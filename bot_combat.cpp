//
// What a bot does with its job: heals, buffs, songs, nukes, enfeebles, abilities and weapon skills.
//
//   Every action goes through the same client packet a player would send, so the
//   server's own checks (range, MP, recasts, claim) still apply. Attempts are
//   throttled per action so a refused one isn't retried every tick.
//

#include "bots.h"
#include "bot_party_ready.h"
#include "bot_sleep_fix.h"
#include "bot_spell_base_data.h" // S415 LSBUP

#include "common/logging.h"
#include "common/utils.h"

#include "map/ability.h"
#include "map/ai/ai_container.h"
#include "map/ai/states/magic_state.h"
#include "map/ai/controllers/player_controller.h"
#include "map/entities/char_entity.h"
#include "map/mob_spell_container.h"
#include "map/entities/mob_entity.h"
#include "map/enmity_container.h"
#include "map/entities/pet_entity.h"
#include "map/entities/trust_entity.h"
#include "map/items/item_weapon.h"
#include "map/party.h"
#include "map/recast_container.h"
#include "map/spell.h"
#include "map/status_effect.h"
#include "map/status_effect_container.h"
#include "map/utils/battleutils.h"
#include "map/utils/charutils.h"
#include "map/utils/petutils.h"
#include "map/utils/zoneutils.h"
#include "map/zone.h"
#include "common/xirand.h"
#include "map/weapon_skill.h"

#include <algorithm>
#include <cctype>
#include <array>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <span>
#include <string_view>
#include <tuple>
#include <list>
#include <map>
#include <vector>

namespace bots
{

// m_Abilities is 512 bits. Blood pacts start at ABILITY_HEALING_RUBY and live in m_PetCommands, offset by that.
auto knowsAbility(CCharEntity* PChar, const uint16 id) -> bool
{
    if (id >= ABILITY_HEALING_RUBY)
    {
        return charutils::hasPetAbility(PChar, id - ABILITY_HEALING_RUBY);
    }
    return charutils::hasAbility(PChar, id);
}

namespace
{

using xi::Job;
using xi::StatusEffect;

constexpr float kSpellRange      = 20.0f;
constexpr uint8 kDangerHPP       = 35; // while the main healer can still cure, another bot steps in only this low
constexpr int64 kHateMargin      = 80; // percent of the holder's enmity a damage dealer stays under
constexpr uint8 kWhmCureHPP      = 75;
constexpr uint8 kHasteTankMPP    = 50; // a healer hastes the tank down to this
constexpr uint8 kHasteAllMPP     = 85; // and every melee above this
constexpr uint8 kStrangerCureMPP = 50; // a passer-by is cured only with this much MP left
constexpr uint8 kStrangerBuffMPP = 90; // and given Protect or Shell only with this

// Everyone in the party in this zone, trusts and the dead included.
auto partyMembersAll(CCharEntity* PChar) -> std::vector<CBattleEntity*>
{
    std::vector<CBattleEntity*> members{ PChar };
    for (auto* PMember : withTrusts(PChar))
    {
        if (PMember != PChar && PMember->getZone() == PChar->getZone())
        {
            members.push_back(PMember);
        }
    }
    return members;
}

// Throttle keys: spells by id, abilities and weapon skills offset past them.
constexpr uint32 kAbilityKey = 0x10000;
constexpr uint32 kSkillKey   = 0x20000;
constexpr uint32 kShootKey   = 0x40000;
constexpr uint32 kTellKey    = 0x50000;
constexpr uint32 kKindKey    = 0x60000; // buffs on strangers, by effect
constexpr uint32 kRaisedKey  = 0x70000;
constexpr uint32 kItemKey     = 0x80000;
constexpr uint32 kHealSkipKey  = 0xD0000; // a cure that was not cast, by reason

constexpr float kNoticeRange = 40.0f; // how far a bot notices someone it could help

constexpr auto kReleaseAfter = std::chrono::seconds(20);
constexpr auto kChainOpens   = std::chrono::seconds(3); // a skill this soon after the last only reopens
constexpr auto kChainHold    = std::chrono::seconds(6); // how long an opener is left for someone who can close it

// While it's set, the bot is doing what it was told to, so what it was told to stop doesn't hold it back.
struct Directed
{
    Bot&       bot;
    const bool before;

    explicit Directed(Bot& who, const bool on = true)
    : bot(who)
    , before(who.directed)
    {
        bot.directed = before || on;
    }
    ~Directed()
    {
        bot.directed = before;
    }
    Directed(const Directed&)            = delete;
    Directed& operator=(const Directed&) = delete;
};

// The effect that shows a spell is still on: the spell table's, or for enfeebles (which it leaves out) what they give.
auto keptEffect(const xi::Spell id) -> std::optional<StatusEffect>
{
    auto* PSpell = spell::GetSpell(id);
    if (PSpell == nullptr)
    {
        return std::nullopt;
    }
    if (const auto effect = PSpell->statusEffect())
    {
        return *effect;
    }
    static const std::map<std::string, StatusEffect> enfeebles = {
        { "dia", StatusEffect::Dia },          { "bio", StatusEffect::Bio },           { "slow", StatusEffect::Slow },
        { "paralyze", StatusEffect::Paralysis }, { "blind", StatusEffect::Blindness }, { "silence", StatusEffect::Silence },
        { "gravity", StatusEffect::Weight },   { "bind", StatusEffect::Bind },         { "poison", StatusEffect::Poison },
        { "poisonga", StatusEffect::Poison },  { "addle", StatusEffect::Addle },       { "burn", StatusEffect::Burn },
        { "frost", StatusEffect::Frost },      { "choke", StatusEffect::Choke },       { "rasp", StatusEffect::Rasp },
        { "shock", StatusEffect::Shock },      { "drown", StatusEffect::Drown },       { "battlefield_elegy", StatusEffect::Elegy },
        { "carnage_elegy", StatusEffect::Elegy }, { "foe_requiem", StatusEffect::Requiem },
    };
    const auto it = enfeebles.find(familyName(PSpell->getName()));
    return it != enfeebles.end() ? std::optional(it->second) : std::nullopt;
}

auto isSleep(const std::string& family) -> bool
{
    return family.find("sleep") != std::string::npos || family.find("lullaby") != std::string::npos || family == "repose";
}

// Something the party told this bot to stop using.
auto restrained(const Bot& bot, CSpell* PSpell) -> bool
{
    const auto& told = bot.directives;
    if (bot.directed || (told.restraints == 0 && told.avoid.empty()))
    {
        return false;
    }

    const auto family  = familyName(PSpell->getName());
    const bool hostile = (PSpell->getValidTarget() & xi::TargetType::Enemy) != xi::TargetType::None;
    const bool lasting = keptEffect(PSpell->getID()).has_value();
    const bool sleep   = isSleep(family);
    return std::ranges::contains(told.avoid, family) || ((told.restraints & kNoSleeps) && sleep) ||
           ((told.restraints & kNoSongs) && PSpell->getSpellGroup() == xi::SpellGroup::Song) ||
           ((told.restraints & kNoNukes) && hostile && !lasting && PSpell->getSkillType() == xi::SkillType::ElementalMagic) ||
           ((told.restraints & kNoEnfeebles) && hostile && lasting && !sleep) ||
           ((told.restraints & kNoBuffs) && !hostile && PSpell->getSkillType() == xi::SkillType::EnhancingMagic);
}

// Beastmen proc when magic, a weaponskill, or a job ability lands on them (dynamis_beastmen.lua).
// Those choices stay with the players. A cure, a buff, or a self ability does not land on the mob.
auto dynamisFight(const CCharEntity* PChar) -> bool
{
    return dynamisOn() && PChar != nullptr && PChar->loc.zone != nullptr && dynamisZone(PChar->getZone());
}

auto dynamisMob(const CCharEntity* PChar, const CBattleEntity* PTarget) -> bool
{
    return dynamisFight(PChar) && PTarget != nullptr && PTarget->objtype == TYPE_MOB;
}

auto pretty(std::string name) -> std::string;

// Party-local "I'm casting this on them", so two bots don't start the same spell in one tick.
// A few seconds covers the cast; the mob's effect container is what lasts after that.
constexpr uint16 kCureClaim  = 0xFFFE;
constexpr uint16 kSleepClaim = 0xFFFD; // PARTY_SLEEP_FIX: one sleeper per extra monster
constexpr uint16 kRaiseClaim = 0xFFFC; // RAISE_KNOWN_FIX: one Raise per body
constexpr auto   kRaiseHold  = std::chrono::seconds(18); // its cast is 15
constexpr uint32 kSkipLogKey = 0xA0000;
constexpr auto   kClaimHold  = std::chrono::seconds(6);
constexpr auto   kCureHold   = std::chrono::seconds(1); // added on top of the cast or the waltz animation
constexpr auto   kBuffLead   = std::chrono::seconds(20);

struct ClaimKey
{
    uint32 party{};
    uint32 target{};
    uint16 family{};

    auto operator<(const ClaimKey& other) const -> bool
    {
        if (party != other.party)
        {
            return party < other.party;
        }
        if (target != other.target)
        {
            return target < other.target;
        }
        return family < other.family;
    }
};

struct CastClaim
{
    uint32            casterId{};
    std::string       casterName;
    timer::time_point until{};
};

std::map<ClaimKey, CastClaim> castClaims;

auto partyKey(const CCharEntity* PChar) -> uint32
{
    return PChar->PParty != nullptr ? PChar->PParty->GetPartyID() : PChar->id;
}

auto pruneClaims(const timer::time_point tick) -> void
{
    if (castClaims.size() < 64)
    {
        return;
    }
    std::erase_if(castClaims, [&](const auto& entry) { return tick >= entry.second.until; });
}

// Another party member's live claim, if they aren't us.
auto claimedBy(CCharEntity* PChar, const uint32 targetId, const uint16 family, const timer::time_point tick) -> std::optional<std::string>
{
    pruneClaims(tick);
    const auto it = castClaims.find(ClaimKey{ partyKey(PChar), targetId, family });
    if (it == castClaims.end() || tick >= it->second.until || it->second.casterId == PChar->id)
    {
        return std::nullopt;
    }
    return it->second.casterName;
}

auto claimCast(CCharEntity* PChar, const uint32 targetId, const uint16 family, const timer::duration hold, const timer::time_point tick) -> void
{
    pruneClaims(tick);
    castClaims[ClaimKey{ partyKey(PChar), targetId, family }] = CastClaim{ PChar->id, PChar->getName(), tick + hold };
}

// Dia and Bio are one slot: the spell scripts delete the other when the new tier is higher.
// The six elemental DoTs are one slot too, so the party doesn't layer Burn and Shock.
constexpr uint16 kDiaFamily = static_cast<uint16>(StatusEffect::Dia);
constexpr uint16 kDotFamily = static_cast<uint16>(StatusEffect::Burn);

auto debuffFamily(CSpell* PSpell) -> std::optional<uint16>
{
    const auto fromEffect = [](const StatusEffect effect) -> std::optional<uint16>
    {
        switch (effect)
        {
            case StatusEffect::Dia:
            case StatusEffect::Bio:
                return kDiaFamily;
            case StatusEffect::Burn:
            case StatusEffect::Frost:
            case StatusEffect::Choke:
            case StatusEffect::Rasp:
            case StatusEffect::Shock:
            case StatusEffect::Drown:
                return kDotFamily;
            case StatusEffect::Slow:
            case StatusEffect::Paralysis:
            case StatusEffect::Blindness:
            case StatusEffect::Silence:
            case StatusEffect::Weight:
            case StatusEffect::Poison:
            case StatusEffect::Addle:
            case StatusEffect::Bind:
            case StatusEffect::Elegy:
            case StatusEffect::Requiem:
                return static_cast<uint16>(effect);
            default:
                return std::nullopt;
        }
    };

    switch (PSpell->getSpellFamily())
    {
        case xi::SpellFamily::Dia:
        case xi::SpellFamily::Diaga:
        case xi::SpellFamily::Bio:
            return kDiaFamily;
        case xi::SpellFamily::EleDot:
            return kDotFamily;
        case xi::SpellFamily::Poison:
        case xi::SpellFamily::Poisonga:
            return static_cast<uint16>(StatusEffect::Poison);
        case xi::SpellFamily::Slow:
            return static_cast<uint16>(StatusEffect::Slow);
        case xi::SpellFamily::Paralyze:
            return static_cast<uint16>(StatusEffect::Paralysis);
        case xi::SpellFamily::Blind:
            return static_cast<uint16>(StatusEffect::Blindness);
        case xi::SpellFamily::Gravity:
            return static_cast<uint16>(StatusEffect::Weight);
        default:
            break;
    }
    if (const auto effect = keptEffect(PSpell->getID()))
    {
        return fromEffect(*effect);
    }
    return std::nullopt;
}

// Tiers the spell scripts pass to addStatusEffect. Dia/Bio share a ladder; a higher one deletes the lower.
auto spellTier(CSpell* PSpell) -> uint16
{
    switch (PSpell->getID())
    {
        case xi::Spell::Dia:
        case xi::Spell::Diaga:
            return 1;
        case xi::Spell::Bio:
            return 2;
        case xi::Spell::DiaIi:
        case xi::Spell::DiagaIi:
            return 3;
        case xi::Spell::BioIi:
            return 4;
        case xi::Spell::DiaIii:
        case xi::Spell::DiagaIii:
            return 5;
        case xi::Spell::BioIii:
            return 6;
        case xi::Spell::DiaIv:
        case xi::Spell::DiagaIv:
            return 7;
        case xi::Spell::BioIv:
            return 8;
        case xi::Spell::DiaV:
        case xi::Spell::DiagaV:
            return 9;
        case xi::Spell::BioV:
            return 10;
        case xi::Spell::Slow:
            return 3;
        case xi::Spell::SlowIi:
            return 7;
        case xi::Spell::Slowga:
            return 8;
        case xi::Spell::Paralyze:
            return 1;
        case xi::Spell::ParalyzeIi:
            return 3;
        case xi::Spell::Paralyga:
            return 2;
        case xi::Spell::Blind:
            return 1;
        case xi::Spell::BlindIi:
            return 3;
        case xi::Spell::Blindga:
            return 2;
        case xi::Spell::Gravity:
            return 1;
        case xi::Spell::GravityIi:
            return 2;
        default:
            break;
    }
    const auto tier = PSpell->statusEffectTier();
    return tier != 0 ? tier : 1;
}

// Poison, Silence, Addle, and Bind never overwrite, so a higher tier does not replace what's on.
auto noOverwrite(const uint16 family) -> bool
{
    switch (static_cast<StatusEffect>(family))
    {
        case StatusEffect::Poison:
        case StatusEffect::Silence:
        case StatusEffect::Addle:
        case StatusEffect::Bind:
            return true;
        default:
            return false;
    }
}

auto effectTier(CBattleEntity* PTarget, const StatusEffect effect) -> std::optional<uint16>
{
    auto* PEffect = PTarget->StatusEffectContainer->GetStatusEffect(effect);
    if (PEffect == nullptr)
    {
        return std::nullopt;
    }
    return PEffect->GetTier();
}

auto dotLanded(CBattleEntity* PTarget) -> bool
{
    return PTarget->StatusEffectContainer->HasStatusEffect(
        { StatusEffect::Burn, StatusEffect::Frost, StatusEffect::Choke, StatusEffect::Rasp, StatusEffect::Shock, StatusEffect::Drown });
}

// True when this tier would not land, or when a cheaper tier of the same job is already doing it.
// A standing keep_up (directed) may still raise a weaker tier to the one it was told to keep.
auto debuffBlocked(const Bot& bot, CSpell* PSpell, CBattleEntity* PTarget) -> bool
{
    const auto family = debuffFamily(PSpell);
    if (!family)
    {
        return false;
    }

    const auto tier = spellTier(PSpell);
    const auto blocks = [&](const std::optional<uint16>& have) -> bool
    {
        if (!have)
        {
            return false;
        }
        if (!bot.directed || noOverwrite(*family) || *have == 0)
        {
            return true;
        }
        return *have >= tier;
    };

    if (*family == kDiaFamily)
    {
        return blocks(effectTier(PTarget, StatusEffect::Dia)) || blocks(effectTier(PTarget, StatusEffect::Bio));
    }
    if (*family == kDotFamily)
    {
        if (!bot.directed)
        {
            return dotLanded(PTarget);
        }
        if (const auto effect = keptEffect(PSpell->getID()))
        {
            return PTarget->StatusEffectContainer->HasStatusEffect(*effect);
        }
        return dotLanded(PTarget);
    }
    if (const auto effect = keptEffect(PSpell->getID()))
    {
        return blocks(effectTier(PTarget, *effect));
    }
    return false;
}

auto castingName(CCharEntity* PChar, CBattleEntity* PTarget, const uint16 family) -> std::optional<std::string>
{
    for (auto* PMember : withTrusts(PChar))
    {
        if (PMember == PChar || PMember->PAI == nullptr || !PMember->PAI->IsCurrentState<CMagicState>())
        {
            continue;
        }
        auto* PState = static_cast<CMagicState*>(PMember->PAI->GetCurrentState());
        auto* PSpell = PState->GetSpell();
        if (PSpell == nullptr || PState->target() != PTarget)
        {
            continue;
        }
        if (const auto theirs = debuffFamily(PSpell); theirs && *theirs == family)
        {
            return std::string(PMember->getName());
        }
    }
    return std::nullopt;
}

// Who already has this debuff covered: the mob, a caster mid-spell, or a party claim. Empty if it's free.
auto redundantDebuff(const Bot& bot, CSpell* PSpell, CBattleEntity* PTarget, CCharEntity* PChar, const timer::time_point tick) -> std::optional<std::string>
{
    const auto family = debuffFamily(PSpell);
    if (!family)
    {
        return std::nullopt;
    }
    if (debuffBlocked(bot, PSpell, PTarget))
    {
        return std::string("mob");
    }
    if (auto name = castingName(PChar, PTarget, *family))
    {
        return name;
    }
    return claimedBy(PChar, PTarget->id, *family, tick);
}

auto noteSkip(Bot& bot, CCharEntity* PChar, CSpell* PSpell, CBattleEntity* PTarget, const uint16 family, const std::string& who, const timer::time_point tick) -> void
{
    if (throttle(bot, kSkipLogKey | family, PTarget->id, std::chrono::seconds(30), tick))
    {
        ShowInfoFmt("bots: {} skips {} on {} ({} has it)", PChar->getName(), pretty(PSpell->getName()), PTarget->getName(), who);
    }
}

// WHM, RDM, SCH, and a GEO with a cure sub keep MP back for an emergency cure.
auto keepsCureMp(const CBattleEntity* PEntity) -> bool
{
    if (PEntity == nullptr || PEntity->GetMaxMP() == 0)
    {
        return false;
    }
    const auto job = PEntity->GetMJob();
    if (job == Job::WHM || job == Job::RDM || job == Job::SCH)
    {
        return true;
    }
    return job == Job::GEO && (PEntity->GetSJob() == Job::WHM || PEntity->GetSJob() == Job::RDM);
}

auto savingCureMp(const Bot& bot) -> bool
{
    const auto* PChar = bot.entity();
    return !bot.directed && keepsCureMp(PChar) && PChar->GetMPP() < healerMpReserve();
}

auto isCureSpell(CSpell* PSpell) -> bool
{
    const auto id = PSpell->getID();
    return PSpell->isCure() || id == xi::Spell::MagicFruit || id == xi::Spell::WildCarrot || id == xi::Spell::HealingBreeze || id == xi::Spell::Pollen;
}

// The reserve is for cures. A caster under it can still refresh its own MP, reraise itself, or sleep
// whatever is about to kill it.
auto reserveAllows(CSpell* PSpell, CBattleEntity* PTarget, CCharEntity* PChar) -> bool
{
    if (isCureSpell(PSpell) || PSpell->isNa() || PSpell->isRaise())
    {
        return true;
    }
    if (PTarget == PChar && (PSpell->getSpellFamily() == xi::SpellFamily::Refresh || PSpell->getSpellFamily() == xi::SpellFamily::Reraise))
    {
        return true;
    }
    return isSleep(familyName(PSpell->getName())) && PChar->GetHPP() < kEmergencyHPP && PTarget != nullptr && PTarget->GetBattleTarget() == PChar;
}

// A cure already spoken for: a party claim, or a member mid-cast on this target.
auto cureIncoming(CCharEntity* PChar, CBattleEntity* PTarget, const timer::time_point tick) -> bool
{
    if (claimedBy(PChar, PTarget->id, kCureClaim, tick))
    {
        return true;
    }
    for (auto* PMember : withTrusts(PChar))
    {
        if (PMember == PChar || PMember->PAI == nullptr || !PMember->PAI->IsCurrentState<CMagicState>())
        {
            continue;
        }
        auto* PState = static_cast<CMagicState*>(PMember->PAI->GetCurrentState());
        auto* PSpell = PState->GetSpell();
        if (PSpell != nullptr && PState->target() == PTarget && isCureSpell(PSpell))
        {
            return true;
        }
    }
    return false;
}

auto partyBuffOf(CSpell* PSpell) -> std::optional<StatusEffect>
{
    switch (PSpell->getSpellFamily())
    {
        case xi::SpellFamily::Protect:
        case xi::SpellFamily::Protectra:
            return StatusEffect::Protect;
        case xi::SpellFamily::Shell:
        case xi::SpellFamily::Shellra:
            return StatusEffect::Shell;
        case xi::SpellFamily::Haste:
            return StatusEffect::Haste;
        case xi::SpellFamily::Refresh:
            return StatusEffect::Refresh;
        case xi::SpellFamily::Regen:
            return StatusEffect::Regen;
        default:
            return std::nullopt;
    }
}

auto buffLadder(const StatusEffect effect) -> std::span<const xi::Spell>
{
    static constexpr xi::Spell protect[] = { xi::Spell::ProtectV, xi::Spell::ProtectIv, xi::Spell::ProtectIii, xi::Spell::ProtectIi, xi::Spell::Protect };
    static constexpr xi::Spell shell[]   = { xi::Spell::ShellV, xi::Spell::ShellIv, xi::Spell::ShellIii, xi::Spell::ShellIi, xi::Spell::Shell };
    static constexpr xi::Spell haste[]   = { xi::Spell::HasteIi, xi::Spell::Haste };
    static constexpr xi::Spell refresh[] = { xi::Spell::RefreshIii, xi::Spell::RefreshIi, xi::Spell::Refresh };
    static constexpr xi::Spell regen[]   = { xi::Spell::RegenV, xi::Spell::RegenIv, xi::Spell::RegenIii, xi::Spell::RegenIi, xi::Spell::Regen };
    switch (effect)
    {
        case StatusEffect::Protect:
            return protect;
        case StatusEffect::Shell:
            return shell;
        case StatusEffect::Haste:
            return haste;
        case StatusEffect::Refresh:
            return refresh;
        case StatusEffect::Regen:
            return regen;
        default:
            return std::span<const xi::Spell>{};
    }
}

// spell::CanUseSpell checks the job and the level only. The server casts through CCharEntity::CanUseSpell,
// which also requires the spell to be learned. An unlearned Protect used to pass here, get packet-sent,
// and never land, so the 30s throttle fired again for the whole hour.
auto spellReady(CBattleEntity* PEntity, CSpell* PSpell) -> bool
{
    if (PEntity == nullptr || PSpell == nullptr)
    {
        return false;
    }
    if (auto* PChar = dynamic_cast<CCharEntity*>(PEntity))
    {
        // hasSpell is what the server requires. CanUseSpell also folds in the magic recast, which would
        // make a learned Protect look unknown for the whole recast and hand the buff to someone else.
        return charutils::hasSpell(PChar, static_cast<uint16>(PSpell->getID())) != 0 && spell::CanUseSpell(PChar, PSpell);
    }
    return spell::CanUseSpell(PEntity, PSpell);
}

auto knowsBuff(CCharEntity* PChar, const StatusEffect effect) -> bool
{
    return std::ranges::any_of(buffLadder(effect), [&](const xi::Spell id)
                               {
                                   auto* PSpell = spell::GetSpell(id);
                                   return spellReady(PChar, PSpell);
                               });
}

auto ownerCanBuff(CBattleEntity* POwner, const StatusEffect effect) -> bool
{
    if (POwner == nullptr || POwner->isDead() || POwner->StatusEffectContainer->HasStatusEffect(StatusEffect::Silence))
    {
        return false;
    }
    if (keepsCureMp(POwner) && POwner->GetMPP() < healerMpReserve())
    {
        return false;
    }
    // CanUseSpell reads a trust's spell list. A trust without one is not an owner.
    if (POwner->objtype == TYPE_TRUST && static_cast<CMobEntity*>(POwner)->m_SpellListContainer == nullptr)
    {
        return false;
    }
    return std::ranges::any_of(buffLadder(effect), [&](const xi::Spell id)
                               {
                                   auto* PSpell = spell::GetSpell(id);
                                   return spellReady(POwner, PSpell) && POwner->health.mp >= PSpell->getMPCost();
                               });
}

// A player or a trust white mage in this zone. A bot white mage is not one of these.
auto outsideWhm(CBattleEntity* PMember, const CCharEntity* PChar) -> bool
{
    if (PMember->isDead() || PMember->getZone() != PChar->getZone() || PMember->GetMJob() != Job::WHM)
    {
        return false;
    }
    if (PMember->objtype == TYPE_TRUST)
    {
        return true;
    }
    const auto* PCaster = dynamic_cast<const CCharEntity*>(PMember);
    return PCaster != nullptr && !isPoolChar(PCaster->id);
}

// One caster keeps each party buff. A living player or trust white mage here owns it when they can cast it.
// Otherwise a bot: white mage, then scholar, then red mage, except Refresh (red mage, then scholar) and Regen.
auto chooseBuffOwner(CCharEntity* PChar, const StatusEffect effect) -> CBattleEntity*
{
    CBattleEntity* PWhm = nullptr;
    for (auto* PMember : withTrusts(PChar))
    {
        if (!outsideWhm(PMember, PChar) || !ownerCanBuff(PMember, effect))
        {
            continue;
        }
        if (PWhm == nullptr || PMember->GetMLevel() > PWhm->GetMLevel() || (PMember->GetMLevel() == PWhm->GetMLevel() && PMember->id < PWhm->id))
        {
            PWhm = PMember;
        }
    }
    if (PWhm != nullptr)
    {
        return PWhm;
    }

    if (PChar->PParty == nullptr)
    {
        return PChar;
    }

    const auto rank = [&](const CCharEntity* PMember)
    {
        const auto job = PMember->GetMJob();
        int        place = 0;
        if (effect == StatusEffect::Refresh)
        {
            place = job == Job::RDM ? 3 : job == Job::SCH ? 2 : 0;
        }
        else if (effect == StatusEffect::Regen)
        {
            place = job == Job::WHM ? 3 : job == Job::SCH ? 2 : 0;
        }
        else
        {
            place = job == Job::WHM ? 3 : job == Job::SCH ? 2 : job == Job::RDM ? 1 : 0;
        }
        return std::tuple(place, static_cast<int>(PMember->GetMLevel()));
    };

    CCharEntity* PBest = nullptr;
    for (auto* PMember : withTrusts(PChar))
    {
        auto* PCaster = dynamic_cast<CCharEntity*>(PMember);
        if (PCaster == nullptr || PCaster->isDead() || PCaster->getZone() != PChar->getZone() || !isPoolChar(PCaster->id) || !knowsBuff(PCaster, effect))
        {
            continue;
        }
        if (PBest == nullptr || rank(PCaster) > rank(PBest) || (rank(PCaster) == rank(PBest) && PCaster->id < PBest->id))
        {
            PBest = PCaster;
        }
    }
    return PBest != nullptr ? PBest : PChar;
}

struct BuffOwnerHit
{
    timer::time_point tick{};
    uint32            party{};
    StatusEffect      effect{};
    CBattleEntity*    owner{};
};

std::vector<BuffOwnerHit> buffOwnerHits;

// One answer per party, effect, and tick. The next tick looks again.
auto buffOwner(CCharEntity* PChar, const StatusEffect effect, const timer::time_point tick) -> CBattleEntity*
{
    const auto party = partyKey(PChar);
    if (!buffOwnerHits.empty() && buffOwnerHits.front().tick != tick)
    {
        buffOwnerHits.clear();
    }
    if (const auto it = std::ranges::find_if(buffOwnerHits, [&](const BuffOwnerHit& hit) { return hit.party == party && hit.effect == effect; });
        it != buffOwnerHits.end())
    {
        return it->owner;
    }
    auto* POwner = chooseBuffOwner(PChar, effect);
    buffOwnerHits.push_back(BuffOwnerHit{ tick, party, effect, POwner });
    return POwner;
}

auto ownsBuff(const Bot& bot, const StatusEffect effect, const timer::time_point tick) -> bool
{
    if (bot.directed)
    {
        return true;
    }
    auto* POwner = buffOwner(bot.entity(), effect, tick);
    return POwner == nullptr || POwner == bot.entity() || !ownerCanBuff(POwner, effect);
}

// buff() already decided this bot owns the effect. tryCast does not look the owner up again.
struct BuffChecked
{
    const Bot*   bot;
    StatusEffect effect;
    BuffChecked* prev;

    static auto stack() -> BuffChecked*&
    {
        static BuffChecked* top = nullptr;
        return top;
    }

    BuffChecked(const Bot& who, const StatusEffect which)
    : bot(&who)
    , effect(which)
    , prev(stack())
    {
        stack() = this;
    }
    ~BuffChecked()
    {
        stack() = prev;
    }
    BuffChecked(const BuffChecked&)            = delete;
    BuffChecked& operator=(const BuffChecked&) = delete;

    static auto covers(const Bot& who, const StatusEffect which) -> bool
    {
        for (auto* at = stack(); at != nullptr; at = at->prev)
        {
            if (at->bot == &who && at->effect == which)
            {
                return true;
            }
        }
        return false;
    }
};

auto partyTarget(CCharEntity* PChar, const CBattleEntity* PTarget) -> bool
{
    if (PTarget == PChar)
    {
        return true;
    }
    return PChar->PParty != nullptr && std::ranges::any_of(withTrusts(PChar), [&](const CBattleEntity* PMember) { return PMember == PTarget; });
}

// Missing, or about to wear. A buff with no duration is left alone.
auto buffFalling(CBattleEntity* PTarget, const StatusEffect effect, const timer::time_point tick) -> bool
{
    auto* PEffect = PTarget->StatusEffectContainer->GetStatusEffect(effect);
    if (PEffect == nullptr)
    {
        return true;
    }
    if (PEffect->GetDuration() <= 0s)
    {
        return false;
    }
    return PEffect->GetStartTime() + PEffect->GetDuration() - tick < kBuffLead;
}

auto isPartyBuff(const StatusEffect effect) -> bool
{
    switch (effect)
    {
        case StatusEffect::Protect:
        case StatusEffect::Shell:
        case StatusEffect::Haste:
        case StatusEffect::Refresh:
        case StatusEffect::Regen:
            return true;
        default:
            return false;
    }
}

// MP for the cheapest cure this healer can cast. Empty when it has no cure.
auto cheapestCureMp(CBattleEntity* PHealer) -> std::optional<uint16>
{
    static constexpr std::array<xi::Spell, 6> cures = { xi::Spell::Cure, xi::Spell::CureIi, xi::Spell::CureIii, xi::Spell::CureIv, xi::Spell::CureV, xi::Spell::CureVi };
    std::optional<uint16>       cheapest;
    for (const auto id : cures)
    {
        auto* PSpell = spell::GetSpell(id);
        if (PSpell == nullptr || !spell::CanUseSpell(PHealer, PSpell))
        {
            continue;
        }
        const auto cost = PSpell->getMPCost();
        if (!cheapest || cost < *cheapest)
        {
            cheapest = cost;
        }
    }
    return cheapest;
}

// The main healer can't take this cure: dead, short the MP for its cheapest cure, already casting, or unable to act.
// The 20% reserve is MP it keeps so it can still cure, so that alone does not make it unavailable.
auto healerUnavailable(CBattleEntity* PHealer) -> bool
{
    if (PHealer == nullptr || PHealer->isDead())
    {
        return true;
    }
    const auto cost = cheapestCureMp(PHealer);
    if (!cost || PHealer->health.mp < *cost)
    {
        return true;
    }
    if (PHealer->PAI != nullptr && PHealer->PAI->IsCurrentState<CMagicState>())
    {
        return true;
    }
    if (auto* PChar = dynamic_cast<CCharEntity*>(PHealer); PChar != nullptr && !canAct(PChar))
    {
        return true;
    }
    return false;
}

auto tryCast(Bot& bot, PacketSystem& packets, const xi::Spell id, CBattleEntity* PTarget, const timer::duration cooldown, const timer::time_point tick) -> bool
{
    auto* PChar  = bot.entity();
    auto* PSpell = spell::GetSpell(id);

    // Nukes, enfeebles, and sleeps. Party cures and songs have no xi::TargetType::Enemy bit.
    if (PSpell != nullptr && dynamisMob(PChar, PTarget) && (PSpell->getValidTarget() & xi::TargetType::Enemy) != xi::TargetType::None)
    {
        return false;
    }

    if (PSpell == nullptr || !spellReady(PChar, PSpell) || restrained(bot, PSpell) || PChar->health.mp < PSpell->getMPCost() ||
        PChar->PRecastContainer->HasRecast(xi::RecastType::Magic, static_cast<xi::Recast>(id), 0s) || distance(PChar->loc.p, PTarget->loc.p) > kSpellRange)
    {
        return false;
    }

    const bool cure = isCureSpell(PSpell);
    if (!reserveAllows(PSpell, PTarget, PChar) && savingCureMp(bot))
    {
        return false;
    }

    uint16     claimFamily = 0;
    auto       claimFor    = kClaimHold;
    if (const auto buff = partyBuffOf(PSpell))
    {
        if (!buffFalling(PTarget, *buff, tick))
        {
            return false;
        }
        if (!bot.directed && partyTarget(PChar, PTarget) && !BuffChecked::covers(bot, *buff) && !ownsBuff(bot, *buff, tick))
        {
            return false;
        }
        if (claimedBy(PChar, PTarget->id, static_cast<uint16>(*buff), tick))
        {
            return false;
        }
        claimFamily = static_cast<uint16>(*buff);
    }
    else if (cure)
    {
        if (cureIncoming(PChar, PTarget, tick))
        {
            return false;
        }
        claimFamily = kCureClaim;
        claimFor    = std::chrono::ceil<std::remove_cvref_t<decltype(claimFor)>>(PSpell->getCastTime() + kCureHold);
    }
    else if (const auto who = redundantDebuff(bot, PSpell, PTarget, PChar, tick))
    {
        // Already on the mob is not a line. Log when another member has claimed it or is casting it.
        if (*who != "mob")
        {
            if (const auto family = debuffFamily(PSpell))
            {
                noteSkip(bot, PChar, PSpell, PTarget, *family, *who, tick);
            }
        }
        return false;
    }
    else if (const auto family = debuffFamily(PSpell))
    {
        claimFamily = *family;
    }

    if (!throttle(bot, static_cast<uint32>(id), PTarget->id, cooldown, tick))
    {
        return false;
    }

    if (claimFamily != 0)
    {
        claimCast(PChar, PTarget->id, claimFamily, claimFor, tick);
    }
    castSpell(bot, packets, id, PTarget);
    noteSoloCast(bot, PChar, PSpell, PTarget);
    return true;
}

// Highest tier first; the first one the bot can cast goes.
auto castBest(Bot& bot, PacketSystem& packets, const std::initializer_list<xi::Spell> ladder, CBattleEntity* PTarget, const timer::duration cooldown, const timer::time_point tick) -> bool
{
    return std::ranges::any_of(ladder,
                               [&](const xi::Spell id)
                               {
                                   return tryCast(bot, packets, id, PTarget, cooldown, tick);
                               });
}

auto castLadder(Bot& bot, PacketSystem& packets, const std::vector<xi::Spell>& ladder, CBattleEntity* PTarget, const timer::duration cooldown, const timer::time_point tick) -> bool
{
    return std::ranges::any_of(ladder, [&](const xi::Spell id) { return tryCast(bot, packets, id, PTarget, cooldown, tick); });
}

// Cheapest tier first. A standing keep_up still walks the ladder it was given, asked spell first.
auto castCheapest(Bot& bot, PacketSystem& packets, const std::vector<xi::Spell>& ladder, CBattleEntity* PTarget, const timer::duration cooldown, const timer::time_point tick) -> bool
{
    for (auto it = ladder.rbegin(); it != ladder.rend(); ++it)
    {
        if (tryCast(bot, packets, *it, PTarget, cooldown, tick))
        {
            return true;
        }
    }
    return false;
}

auto tryAbility(Bot& bot, PacketSystem& packets, const uint16 id, CBattleEntity* PTarget, const timer::time_point tick) -> bool
{
    auto* PChar    = bot.entity();
    auto* PAbility = ability::GetAbility(id);
    const auto told = [&]
    {
        return !bot.directed && (((bot.directives.restraints & kNoProvoke) && id == ABILITY_PROVOKE) ||
                                 (!bot.directives.avoid.empty() && std::ranges::contains(bot.directives.avoid, familyName(PAbility->getName()))));
    };

    // Provoke, bash, jump, mug, blood pacts, Fight, and Assault. A self buff and a curing waltz target a player.
    if (dynamisMob(PChar, PTarget))
    {
        return false;
    }

    if (PAbility == nullptr || !knowsAbility(PChar, id) || told() || PChar->PRecastContainer->HasRecast(xi::RecastType::Ability, PAbility->getRecastId(), 0s) ||
        !throttle(bot, kAbilityKey | id, PTarget->id, std::chrono::seconds(5), tick))
    {
        return false;
    }

    useAbility(bot, packets, id, PTarget);
    return true;
}

using SleepTries = sleepfix::Tries;

// Sleep casts per monster, shared by every bot: reset when one lands, given up after a few resists.
std::map<uint32, SleepTries> sleepTries;

constexpr int   kSleepTries  = sleepfix::kTries;
constexpr float kHordeRadius = 10.0f; // Horde Lullaby this close to another monster would put it to sleep too
constexpr uint8 kNotWorthHPP = 25;    // an add this low is killed, not slept

enum class SleepKind : uint8
{
    Single, // one add, or one next to the monster being fought
    Area,   // several adds together, clear of the monster being fought
};

constexpr std::array kSleeps = { xi::Spell::HordeLullaby, xi::Spell::FoeLullaby, xi::Spell::Sleepga, xi::Spell::SleepIi, xi::Spell::Sleep };

// PARTY_SLEEP_FIX from here to trySleepOnce.
struct SleepCast
{
    uint32    mob{};
    xi::Spell spell{};
};

// A sleep in the air, by caster. It counts as a try once it has finished.
std::map<uint32, SleepCast> sleepCasts;

void noteSleepLog(const CCharEntity* PChar, const uint32 mobId, const timer::time_point tick)
{
    if (deathLogOn() && PChar->PParty != nullptr && PChar->PParty->GetLeader() != nullptr) // DEATH_LOG: the wipe line's sleep count
    {
        deathlog::noteSleepTry(deathlog::fights(), PChar->PParty->GetLeader()->id, mobId, partyLocalMs(tick));
    }
}

void settleSleep(CCharEntity* PChar, const timer::time_point tick)
{
    const auto it = sleepCasts.find(PChar->id);
    if (it == sleepCasts.end())
    {
        return;
    }
    const auto end = sleepfix::castEnd(PChar->PAI->IsCurrentState<CMagicState>(),
                                       PChar->PRecastContainer->HasRecast(xi::RecastType::Magic, static_cast<xi::Recast>(it->second.spell), 0s));
    if (end == sleepfix::CastEnd::Casting)
    {
        return;
    }
    if (end == sleepfix::CastEnd::Finished)
    {
        sleepfix::noteFinished(sleepTries[it->second.mob], partyLocalMs(tick));
        noteSleepLog(PChar, it->second.mob, tick);
    }
    else
    {
        sleepfix::noteBroken(sleepTries[it->second.mob], partyLocalMs(tick));
    }
    sleepCasts.erase(it);
}

// A real player is on this monster: swinging, casting at it, or holding its claim with nothing else to fight.
auto playerFights(const CCharEntity* PChar, const CBattleEntity* PMob) -> bool
{
    const auto* PTarget = dynamic_cast<const CMobEntity*>(PMob);
    return std::ranges::any_of(realPlayerIds(PChar->getZone()),
                               [&](const uint32 id)
                               {
                                   auto* PPlayer = PChar->loc.zone->GetCharByID(id);
                                   if (PPlayer == nullptr || PPlayer->PAI == nullptr)
                                   {
                                       return false;
                                   }
                                   sleepfix::PlayerFacts f;
                                   const bool            engaged = PPlayer->PAI->IsEngaged() && PPlayer->GetBattleTarget() != nullptr;
                                   f.engagedOnIt                 = engaged && PPlayer->GetBattleTarget() == PMob;
                                   f.engagedElsewhere            = engaged && !f.engagedOnIt;
                                   f.castingAtIt = PPlayer->PAI->IsCurrentState<CMagicState>() && static_cast<CMagicState*>(PPlayer->PAI->GetCurrentState())->target() == PMob;
                                   f.ownsClaim   = PTarget != nullptr && PTarget->m_OwnerID.isSet() && PTarget->m_OwnerID.UniqueNo == id;
                                   return sleepfix::playerFights(f);
                               });
}

// The first of these spells the bot can cast on this monster now and that could hold it. nullopt: leave it alone.
auto sleepFor(CCharEntity* PChar, CBattleEntity* PMob, const std::span<const xi::Spell> spells, const timer::time_point tick) -> std::optional<xi::Spell>
{
    std::optional<xi::Spell> pick;
    sleepfix::AddFacts       f;
    for (const auto id : spells)
    {
        auto* PSpell = spell::GetSpell(id);
        if (PSpell == nullptr || !spellReady(PChar, PSpell) || PChar->health.mp < PSpell->getMPCost() ||
            PChar->PRecastContainer->HasRecast(xi::RecastType::Magic, static_cast<xi::Recast>(id), 0s) ||
            (keepsCureMp(PChar) && PChar->GetMPP() < healerMpReserve() && !reserveAllows(PSpell, PMob, PChar)))
        {
            continue;
        }
        const bool song = PSpell->getSpellGroup() == xi::SpellGroup::Song;
        f.immune        = PMob->hasImmunity(song ? xi::Immunity::LightSleep : xi::Immunity::DarkSleep);
        f.rank          = PMob->getMod(song ? xi::Mod::LIGHT_SLEEP_RES_RANK : xi::Mod::DARK_SLEEP_RES_RANK);
        if (sleepfix::sleepable(f))
        {
            pick = id;
            break;
        }
    }
    if (!pick || PChar->StatusEffectContainer->HasStatusEffect(StatusEffect::Silence))
    {
        return std::nullopt;
    }
    f.dot          = PMob->getMod(xi::Mod::REGEN_DOWN) > 0;
    f.claimed      = claimedBy(PChar, PMob->id, kSleepClaim, tick).has_value();
    f.playerFights = playerFights(PChar, PMob);
    return sleepfix::sleepable(f) ? pick : std::nullopt;
}

// One member's sleep on this monster: Elemental Seal first, then the best sleep that can hold it.
auto trySleepOnce(Bot& bot, PacketSystem& packets, CBattleEntity* PMob, const SleepKind kind, SleepTries& tries, const timer::time_point tick) -> bool
{
    static constexpr std::array area   = { xi::Spell::HordeLullaby, xi::Spell::SleepgaIi, xi::Spell::Sleepga, xi::Spell::FoeLullaby, xi::Spell::SleepIi, xi::Spell::Sleep };
    static constexpr std::array single = { xi::Spell::FoeLullaby, xi::Spell::SleepIi, xi::Spell::Sleep };

    auto* PChar = bot.entity();
    settleSleep(PChar, tick);
    if (tries.casts >= kSleepTries || distance(PChar->loc.p, PMob->loc.p) > kSpellRange || dynamisMob(PChar, PMob))
    {
        return false;
    }
    bool wide = kind == SleepKind::Area;
    if (wide)
    {
        snapshotHot(PChar->loc.zone,
                    [&](CMobEntity* POther)
                    { wide = wide && (POther == PMob || !POther->isAlive() || distance(POther->loc.p, PMob->loc.p) >= kHordeRadius || !playerFights(PChar, POther)); });
    }
    const auto id = sleepFor(PChar, PMob, wide ? std::span<const xi::Spell>(area) : std::span<const xi::Spell>(single), tick);
    if (!id || restrained(bot, spell::GetSpell(*id)))
    {
        return false;
    }

    sleepfix::SealFacts seal;
    seal.blackMage = PChar->GetMJob() == Job::BLM;
    seal.level     = PChar->GetMLevel();
    seal.active    = PChar->StatusEffectContainer->HasStatusEffect(StatusEffect::ElementalSeal);
    seal.song      = spell::GetSpell(*id)->getSpellGroup() == xi::SpellGroup::Song;
    seal.forbidden = (bot.directives.restraints & kNoAbilities) != 0;
    if (sleepfix::sealFirst(seal) && tryAbility(bot, packets, ABILITY_ELEMENTAL_SEAL, PChar, tick))
    {
        claimCast(PChar, PMob->id, kSleepClaim, std::chrono::seconds(5), tick); // or a second mage spends its seal on this one too
        return true;
    }

    if (!tryCast(bot, packets, *id, PMob, std::chrono::seconds(3), tick))
    {
        return false;
    }
    if (!PChar->PAI->IsCurrentState<CMagicState>())
    {
        // The server refused it (line of sight). It counts, or the same refusal comes back every 3 seconds.
        sleepfix::noteFinished(tries, partyLocalMs(tick));
        return false;
    }
    sleepCasts[PChar->id] = SleepCast{ PMob->id, *id };
    claimCast(PChar, PMob->id, kSleepClaim,
              std::chrono::duration_cast<timer::duration>(spell::GetSpell(*id)->getCastTime()) + std::chrono::seconds(3), tick);
    return true;
}

auto trySleep(Bot& bot, PacketSystem& packets, CBattleEntity* PMob, const SleepKind kind, const timer::time_point tick) -> bool
{
    if (sleepTries.size() > 256)
    {
        std::erase_if(sleepTries, [&](const auto& entry) { return partyLocalMs(tick) - entry.second.last > 5 * 60 * 1000; });
    }

    auto& tries = sleepTries[PMob->id];
    sleepfix::forgetOld(tries, partyLocalMs(tick));
    if (partySleepFixOn())
    {
        return trySleepOnce(bot, packets, PMob, kind, tries, tick);
    }
    if (tries.casts >= kSleepTries)
    {
        return false;
    }

    const auto cooldown = std::chrono::seconds(3);
    const bool cast     = kind == SleepKind::Area
                              ? castBest(bot, packets, { xi::Spell::HordeLullaby, xi::Spell::SleepgaIi, xi::Spell::Sleepga, xi::Spell::FoeLullaby, xi::Spell::SleepIi, xi::Spell::Sleep },
                                         PMob, cooldown, tick)
                              : castBest(bot, packets, { xi::Spell::FoeLullaby, xi::Spell::SleepIi, xi::Spell::Sleep }, PMob, cooldown, tick);
    if (cast)
    {
        ++tries.casts;
        tries.last = partyLocalMs(tick);
        if (deathLogOn()) // DEATH_LOG: the wipe line's sleep count
        {
            auto* PChar = bot.entity();
            if (PChar != nullptr && PChar->PParty != nullptr && PChar->PParty->GetLeader() != nullptr)
            {
                deathlog::noteSleepTry(deathlog::fights(), PChar->PParty->GetLeader()->id, PMob->id, partyLocalMs(tick));
            }
        }
    }
    return cast;
}

// PARTY_SLEEP_FIX: a sleep it has learned. Off: any its job and level allow. findAdd asks the rest (MP, recast) per monster,
// so a mage on recast still sees that its sleep landed.
auto canSleep(CCharEntity* PChar) -> bool
{
    if (partySleepFixOn())
    {
        return bots::knowsSleep(PChar);
    }
    return std::ranges::any_of(kSleeps, [&](const xi::Spell id) { return spell::CanUseSpell(PChar, id); });
}

// An awake add on the party worth sleeping: not this bot's target or the tank's, not being pulled, not out of tries.
auto findAdd(CCharEntity* PChar, CBattleEntity* PTarget, std::size_t* groupSize = nullptr) -> CBattleEntity*
{
    if (PChar->PParty == nullptr || !canSleep(PChar))
    {
        return nullptr;
    }

    const bool fix = partySleepFixOn();
    if (fix)
    {
        settleSleep(PChar, timer::now());
    }
    auto*                       PTank    = mainTank(PChar);
    const auto*                 PTanking = PTank != nullptr ? PTank->GetBattleTarget() : nullptr;
    std::vector<CBattleEntity*> adds;
    snapshotHot(PChar->loc.zone, 
        [&](CMobEntity* PMob)
        {
            if (!PMob->isAlive() || !PMob->PAI->IsEngaged() || PMob == PTarget || PMob == PTanking || PMob->GetBattleTarget() == nullptr ||
                PMob->GetBattleTarget()->PParty != PChar->PParty || beingPulled(PChar, PMob) || distance(PChar->loc.p, PMob->loc.p) > kSpellRange)
            {
                return;
            }
            if (asleep(PMob))
            {
                sleepTries[PMob->id].casts = 0; // it landed
                if (deathLogOn())
                {
                    deathlog::noteAsleep(deathlog::fights(), PMob->id, partyLocalMs(timer::now()));
                }
                return;
            }
            const bool left = fix ? sleepfix::mayTry(sleepTries[PMob->id], partyLocalMs(timer::now())) : sleepTries[PMob->id].casts < kSleepTries;
            if (PMob->GetHPP() >= kNotWorthHPP && left && (!fix || sleepFor(PChar, PMob, kSleeps, timer::now())))
            {
                adds.push_back(PMob);
            }
        });

    // The one with the most others around it, so an area sleep catches the lot.
    CBattleEntity* PAdd    = nullptr;
    std::size_t    bestNear = 0;
    for (auto* PCandidate : adds)
    {
        const auto near = static_cast<std::size_t>(
            std::ranges::count_if(adds, [&](const CBattleEntity* POther) { return distance(POther->loc.p, PCandidate->loc.p) < kHordeRadius; }));
        if (PAdd == nullptr || near > bestNear)
        {
            PAdd     = PCandidate;
            bestNear = near;
        }
    }
    if (groupSize != nullptr)
    {
        *groupSize = bestNear;
    }
    return PAdd;
}

// Adds on the party go to sleep while the one being fought dies.
auto sleepAdds(Bot& bot, PacketSystem& packets, CBattleEntity* PTarget, const timer::time_point tick) -> bool
{
    std::size_t group = 0;
    auto*       PAdd  = findAdd(bot.entity(), PTarget, &group);
    if (PAdd == nullptr)
    {
        return false;
    }

    // Area sleep for two or more together, unless it would catch the monster being fought.
    const bool area = group >= 2 && distance(PAdd->loc.p, PTarget->loc.p) >= kHordeRadius;
    return trySleep(bot, packets, PAdd, area ? SleepKind::Area : SleepKind::Single, tick);
}

// "thunder_iii" -> "Thunder III", for callouts.
auto pretty(std::string name) -> std::string
{
    bool start = true;
    for (std::size_t i = 0; i < name.size(); ++i)
    {
        if (name[i] == '_')
        {
            name[i] = ' ';
            start   = true;
            continue;
        }
        if (start)
        {
            const auto end   = name.find('_', i);
            const auto word  = name.substr(i, end == std::string::npos ? std::string::npos : end - i);
            const bool roman = word.find_first_not_of("iv") == std::string::npos;
            for (std::size_t j = i; j < i + word.size(); ++j)
            {
                if (roman || j == i)
                {
                    name[j] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[j])));
                }
            }
            start = false;
        }
    }
    // Zone names drop the apostrophe: "Port_San_dOria" would read "Port San DOria".
    for (const std::string_view from : { "DOria", "DOraguille" })
    {
        if (const auto at = name.find(from); at != std::string::npos)
        {
            name.replace(at, 1, "d'");
        }
    }
    return name;
}

// The skillchain state on a target: an opener (tier 0) waiting for a closer, or a chain that has formed.
auto chainOn(const CBattleEntity* PTarget) -> CStatusEffect*
{
    return PTarget->StatusEffectContainer->GetStatusEffect(StatusEffect::Skillchain, 0);
}

auto chainsWith(const CStatusEffect* PChain, const CWeaponSkill* PSkill) -> bool
{
    const auto power = PChain->GetPower();

    std::list<xi::SkillchainType> resonance;
    if (PChain->GetTier() == 0)
    {
        resonance = { static_cast<xi::SkillchainType>(power & 0xF), static_cast<xi::SkillchainType>((power >> 4) & 0xF),
                      static_cast<xi::SkillchainType>((power >> 8) & 0xF) };
    }
    else
    {
        resonance = { static_cast<xi::SkillchainType>(power) };
    }

    return battleutils::FormSkillchain(resonance, { static_cast<xi::SkillchainType>(PSkill->getPrimarySkillchain()),
                                                    static_cast<xi::SkillchainType>(PSkill->getSecondarySkillchain()),
                                                    static_cast<xi::SkillchainType>(PSkill->getTertiarySkillchain()) }) != xi::SkillchainType::None;
}

// Cumulative plus volatile enmity: what the monster compares to pick its target.
auto enmityOn(CBattleEntity* PTarget, CBattleEntity* PEntity) -> int64
{
    auto* PMob = dynamic_cast<CMobEntity*>(PTarget);
    if (PMob == nullptr || PMob->PEnmityContainer == nullptr)
    {
        return 0;
    }
    return static_cast<int64>(PMob->PEnmityContainer->GetCE(PEntity)) + PMob->PEnmityContainer->GetVE(PEntity);
}

auto volatileOn(CBattleEntity* PTarget, CBattleEntity* PEntity) -> int64
{
    auto* PMob = dynamic_cast<CMobEntity*>(PTarget);
    return PMob != nullptr && PMob->PEnmityContainer != nullptr ? PMob->PEnmityContainer->GetVE(PEntity) : 0;
}

// Damage that would bring a damage dealer's enmity this close to whoever holds the monster waits until they pull ahead.
// Only the main tank never holds back, and a party without one still keeps off whoever has it.
auto nearHate(CCharEntity* PChar, CBattleEntity* PTarget) -> bool
{
    auto* PHolder = PTarget->GetBattleTarget();
    if (PHolder == nullptr || PHolder == PChar || mainTank(PChar) == PChar)
    {
        return false;
    }
    return enmityOn(PTarget, PChar) * 100 >= enmityOn(PTarget, PHolder) * kHateMargin;
}

constexpr std::size_t kNukeRatios = 5;    // recent nukes the estimate learns from
constexpr float       kBurstHate  = 1.5f; // a magic burst's damage over a plain nuke's

// What a nuke would add to this bot's enmity: LSB counts damage as 80 CE and 240 VE over the monster's level divisor,
// and the damage is the spell's base plus its multiplier on the INT gap.
auto nukeEstimate(CCharEntity* PChar, CBattleEntity* PTarget, const CSpell* PSpell) -> int64
{
    // S415 LSBUP: CSpell lost getBase/getMultiplier (LSB 0bc531a6fa, spells in YAML); the old SQL values are in kSpellBase.
    const auto  spellId = static_cast<uint16>(const_cast<CSpell*>(PSpell)->getID());
    const auto* row     = std::ranges::find(kSpellBase, spellId, &SpellBaseRow::id);
    const auto  base    = row != std::end(kSpellBase) ? static_cast<float>(row->base) : 0.0f;
    const auto  mult    = row != std::end(kSpellBase) ? row->multiplier : 1.0f;
    const auto  gap     = std::max(0, static_cast<int>(PChar->INT()) - static_cast<int>(PTarget->INT()));
    const auto  damage  = base + mult * static_cast<float>(gap);
    return static_cast<int64>(320.0f * damage / static_cast<float>(battleutils::GetEnmityModDamage(PTarget->GetMLevel())));
}

// The estimate scaled to what this bot's nukes have really added (gear, merits, resists): the largest of the last few.
auto nukeScale(const Bot& bot) -> float
{
    return bot.nukeRatios.empty() ? 1.25f : *std::ranges::max_element(bot.nukeRatios);
}

// A nuke that keeps this bot under the margin of whoever holds the monster, counting the enmity it would add.
auto nukeFits(const Bot& bot, CCharEntity* PChar, CBattleEntity* PTarget, const CSpell* PSpell, const float burst) -> bool
{
    auto* PHolder = PTarget->GetBattleTarget();
    if (PHolder == nullptr || PHolder == PChar || mainTank(PChar) == PChar)
    {
        return true;
    }
    const auto added = static_cast<int64>(static_cast<float>(nukeEstimate(PChar, PTarget, PSpell)) * nukeScale(bot) * burst);
    return (enmityOn(PTarget, PChar) + added) * 100 < enmityOn(PTarget, PHolder) * kHateMargin;
}

auto castNuke(Bot& bot, PacketSystem& packets, const xi::Spell id, CBattleEntity* PTarget, const float burst, const timer::time_point tick) -> bool
{
    auto*       PChar  = bot.entity();
    const auto* PSpell = spell::GetSpell(id);
    if (PSpell == nullptr || !nukeFits(bot, PChar, PTarget, PSpell, burst))
    {
        return false;
    }

    const auto before   = enmityOn(PTarget, PChar);
    const auto beforeVE = volatileOn(PTarget, PChar);
    if (!tryCast(bot, packets, id, PTarget, 0s, tick))
    {
        return false;
    }
    bot.nukeWatch = NukeWatch{ EntityId(PTarget), id, before, beforeVE, static_cast<int64>(static_cast<float>(nukeEstimate(PChar, PTarget, PSpell)) * burst), tick };
    return true;
}

// The last nuke has landed: what it added against the estimate goes into the scale. One that took the monster off
// the main tank is logged, so the margin can be checked against real fights.
void learnNuke(Bot& bot, CCharEntity* PChar, const timer::time_point tick)
{
    if (!bot.nukeWatch)
    {
        return;
    }
    const auto watch = *bot.nukeWatch;
    bot.nukeWatch.reset();

    auto* PTarget = watch.target.resolve<CBattleEntity>();
    if (PTarget == nullptr || PTarget->isDead() || watch.estimate <= 0)
    {
        return;
    }

    // The volatile part lost while it was cast goes back on: 60 a second.
    const auto seconds = std::chrono::duration<float>(tick - watch.castAt).count();
    const auto decayed = std::min(watch.beforeVE, static_cast<int64>(60.0f * seconds));
    const auto added   = enmityOn(PTarget, PChar) - watch.before + decayed;
    if (added <= 0)
    {
        return; // interrupted, or it missed
    }

    bot.nukeRatios.push_back(static_cast<float>(added) / static_cast<float>(watch.estimate));
    if (bot.nukeRatios.size() > kNukeRatios)
    {
        bot.nukeRatios.pop_front();
    }

    auto* PTank = mainTank(PChar);
    if (PTarget->GetBattleTarget() == PChar && PTank != nullptr && PTank != PChar)
    {
        const auto* PSpell = spell::GetSpell(watch.spell);
        ShowInfoFmt("bots: {} took {} off {} with {}: added {} enmity, estimated {} (scale now {:.2f})", PChar->getName(), PTarget->getName(), PTank->getName(),
                    PSpell != nullptr ? const_cast<CSpell*>(PSpell)->getName() : std::string("a nuke"), added, watch.estimate, nukeScale(bot));
    }
}

auto holdDamage(CCharEntity* PChar, CBattleEntity* PTarget) -> bool
{
    return pulledHate(PChar, PTarget) || nearHate(PChar, PTarget);
}

auto tryWeaponSkill(Bot& bot, PacketSystem& packets, CBattleEntity* PTarget, const timer::time_point tick) -> bool
{
    auto* PChar = bot.entity();
    // A weaponskill is always on the fight target, and that hit procs.
    if (dynamisFight(PChar) || holdDamage(PChar, PTarget) || (bot.directives.restraints & kNoWeaponSkills))
    {
        return false;
    }
    if (PChar->health.tp < 1000 && !PChar->StatusEffectContainer->HasStatusEffect(StatusEffect::MeikyoShisui))
    {
        return false;
    }

    const auto* PWeapon = dynamic_cast<CItemWeapon*>(isRanged(PChar) ? PChar->getEquip(SLOT_RANGED) : PChar->m_Weapons[SLOT_MAIN]);
    const auto  skill   = PWeapon ? PWeapon->getSkillType() : xi::SkillType::HandToHand;

    // The list runs from the lowest skill requirement up, so the last known one is the strongest.
    std::vector<const CWeaponSkill*> known;
    for (const auto* PSkill : battleutils::GetWeaponSkills(static_cast<uint8>(skill)))
    {
        if (charutils::hasWeaponSkill(PChar, PSkill->getID()))
        {
            known.push_back(PSkill);
        }
    }
    if (known.empty())
    {
        return false;
    }

    // Close an opener or extend a chain when a known skill links; the window opens 3 s after the last skill.
    // Otherwise leave the opener a few seconds for someone who can close it, and never step on a chain's burst.
    const CWeaponSkill* PBest = known.back();
    if (const auto* PChain = chainOn(PTarget))
    {
        const auto age = timer::now() - PChain->GetStartTime();
        if (age < kChainOpens)
        {
            return false;
        }

        const auto link = std::find_if(known.rbegin(), known.rend(), [&](const CWeaponSkill* PSkill) { return chainsWith(PChain, PSkill); });
        if (link != known.rend())
        {
            PBest = *link;
        }
        else if (PChain->GetTier() > 0 || age < kChainHold)
        {
            return false;
        }
    }

    if (PBest == nullptr || !throttle(bot, kSkillKey | PBest->getID(), PTarget->id, std::chrono::seconds(2), tick))
    {
        return false;
    }

    weaponSkill(bot, packets, PBest->getID(), PTarget);

    const auto* PChain = chainOn(PTarget);
    const auto  name   = pretty(const_cast<CWeaponSkill*>(PBest)->getName());
    callout(bot, PChain != nullptr && chainsWith(PChain, PBest) ? fmt::format("{} - closing!", name) : fmt::format("{} >> {}", name, pretty(PTarget->getName())), true);
    return true;
}

auto partyMembers(CCharEntity* PChar) -> std::vector<CBattleEntity*>
{
    std::vector<CBattleEntity*> members;
    for (auto* PMember : withTrusts(PChar))
    {
        if (PMember->getZone() == PChar->getZone() && !PMember->isDead() && distance(PChar->loc.p, PMember->loc.p) <= kSpellRange)
        {
            members.push_back(PMember);
        }
    }
    return members;
}

auto isSquishy(const Job job) -> bool
{
    switch (job)
    {
        case Job::WHM:
        case Job::BLM:
        case Job::RDM:
        case Job::BRD:
        case Job::SMN:
        case Job::SCH:
        case Job::GEO:
            return true;
        default:
            return false;
    }
}

// One line per skipped cure, per target and reason, at most every 30s. The text is a static literal.
// true when the line was logged (not throttled).
auto noteHealSkip(Bot& bot, CCharEntity* PChar, CBattleEntity* PTarget, const uint32 why, const char* text, const timer::time_point tick) -> bool
{
    if (PTarget == nullptr || text == nullptr)
    {
        return false;
    }
    if (throttle(bot, kHealSkipKey | why, PTarget->id, std::chrono::seconds(30), tick))
    {
        ShowInfoFmt("bots: {} skips Cure on {} ({})", PChar->getName(), memberName(PTarget), text);
        return true;
    }
    return false;
}

// Someone in this zone is under the cure line, or has asked. Dia and Paralyze wait. The real player is in the party list.
auto cureOwed(CCharEntity* PChar, const uint8 line, const timer::time_point tick) -> bool
{
    if (PChar == nullptr)
    {
        return false;
    }
    // An asked-for cure is the main healer's (the bot that answers asks). A tank or melee with a cure sub is not silenced by it.
    const bool answers = partyHealer(PChar) == PChar;
    const auto owed = [&](const CBattleEntity* PMember)
    {
        if (PMember == nullptr || PMember->PAI == nullptr || PMember->isDead() || PMember->getZone() != PChar->getZone())
        {
            return false;
        }
        // Farther than a bot notices, the cure is logged and not chased. Dia is not held for that walk.
        if (distance(PChar->loc.p, PMember->loc.p) > kNoticeRange)
        {
            return false;
        }
        return PMember->GetHPP() < line || (answers && PMember->GetHPP() < 100 && askedForCure(PMember->id, tick));
    };
    if (PChar->PParty == nullptr)
    {
        return owed(PChar);
    }
    return std::ranges::any_of(withTrusts(PChar), owed);
}

auto heal(Bot& bot, PacketSystem& packets, const std::vector<CBattleEntity*>& members, const uint8 threshold, const timer::time_point tick, const bool ownParty = true) -> bool
{
    // The party's healer cures its own party. Anyone else there cures only when that healer is busy or
    // can't pay for a cure, or someone is in danger. A stranger keeps the threshold the caller passed.
    auto*       PChar    = bot.entity();
    auto*       PHealer  = ownParty ? partyHealer(PChar) : nullptr;
    const bool  answers  = ownParty && PHealer == PChar;
    const bool  main     = !ownParty || answers || PHealer == nullptr;
    const bool  cover    = ownParty && !main && healerUnavailable(PHealer);
    const uint8 line     = (!main && !cover) ? kDangerHPP : threshold;
    const auto  asked    = [&](const CBattleEntity* PMember) { return answers && PMember->GetHPP() < 100 && askedForCure(PMember->id, tick); };

    // Own party: every living member in the zone, the real player included. Range used to drop them
    // before the choice, so a hurt tank a few steps past 20 yalms was never a cure and never a log line.
    std::vector<CBattleEntity*> wide;
    const std::vector<CBattleEntity*>* watched = &members;
    if (ownParty)
    {
        for (auto* PMember : withTrusts(PChar))
        {
            if (PMember != nullptr && PMember->PAI != nullptr && !PMember->isDead() && PMember->getZone() == PChar->getZone())
            {
                wide.push_back(PMember);
            }
        }
        watched = &wide;
    }

    const bool engaged = PChar->PAI != nullptr && (PChar->PAI->IsEngaged() || PChar->GetBattleTarget() != nullptr ||
                                                   std::ranges::any_of(*watched, [](const CBattleEntity* PMember)
                                                                       {
                                                                           return PMember->PAI != nullptr && PMember->PAI->IsEngaged();
                                                                       }));
    auto*      PTank   = engaged ? mainTank(PChar) : nullptr;

    // Emergency first (lowest HP%), then a cure that was asked for, then everyone else under the line
    // (lowest HP% again). While engaged the tank wins a near tie, not a member who is far lower.
    const auto rank = [&](const CBattleEntity* PMember)
    {
        const auto hpp  = PMember->GetHPP();
        const int  band = hpp < kEmergencyHPP ? 0 : asked(PMember) ? 1 : 2;
        const int  adj  = band == 2 && PMember == PTank ? std::max(0, static_cast<int>(hpp) - 15) : static_cast<int>(hpp);
        return std::tuple(band, adj);
    };

    // In range first. Just past spell range is a short walk. Across the zone is a log, not a chase:
    // a player still on the road must not pull the healer off the tank.
    CBattleEntity*       PCast = nullptr;
    CBattleEntity*       PWalk = nullptr;
    CBattleEntity*       PFar  = nullptr;
    std::tuple<int, int> castRank{};
    std::tuple<int, int> walkRank{};
    std::tuple<int, int> farRank{};
    for (auto* PMember : *watched)
    {
        if (PMember == nullptr || (PMember->GetHPP() >= line && !asked(PMember)))
        {
            continue;
        }
        const auto r    = rank(PMember);
        const auto away = distance(PChar->loc.p, PMember->loc.p);
        const auto take = [&](CBattleEntity*& slot, std::tuple<int, int>& held)
        {
            if (slot == nullptr || r < held)
            {
                slot = PMember;
                held = r;
            }
        };
        if (!ownParty || away <= kSpellRange)
        {
            take(PCast, castRank);
        }
        else if (away <= kNoticeRange)
        {
            take(PWalk, walkRank);
        }
        else
        {
            take(PFar, farRank);
        }
    }

    // A worse band just outside spell range (an emergency, or a cure that was asked for) beats a
    // softer target already in range. The caster is always in range, and a white mage under 75%
    // must not cure itself while the tank is dying a few steps past 20 yalms. Same band stays in
    // range so the cure actually lands. Past notice range is a log, not a chase.
    const auto bandOf = [](const std::tuple<int, int>& ranked) { return std::get<0>(ranked); };
    CBattleEntity* PWorst = nullptr;
    bool           walk   = false;
    if (PCast != nullptr && PWalk != nullptr && bandOf(walkRank) < bandOf(castRank))
    {
        PWorst = PWalk;
        walk   = true;
    }
    else if (PCast != nullptr)
    {
        PWorst = PCast;
    }
    else if (PWalk != nullptr)
    {
        PWorst = PWalk;
        walk   = true;
    }
    else if (PFar != nullptr)
    {
        noteHealSkip(bot, PChar, PFar, 1, "out of range", tick);
        return false;
    }
    else
    {
        return false;
    }
    if (walk)
    {
        // The main healer walks out to a cure, and so does a party with no WHM/RDM/SCH, or a bot
        // covering while that healer can't cast. Not while this bot is engaged or holding hate.
        // A tank or a melee with a cure sub, and a healer who is up, cures in range.
        const bool selfEngaged = PChar->PAI != nullptr && (PChar->PAI->IsEngaged() || PChar->GetBattleTarget() != nullptr);
        const bool mainWalk    = PHealer == PChar || PHealer == nullptr || cover;
        bool       holdingHate = false;
        if (mainWalk && !selfEngaged && PChar->loc.zone != nullptr)
        {
            snapshotHot(PChar->loc.zone, [&](CMobEntity* PMob)
                        {
                            if (!holdingHate && PMob != nullptr && PMob->PAI != nullptr && PMob->isAlive() && PMob->PAI->IsEngaged() &&
                                PMob->GetBattleTarget() == PChar)
                            {
                                holdingHate = true;
                            }
                        });
        }
        if (mainWalk && !selfEngaged && !holdingHate)
        {
            noteHealSkip(bot, PChar, PWorst, 1, "out of range", tick);
            walkTo(PChar, PWorst->loc.p, std::max(4.0f, kSpellRange - 4.0f), tick, "a cure");
            return true;
        }
        if (PCast != nullptr)
        {
            PWorst = PCast;
        }
        else
        {
            noteHealSkip(bot, PChar, PWorst, 1, "out of range", tick);
            return false;
        }
    }

    const auto away = distance(PChar->loc.p, PWorst->loc.p);

    const bool losBlocks = PChar->loc.zone != nullptr && PChar->loc.zone->CanUseMisc(xi::ZoneMisc::LosPlayerBlock) && !PChar->CanSeeTarget(PWorst);
    if (losBlocks)
    {
        noteHealSkip(bot, PChar, PWorst, 2, "no line of sight", tick);
        if (away > 6.0f)
        {
            walkTo(PChar, PWorst->loc.p, 4.0f, tick, "a cure");
            return true;
        }
        return false;
    }

    // The cheapest cure that gets away with it. A non-emergency cast leaves the MP reserve; an emergency may spend it.
    static constexpr std::array<xi::Spell, 6> cures  = { xi::Spell::Cure, xi::Spell::CureIi, xi::Spell::CureIii, xi::Spell::CureIv, xi::Spell::CureV, xi::Spell::CureVi };
    static constexpr std::array<int32, 6>   amount = { 40, 100, 220, 450, 700, 1100 }; // rough heal per tier

    const bool emergency = PWorst->GetHPP() < kEmergencyHPP;
    const auto reserveMp = keepsCureMp(PChar) ? static_cast<int32>(PChar->GetMaxMP()) * static_cast<int32>(healerMpReserve()) / 100 : 0;
    const auto pays      = [&](CSpell* PSpell)
    {
        if (PSpell == nullptr || !spell::CanUseSpell(PChar, PSpell))
        {
            return false;
        }
        const auto cost = static_cast<int32>(PSpell->getMPCost());
        if (PChar->health.mp < cost)
        {
            return false;
        }
        return emergency || !keepsCureMp(PChar) || PChar->health.mp - cost >= reserveMp;
    };

    const auto missing = PWorst->GetMaxHP() - PWorst->health.hp;
    // S415 R23 (PARTY_LOCAL_FIRST): a low-level main healer cures a member at 50% or more with its cheapest Cure
    // (Cure I heals more per MP than Cure II); under 50% and in an emergency, the old choice.
    const bool paced   = !emergency && partyready::lowPace(partyLocalFirstOn(), answers, static_cast<int>(PChar->GetMLevel()));
    const auto needed  = static_cast<int32>(partyready::cureNeed(static_cast<int>(PWorst->GetHPP()), static_cast<int>(missing), paced));

    std::size_t tier    = cures.size();
    std::size_t biggest = cures.size();
    bool        knows   = false;
    bool        held    = false; // a cure the MP pays for, held only by the reserve
    for (std::size_t i = 0; i < cures.size(); ++i)
    {
        auto* PSpell = spell::GetSpell(cures[i]);
        if (PSpell == nullptr || !spell::CanUseSpell(PChar, PSpell))
        {
            continue;
        }
        knows = true;
        if (!pays(PSpell))
        {
            held = held || PChar->health.mp >= static_cast<int32>(PSpell->getMPCost());
            continue;
        }
        if (biggest == cures.size() || amount[i] > amount[biggest])
        {
            biggest = i;
        }
        if (amount[i] >= needed && (tier == cures.size() || amount[i] < amount[tier]))
        {
            tier = i;
        }
    }
    if (tier == cures.size())
    {
        tier = biggest;
    }
    if (tier == cures.size())
    {
        if (knows)
        {
            const bool fix = fillerHealFixOn();
            if (noteHealSkip(bot, PChar, PWorst, 3, filler::cureSkipText(fix, held), tick) && fix)
            {
                fillerNoteCureSkip(PChar->id, held);
            }
        }
        return false;
    }

    const auto cooldown = std::chrono::seconds(3);
    const auto castTier = [&](const std::size_t i)
    {
        auto* PSpell = spell::GetSpell(cures[i]);
        return pays(PSpell) && tryCast(bot, packets, cures[i], PWorst, cooldown, tick);
    };
    for (std::size_t i = tier + 1; i-- > 0;)
    {
        if (castTier(i))
        {
            return true;
        }
    }
    for (auto i = tier + 1; i < cures.size(); ++i)
    {
        if (castTier(i))
        {
            return true;
        }
    }
    // MP was there and the cast did not go (recast). Dia stays off through cureOwed.
    return false;
}

auto buff(Bot& bot, PacketSystem& packets, const std::vector<CBattleEntity*>& members, const StatusEffect effect, const std::initializer_list<xi::Spell> ladder, const timer::time_point tick) -> bool
{
    if (!ownsBuff(bot, effect, tick))
    {
        return false;
    }
    // The owner was just checked. tryCast does not look it up again for each tier.
    const BuffChecked checked(bot, effect);
    // Refresh shortly before it wears. A second caster is claimed inside tryCast.
    return std::ranges::any_of(members,
                               [&](CBattleEntity* PMember)
                               {
                                   return buffFalling(PMember, effect, tick) && castBest(bot, packets, ladder, PMember, std::chrono::seconds(30), tick);
                               });
}

struct EnfeebleTries
{
    uint8             casts{};
    timer::time_point last{};
};

// Enfeeble casts per monster and effect, shared by the party: reset when one lands, given up after a few resists.
std::map<uint64, EnfeebleTries> enfeebleTries;

constexpr uint8 kEnfeebleTries = 3;

auto enfeeble(Bot& bot, PacketSystem& packets, CBattleEntity* PTarget, const StatusEffect effect, const std::vector<xi::Spell>& ladder, const timer::time_point tick) -> bool
{
    if (enfeebleTries.size() > 512)
    {
        std::erase_if(enfeebleTries, [&](const auto& entry) { return tick - entry.second.last > std::chrono::minutes(5); });
    }

    auto& tries = enfeebleTries[(static_cast<uint64>(PTarget->id) << 16) | static_cast<uint16>(effect)];
    if (PTarget->StatusEffectContainer->HasStatusEffect(effect))
    {
        // tryCast only blocks a family it knows. Sleep, Distract, and Break are not among them, so they
        // would go out again on the 8s cooldown. A directed keep_up may still raise a weaker tier.
        const bool upgrading = bot.directed && std::ranges::any_of(ladder, [&](const xi::Spell id)
                                                                    {
                                                                        auto* PSpell = spell::GetSpell(id);
                                                                        return PSpell != nullptr && debuffFamily(PSpell) && !debuffBlocked(bot, PSpell, PTarget);
                                                                    });
        if (!upgrading)
        {
            tries.casts = 0;
            return false;
        }
    }
    if (tick - tries.last > std::chrono::minutes(2))
    {
        tries = {};
    }
    if (tries.casts >= kEnfeebleTries)
    {
        return false;
    }

    // keep_up walks the spell it was asked for first. On its own, the party uses the cheapest tier that lands the effect.
    const auto cast = bot.directed ? castLadder(bot, packets, ladder, PTarget, std::chrono::seconds(8), tick)
                                   : castCheapest(bot, packets, ladder, PTarget, std::chrono::seconds(8), tick);
    if (cast)
    {
        ++tries.casts;
        tries.last = tick;
        return true;
    }
    return false;
}

auto partyHas(CCharEntity* PChar, const Job job) -> bool
{
    return PChar->PParty != nullptr && std::ranges::any_of(withTrusts(PChar),
                                                           [&](const CBattleEntity* PMember) { return !PMember->isDead() && PMember->GetMJob() == job; });
}

// Buffs a monster puts up that Dispel takes off.
auto buffed(CBattleEntity* PTarget) -> bool
{
    return PTarget->StatusEffectContainer->HasStatusEffect({ StatusEffect::Protect, StatusEffect::Shell, StatusEffect::Haste, StatusEffect::Blink,
                                                             StatusEffect::Stoneskin, StatusEffect::Regen, StatusEffect::BlazeSpikes, StatusEffect::IceSpikes,
                                                             StatusEffect::ShockSpikes, StatusEffect::AttackBoost, StatusEffect::DefenseBoost,
                                                             StatusEffect::MagicAtkBoost, StatusEffect::MagicDefBoost, StatusEffect::Berserk,
                                                             StatusEffect::Defender, StatusEffect::Phalanx });
}

// The red mage's list: Silence a caster first, strip its buffs, then Dia (Bio shares that slot), Slow, Paralyze,
// and Blind on monsters that only melee. The cheapest tier that isn't already on; Dia III and the II's come at 75.
auto debuff(Bot& bot, PacketSystem& packets, CBattleEntity* PTarget, const timer::time_point tick) -> bool
{
    const auto* PMob   = dynamic_cast<CMobEntity*>(PTarget);
    const bool  caster = PMob != nullptr && PMob->SpellContainer != nullptr && PMob->SpellContainer->HasSpells();

    if (caster && enfeeble(bot, packets, PTarget, StatusEffect::Silence, { xi::Spell::Silence }, tick))
    {
        return true;
    }
    if (buffed(PTarget) && tryCast(bot, packets, xi::Spell::Dispel, PTarget, std::chrono::seconds(10), tick))
    {
        return true;
    }
    if (enfeeble(bot, packets, PTarget, StatusEffect::Dia, { xi::Spell::DiaIii, xi::Spell::DiaIi, xi::Spell::Dia }, tick))
    {
        return true;
    }
    return enfeeble(bot, packets, PTarget, StatusEffect::Slow, { xi::Spell::SlowIi, xi::Spell::Slow }, tick) ||
           enfeeble(bot, packets, PTarget, StatusEffect::Paralysis, { xi::Spell::ParalyzeIi, xi::Spell::Paralyze }, tick) ||
           (!caster && enfeeble(bot, packets, PTarget, StatusEffect::Blindness, { xi::Spell::BlindIi, xi::Spell::Blind }, tick));
}

constexpr xi::Spell kNukes[] = { xi::Spell::ThunderIii, xi::Spell::BlizzardIii, xi::Spell::FireIii, xi::Spell::AeroIii, xi::Spell::WaterIii, xi::Spell::StoneIii,
                               xi::Spell::ThunderIi,  xi::Spell::BlizzardIi,  xi::Spell::FireIi,  xi::Spell::AeroIi,  xi::Spell::WaterIi,  xi::Spell::StoneIi,
                               xi::Spell::Thunder,     xi::Spell::Blizzard,     xi::Spell::Fire,     xi::Spell::Aero,     xi::Spell::Water,     xi::Spell::Stone };

// The monster is hitting the tank. A fresh pull, or hate still on the puller, is not a time to nuke.
auto tankHoldsHate(CCharEntity* PChar, CBattleEntity* PTarget) -> bool
{
    auto* PTank = mainTank(PChar);
    if (PTank == nullptr || PTank->isDead() || PTank->getZone() != PChar->getZone())
    {
        return true;
    }
    return PTarget->GetBattleTarget() == PTank;
}

auto magicDamageJob(const Job job) -> bool
{
    return job == Job::BLM || job == Job::SCH || job == Job::GEO;
}

// A damage spell in the air. A support geomancer's indi is not one.
auto castingDamage(CBattleEntity* PMember) -> bool
{
    if (PMember->PAI == nullptr || !PMember->PAI->IsCurrentState<CMagicState>())
    {
        return false;
    }
    auto* PSpell = static_cast<CMagicState*>(PMember->PAI->GetCurrentState())->GetSpell();
    return PSpell != nullptr && PSpell->dealsDamage();
}

// A red mage leaves the nukes to a black mage, scholar, or geomancer in this zone who is actually
// casting damage: one of our bots, or anyone else mid-spell. Another zone, a player who isn't nuking,
// or a support geomancer does not count.
auto partyMagicDamage(CCharEntity* PChar) -> bool
{
    if (PChar->PParty == nullptr)
    {
        return false;
    }
    return std::ranges::any_of(withTrusts(PChar), [&](CBattleEntity* PMember)
                               {
                                   if (PMember->isDead() || PMember->getZone() != PChar->getZone() || !magicDamageJob(PMember->GetMJob()))
                                   {
                                       return false;
                                   }
                                   if (const auto* PCaster = dynamic_cast<CCharEntity*>(PMember); PCaster != nullptr && isPoolChar(PCaster->id))
                                   {
                                       return true;
                                   }
                                   return castingDamage(PMember);
                               });
}

// Each nuke is the strongest whose enmity keeps the bot under whoever holds the monster, a burst included; when even
// the weakest would pull it, the bot waits for the holder to get further ahead. Damage jobs nuke, and only once the tank has it.
auto nuke(Bot& bot, PacketSystem& packets, CBattleEntity* PTarget, const timer::duration cooldown, const timer::time_point tick) -> bool
{
    auto* PChar = bot.entity();
    if (!bot.directed && ((!magicDamageJob(PChar->GetMJob()) && partyMagicDamage(PChar)) || !tankHoldsHate(PChar, PTarget)))
    {
        return false;
    }
    if (pulledHate(PChar, PTarget))
    {
        return false;
    }

    // A formed skillchain: burst it straight away with a matching element.
    if (const auto* PChain = chainOn(PTarget); PChain != nullptr && PChain->GetTier() > 0)
    {
        const auto elements = battleutils::GetSkillchainMagicElement(static_cast<xi::SkillchainType>(PChain->GetPower()));
        for (const auto id : kNukes)
        {
            const auto* PSpell = spell::GetSpell(id);
            if (PSpell != nullptr && std::ranges::find(elements, PSpell->getElement()) != elements.end() && // S415 LSBUP: both are xi::Element now
                castNuke(bot, packets, id, PTarget, kBurstHate, tick))
            {
                callout(bot, fmt::format("Magic Burst: {}!", pretty(const_cast<CSpell*>(PSpell)->getName())), true);
                return true;
            }
        }
    }

    // Let whoever holds hate keep it for a moment before the first nuke.
    if (PTarget->GetHPP() > 95 || !throttle(bot, 0xFFFF, PTarget->id, cooldown, tick))
    {
        return false;
    }

    return std::ranges::any_of(kNukes, [&](const xi::Spell id) { return castNuke(bot, packets, id, PTarget, 1.0f, tick); });
}

constexpr float  kSongRadius  = 10.0f;                   // a song reaches everyone this close to the bard
constexpr auto   kSongRefresh = std::chrono::seconds(30); // sung again with this little left
constexpr auto   kSongWalk    = std::chrono::seconds(10); // a spot not reached by then is given up on for a while
constexpr uint32 kSongWalkKey = 0x90000;

struct Song
{
    xi::Spell      id;
    StatusEffect effect;
    uint16       tier; // tiers of one song stack; the same tier from anyone replaces it
};

// Best first: a member gets the first ones the bard knows, as many as the bard can hold.
constexpr std::array kMeleeSongs = {
    Song{ xi::Spell::VictoryMarch, StatusEffect::March, 2 },     Song{ xi::Spell::ValorMinuetIv, StatusEffect::Minuet, 4 },
    Song{ xi::Spell::ValorMinuetIii, StatusEffect::Minuet, 3 }, Song{ xi::Spell::AdvancingMarch, StatusEffect::March, 1 },
    Song{ xi::Spell::ValorMinuetIi, StatusEffect::Minuet, 2 },  Song{ xi::Spell::ValorMinuet, StatusEffect::Minuet, 1 },
    Song{ xi::Spell::ArmysPaeonV, StatusEffect::Paeon, 5 },     Song{ xi::Spell::ArmysPaeonIv, StatusEffect::Paeon, 4 },
    Song{ xi::Spell::ArmysPaeonIii, StatusEffect::Paeon, 3 },   Song{ xi::Spell::ArmysPaeonIi, StatusEffect::Paeon, 2 },
    Song{ xi::Spell::ArmysPaeon, StatusEffect::Paeon, 1 },
};
constexpr std::array kMageSongs = {
    Song{ xi::Spell::MagesBalladIi, StatusEffect::Ballad, 2 }, Song{ xi::Spell::MagesBallad, StatusEffect::Ballad, 1 },
    Song{ xi::Spell::ArmysPaeonV, StatusEffect::Paeon, 5 },    Song{ xi::Spell::ArmysPaeonIv, StatusEffect::Paeon, 4 },
    Song{ xi::Spell::ArmysPaeonIii, StatusEffect::Paeon, 3 },  Song{ xi::Spell::ArmysPaeonIi, StatusEffect::Paeon, 2 },
    Song{ xi::Spell::ArmysPaeon, StatusEffect::Paeon, 1 },
};

// Every party song, so whichever one the party asks for is kept up like the bard's own picks.
constexpr std::array kAllSongs = {
    Song{ xi::Spell::VictoryMarch, StatusEffect::March, 2 },      Song{ xi::Spell::AdvancingMarch, StatusEffect::March, 1 },
    Song{ xi::Spell::ValorMinuetIv, StatusEffect::Minuet, 4 },   Song{ xi::Spell::ValorMinuetIii, StatusEffect::Minuet, 3 },
    Song{ xi::Spell::ValorMinuetIi, StatusEffect::Minuet, 2 },   Song{ xi::Spell::ValorMinuet, StatusEffect::Minuet, 1 },
    Song{ xi::Spell::BladeMadrigal, StatusEffect::Madrigal, 2 },  Song{ xi::Spell::SwordMadrigal, StatusEffect::Madrigal, 1 },
    Song{ xi::Spell::MagesBalladIi, StatusEffect::Ballad, 2 },   Song{ xi::Spell::MagesBallad, StatusEffect::Ballad, 1 },
    Song{ xi::Spell::ArmysPaeonV, StatusEffect::Paeon, 5 },      Song{ xi::Spell::ArmysPaeonIv, StatusEffect::Paeon, 4 },
    Song{ xi::Spell::ArmysPaeonIii, StatusEffect::Paeon, 3 },    Song{ xi::Spell::ArmysPaeonIi, StatusEffect::Paeon, 2 },
    Song{ xi::Spell::ArmysPaeon, StatusEffect::Paeon, 1 },        Song{ xi::Spell::KnightsMinneIv, StatusEffect::Minne, 4 },
    Song{ xi::Spell::KnightsMinneIii, StatusEffect::Minne, 3 },  Song{ xi::Spell::KnightsMinneIi, StatusEffect::Minne, 2 },
    Song{ xi::Spell::KnightsMinne, StatusEffect::Minne, 1 },      Song{ xi::Spell::DragonfoeMambo, StatusEffect::Mambo, 2 },
    Song{ xi::Spell::SheepfoeMambo, StatusEffect::Mambo, 1 },     Song{ xi::Spell::ArchersPrelude, StatusEffect::Prelude, 2 },
    Song{ xi::Spell::HuntersPrelude, StatusEffect::Prelude, 1 },
};

constexpr std::array<std::pair<StatusEffect, const char*>, 8> kSongDoes = { {
    { StatusEffect::Minuet, "attack" },       { StatusEffect::March, "attack speed" },  { StatusEffect::Madrigal, "accuracy" },
    { StatusEffect::Ballad, "MP over time" }, { StatusEffect::Paeon, "HP over time" },  { StatusEffect::Minne, "defense" },
    { StatusEffect::Mambo, "evasion" },       { StatusEffect::Prelude, "ranged accuracy" },
} };

auto songOf(const xi::Spell id) -> const Song*
{
    const auto it = std::ranges::find(kAllSongs, id, &Song::id);
    return it != kAllSongs.end() ? &*it : nullptr;
}

// Two songs on each member with an instrument, one without (as the song script counts them).
auto songsHeld(CCharEntity* PChar) -> int
{
    const auto* PInstrument = dynamic_cast<CItemWeapon*>(PChar->getEquip(SLOT_RANGED));
    const bool  instrument  = PInstrument != nullptr &&
                             (PInstrument->getSkillType() == xi::SkillType::StringInstrument || PInstrument->getSkillType() == xi::SkillType::WindInstrument);
    return std::max(1, (instrument ? 2 : 1) + PChar->getMod(xi::Mod::MAXIMUM_SONGS_BONUS));
}

// Whom a standing instruction covers.
auto covers(const KeepUp& keep, const CBattleEntity* PMember, const CCharEntity* PSelf) -> bool
{
    switch (keep.who)
    {
        case KeepFor::Self: return PMember == PSelf;
        case KeepFor::Member: return PMember->id == keep.memberId;
        case KeepFor::Melee: return !isSquishy(PMember->GetMJob());
        case KeepFor::Mages: return isSquishy(PMember->GetMJob());
        case KeepFor::Everyone: return true;
        case KeepFor::Monster: return false;
    }
    return false;
}

// One member's songs: what the party asked for first (everyone's, when the bard can't single anyone out), then the
// bard's own picks unless it was told to stop singing. Asked-for songs go into asked.
auto songsFor(const Bot& bot, const CBattleEntity* PMember, const bool mage, const bool shared, const int held, std::vector<const Song*>& asked)
    -> std::vector<const Song*>
{
    auto*                    PBard = bot.entity();
    std::vector<const Song*> songs;
    const auto add = [&](const xi::Spell id)
    {
        if (std::ssize(songs) < held && !std::ranges::contains(songs, id, &Song::id))
        {
            songs.push_back(songOf(id));
        }
    };

    for (const auto& keep : bot.directives.keep)
    {
        if (keep.ability != 0 || (!shared && !covers(keep, PMember, PBard)))
        {
            continue;
        }
        const auto known = std::ranges::find_if(keep.ladder, [&](const xi::Spell id) { return songOf(id) != nullptr && spell::CanUseSpell(PBard, id); });
        if (known != keep.ladder.end())
        {
            add(*known);
            if (!std::ranges::contains(asked, *known, &Song::id))
            {
                asked.push_back(songOf(*known));
            }
        }
    }

    if ((bot.directives.restraints & kNoSongs) == 0)
    {
        for (const auto& song : mage ? std::span<const Song>(kMageSongs) : std::span<const Song>(kMeleeSongs))
        {
            if (spell::CanUseSpell(PBard, song.id))
            {
                add(song.id);
            }
        }
    }
    return songs;
}

// Time left on a song of this kind and tier, whoever sang it.
auto songLeft(CBattleEntity* PMember, const Song& song, const timer::time_point tick) -> timer::duration
{
    timer::duration left{};
    PMember->StatusEffectContainer->ForEachEffect(
        [&](CStatusEffect& effect)
        {
            if (effect.GetStatusID() == song.effect && effect.GetTier() == song.tier)
            {
                left = std::max(left, effect.GetStartTime() + effect.GetDuration() - tick);
            }
        });
    return left;
}

// Melee get March and Minuet, mages Ballad. A song reaches everyone near the bard, so it walks over to the members a song
// is for, to a spot nobody who wants other songs is near; Pianissimo narrows a song to one member when they're bunched up.
auto sing(Bot& bot, PacketSystem& packets, CBattleEntity* PTarget, const timer::time_point tick) -> bool
{
    auto*       PChar      = bot.entity();
    const int   held       = songsHeld(PChar);
    const bool  narrowed   = PChar->StatusEffectContainer->HasStatusEffect(StatusEffect::Pianissimo);
    const auto* PPiano     = ability::GetAbility(ABILITY_PIANISSIMO);
    const bool  hasPiano   = PPiano != nullptr && charutils::hasAbility(PChar, ABILITY_PIANISSIMO);
    const bool  pianissimo = hasPiano && (narrowed || !PChar->PRecastContainer->HasRecast(xi::RecastType::Ability, PPiano->getRecastId(), 0s));

    // Anyone a song sung from a reachable spot could land on.
    std::vector<CBattleEntity*> others;
    std::ranges::copy_if(partyMembersAll(PChar), std::back_inserter(others),
                         [&](const CBattleEntity* PMember)
                         { return PMember != PChar && !PMember->isDead() && distance(PChar->loc.p, PMember->loc.p) <= kSpellRange + kSongRadius; });
    const bool alone = others.empty();
    if (alone)
    {
        others.push_back(PChar);
    }

    // Without Pianissimo nobody can be left out, so everyone gets what most of the party wants.
    const auto mages      = alone ? 0 : std::ranges::count_if(others, [](const CBattleEntity* PMember) { return isSquishy(PMember->GetMJob()); });
    const bool mostlyMage = 2 * mages > std::ssize(others);

    struct Wants
    {
        CBattleEntity*           member;
        std::vector<const Song*> songs;
    };
    std::vector<Wants>       wants;
    std::vector<const Song*> asked;
    for (auto* PMember : others)
    {
        wants.push_back({ PMember, songsFor(bot, PMember, hasPiano ? !alone && isSquishy(PMember->GetMJob()) : mostlyMage, !hasPiano, held, asked) });
    }

    struct Plan
    {
        const Song*    song{};
        CBattleEntity* PTo{}; // a Pianissimo target; none for everyone around the bard
        position_t     spot{};
        int            score{};
    };
    Plan best;

    const auto walkBlocked = [&](const Song* song)
    {
        const auto it = bot.attempts.find(kSongWalkKey | static_cast<uint32>(song->id));
        return it != bot.attempts.end() && tick < it->second;
    };

    std::vector<const Song*> considered;
    for (const auto& want : wants)
    {
        for (const auto* song : want.songs)
        {
            if (std::ranges::contains(considered, song) || PChar->PRecastContainer->HasRecast(xi::RecastType::Magic, static_cast<xi::Recast>(song->id), 0s))
            {
                continue;
            }
            considered.push_back(song);

            // Missing counts double against running low.
            std::vector<std::pair<CBattleEntity*, int>> needers;
            std::vector<CBattleEntity*>                 refusers;
            for (const auto& other : wants)
            {
                if (!std::ranges::contains(other.songs, song))
                {
                    if (other.member != PChar)
                    {
                        refusers.push_back(other.member);
                    }
                }
                else if (const auto left = songLeft(other.member, *song, tick); left < kSongRefresh)
                {
                    needers.emplace_back(other.member, left <= 0s ? 2 : 1);
                }
            }
            if (needers.empty())
            {
                continue;
            }

            // Everyone at once, from the middle of them or beside one of them, with nobody else in reach.
            if (!narrowed && !walkBlocked(song))
            {
                position_t middle{};
                for (const auto& [PMember, weight] : needers)
                {
                    middle.x += PMember->loc.p.x / needers.size();
                    middle.y += PMember->loc.p.y / needers.size();
                    middle.z += PMember->loc.p.z / needers.size();
                }
                std::vector<position_t> spots{ middle };
                for (const auto& [PMember, weight] : needers)
                {
                    spots.push_back(PMember->loc.p);
                }

                for (const auto& spot : spots)
                {
                    if (std::ranges::any_of(refusers, [&](const CBattleEntity* PRefuser) { return distance(PRefuser->loc.p, spot) <= kSongRadius + 1.0f; }))
                    {
                        continue;
                    }
                    int score = 0;
                    for (const auto& [PMember, weight] : needers)
                    {
                        score += distance(PMember->loc.p, spot) <= kSongRadius - 1.5f ? weight : 0;
                    }
                    if (score > best.score)
                    {
                        best = { song, nullptr, spot, score };
                    }
                }
            }

            // One member at a time.
            if (pianissimo)
            {
                for (const auto& [PMember, weight] : needers)
                {
                    if (PMember != PChar && weight > best.score)
                    {
                        best = { song, PMember, {}, weight };
                    }
                }
            }
        }
    }

    if (best.song == nullptr)
    {
        return false;
    }
    const Directed directed(bot, std::ranges::contains(asked, best.song));

    // Walking over, unless the bard has hate and belongs with the tank.
    const auto walk = [&](const position_t& to, const float within)
    {
        if (PTarget != nullptr && (pulledHate(PChar, PTarget) || chasedOffTank(PChar)))
        {
            return false;
        }
        if (bot.songWalk != best.song->id || tick > bot.songWalkUntil)
        {
            bot.songWalk      = best.song->id;
            bot.songWalkSince = tick;
        }
        else if (tick - bot.songWalkSince > kSongWalk)
        {
            bot.attempts[kSongWalkKey | static_cast<uint32>(best.song->id)] = tick + std::chrono::seconds(30);
            return false;
        }
        bot.songWalkUntil = tick + std::chrono::seconds(1);
        walkTo(PChar, to, within, tick, "a song");
        return true;
    };

    if (best.PTo == nullptr)
    {
        if (distance(PChar->loc.p, best.spot) > 1.5f)
        {
            return walk(best.spot, 1.0f);
        }
        return tryCast(bot, packets, best.song->id, PChar, std::chrono::seconds(3), tick);
    }

    if (!narrowed)
    {
        return tryAbility(bot, packets, ABILITY_PIANISSIMO, PChar, tick);
    }
    if (distance(PChar->loc.p, best.PTo->loc.p) > kSpellRange - 2.0f)
    {
        return walk(best.PTo->loc.p, kSpellRange - 5.0f);
    }
    return tryCast(bot, packets, best.song->id, best.PTo, std::chrono::seconds(3), tick);
}

// Elegy slows the monster for the rest of the fight: once, early, while hate allows.
auto elegy(Bot& bot, PacketSystem& packets, CBattleEntity* PTarget, const timer::time_point tick) -> bool
{
    auto* PChar = bot.entity();
    return PTarget->GetHPP() > 50 && !asleep(PTarget) && !PTarget->StatusEffectContainer->HasStatusEffect(StatusEffect::Elegy) && !holdDamage(PChar, PTarget) &&
           castBest(bot, packets, { xi::Spell::CarnageElegy, xi::Spell::BattlefieldElegy }, PTarget, std::chrono::seconds(20), tick);
}

auto isAvatar(const KeepUp& keep) -> bool
{
    const auto* PSpell = keep.ladder.empty() ? nullptr : spell::GetSpell(keep.ladder.front());
    return PSpell != nullptr && PSpell->getSpellGroup() == xi::SpellGroup::Summoning;
}

// What the party told this bot to keep up, ahead of anything it would pick itself: buffs on members and enfeebles on the
// monster. Songs, rolls and avatars are kept by sing(), upkeep() and pets().
auto directed(Bot& bot, PacketSystem& packets, const std::vector<CBattleEntity*>& members, CBattleEntity* PTarget, const timer::time_point tick) -> bool
{
    auto*          PChar = bot.entity();
    const Directed directing(bot);
    for (const auto& keep : bot.directives.keep)
    {
        if (keep.ladder.empty() || songOf(keep.ladder.front()) != nullptr || isAvatar(keep))
        {
            continue;
        }
        const auto effect = keptEffect(keep.ladder.front());
        if (!effect)
        {
            continue;
        }

        if (keep.who == KeepFor::Monster)
        {
            if (PTarget != nullptr && enfeeble(bot, packets, PTarget, *effect, keep.ladder, tick))
            {
                return true;
            }
            continue;
        }
        for (auto* PMember : members)
        {
            const bool needed = isPartyBuff(*effect) ? buffFalling(PMember, *effect, tick) : !PMember->StatusEffectContainer->HasStatusEffect(*effect);
            if (covers(keep, PMember, PChar) && needed && castLadder(bot, packets, keep.ladder, PMember, std::chrono::seconds(20), tick))
            {
                return true;
            }
        }
    }
    return false;
}

struct Cleanse
{
    StatusEffect effect;
    xi::Spell      spell;
};

// Ailments a healer lifts, worst first. A cure wakes the sleeping.
constexpr Cleanse kCleanses[] = {
    { StatusEffect::Doom, xi::Spell::Cursna },          { StatusEffect::SleepI, xi::Spell::Cure },     { StatusEffect::SleepIi, xi::Spell::Cure },
    { StatusEffect::Lullaby, xi::Spell::Cure },         { StatusEffect::Petrification, xi::Spell::Stona }, { StatusEffect::Silence, xi::Spell::Silena },
    { StatusEffect::Paralysis, xi::Spell::Paralyna },   { StatusEffect::CurseI, xi::Spell::Cursna },   { StatusEffect::CurseIi, xi::Spell::Cursna },
    { StatusEffect::Blindness, xi::Spell::Blindna },    { StatusEffect::Poison, xi::Spell::Poisona },  { StatusEffect::Disease, xi::Spell::Viruna },
    { StatusEffect::Plague, xi::Spell::Viruna },        { StatusEffect::Slow, xi::Spell::Erase },      { StatusEffect::Weight, xi::Spell::Erase },
    { StatusEffect::Bind, xi::Spell::Erase },
};

// White Mages take on every ailment; other healers only wake the sleeping.
auto cleanse(Bot& bot, PacketSystem& packets, const std::vector<CBattleEntity*>& members, const bool everything, const timer::time_point tick) -> bool
{
    for (const auto& [effect, spell] : kCleanses)
    {
        if (!everything && spell != xi::Spell::Cure)
        {
            continue;
        }
        for (auto* PMember : members)
        {
            if (PMember->StatusEffectContainer->HasStatusEffect(effect) && tryCast(bot, packets, spell, PMember, std::chrono::seconds(5), tick))
            {
                return true;
            }
        }
    }
    return false;
}

// Defined with the low-mage helpers. A full MP bar, or this buff plus one opening nuke, is the Shell/Protect gate.
auto openingSpell(const CCharEntity* PChar, CBattleEntity* PTarget = nullptr) -> CSpell*;
// MP to leave for one opening spell. WHM is Dia or Banish. BLM and RDM are the cheapest nuke they can
// cast, even when current MP cannot pay for it twice (openingSpell returns null in that case).
auto openingReserve(const CCharEntity* PChar) -> int32;

// Refresh on anyone with MP, Regen on the tank, Protect and Shell on everyone (in a fight too), Haste on the melee.
// One caster owns each of those. A player or trust white mage here owns it when they can cast it; a red mage or
// scholar casts it when that mage, or the bot who would own it, cannot.
auto support(Bot& bot, PacketSystem& packets, const std::vector<CBattleEntity*>& members, CBattleEntity* PTarget, const timer::time_point tick) -> bool
{
    auto*      PChar  = bot.entity();
    const auto job    = PChar->GetMJob();
    const bool covers = job == Job::WHM || job == Job::RDM || job == Job::SCH;
    // FILLER_HEAL_FIX: a filler's MP is for cures; its party buffs wait for filler::kBuffMPP.
    if (fillerHealFixOn() && fillerBotsOn() && isFillerChar(PChar->id) && !filler::buffMpOk(static_cast<int>(PChar->GetMPP())))
    {
        return false;
    }

    std::vector<CBattleEntity*> melee;
    std::vector<CBattleEntity*> mana;
    for (auto* PMember : members)
    {
        if (!isSquishy(PMember->GetMJob()))
        {
            melee.push_back(PMember);
        }
        if (PMember->GetMaxMP() > 0)
        {
            mana.push_back(PMember);
        }
    }

    if (job == Job::RDM && buff(bot, packets, mana, StatusEffect::Refresh, { xi::Spell::Refresh }, tick))
    {
        return true;
    }

    // Regen stays on the main tank all fight, or on whoever is being hit without one; red mages don't get it this era.
    if (job == Job::WHM && PTarget != nullptr)
    {
        CBattleEntity* PRegen = mainTank(PChar);
        if (PRegen == nullptr || std::ranges::find(members, PRegen) == members.end())
        {
            PRegen = PTarget->GetBattleTarget();
        }
        if (PRegen != nullptr && std::ranges::find(members, PRegen) != members.end() && ownsBuff(bot, StatusEffect::Regen, tick) &&
            buffFalling(PRegen, StatusEffect::Regen, tick))
        {
            const BuffChecked checked(bot, StatusEffect::Regen);
            if (castBest(bot, packets, { xi::Spell::RegenIi, xi::Spell::Regen }, PRegen, std::chrono::seconds(20), tick))
            {
                return true;
            }
        }
    }

    // A low solo mage spends its nuke MP on Protect before every fight when this runs in combat.
    // Out of combat only. Each buff has its own bar: full MP, or enough for that buff and one nuke.
    // Shell is first. Protect used to spend the full bar, and the shared full-MP gate then never reached Shell.
    if (covers)
    {
        const bool lowSolo = PChar->PParty == nullptr && lowLevelMage(PChar);
        const auto shellOk = [&]()
        {
            if (!lowSolo)
            {
                return true;
            }
            if (PTarget != nullptr || PChar->GetMaxMP() <= 0)
            {
                return false;
            }
            if (PChar->health.mp >= PChar->GetMaxMP())
            {
                return true;
            }
            const auto reserve = openingReserve(PChar);
            for (const auto id : { xi::Spell::ShellIii, xi::Spell::ShellIi, xi::Spell::Shell })
            {
                auto* spell = spell::GetSpell(id);
                if (!spellReady(PChar, spell))
                {
                    continue;
                }
                const auto cost = static_cast<int32>(spell->getMPCost());
                if (cost > 0 && PChar->health.mp >= cost + reserve)
                {
                    return true;
                }
            }
            return false;
        };
        const auto protectOk = [&]()
        {
            if (!lowSolo)
            {
                return true;
            }
            if (PTarget != nullptr || PChar->GetMaxMP() <= 0)
            {
                return false;
            }
            if (PChar->health.mp >= PChar->GetMaxMP())
            {
                return true;
            }
            const auto reserve = openingReserve(PChar);
            for (const auto id : { xi::Spell::ProtectIii, xi::Spell::ProtectIi, xi::Spell::Protect })
            {
                auto* spell = spell::GetSpell(id);
                if (!spellReady(PChar, spell))
                {
                    continue;
                }
                const auto cost = static_cast<int32>(spell->getMPCost());
                if (cost > 0 && PChar->health.mp >= cost + reserve)
                {
                    return true;
                }
            }
            return false;
        };
        if (lowSolo)
        {
            if (shellOk() && buff(bot, packets, members, StatusEffect::Shell, { xi::Spell::ShellIii, xi::Spell::ShellIi, xi::Spell::Shell }, tick))
            {
                return true;
            }
            if (protectOk() && buff(bot, packets, members, StatusEffect::Protect, { xi::Spell::ProtectIii, xi::Spell::ProtectIi, xi::Spell::Protect }, tick))
            {
                return true;
            }
        }
        else if (buff(bot, packets, members, StatusEffect::Protect, { xi::Spell::ProtectIii, xi::Spell::ProtectIi, xi::Spell::Protect }, tick) ||
                 buff(bot, packets, members, StatusEffect::Shell, { xi::Spell::ShellIii, xi::Spell::ShellIi, xi::Spell::Shell }, tick))
        {
            return true;
        }
    }

    if (PTarget == nullptr || (job != Job::WHM && job != Job::RDM && job != Job::SCH))
    {
        return false;
    }

    // Haste is 40 MP: the main tank (or whoever the monster is on) gets it while half the MP is left, the other melee
    // only with plenty to spare.
    std::vector<CBattleEntity*> hasted;
    if (PChar->GetMPP() >= kHasteAllMPP)
    {
        hasted = std::move(melee);
    }
    else if (PChar->GetMPP() >= kHasteTankMPP)
    {
        auto* PFront = mainTank(PChar);
        if (PFront == nullptr)
        {
            PFront = PTarget->GetBattleTarget();
        }
        if (std::ranges::find(melee, PFront) != melee.end())
        {
            hasted.push_back(PFront);
        }
    }
    return buff(bot, packets, hasted, StatusEffect::Haste, { xi::Spell::Haste }, tick);
}

// Mobs already fighting this party. Three or more is desperate()'s "several awake linked mobs".
constexpr int kAwakeOnParty = 3;

auto awakeOnParty(CCharEntity* PChar) -> int
{
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return 0;
    }
    int awake = 0;
    snapshotHot(PChar->loc.zone,
        [&](CMobEntity* POther)
        {
            if (POther == nullptr || POther->PAI == nullptr)
            {
                return;
            }
            auto* PVictim = POther->GetBattleTarget();
            if (POther->isAlive() && POther->PAI->IsEngaged() && PVictim != nullptr && (PVictim == PChar || (PChar->PParty != nullptr && PVictim->PParty == PChar->PParty)) &&
                !asleep(POther))
            {
                ++awake;
            }
        });
    return awake;
}

// A notorious monster, three or more awake on the party, or the tank about to fall with the monster still fresh.
auto desperate(CCharEntity* PChar, CBattleEntity* PTarget) -> bool
{
    auto* PMob = dynamic_cast<CMobEntity*>(PTarget);
    if (PMob == nullptr)
    {
        return false;
    }
    if ((PMob->m_Type & xi::MobType::Notorious) != xi::MobType::Normal && PMob->GetHPP() > 20)
    {
        return true;
    }

    if (awakeOnParty(PChar) >= kAwakeOnParty)
    {
        return true;
    }

    const auto* PTank = mainTank(PChar);
    const auto* PHurt = PTank != nullptr ? PTank : PMob->GetBattleTarget();
    return PHurt != nullptr && PHurt->GetHPP() < 30 && PMob->GetHPP() > 40;
}

// Fighter's Roll through Tactician's Roll: their effects run in the same order as the abilities.
auto rollStatus(const uint16 ability) -> std::optional<StatusEffect>
{
    if (ability < ABILITY_FIGHTERS_ROLL || ability > ABILITY_TACTICIANS_ROLL)
    {
        return std::nullopt;
    }
    return static_cast<StatusEffect>(static_cast<uint16>(StatusEffect::FightersRoll) + ability - ABILITY_FIGHTERS_ROLL);
}

// Scholar arts and Sublimation, Corsair rolls, Geomancer colures: the buffs a job keeps going between fights and in them.
auto upkeep(Bot& bot, PacketSystem& packets, const std::vector<CBattleEntity*>& members, CBattleEntity* PTarget, const timer::time_point tick) -> bool
{
    auto*      PChar  = bot.entity();
    const auto job    = PChar->GetMJob();
    const auto self   = [&](const uint16 id) { return tryAbility(bot, packets, id, PChar, tick); };
    const auto effect = [&](const StatusEffect id) { return PChar->StatusEffectContainer->HasStatusEffect(id); };
    const auto casters =
        std::ranges::count_if(members, [](const CBattleEntity* PMember) { return isCaster(PMember->GetMJob()) || PMember->GetMJob() == Job::RDM; });
    const bool town = (static_cast<uint16>(PChar->loc.zone->GetTypeMask()) & static_cast<uint16>(xi::ZoneType::City)) != 0;

    if (job == Job::SCH)
    {
        // The healer's arts when there's no White Mage to heal, the nuker's otherwise.
        if (!effect(StatusEffect::LightArts) && !effect(StatusEffect::DarkArts) && self(partyHas(PChar, Job::WHM) ? ABILITY_DARK_ARTS : ABILITY_LIGHT_ARTS))
        {
            return true;
        }
        // Sublimation charges on HP, then pays out as MP. It charges in fights only: its HP drain stands a resting bot up,
        // so out of a fight whatever it has stored is taken, and the bot rests.
        return (PTarget != nullptr && !effect(StatusEffect::SublimationActivated) && !effect(StatusEffect::SublimationComplete) && PChar->GetHPP() > 60 &&
                self(ABILITY_SUBLIMATION)) ||
               (effect(StatusEffect::SublimationComplete) && PChar->GetMPP() < 75 && self(ABILITY_SUBLIMATION)) ||
               (PTarget == nullptr && effect(StatusEffect::SublimationActivated) && PChar->GetMPP() < 100 && self(ABILITY_SUBLIMATION));
    }

    if (job == Job::GEO && !town && (bot.directives.restraints & kNoBuffs) == 0)
    {
        // Indi- on itself. Refresh only when someone else spends MP; alone, attack then defence, regen, accuracy,
        // then the low colures, so a level that doesn't know the first one still casts one it has.
        const auto othersWithMP = std::ranges::count_if(members, [&](const CBattleEntity* PMember) { return PMember != PChar && PMember->GetMaxMP() > 0; });
        if (!effect(StatusEffect::ColureActive) &&
            (othersWithMP > 0 ? castBest(bot, packets,
                                         { xi::Spell::IndiRefresh, xi::Spell::IndiFury, xi::Spell::IndiBarrier, xi::Spell::IndiRegen, xi::Spell::IndiPrecision,
                                           xi::Spell::IndiVoidance, xi::Spell::IndiPoison },
                                         PChar, std::chrono::seconds(10), tick)
                              : castBest(bot, packets,
                                         { xi::Spell::IndiFury, xi::Spell::IndiBarrier, xi::Spell::IndiRegen, xi::Spell::IndiPrecision, xi::Spell::IndiVoidance,
                                           xi::Spell::IndiPoison },
                                         PChar, std::chrono::seconds(10), tick)))
        {
            return true;
        }
        // A luopan by the melee for each fight; Full Circle gives some MP back once the fight is over.
        if (PTarget == nullptr)
        {
            return PChar->PPet != nullptr && tick - bot.foughtAt > std::chrono::seconds(15) && self(ABILITY_FULL_CIRCLE);
        }
        auto* PTank = mainTank(PChar);
        auto* PBy   = PTank != nullptr && std::ranges::find(members, PTank) != members.end() ? PTank : PChar;
        return PChar->PPet == nullptr &&
               (othersWithMP > 0 ? castBest(bot, packets,
                                            { xi::Spell::GeoRefresh, xi::Spell::GeoFury, xi::Spell::GeoBarrier, xi::Spell::GeoRegen, xi::Spell::GeoPrecision,
                                              xi::Spell::GeoVoidance },
                                            PBy, std::chrono::seconds(10), tick)
                                 : castBest(bot, packets,
                                            { xi::Spell::GeoFury, xi::Spell::GeoBarrier, xi::Spell::GeoRegen, xi::Spell::GeoPrecision, xi::Spell::GeoVoidance },
                                            PBy, std::chrono::seconds(10), tick));
    }

    if ((job != Job::COR && PChar->GetSJob() != Job::COR) || town)
    {
        return false;
    }

    // Double-Up while the total is low or unlucky, and never on a lucky one or 7 and up.
    if (const auto* PChance = PChar->StatusEffectContainer->GetStatusEffect(StatusEffect::DoubleUpChance))
    {
        static const std::map<StatusEffect, std::pair<uint16, uint16>> luck = {
            { StatusEffect::ChaosRoll, { 4, 8 } },   { StatusEffect::SamuraiRoll, { 2, 6 } }, { StatusEffect::FightersRoll, { 5, 9 } },
            { StatusEffect::HuntersRoll, { 4, 8 } }, { StatusEffect::CorsairsRoll, { 5, 9 } }, { StatusEffect::EvokersRoll, { 5, 9 } },
            { StatusEffect::WarlocksRoll, { 4, 8 } }, { StatusEffect::HealersRoll, { 3, 7 } },
        };
        const auto  rolled = static_cast<StatusEffect>(PChance->GetSubPower());
        const auto* PRoll  = PChar->StatusEffectContainer->GetStatusEffect(rolled);
        const auto  lucky  = luck.contains(rolled) ? luck.at(rolled) : std::pair<uint16, uint16>{ 0, 0 };
        if (PRoll != nullptr)
        {
            const auto total = PRoll->GetSubPower();
            if (total != lucky.first && (total <= 5 || total == lucky.second) && self(ABILITY_DOUBLE_UP))
            {
                return true;
            }
        }
        return false;
    }

    // Rolls reach 8 yalms, so only with most of the party gathered round.
    const auto near = std::ranges::count_if(members, [&](const CBattleEntity* PMember) { return distance(PChar->loc.p, PMember->loc.p) <= 7.0f; });
    if (near * 3 < static_cast<std::ptrdiff_t>(members.size()) * 2)
    {
        return false;
    }

    // Attack and Store TP for a melee party, Refresh and magic accuracy for a casting one; Corsair's for the experience.
    const bool melee = casters * 2 < static_cast<std::ptrdiff_t>(members.size());
    static constexpr std::array<std::pair<uint16, StatusEffect>, 5> meleeRolls = { { { ABILITY_CHAOS_ROLL, StatusEffect::ChaosRoll },
                                                                                     { ABILITY_SAMURAI_ROLL, StatusEffect::SamuraiRoll },
                                                                                     { ABILITY_FIGHTERS_ROLL, StatusEffect::FightersRoll },
                                                                                     { ABILITY_HUNTERS_ROLL, StatusEffect::HuntersRoll },
                                                                                     { ABILITY_CORSAIRS_ROLL, StatusEffect::CorsairsRoll } } };
    static constexpr std::array<std::pair<uint16, StatusEffect>, 5> magicRolls = { { { ABILITY_EVOKERS_ROLL, StatusEffect::EvokersRoll },
                                                                                     { ABILITY_WARLOCKS_ROLL, StatusEffect::WarlocksRoll },
                                                                                     { ABILITY_HEALERS_ROLL, StatusEffect::HealersRoll },
                                                                                     { ABILITY_CHAOS_ROLL, StatusEffect::ChaosRoll },
                                                                                     { ABILITY_CORSAIRS_ROLL, StatusEffect::CorsairsRoll } } };
    const auto most = job == Job::COR ? 2 : 1;

    // Rolls the party asked for first, then its own picks unless it was told to stop buffing.
    std::vector<std::pair<uint16, StatusEffect>> wanted;
    for (const auto& keep : bot.directives.keep)
    {
        if (const auto asked = rollStatus(keep.ability))
        {
            wanted.emplace_back(keep.ability, *asked);
        }
    }
    if ((bot.directives.restraints & kNoBuffs) == 0)
    {
        for (const auto& roll : melee ? meleeRolls : magicRolls)
        {
            if (!std::ranges::contains(wanted, roll.first, &std::pair<uint16, StatusEffect>::first))
            {
                wanted.push_back(roll);
            }
        }
    }

    // The first rolls on the list it knows, up to how many it can hold.
    int up = 0;
    for (const auto& [ability, rollEffect] : wanted)
    {
        if (up >= most || !charutils::hasAbility(PChar, ability))
        {
            continue;
        }
        ++up;
        if (!effect(rollEffect) && !effect(StatusEffect::Bust) && self(ability))
        {
            return true;
        }
    }
    return false;
}

// Highest level in this zone. CheckMob on that level is how hard the NM is for the party.
auto helperPartyCon(CCharEntity* PChar, CMobEntity* PMob) -> uint8
{
    auto level = PChar->GetMLevel();
    if (PChar->PParty != nullptr && PChar->loc.zone != nullptr)
    {
        for (auto* member : PChar->PParty->members)
        {
            if (member == nullptr || member->objtype != TYPE_PC || member->loc.zone == nullptr || member->getZone() != PChar->getZone())
            {
                continue;
            }
            if (member->GetMLevel() > level)
            {
                level = member->GetMLevel();
            }
        }
    }
    return static_cast<uint8>(charutils::CheckMob(level, PMob));
}

// A living party member in this zone under the red bar.
auto helperPartyRed(CCharEntity* PChar) -> bool
{
    const auto red = [](CBattleEntity* member) -> bool
    {
        if (member == nullptr || member->objtype != TYPE_PC || member->PAI == nullptr || !member->isAlive())
        {
            return false;
        }
        return member->GetHPP() < kHuntRedHp;
    };
    if (red(PChar))
    {
        return true;
    }
    if (PChar->PParty == nullptr || PChar->loc.zone == nullptr)
    {
        return false;
    }
    for (auto* member : PChar->PParty->members)
    {
        if (member == nullptr || member == PChar || member->objtype != TYPE_PC || member->loc.zone == nullptr || member->getZone() != PChar->getZone())
        {
            continue;
        }
        if (red(member))
        {
            return true;
        }
    }
    return false;
}

static_assert(static_cast<uint8>(EMobDifficulty::Tough) == kHuntTwoHourCon);

// Two-hour and other big abilities, saved for when they're needed.
auto emergency(Bot& bot, PacketSystem& packets, const std::vector<CBattleEntity*>& members, CBattleEntity* PTarget, const timer::time_point tick) -> bool
{
    auto* PChar = bot.entity();
    const auto announce = [&](const bool used, const char* what)
    {
        if (used)
        {
            callout(bot, what, false);
        }
        return used;
    };
    if (bot.directives.restraints & kNoTwoHours)
    {
        return PChar->GetMJob() == Job::RDM && PChar->GetMPP() < 25 && PChar->GetHPP() > 70 && tryAbility(bot, packets, ABILITY_CONVERT, PChar, tick);
    }

    // A hunt helper keeps a two-hour for a fight the party could lose. Other bots keep desperate().
    const auto spendTwoHour = [&]() -> bool
    {
        if (PTarget == nullptr)
        {
            return false;
        }
        if (huntHelpFixOn() && huntHelpActive(bot.charId))
        {
            const bool red    = helperPartyRed(PChar);
            const bool linked = awakeOnParty(PChar) >= kAwakeOnParty;
            if (red || linked)
            {
                return true;
            }
            auto* PMob = dynamic_cast<CMobEntity*>(PTarget);
            if (PMob == nullptr)
            {
                return false;
            }
            return huntHelperTwoHour(helperPartyCon(PChar, PMob), false, false);
        }
        return desperate(PChar, PTarget);
    };

    switch (PChar->GetMJob())
    {
        case Job::WHM:
            return announce(std::ranges::count_if(members, [](const CBattleEntity* PMember) { return PMember->GetHPP() < 35; }) >= 2 &&
                   tryAbility(bot, packets, ABILITY_BENEDICTION, PChar, tick), "Benediction!");
        case Job::PLD:
            return announce(PTarget != nullptr && PTarget->GetBattleTarget() == PChar && PChar->GetHPP() < 25 && tryAbility(bot, packets, ABILITY_INVINCIBLE, PChar, tick),
                            "Invincible!");
        case Job::BLM:
            return announce(PTarget != nullptr && PChar->GetMPP() < 15 && PTarget->GetHPP() > 50 && tryAbility(bot, packets, ABILITY_MANAFONT, PChar, tick), "Manafont!");
        case Job::RDM:
            return (PChar->GetMPP() < 25 && PChar->GetHPP() > 70 && tryAbility(bot, packets, ABILITY_CONVERT, PChar, tick)) ||
                   announce(PTarget != nullptr && spendTwoHour() && tryAbility(bot, packets, ABILITY_CHAINSPELL, PChar, tick), "Chainspell!");
        case Job::THF:
            return announce(PTarget != nullptr && PTarget->GetBattleTarget() == PChar && PChar->GetHPP() < 40 && tryAbility(bot, packets, ABILITY_PERFECT_DODGE, PChar, tick),
                            "Perfect Dodge!");
        default:
            break;
    }

    if (PTarget == nullptr || !spendTwoHour())
    {
        return false;
    }

    switch (PChar->GetMJob())
    {
        case Job::WAR:
            return announce(tryAbility(bot, packets, ABILITY_MIGHTY_STRIKES, PChar, tick), "Mighty Strikes!");
        case Job::MNK:
            return announce(tryAbility(bot, packets, ABILITY_HUNDRED_FISTS, PChar, tick), "Hundred Fists!");
        case Job::DRK:
            return announce(tryAbility(bot, packets, ABILITY_BLOOD_WEAPON, PChar, tick), "Blood Weapon!");
        case Job::SAM:
            return announce(tryAbility(bot, packets, ABILITY_MEIKYO_SHISUI, PChar, tick), "Meikyo Shisui!");
        case Job::RNG:
            return announce(isRanged(PChar) && tryAbility(bot, packets, ABILITY_EAGLE_EYE_SHOT, PTarget, tick), "Eagle Eye Shot!");
        case Job::DRG:
            return announce(PChar->PPet != nullptr && tryAbility(bot, packets, ABILITY_SPIRIT_SURGE, PChar, tick), "Spirit Surge!");
        case Job::BRD:
            return announce(tryAbility(bot, packets, ABILITY_SOUL_VOICE, PChar, tick), "Soul Voice!");
        case Job::BST:
            return announce(PChar->PPet != nullptr && tryAbility(bot, packets, ABILITY_FAMILIAR, PChar, tick), "Familiar!");
        default:
            return false;
    }
}

constexpr uint8 kTankHandOverHPP = 40;

auto shoot(Bot& bot, PacketSystem& packets, CBattleEntity* PTarget, const timer::time_point tick) -> bool
{
    auto* PChar = bot.entity();
    if (!isRanged(PChar) || (bot.directives.restraints & kNoRanged) || holdDamage(PChar, PTarget) || distance(PChar->loc.p, PTarget->loc.p) > PChar->GetRangedAttackRange() ||
        !throttle(bot, kShootKey, PTarget->id, std::chrono::seconds(1), tick))
    {
        return false;
    }

    rangedAttack(bot, packets, PTarget);
    return true;
}

// Utsusemi whenever the shadows are gone, for a ninja main or sub.
auto shadows(Bot& bot, PacketSystem& packets, const timer::time_point tick) -> bool
{
    auto* PChar = bot.entity();
    if ((PChar->GetMJob() != Job::NIN && PChar->GetSJob() != Job::NIN) || PChar->StatusEffectContainer->HasStatusEffect(StatusEffect::CopyImage))
    {
        return false;
    }
    return castBest(bot, packets, { xi::Spell::UtsusemiNi, xi::Spell::UtsusemiIchi }, PChar, std::chrono::seconds(3), tick);
}

// Each avatar's strongest damaging pact first.
auto bloodPacts(const uint32 petId) -> std::vector<uint16>
{
    switch (petId)
    {
        case PETID_IFRIT: return { ABILITY_FLAMING_CRUSH, ABILITY_DOUBLE_PUNCH, ABILITY_PUNCH };
        case PETID_GARUDA: return { ABILITY_PREDATOR_CLAWS, ABILITY_CLAW };
        case PETID_TITAN: return { ABILITY_MEGALITH_THROW, ABILITY_ROCK_BUSTER, ABILITY_ROCK_THROW };
        case PETID_CARBUNCLE: return { ABILITY_METEORITE, ABILITY_POISON_NAILS };
        default: return {};
    }
}

// Avatars and wyverns: call one up for a fight, send it in, and let a summoner's go once things are quiet.
auto pets(Bot& bot, PacketSystem& packets, CBattleEntity* PTarget, const timer::time_point tick) -> bool
{
    auto* PChar = bot.entity();
    auto* PPet  = PChar->PPet;

    // Told to put it away: a summoner sends its avatar home; other pets are left be.
    const auto avatar = std::ranges::find_if(bot.directives.keep, isAvatar);
    if ((bot.directives.restraints & kNoPets) && avatar == bot.directives.keep.end())
    {
        return PChar->GetMJob() == Job::SMN && PPet != nullptr && tryAbility(bot, packets, ABILITY_RELEASE, PChar, tick);
    }

    // The luopan is not a jug, an avatar or an automaton. Full Circle is upkeep, and only once the fight is over.
    if (PChar->GetMJob() == Job::GEO)
    {
        return false;
    }

    if (PChar->GetMJob() == Job::DRG)
    {
        return PPet == nullptr && tryAbility(bot, packets, ABILITY_CALL_WYVERN, PChar, tick);
    }

    // The automaton stays out; in a fight it's sent in, kept on three maneuvers and repaired when it's hurt.
    if (PChar->GetMJob() == Job::PUP)
    {
        const bool town = (static_cast<uint16>(PChar->loc.zone->GetTypeMask()) & static_cast<uint16>(xi::ZoneType::City)) != 0;
        if (PPet == nullptr)
        {
            return !town && tryAbility(bot, packets, ABILITY_ACTIVATE, PChar, tick);
        }
        if (PTarget == nullptr)
        {
            return false;
        }
        if (PPet->GetHPP() < 40 && PChar->getEquip(SLOT_AMMO) != nullptr && tryAbility(bot, packets, ABILITY_REPAIR, PChar, tick))
        {
            return true;
        }
        if (PPet->GetBattleTarget() != PTarget)
        {
            return tryAbility(bot, packets, ABILITY_DEPLOY, PTarget, tick);
        }
        if (PChar->StatusEffectContainer->HasStatusEffect(StatusEffect::Overload))
        {
            return false;
        }

        // Fire, Thunder and Wind for a melee frame: the one with the fewest up.
        static constexpr std::array<std::pair<StatusEffect, uint16>, 3> maneuvers = { { { StatusEffect::FireManeuver, ABILITY_FIRE_MANEUVER },
                                                                                        { StatusEffect::ThunderManeuver, ABILITY_THUNDER_MANEUVER },
                                                                                        { StatusEffect::WindManeuver, ABILITY_WIND_MANEUVER } } };
        std::size_t total = 0;
        auto        least = maneuvers.front();
        std::size_t fewest = 99;
        for (const auto& maneuver : maneuvers)
        {
            const auto count = static_cast<std::size_t>(PChar->StatusEffectContainer->GetStatusEffectCountInIDRange(maneuver.first, maneuver.first));
            total += count;
            if (count < fewest)
            {
                fewest = count;
                least  = maneuver;
            }
        }
        return total < 3 && tryAbility(bot, packets, least.second, PChar, tick);
    }

    // A jug pet for each fight; it stays out between them.
    // BST_SOLO: a solo beastmaster charms instead, until charm is unsafe. Sic and a jug's own pet skill are that switch only.
    if (PChar->GetMJob() == Job::BST)
    {
        if (PTarget == nullptr)
        {
            return false;
        }
        const bool asked    = bot.bstAskedUntil != timer::time_point{} && tick < bot.bstAskedUntil;
        const bool charming = bstSoloer(PChar) && (PChar->PParty == nullptr || asked) &&
                              (bot.bstJugUntil == timer::time_point{} || tick >= bot.bstJugUntil);
        if (PPet == nullptr)
        {
            if (charming)
            {
                return false;
            }
            const auto* PAmmo = PChar->getEquip(SLOT_AMMO);
            if (PAmmo == nullptr || !tryAbility(bot, packets, ABILITY_CALL_BEAST, PChar, tick))
            {
                return false;
            }
            if (bstSoloer(PChar))
            {
                ShowInfoFmt("bots: {} calls {}", bot.name, bstJugName(PAmmo));
            }
            return true;
        }
        if (PPet->GetBattleTarget() != PTarget && tryAbility(bot, packets, ABILITY_FIGHT, PTarget, tick))
        {
            return true;
        }
        if (!bstSoloer(PChar))
        {
            return false;
        }
        // Sic takes self or the pet (validTarget 257). Ready (251) is only the menu and takes self, with no script.
        if (PPet->isCharmed)
        {
            return tryAbility(bot, packets, ABILITY_SIC, PChar, tick);
        }
        const auto* PJug = dynamic_cast<CPetEntity*>(PPet);
        if (PJug == nullptr || PJug->getPetType() != PET_TYPE::JUG_PET || PJug->PAI == nullptr || !PJug->PAI->IsEngaged() || PJug->health.tp < 1000)
        {
            return false;
        }
        // The packet is the pet skill itself (Foot Kick through Pentapeck), aimed at the master. The pet uses its battle target.
        const auto& skills = battleutils::GetMobSkillList(PJug->m_MobSkillList);
        for (const auto skillId : skills)
        {
            const auto id = static_cast<uint16>(skillId); // S415 LSBUP: list entries are xi::MobSkill now
            if (id >= ABILITY_FOOT_KICK && id <= ABILITY_PENTAPECK && knowsAbility(PChar, id))
            {
                return tryAbility(bot, packets, id, PChar, tick);
            }
        }
        return false;
    }

    if (PChar->GetMJob() != Job::SMN)
    {
        return false;
    }

    // An avatar the party asked for stays out between fights too; a different one goes home first.
    if (avatar != bot.directives.keep.end())
    {
        if (PPet != nullptr && familyName(PPet->getName()) != familyName(spell::GetSpell(avatar->ladder.front())->getName()))
        {
            return tryAbility(bot, packets, ABILITY_RELEASE, PChar, tick);
        }
        if (PPet == nullptr)
        {
            const Directed directing(bot);
            return castLadder(bot, packets, avatar->ladder, PChar, std::chrono::seconds(10), tick);
        }
        if (PTarget == nullptr)
        {
            return false;
        }
    }
    else if (PTarget == nullptr)
    {
        // Perpetuation eats MP, so the avatar goes home between fights.
        return PPet != nullptr && tick - bot.foughtAt > kReleaseAfter && tryAbility(bot, packets, ABILITY_RELEASE, PChar, tick);
    }

    if (PPet == nullptr)
    {
        return castBest(bot, packets, { xi::Spell::Ifrit, xi::Spell::Garuda, xi::Spell::Titan, xi::Spell::Carbuncle }, PChar, std::chrono::seconds(10), tick);
    }

    if (PPet->GetBattleTarget() != PTarget)
    {
        return tryAbility(bot, packets, ABILITY_ASSAULT, PTarget, tick);
    }

    const auto* PPetEntity = dynamic_cast<CPetEntity*>(PPet);
    if (PPetEntity == nullptr || PChar->GetMPP() < 30)
    {
        return false;
    }
    return std::ranges::any_of(bloodPacts(PPetEntity->petID()), [&](const uint16 id) { return tryAbility(bot, packets, id, PTarget, tick); });
}

// A monster in the party beating on someone the tank should protect: a non-tank, or a tank getting low.
auto strayMonster(CCharEntity* PChar) -> CBattleEntity*
{
    CBattleEntity* PNearest = nullptr;
    snapshotHot(PChar->loc.zone, 
        [&](CMobEntity* PMob)
        {
            auto* PVictim = PMob->GetBattleTarget();
            if (!PMob->isAlive() || !PMob->PAI->IsEngaged() || PVictim == nullptr || PVictim == PChar || PVictim->PParty != PChar->PParty ||
                distance(PChar->loc.p, PMob->loc.p) > kSpellRange || beingPulled(PChar, PMob) || asleep(PMob))
            {
                return;
            }
            if (isTank(PVictim->GetMJob()) && PVictim->GetHPP() >= kTankHandOverHPP)
            {
                return;
            }
            if (PNearest == nullptr || distance(PChar->loc.p, PMob->loc.p) < distance(PChar->loc.p, PNearest->loc.p))
            {
                PNearest = PMob;
            }
        });
    return PNearest;
}

auto grab(Bot& bot, PacketSystem& packets, CBattleEntity* PMob, const timer::time_point tick) -> bool
{
    if (tryAbility(bot, packets, ABILITY_PROVOKE, PMob, tick) || tryCast(bot, packets, xi::Spell::Flash, PMob, std::chrono::seconds(5), tick))
    {
        callout(bot, fmt::format("Provoke >> {}", pretty(PMob->getName())), true);
        return true;
    }
    return false;
}

auto runes(Bot& bot, PacketSystem& packets, CBattleEntity* PTarget, const timer::time_point tick) -> bool;

auto provokeReady(CBattleEntity* PEntity) -> bool
{
    auto* PChar    = dynamic_cast<CCharEntity*>(PEntity);
    auto* PProvoke = ability::GetAbility(ABILITY_PROVOKE);
    return PChar != nullptr && PProvoke != nullptr && charutils::hasAbility(PChar, ABILITY_PROVOKE) &&
           !PChar->PRecastContainer->HasRecast(xi::RecastType::Ability, PProvoke->getRecastId(), 0s);
}

// Tanks take hate from anyone but another tank, and from that tank too once it gets low.
auto tank(Bot& bot, PacketSystem& packets, CBattleEntity* PTarget, const timer::time_point tick) -> bool
{
    auto* PChar   = bot.entity();
    auto* PVictim = PTarget->GetBattleTarget();

    // A link or add on someone else comes first: the main tank grabs it, and an off-tank does when the main tank's Provoke is down.
    if (PChar->PParty != nullptr)
    {
        auto* PTank = mainTank(PChar);
        if (auto* PStray = strayMonster(PChar); PStray != nullptr && (PTank == PChar || !provokeReady(PTank)) && grab(bot, packets, PStray, tick))
        {
            return true;
        }
    }

    // The main tank builds a lead with every enmity tool as it comes off cooldown, whoever has the monster right now.
    // A rune fencer keeps its runes and Vallation up before it spends the action on Provoke.
    if (mainTank(PChar) == PChar)
    {
        if (runes(bot, packets, PTarget, tick))
        {
            return true;
        }
        if (tryAbility(bot, packets, ABILITY_PROVOKE, PTarget, tick))
        {
            if (PVictim != nullptr && PVictim != PChar)
            {
                callout(bot, fmt::format("Provoke >> {}", pretty(PTarget->getName())), true);
            }
            return true;
        }
        return tryCast(bot, packets, xi::Spell::Flash, PTarget, std::chrono::seconds(5), tick) ||
               tryCast(bot, packets, xi::Spell::Foil, PChar, std::chrono::seconds(10), tick) ||
               (PChar->GetHPP() < 50 && tryAbility(bot, packets, ABILITY_SENTINEL, PChar, tick)) ||
               tryAbility(bot, packets, ABILITY_WARCRY, PChar, tick) ||
               (PVictim != PChar && tryAbility(bot, packets, ABILITY_SHIELD_BASH, PTarget, tick));
    }

    if (PVictim == nullptr || PVictim == PChar || (PVictim->PParty != PChar->PParty || PChar->PParty == nullptr))
    {
        return false;
    }

    // Off-tanks leave a tank with hate alone until it gets low.
    if (isTank(PVictim->GetMJob()) && PVictim->GetHPP() >= kTankHandOverHPP)
    {
        return false;
    }

    if (tryAbility(bot, packets, ABILITY_PROVOKE, PTarget, tick))
    {
        callout(bot, fmt::format("Provoke >> {}", pretty(PTarget->getName())), true);
        return true;
    }
    return tryCast(bot, packets, xi::Spell::Flash, PTarget, std::chrono::seconds(5), tick) ||
           tryCast(bot, packets, xi::Spell::Foil, PChar, std::chrono::seconds(10), tick) ||
           tryAbility(bot, packets, ABILITY_SHIELD_BASH, PTarget, tick);
}

} // namespace

auto isTank(const xi::Job job) -> bool
{
    return job == xi::Job::PLD || job == xi::Job::WAR || job == xi::Job::NIN || job == xi::Job::RUN;
}

// Main tanks the party named, by party.
std::map<uint32, uint32> tankChoices;

void setMainTank(const uint32 partyId, const uint32 memberId)
{
    tankChoices[partyId] = memberId;
}

auto chosenTank(const uint32 partyId) -> uint32
{
    const auto it = tankChoices.find(partyId);
    return it != tankChoices.end() ? it->second : 0;
}

// Whoever the party named, else the best tank in it, players and trusts included: PLD, then NIN or RUN, then WAR; the
// higher level breaks a tie.
auto mainTank(CCharEntity* PChar) -> CBattleEntity*
{
    if (PChar->PParty == nullptr)
    {
        return nullptr;
    }

    const auto members = withTrusts(PChar);
    if (const auto chosen = chosenTank(PChar->PParty->GetPartyID()); chosen != 0)
    {
        for (auto* PMember : members)
        {
            if (PMember->id == chosen && !PMember->isDead() && PMember->getZone() == PChar->getZone())
            {
                return PMember;
            }
        }
    }

    const auto rank = [](const Job job)
    {
        switch (job)
        {
            case Job::PLD: return 3;
            case Job::NIN:
            case Job::RUN: return 2;
            case Job::WAR: return 1;
            default: return 0;
        }
    };

    CBattleEntity* PBest = nullptr;
    for (auto* PMember : members)
    {
        if (PMember->isDead() || PMember->getZone() != PChar->getZone() || rank(PMember->GetMJob()) == 0)
        {
            continue;
        }
        if (PBest == nullptr || rank(PMember->GetMJob()) > rank(PBest->GetMJob()) ||
            (rank(PMember->GetMJob()) == rank(PBest->GetMJob()) && PMember->GetMLevel() > PBest->GetMLevel()))
        {
            PBest = PMember;
        }
    }
    return PBest;
}

// Whom the party leans on for cures: its White Mage, else a Red Mage or Scholar, else a Geomancer / White Mage; the
// higher level breaks a tie. A trust only when no player or bot heals, since trusts don't answer a call for cures.
auto partyHealer(CCharEntity* PChar) -> CBattleEntity*
{
    if (PChar->PParty == nullptr)
    {
        return nullptr;
    }

    const auto rank = [](const CBattleEntity* PMember)
    {
        const auto job = PMember->GetMJob();
        int        place = 0;
        if (job == Job::WHM)
        {
            place = 3;
        }
        else if (job == Job::RDM || job == Job::SCH)
        {
            place = 2;
        }
        else if (job == Job::GEO && PMember->GetSJob() == Job::WHM)
        {
            place = 1;
        }
        return std::tuple(PMember->objtype != TYPE_TRUST, place, PMember->GetMLevel());
    };

    CBattleEntity* PBest = nullptr;
    for (auto* PMember : withTrusts(PChar))
    {
        if (PMember->isDead() || PMember->getZone() != PChar->getZone() || std::get<1>(rank(PMember)) == 0)
        {
            continue;
        }
        if (PBest == nullptr || rank(PMember) > rank(PBest))
        {
            PBest = PMember;
        }
    }
    return PBest;
}

auto withTrusts(const CCharEntity* PChar) -> std::vector<CBattleEntity*>
{
    std::vector<CBattleEntity*> members;
    if (PChar->PParty == nullptr)
    {
        members.push_back(const_cast<CCharEntity*>(PChar));
        members.insert(members.end(), PChar->PTrusts.begin(), PChar->PTrusts.end());
        return members;
    }
    members.assign(PChar->PParty->members.begin(), PChar->PParty->members.end());
    for (auto* PMember : PChar->PParty->members)
    {
        if (const auto* POwner = dynamic_cast<const CCharEntity*>(PMember))
        {
            members.insert(members.end(), POwner->PTrusts.begin(), POwner->PTrusts.end());
        }
    }
    return members;
}

auto memberName(const CBattleEntity* PMember) -> std::string
{
    return PMember->objtype == TYPE_TRUST ? pretty(PMember->getName()) : PMember->getName();
}

auto namedAs(const CBattleEntity* PMember, const std::string_view name) -> bool
{
    const auto key = [](const std::string_view text)
    {
        std::string out;
        for (const unsigned char c : text)
        {
            if (std::isalnum(c))
            {
                out += static_cast<char>(std::tolower(c));
            }
        }
        return out;
    };
    return !name.empty() && key(PMember->getName()) == key(name);
}

// As scripts/effects/healing.lua has it: Signet in the old regions, Sigil on the Crystal War fronts.
auto signetWorks(const CBattleEntity* PEntity) -> bool
{
    if (PEntity->loc.zone == nullptr)
    {
        return false;
    }
    const auto region = PEntity->loc.zone->GetRegionID();
    return (region <= xi::Region::Limbus && PEntity->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Signet)) ||
           (region >= xi::Region::RonfaureFront && region <= xi::Region::ValdeauniaFront && PEntity->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Sigil));
}

namespace
{

// Who asked for a cure and when. Asks are renewed every tick while still needed, so a stale one is a met one.
std::map<uint32, timer::time_point> cureAsks;
constexpr auto                      kAskLasts   = std::chrono::seconds(5);
constexpr uint32                    kAskCureKey = 0xC0000;

// A spell-less mage under the HP line, next to a healer, with TP that /heal would drop. The ask is renewed
// every tick, so this remembers the first one. floor is the lowest HP percent since that ask. Damage
// lowers it, so a cure is a rise from the bottom, not from the first sample. A point or two is regen.
// Twenty seconds with no rise of 5 and wantsRest kneels anyway. Logout drops the row.
// The cap drops the oldest clock, not the lowest char id.
struct CureWait
{
    timer::time_point since{};
    uint8             floor{ 255 };
};
std::map<uint32, CureWait> cureWaits;
constexpr auto             kCureWait = std::chrono::seconds(20);
constexpr auto             kCureRise = 5;

void trackCureAsk(const CCharEntity* PChar, const timer::time_point tick)
{
    if (PChar == nullptr)
    {
        return;
    }
    if (cureWaits.size() >= 512 && !cureWaits.contains(PChar->id))
    {
        auto oldest = cureWaits.begin();
        for (auto it = cureWaits.begin(); it != cureWaits.end(); ++it)
        {
            if (it->second.since < oldest->second.since)
            {
                oldest = it;
            }
        }
        cureWaits.erase(oldest);
    }
    auto&      row = cureWaits[PChar->id];
    const auto hpp = PChar->GetHPP();
    if (row.since == timer::time_point{})
    {
        row.since = tick;
        row.floor = hpp;
    }
    else if (hpp < row.floor)
    {
        row.floor = hpp;
    }
    else if (hpp >= static_cast<uint16>(row.floor) + kCureRise)
    {
        row.since = tick;
        row.floor = hpp;
    }
}

} // namespace

void clearCureWait(const uint32 charId)
{
    cureWaits.erase(charId);
}

void askForCure(Bot& bot, const timer::time_point tick)
{
    if (const auto* PChar = bot.entity(); PChar != nullptr && spelllessMelee(PChar))
    {
        trackCureAsk(PChar, tick);
    }
    cureAsks[bot.charId] = tick;
    if (throttle(bot, kAskCureKey, bot.charId, std::chrono::minutes(2), tick))
    {
        static constexpr std::array<const char*, 4> lines = { "cure pls", "can i get a cure?", "need a cure when you get a sec", "heal pls" };
        callout(bot, lines[xirand::GetRandomNumber<std::size_t>(lines.size())], false);
    }
}

auto askedForCure(const uint32 charId, const timer::time_point tick) -> bool
{
    const auto it = cureAsks.find(charId);
    return it != cureAsks.end() && tick - it->second < kAskLasts;
}

// For !bot: this bot's hate on its target against whoever holds it.
auto hateStatus(CCharEntity* PChar, CBattleEntity* PTarget) -> std::string
{
    if (PTarget == nullptr)
    {
        return "Hate: not fighting";
    }
    auto*      PHolder = PTarget->GetBattleTarget();
    auto*      PTank   = mainTank(PChar);
    const auto mine    = enmityOn(PTarget, PChar);
    const auto theirs  = PHolder != nullptr ? enmityOn(PTarget, PHolder) : 0;
    const auto state   = PHolder == PChar ? "it's on me" : nearHate(PChar, PTarget) ? "holding back, close to pulling it" : "clear";
    return fmt::format("Hate on {}: mine {}, {} {}; {}; main tank {}", pretty(PTarget->getName()), mine, PHolder ? PHolder->getName() : std::string("nobody"),
                       theirs, state, PTank ? PTank->getName() : std::string("none"));
}

// A White Mage stands for an ailment on this list. Sleep is a cure; the rest are the na spells.
auto needsCleanse(const CCharEntity* PChar, const CBattleEntity* PMember) -> bool
{
    if (PChar == nullptr || PMember == nullptr || PChar->GetMJob() != xi::Job::WHM || PMember->StatusEffectContainer == nullptr)
    {
        return false;
    }
    return std::ranges::any_of(kCleanses, [&](const Cleanse& cleanse) { return PMember->StatusEffectContainer->HasStatusEffect(cleanse.effect); });
}

// Someone this healer should get up for: within range and below its cure threshold, dead with a raise to hand, or (for a
// White Mage) carrying an ailment it lifts. Only with the MP for a Cure.
auto healingWanted(CCharEntity* PChar) -> bool
{
    const auto  job    = PChar->GetMJob();
    const auto* PCure  = spell::GetSpell(xi::Spell::Cure);
    if (PCure == nullptr || !spell::CanUseSpell(PChar, xi::Spell::Cure) || PChar->health.mp < PCure->getMPCost())
    {
        return false;
    }

    const bool  geoHeals  = job == Job::GEO && PChar->GetSJob() == Job::WHM && !partyHas(PChar, Job::WHM) && !partyHas(PChar, Job::RDM) && !partyHas(PChar, Job::SCH);
    const uint8 threshold = job == Job::WHM ? kWhmCureHPP : job == Job::RDM || job == Job::SCH || geoHeals ? 60 : kEmergencyHPP;
    const bool  raises    = raiseReady(PChar, xi::Spell::Raise) || raiseReady(PChar, xi::Spell::RaiseIi);
    return std::ranges::any_of(partyMembersAll(PChar),
                               [&](CBattleEntity* PMember)
                               {
                                   if (distance(PChar->loc.p, PMember->loc.p) > kSpellRange)
                                   {
                                       return false;
                                   }
                                   if (PMember->isDead())
                                   {
                                       return raises;
                                   }
                                   return PMember->GetHPP() < threshold ||
                                          (PMember->GetHPP() < 100 && askedForCure(PMember->id, timer::now()) && partyHealer(PChar) == PChar) ||
                                          needsCleanse(PChar, PMember);
                               });
}

// A monster other than this bot's target is hitting it while a fit main tank could take it.
auto chasedOffTank(CCharEntity* PChar) -> bool
{
    auto* PTank = mainTank(PChar);
    if (PTank == nullptr || PTank == PChar || PTank->GetHPP() < kTankHandOverHPP)
    {
        return false;
    }

    bool chased = false;
    snapshotHot(PChar->loc.zone, 
        [&](CMobEntity* PMob)
        {
            chased = chased || (PMob->isAlive() && PMob->PAI->IsEngaged() && PMob->GetBattleTarget() == PChar && !beingPulled(PChar, PMob) && !asleep(PMob));
        });
    return chased;
}

// Someone other than the main tank has the monster, and the tank is fit to take it back.
auto pulledHate(CCharEntity* PChar, CBattleEntity* PTarget) -> bool
{
    auto* PTank = mainTank(PChar);
    return PTarget->GetBattleTarget() == PChar && PTank != nullptr && PTank != PChar && PTank->GetHPP() >= kTankHandOverHPP;
}

namespace
{

// Dancer TP: a samba up, and a step for Finishing Moves when there are none; Reverse Flourish turns spare ones back into TP.
auto dance(Bot& bot, PacketSystem& packets, CBattleEntity* PTarget, const timer::time_point tick) -> bool
{
    auto*      PChar = bot.entity();
    const auto tp    = PChar->health.tp;
    if (!PChar->PAI->IsEngaged())
    {
        return false;
    }

    if (!PChar->StatusEffectContainer->HasStatusEffect({ StatusEffect::DrainSamba, StatusEffect::AspirSamba, StatusEffect::HasteSamba }) &&
        ((tp >= 350 && tryAbility(bot, packets, ABILITY_HASTE_SAMBA, PChar, tick)) || (tp >= 250 && tryAbility(bot, packets, ABILITY_DRAIN_SAMBA_II, PChar, tick)) ||
         (tp >= 100 && tryAbility(bot, packets, ABILITY_DRAIN_SAMBA, PChar, tick))))
    {
        return true;
    }

    const auto* PMoves = PChar->StatusEffectContainer->GetStatusEffect(StatusEffect::FinishingMove1);
    if (PMoves == nullptr)
    {
        return tp >= 100 && tp < 1000 && (tryAbility(bot, packets, ABILITY_BOX_STEP, PTarget, tick) || tryAbility(bot, packets, ABILITY_QUICKSTEP, PTarget, tick));
    }
    return PMoves->GetPower() >= 3 && tryAbility(bot, packets, ABILITY_REVERSE_FLOURISH, PChar, tick);
}

// Waltzes for whoever needs them most: a Dancer heals the party, anyone else with a waltz only in an emergency.
auto waltz(Bot& bot, PacketSystem& packets, const std::vector<CBattleEntity*>& members, const timer::time_point tick) -> bool
{
    auto*       PChar     = bot.entity();
    auto*       PHealer   = partyHealer(PChar);
    const bool  main      = PHealer == nullptr || PHealer == PChar;
    const bool  cover     = !main && healerUnavailable(PHealer);
    const uint8 threshold = (!main && !cover) ? kDangerHPP : (PChar->GetMJob() == Job::DNC ? 55 : kEmergencyHPP);

    CBattleEntity* PHurt = nullptr;
    for (auto* PMember : members)
    {
        if (PMember->GetHPP() < threshold && distance(PChar->loc.p, PMember->loc.p) <= 18.0f && (PHurt == nullptr || PMember->GetHPP() < PHurt->GetHPP()))
        {
            PHurt = PMember;
        }
    }
    if (PHurt == nullptr || cureIncoming(PChar, PHurt, tick))
    {
        return false;
    }

    static constexpr std::array<std::pair<uint16, int16>, 5> waltzes = { { { ABILITY_CURING_WALTZ_V, 800 },
                                                                           { ABILITY_CURING_WALTZ_IV, 650 },
                                                                           { ABILITY_CURING_WALTZ_III, 500 },
                                                                           { ABILITY_CURING_WALTZ_II, 350 },
                                                                           { ABILITY_CURING_WALTZ, 200 } } };
    const auto used = std::ranges::find_if(waltzes, [&](const auto& w) { return PChar->health.tp >= w.second && tryAbility(bot, packets, w.first, PHurt, tick); });
    if (used == waltzes.end())
    {
        return false;
    }
    auto hold = kCureHold;
    if (auto* PAbility = ability::GetAbility(used->first))
    {
        hold = std::chrono::ceil<std::remove_cvref_t<decltype(hold)>>(PAbility->getCastTime() + PAbility->getAnimationTime() + kCureHold);
    }
    claimCast(PChar, PHurt->id, kCureClaim, hold, tick);
    return true;
}

// Rune Fencer: as many runes as it can hold, then Swordplay, Vallation, Valiance, Pflug, Battuta, Liement or One for All
// while it takes the hits. No weakness is stored on a monster here, so the eight runes rotate and are not all one element.
auto runes(Bot& bot, PacketSystem& packets, CBattleEntity* PTarget, const timer::time_point tick) -> bool
{
    auto* PChar = bot.entity();
    if (PChar->GetMJob() != Job::RUN || PTarget == nullptr)
    {
        return false;
    }

    // Each rune is its own effect, including two of one element. HasStatusEffect would count that as one.
    const auto held = PChar->StatusEffectContainer->GetStatusEffectCountInIDRange(StatusEffect::Ignis, StatusEffect::Tenebrae);
    const auto most = PChar->GetMLevel() >= 65 ? 3 : PChar->GetMLevel() >= 35 ? 2 : 1;
    const auto self = [&](const uint16 id) { return tryAbility(bot, packets, id, PChar, tick); };
    static constexpr std::array<uint16, 8> order = { ABILITY_IGNIS, ABILITY_GELUS, ABILITY_FLABRA, ABILITY_TELLUS,
                                                     ABILITY_SULPOR, ABILITY_UNDA, ABILITY_LUX, ABILITY_TENEBRAE };
    if (held < most)
    {
        const auto start = static_cast<std::size_t>(PTarget->id % order.size());
        if (self(order[(start + static_cast<std::size_t>(held)) % order.size()]))
        {
            return true;
        }
    }
    if (held == 0)
    {
        return false;
    }

    const bool hit      = PTarget->GetBattleTarget() == PChar;
    const bool holdHate = PChar->PParty == nullptr || mainTank(PChar) == PChar;
    return (PChar->PAI->IsEngaged() && !PChar->StatusEffectContainer->HasStatusEffect(StatusEffect::Swordplay) && self(ABILITY_SWORDPLAY)) ||
           (hit && !PChar->StatusEffectContainer->HasStatusEffect({ StatusEffect::Vallation, StatusEffect::Valiance }) &&
            (self(ABILITY_VALIANCE) || self(ABILITY_VALLATION) || self(ABILITY_LIEMENT))) ||
           (hit && PChar->GetHPP() < 70 && !PChar->StatusEffectContainer->HasStatusEffect(StatusEffect::Pflug) && self(ABILITY_PFLUG)) ||
           (hit && self(ABILITY_BATTUTA)) || (hit && PChar->GetHPP() < 40 && self(ABILITY_ONE_FOR_ALL)) ||
           (hit && holdHate && (tryCast(bot, packets, xi::Spell::Foil, PChar, std::chrono::seconds(10), tick) ||
                                tryCast(bot, packets, xi::Spell::Flash, PTarget, std::chrono::seconds(5), tick)));
}

// A monster mid-spell is bashed or stunned out of it, by whoever can.
auto interrupt(Bot& bot, PacketSystem& packets, CBattleEntity* PTarget, const timer::time_point tick) -> bool
{
    auto* PChar = bot.entity();
    if (!PTarget->PAI->IsCurrentState<CMagicState>())
    {
        return false;
    }

    const auto* PWeapon = dynamic_cast<CItemWeapon*>(PChar->m_Weapons[SLOT_MAIN]);
    const bool  melee   = PChar->PAI->IsEngaged() && distance(PChar->loc.p, PTarget->loc.p) <= 5.0f;
    if ((melee && (tryAbility(bot, packets, ABILITY_SHIELD_BASH, PTarget, tick) ||
                   (PWeapon != nullptr && PWeapon->isTwoHanded() && tryAbility(bot, packets, ABILITY_WEAPON_BASH, PTarget, tick)) ||
                   (PChar->StatusEffectContainer->HasStatusEffect(StatusEffect::FinishingMove1) && tryAbility(bot, packets, ABILITY_VIOLENT_FLOURISH, PTarget, tick)))) ||
        tryCast(bot, packets, xi::Spell::Stun, PTarget, std::chrono::seconds(3), tick) || tryCast(bot, packets, xi::Spell::HeadButt, PTarget, std::chrono::seconds(3), tick))
    {
        callout(bot, fmt::format("Interrupting {}!", pretty(PTarget->getName())), true);
        return true;
    }
    return false;
}

// Job abilities from the main job and the subjob alike. Damage buffs are for the damage dealers, and wait while hate is close.
auto jobAbilities(Bot& bot, PacketSystem& packets, CBattleEntity* PTarget, const timer::time_point tick) -> bool
{
    auto* PChar = bot.entity();

    if ((isTank(PChar->GetMJob()) || isTank(PChar->GetSJob())) && tank(bot, packets, PTarget, tick))
    {
        return true;
    }
    if (bot.directives.restraints & kNoAbilities)
    {
        return false;
    }

    auto*      PTank    = mainTank(PChar);
    const bool tanking  = PTank == PChar;
    const bool targeted = PTarget->GetBattleTarget() == PChar;
    const bool hold     = holdDamage(PChar, PTarget);
    const bool healer   = partyHas(PChar, Job::WHM) || partyHas(PChar, Job::RDM) || partyHas(PChar, Job::SCH);
    const auto self     = [&](const uint16 id) { return tryAbility(bot, packets, id, PChar, tick); };

    // Staying alive.
    if ((PChar->GetHPP() < 50 && (self(ABILITY_CHAKRA) || self(ABILITY_SENTINEL))) || (tanking && PChar->GetHPP() < 60 && self(ABILITY_DEFENDER)) ||
        (targeted && (self(ABILITY_THIRD_EYE) || self(ABILITY_DODGE))))
    {
        return true;
    }

    // Ninjas tank in Yonin and deal damage in Innin.
    if (PChar->GetMJob() == Job::NIN && !PChar->StatusEffectContainer->HasStatusEffect({ StatusEffect::Yonin, StatusEffect::Innin }) &&
        self(tanking ? ABILITY_YONIN : ABILITY_INNIN))
    {
        return true;
    }

    // Meditate before the first weapon skill is ready.
    if (PChar->health.tp < 1000 && PChar->PAI->IsEngaged() && self(ABILITY_MEDITATE))
    {
        return true;
    }

    // A circle against the kind of monster it wards.
    for (const auto& [ecosystem, ability, effect] : { std::tuple{ xi::Ecosystem::Undead, ABILITY_HOLY_CIRCLE, StatusEffect::HolyCircle },
                                                      std::tuple{ xi::Ecosystem::Arcana, ABILITY_ARCANE_CIRCLE, StatusEffect::ArcaneCircle },
                                                      std::tuple{ xi::Ecosystem::Demon, ABILITY_WARDING_CIRCLE, StatusEffect::WardingCircle },
                                                      std::tuple{ xi::Ecosystem::Dragon, ABILITY_ANCIENT_CIRCLE, StatusEffect::AncientCircle } })
    {
        if (PTarget->m_EcoSystem == ecosystem && !PChar->StatusEffectContainer->HasStatusEffect(effect) && self(ability))
        {
            return true;
        }
    }

    if (runes(bot, packets, PTarget, tick))
    {
        return true;
    }

    if (!tanking && !hold)
    {
        if (self(ABILITY_BERSERK) || self(ABILITY_AGGRESSOR) || self(ABILITY_WARCRY) || self(ABILITY_LAST_RESORT) ||
            (!PChar->StatusEffectContainer->HasStatusEffect(StatusEffect::Seigan) && self(ABILITY_HASSO)) || self(ABILITY_FOCUS) ||
            (PChar->GetHPP() > 75 && healer && self(ABILITY_SOULEATER)) || self(ABILITY_SHARPSHOT) || self(ABILITY_BARRAGE))
        {
            return true;
        }
        if ((PTank != nullptr && self(ABILITY_TRICK_ATTACK)) || self(ABILITY_SNEAK_ATTACK) || tryAbility(bot, packets, ABILITY_MUG, PTarget, tick) ||
            tryAbility(bot, packets, ABILITY_CHI_BLAST, PTarget, tick))
        {
            return true;
        }
        if (dance(bot, packets, PTarget, tick) || (PChar->health.tp >= 2000 && self(ABILITY_SEKKANOKI)) || (PChar->health.tp < 1000 && self(ABILITY_BOOST)))
        {
            return true;
        }
    }

    // High Jump sheds enmity, so it's the one to use when hate is close.
    return tryAbility(bot, packets, ABILITY_HIGH_JUMP, PTarget, tick) || (!hold && tryAbility(bot, packets, ABILITY_JUMP, PTarget, tick));
}

// Players and bots close by who aren't in this bot's party.
auto strangers(CCharEntity* PChar, const float range) -> std::vector<CCharEntity*>
{
    std::vector<CCharEntity*> found;
    if (PChar->loc.zone == nullptr)
    {
        return found;
    }

    PChar->loc.zone->ForEachChar(
        [&](CCharEntity* POther)
        {
            if (POther != PChar && (PChar->PParty == nullptr || POther->PParty != PChar->PParty) && POther->status != xi::Status::Disappear &&
                POther->m_moghouseID == 0 && distance(PChar->loc.p, POther->loc.p) <= range)
            {
                found.push_back(POther);
            }
        });
    return found;
}

auto canRaise(CBattleEntity* PCaster) -> bool
{
    if (raiseKnownFixOn())
    {
        return !PCaster->isDead() && raiseReach(PCaster) != raiseknown::Reach::No;
    }
    return !PCaster->isDead() && (spell::CanUseSpell(PCaster, xi::Spell::Raise) || spell::CanUseSpell(PCaster, xi::Spell::RaiseIi));
}

// Kindness to people passing by: raise the dead, cure the badly hurt, and now and then a Protect or Shell outside town.
auto helpStrangers(Bot& bot, PacketSystem& packets, const timer::time_point tick) -> bool
{
    auto*      PChar  = bot.entity();
    const auto nearby = strangers(PChar, kSpellRange);

    for (auto* POther : nearby)
    {
        // Someone who turned a raise down isn't offered another for a while.
        auto& again = bot.attempts[(static_cast<uint64>(POther->id) << 32) | kRaisedKey];
        if (POther->isDead() && !POther->m_hasRaise && tick >= again &&
            castBest(bot, packets, { xi::Spell::RaiseIi, xi::Spell::Raise }, POther, std::chrono::seconds(15), tick))
        {
            again = tick + std::chrono::minutes(2);
            static constexpr std::array<const char*, 4> lines = { "raise incoming", "hang on, raising you", "rr on the way", "got you, raise coming" };
            if (!isPoolChar(POther->id) && throttle(bot, kTellKey, POther->id, std::chrono::minutes(2), tick))
            {
                tell(bot, POther->getName(), lines[xirand::GetRandomNumber<std::size_t>(lines.size())]);
            }
            return true;
        }
    }

    std::vector<CBattleEntity*> living;
    for (auto* POther : nearby)
    {
        if (!POther->isDead())
        {
            living.push_back(POther);
        }
    }
    // The party's MP comes first: passers-by get what is spare.
    if (PChar->GetMPP() >= kStrangerCureMPP && heal(bot, packets, living, 50, tick, false))
    {
        return true;
    }

    const bool town = (static_cast<uint16>(PChar->loc.zone->GetTypeMask()) & static_cast<uint16>(xi::ZoneType::City)) != 0;
    if (town || PChar->GetMPP() < kStrangerBuffMPP)
    {
        return false;
    }
    for (auto* POther : living)
    {
        for (const auto& [effect, ladder] : { std::pair{ StatusEffect::Protect, std::array{ xi::Spell::ProtectIii, xi::Spell::ProtectIi, xi::Spell::Protect } },
                                              std::pair{ StatusEffect::Shell, std::array{ xi::Spell::ShellIii, xi::Spell::ShellIi, xi::Spell::Shell } } })
        {
            if (!POther->StatusEffectContainer->HasStatusEffect(effect) && throttle(bot, kKindKey | static_cast<uint32>(effect), POther->id, std::chrono::minutes(10), tick) &&
                std::ranges::any_of(ladder, [&](const xi::Spell id) { return tryCast(bot, packets, id, POther, std::chrono::seconds(30), tick); }))
            {
                return true;
            }
        }
    }
    return false;
}

} // namespace

// A dead real player shouted, yelled or said "raise" (usually with <pos>). One free bot in that zone that can
// cast and pay for Raise walks over; helpStrangers casts it once in range. Ten minutes, or until raised.
namespace
{
auto affordRaise(CBattleEntity* PCaster) -> bool;
} // namespace

struct RaiseCall
{
    uint32            deadId{};
    timer::time_point until{};
};
std::map<uint32, RaiseCall> gRaiseCalls; // bot charId -> the call it took

auto raiseShout(const std::string& lower) -> bool
{
    return saysPhrase(lower, { "raise", "rr", "need a raise", "raise me", "raise pls", "raise please", "res me" });
}

auto noteRaiseShout(std::vector<Bot>& online, CCharEntity* PDead) -> bool
{
    if (PDead == nullptr || isPoolChar(PDead->id) || PDead->loc.zone == nullptr || PDead->PAI == nullptr || !PDead->isDead() || PDead->m_hasRaise != 0)
    {
        return false;
    }
    const auto now = timer::now();
    std::erase_if(gRaiseCalls, [&](const auto& row) { return now >= row.second.until; });
    if (std::ranges::any_of(gRaiseCalls, [&](const auto& row) { return row.second.deadId == PDead->id; }))
    {
        return true; // someone already took it
    }
    Bot*  best = nullptr;
    float near = std::numeric_limits<float>::max();
    for (auto& bot : online)
    {
        auto* PChar = bot.entity();
        if (bot.leaving || bot.citizen || bot.withPlayer || PChar == nullptr || PChar->loc.zone == nullptr || PChar->getZone() != PDead->getZone() ||
            PChar->PParty != nullptr || huntHelpActive(bot.charId) || kazhamRideBusy(bot.charId) || gRaiseCalls.contains(bot.charId) || PChar->PAI == nullptr || PChar->PAI->IsEngaged() ||
            !affordRaise(PChar))
        {
            continue;
        }
        const float away = distance(PChar->loc.p, PDead->loc.p);
        if (away < near)
        {
            best = &bot;
            near = away;
        }
    }
    if (best == nullptr)
    {
        return false;
    }
    gRaiseCalls[best->charId] = RaiseCall{ PDead->id, now + std::chrono::minutes(10) };
    tell(*best, PDead->getName(), near <= kSpellRange ? "raise coming" : "on my way with a raise");
    ShowInfoFmt("bots: {} answers {}'s raise call ({:.0f} yalms)", best->name, PDead->getName(), near);
    return true;
}

namespace
{

// Bodies the party has been told about: once each, from one bot.
auto cantRaiseSaid() -> std::map<uint32, timer::time_point>&
{
    static std::map<uint32, timer::time_point> said;
    return said;
}

// RAISE_KNOWN_FIX: how a bot's raise of a body is going, by bot and body.
auto raiseAttempts() -> std::map<std::pair<uint32, uint32>, raiseknown::Attempt>&
{
    static std::map<std::pair<uint32, uint32>, raiseknown::Attempt> rows;
    return rows;
}

// Asked again. False: this bot has been brought back to this body often enough for now, and says so.
auto freshRaise(const Bot& bot, const CCharEntity* PDead, const timer::time_point tick) -> bool
{
    const auto row = raiseAttempts().find({ bot.charId, PDead->id });
    if (!raiseKnownFixOn() || row == raiseAttempts().end() || raiseknown::askAgain(row->second, partyLocalMs(tick)))
    {
        return true;
    }
    gRaiseCalls.erase(bot.charId);
    partySay(bot, raiseknown::enoughLine(PDead->getName()));
    return false;
}

void noteCantRaise(const uint32 deadId, const timer::time_point tick)
{
    cantRaiseSaid()[deadId] = tick;
}

// A living real player in this party, here, who can raise. Their name, or nothing.
auto playerWhoRaises(const CCharEntity* PNear) -> std::string
{
    if (PNear->PParty != nullptr)
    {
        for (auto* PMember : PNear->PParty->members)
        {
            if (PMember->objtype == TYPE_PC && !isPoolChar(PMember->id) && PMember->getZone() == PNear->getZone() && canRaise(PMember))
            {
                return PMember->getName();
            }
        }
    }
    return {};
}

} // namespace

// "{ Raise } { Can I have it? }" from a party member. The body is the speaker if they are down, else a dead
// party member. One bot who can pay for Raise takes the call. A living speaker and a party with no corpse
// is not a cast on whoever the model picked.
auto takePartyRaise(const std::vector<Bot*>& hearing, CCharEntity* PSpeaker) -> bool
{
    if (PSpeaker == nullptr || isPoolChar(PSpeaker->id) || hearing.empty() || hearing.front() == nullptr)
    {
        return false;
    }

    const auto down = [](CCharEntity* PWho) -> bool
    {
        return PWho != nullptr && !isPoolChar(PWho->id) && PWho->PAI != nullptr && PWho->health.hp <= 0 && PWho->status != xi::Status::Disappear &&
               PWho->m_hasRaise == 0 && PWho->loc.zone != nullptr;
    };

    CCharEntity* PDead = nullptr;
    if (down(PSpeaker))
    {
        PDead = PSpeaker;
    }
    else if (PSpeaker->PParty != nullptr)
    {
        for (auto* PMember : PSpeaker->PParty->members)
        {
            if (auto* POther = dynamic_cast<CCharEntity*>(PMember); down(POther))
            {
                PDead = POther;
                break;
            }
        }
    }

    auto* speaker = hearing.front();
    if (PDead == nullptr)
    {
        partySay(*speaker, "nobody to raise");
        return true;
    }

    const auto now = timer::now();
    std::erase_if(gRaiseCalls, [&](const auto& row) { return now >= row.second.until; });
    if (raiseKnownFixOn())
    {
        std::erase_if(gRaiseCalls, [&](const auto& row) { return !down(zoneutils::GetChar(row.second.deadId)); }); // raised or gone: its holder is free
        std::erase_if(gRaiseCalls, [&](const auto& row)
                      {
                          auto* PHolder = row.second.deadId == PDead->id ? zoneutils::GetChar(row.first) : nullptr;
                          return row.second.deadId == PDead->id && (PHolder == nullptr || PHolder->getZone() != PDead->getZone() || !canRaise(PHolder));
                      });
    }
    for (const auto& [id, call] : gRaiseCalls)
    {
        if (call.deadId != PDead->id)
        {
            continue;
        }
        if (auto* holder = raiseKnownFixOn() ? missionBot(id) : nullptr; holder != nullptr)
        {
            // Turned down, or given up, and asked for again: a fresh offer, or the honest line.
            if (freshRaise(*holder, PDead, now))
            {
                partySay(*holder, raiseknown::willRaise(raiseReach(holder->entity()), PDead->getName(), awakeOnParty(holder->entity()) > 0));
            }
            return true;
        }
        for (auto* bot : hearing)
        {
            if (bot != nullptr && bot->charId == id)
            {
                partySay(*bot, fmt::format("raising {}", PDead->getName()));
                return true;
            }
        }
        partySay(*speaker, fmt::format("raising {}", PDead->getName()));
        return true;
    }

    const auto rankOf = [](const Job job) -> int
    {
        switch (job)
        {
            case Job::WHM: return 0;
            case Job::RDM: return 1;
            case Job::SCH: return 2;
            case Job::PLD: return 3;
            default: return 4;
        }
    };

    // Everyone in the party, not only who heard it: a tell reaches one bot, and another may know the spell.
    std::vector<Bot*> asked = hearing;
    if (raiseKnownFixOn() && PSpeaker->PParty != nullptr)
    {
        asked.clear();
        for (auto* PMember : PSpeaker->PParty->members)
        {
            if (auto* bot = PMember != nullptr && isPoolChar(PMember->id) ? missionBot(PMember->id) : nullptr; bot != nullptr && !bot->leaving && !bot->citizen)
            {
                asked.push_back(bot);
            }
        }
    }

    std::vector<Bot*>               able;
    std::vector<raiseknown::Raiser> raisers;
    for (auto* bot : asked)
    {
        auto* PChar = bot != nullptr ? bot->entity() : nullptr;
        if (PChar == nullptr || PChar->loc.zone == nullptr || PChar->getZone() != PDead->getZone() || gRaiseCalls.contains(bot->charId))
        {
            continue;
        }
        const auto reach = !raiseKnownFixOn() ? (affordRaise(PChar) ? raiseknown::Reach::Now : raiseknown::Reach::No)
                           : PChar->isDead()  ? raiseknown::Reach::No
                                              : raiseReach(PChar);
        able.push_back(bot);
        raisers.push_back({ reach, rankOf(PChar->GetMJob()), distance(PChar->loc.p, PDead->loc.p) });
    }
    const auto at   = raiseknown::pick(raisers);
    Bot*       best = at >= 0 ? able[static_cast<std::size_t>(at)] : nullptr;
    const auto how  = at >= 0 ? raisers[static_cast<std::size_t>(at)].reach : raiseknown::Reach::No;
    if (best == nullptr && raiseKnownFixOn())
    {
        // The healer that could is on its way to somebody else: this one is next (raiseErrand takes the bodies in turn).
        for (auto* bot : asked)
        {
            const auto it     = gRaiseCalls.find(bot->charId);
            auto*      PChar  = bot->entity();
            auto*      PFirst = it != gRaiseCalls.end() ? zoneutils::GetChar(it->second.deadId) : nullptr;
            if (PFirst != nullptr && PChar != nullptr && PChar->loc.zone != nullptr && PChar->getZone() == PDead->getZone() && canRaise(PChar))
            {
                if (!freshRaise(*bot, PDead, now))
                {
                    return true;
                }
                partySay(*bot, raiseknown::nextInLine(PFirst->getName(), PDead->getName()));
                ShowInfoFmt("bots: {} raises {} after {}", bot->name, PDead->getName(), PFirst->getName());
                return true;
            }
        }
    }
    if (best == nullptr)
    {
        if (raiseKnownFixOn())
        {
            noteCantRaise(PDead->id, now); // this is that line
            partySay(*speaker, raiseknown::nobodyCan(playerWhoRaises(PSpeaker)));
        }
        else
        {
            partySay(*speaker, "can't raise");
        }
        ShowInfoFmt("bots: raise request from {} and nobody here can raise", PSpeaker->getName());
        return true;
    }
    if (!freshRaise(*best, PDead, now))
    {
        return true;
    }
    gRaiseCalls[best->charId] = RaiseCall{ PDead->id, now + std::chrono::minutes(10) };
    partySay(*best, raiseknown::willRaise(how, PDead->getName(), raiseKnownFixOn() && awakeOnParty(best->entity()) > 0));
    ShowInfoFmt("bots: {} takes {}'s raise request{}", best->name, PDead->getName(), how == raiseknown::Reach::Rest ? " after a rest" : "");
    return true;
}

// The body this bot agreed to raise: still dead, same zone, no raise menu up. Clears the call otherwise.
auto raiseCallFor(const Bot& bot) -> CCharEntity*
{
    const auto it = gRaiseCalls.find(bot.charId);
    if (it == gRaiseCalls.end())
    {
        return nullptr;
    }
    auto* PChar = bot.entity();
    auto* PDead = zoneutils::GetChar(it->second.deadId);
    if (PChar == nullptr || PDead == nullptr || timer::now() >= it->second.until || PDead->loc.zone == nullptr || PChar->loc.zone == nullptr ||
        PDead->getZone() != PChar->getZone() || PDead->PAI == nullptr || !PDead->isDead() || PDead->m_hasRaise != 0)
    {
        gRaiseCalls.erase(it);
        return nullptr;
    }
    return PDead;
}

auto raiseCallPending(const Bot& bot) -> bool
{
    const auto it = gRaiseCalls.find(bot.charId);
    if (it == gRaiseCalls.end())
    {
        return false;
    }
    // Same drop as raiseCallFor. A call think() never reaches (a home-city return, a cutscene)
    // must not keep this bot on the every-tick path after the body is gone or the ten minutes end.
    auto* PChar = bot.entity();
    auto* PDead = zoneutils::GetChar(it->second.deadId);
    if (PChar == nullptr || PDead == nullptr || timer::now() >= it->second.until || PDead->loc.zone == nullptr || PChar->loc.zone == nullptr ||
        PDead->getZone() != PChar->getZone() || PDead->PAI == nullptr || !PDead->isDead() || PDead->m_hasRaise != 0)
    {
        gRaiseCalls.erase(it);
        return false;
    }
    return true;
}

auto raiseReady(CBattleEntity* PCaster, const xi::Spell id) -> bool
{
    return raiseKnownFixOn() ? spellReady(PCaster, spell::GetSpell(id)) : spell::CanUseSpell(PCaster, id);
}

auto raiseReach(CBattleEntity* PCaster) -> raiseknown::Reach
{
    auto best = raiseknown::Reach::No;
    for (const auto id : { xi::Spell::RaiseIi, xi::Spell::Raise })
    {
        const auto* PSpell = spell::GetSpell(id);
        if (PCaster == nullptr || PSpell == nullptr || PCaster->PAI == nullptr || (PCaster->objtype == TYPE_TRUST && static_cast<CMobEntity*>(PCaster)->m_SpellListContainer == nullptr))
        {
            continue;
        }
        raiseknown::Facts f;
        f.learned  = raiseReady(PCaster, id);
        f.silenced = PCaster->StatusEffectContainer->HasStatusEffect(StatusEffect::Silence);
        f.mp       = PCaster->health.mp;
        f.maxMp    = PCaster->GetMaxMP();
        f.cost     = PSpell->getMPCost();
        best       = std::max(best, raiseknown::reach(f));
    }
    return best;
}

auto raiseCastable(CCharEntity* PChar, const xi::Spell id) -> bool
{
    if (!raiseKnownFixOn() || (id != xi::Spell::Raise && id != xi::Spell::RaiseIi))
    {
        return spell::CanUseSpell(PChar, id);
    }
    return raiseReady(PChar, id) && raiseReach(PChar) == raiseknown::Reach::Now;
}

auto raiseUnlearned(CCharEntity* PChar, const xi::Spell id) -> bool
{
    return raiseKnownFixOn() && (id == xi::Spell::Raise || id == xi::Spell::RaiseIi) && spell::CanUseSpell(PChar, id) && !raiseReady(PChar, id);
}

// Dead, here, with no raise or tractor menu up. A living player zoning out also reads as dead: its HP says otherwise.
auto raisable(const CCharEntity* PChar, CBattleEntity* PMember) -> bool
{
    const auto* PDown = dynamic_cast<const CCharEntity*>(PMember);
    return PDown != nullptr && PDown != PChar && PDown->PAI != nullptr && PDown->health.hp <= 0 && PDown->status != xi::Status::Disappear &&
           (PChar == nullptr || PDown->getZone() == PChar->getZone()) && PDown->m_hasRaise == 0 && PDown->m_hasTractor == 0;
}

auto restsToRaise(CCharEntity* PChar) -> bool
{
    return raiseKnownFixOn() && PChar != nullptr && PChar->PParty != nullptr &&
           std::ranges::any_of(PChar->PParty->members, [&](CBattleEntity* PMember) { return raisable(PChar, PMember); }) &&
           raiseReach(PChar) == raiseknown::Reach::Rest;
}

auto raiseAsked(const std::string& text, CCharEntity* PSpeaker) -> bool
{
    if (autoTranslateRaise(text))
    {
        return true;
    }
    // Typed words count while a real player is down: the asker, or somebody in the party.
    if (!raiseKnownFixOn() || PSpeaker == nullptr || PSpeaker->PParty == nullptr)
    {
        return false;
    }
    const bool down = std::ranges::any_of(PSpeaker->PParty->members,
                                          [&](CBattleEntity* PMember)
                                          { return PMember != nullptr && !isPoolChar(PMember->id) && PMember->loc.zone != nullptr && raisable(nullptr, PMember); });
    // "i can raise" from a healer on its feet is not a request.
    const bool offers = !PSpeaker->isDead() && canRaise(PSpeaker);
    return !offers && raiseknown::answers(!isPoolChar(PSpeaker->id), down, text);
}

// A dead player or bot a free healer should walk over to and raise.
auto deadToRaise(CCharEntity* PChar) -> CCharEntity*
{
    if (!canRaise(PChar) || (raiseKnownFixOn() && raiseReach(PChar) != raiseknown::Reach::Now))
    {
        return nullptr;
    }
    for (auto* POther : strangers(PChar, kNoticeRange))
    {
        if (POther->isDead() && !POther->m_hasRaise)
        {
            return POther;
        }
    }
    return nullptr;
}

namespace
{

constexpr float kRaiseClose = 17.0f; // still inside the 20-yalm cast; about 20 yalms away still walks
constexpr float kRaiseStop  = 15.0f; // where the walk stops, so the cast is not on the edge
constexpr float kCampEdge   = 8.0f;  // farther than this from the camp spot is outside camp
constexpr uint32 kGoRaiseKey = 0xA1000;
constexpr uint32 kRaiseTryKey = 0xA2000; // one Raise per corpse per 2 minutes: a declined raise is not re-cast every recast

auto knowsTractor(CBattleEntity* PCaster) -> bool
{
    return PCaster->PAI != nullptr && !PCaster->isDead() && spell::CanUseSpell(PCaster, xi::Spell::Tractor);
}

// MP for the spell, and not silenced. canRaise is only "this job can learn it".
auto affordSpell(CBattleEntity* PCaster, const xi::Spell id) -> bool
{
    const auto* PSpell = spell::GetSpell(id);
    return PSpell != nullptr && !PCaster->StatusEffectContainer->HasStatusEffect(StatusEffect::Silence) &&
           raiseReady(PCaster, id) && PCaster->health.mp >= PSpell->getMPCost();
}

auto affordRaise(CBattleEntity* PCaster) -> bool
{
    return PCaster->PAI != nullptr && !PCaster->isDead() && (affordSpell(PCaster, xi::Spell::Raise) || affordSpell(PCaster, xi::Spell::RaiseIi));
}

// A dead real player in this party, same zone, with no raise or tractor menu up.
auto partyCorpse(CCharEntity* PChar) -> CCharEntity*
{
    if (PChar->PParty == nullptr)
    {
        return nullptr;
    }
    for (auto* PMember : PChar->PParty->members)
    {
        if (PMember == PChar || PMember->objtype != TYPE_PC || PMember->PAI == nullptr)
        {
            continue;
        }
        auto* POther = static_cast<CCharEntity*>(PMember);
        if (isPoolChar(POther->id) || POther->getZone() != PChar->getZone() || POther->m_hasRaise != 0 || POther->m_hasTractor != 0)
        {
            continue;
        }
        // A body on the ground. isDead() is also true for status Disappear, which is a living player zoning out.
        if (POther->health.hp <= 0 && POther->status != xi::Status::Disappear)
        {
            return POther;
        }
    }
    return nullptr;
}

// Someone in this zone can Raise, or (outside camp) Tractor. A healer on another map does not count.
auto partyCanRecover(CCharEntity* PChar, const bool outside) -> bool
{
    if (PChar->PParty == nullptr)
    {
        return false;
    }
    return std::ranges::any_of(PChar->PParty->members, [&](CBattleEntity* PMember)
                               {
                                   if (PMember->loc.zone == nullptr || PMember->getZone() != PChar->getZone() || PMember->PAI == nullptr)
                                   {
                                       return false;
                                   }
                                   return canRaise(PMember) || (!raiseKnownFixOn() && outside && knowsTractor(PMember)); // Tractor is parked in raiseErrand
                               });
}

auto bodyOutsideCamp(CCharEntity* PChar, CCharEntity* PDead) -> bool
{
    const auto camp = campSpot(PChar);
    return camp.has_value() && distance(PDead->loc.p, *camp) > kCampEdge;
}

// Once per corpse, from one bot, when nobody here can raise or tractor.
void sayCantRaise(Bot& bot, const uint32 deadId, const timer::time_point tick)
{
    auto& said = cantRaiseSaid();
    std::erase_if(said, [&](const auto& entry) { return tick - entry.second > std::chrono::minutes(10); });
    if (said.contains(deadId))
    {
        return;
    }
    said.emplace(deadId, tick);
    callout(bot, raiseKnownFixOn() ? raiseknown::nobodyCan({}) : std::string("can't raise"), false);
}

} // namespace

namespace
{

// RAISE_KNOWN_FIX: short of the 150 MP. rest() kneels only at 30% MP or less, beside its leader or at camp, and the leader may be
// the one lying there, so a healer at half MP promised a raise and stood. Walk to the body and kneel. False: not this tick.
auto restBesideBody(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const CCharEntity* PDead, const timer::time_point tick) -> bool
{
    if (!raiseKnownFixOn() || raiseReach(PChar) != raiseknown::Reach::Rest || PChar->health.mp >= spell::GetSpell(xi::Spell::Raise)->getMPCost() ||
        !canAct(PChar) || PChar->PPet != nullptr || awakeOnParty(PChar) > 0 || PChar->PAI->IsEngaged() || cureOwed(PChar, kEmergencyHPP, tick))
    {
        return false;
    }
    const bool resting = PChar->StatusEffectContainer->HasStatusEffect(StatusEffect::Healing);
    if (resting)
    {
        return true;
    }
    if (distance(PChar->loc.p, PDead->loc.p) > kRaiseClose)
    {
        walkTo(PChar, PDead->loc.p, kRaiseStop, tick);
        return true;
    }
    if (PChar->PAI->PathFind != nullptr)
    {
        PChar->PAI->PathFind->Clear();
    }
    kneel(bot, packets, true);
    return true;
}

} // namespace

namespace
{

// The next body for this bot: the one it was asked for, then the others. One it has given up, or offered a moment ago, is passed
// over. nullptr: none left. gaveUp: a body it gives up on this tick.
auto nextBody(CCharEntity* PChar, const timer::time_point tick, raiseknown::Step& step, CCharEntity*& PGaveUp) -> CCharEntity*
{
    const auto              now  = partyLocalMs(tick);
    const auto              call = gRaiseCalls.find(PChar->id);
    std::vector<CCharEntity*> bodies;
    for (auto* PMember : PChar->PParty->members)
    {
        if (PMember != nullptr && !isPoolChar(PMember->id) && raisable(PChar, PMember))
        {
            bodies.push_back(static_cast<CCharEntity*>(PMember));
        }
    }
    std::ranges::stable_partition(bodies, [&](const CCharEntity* PBody) { return call != gRaiseCalls.end() && call->second.deadId == PBody->id; });
    auto& rows = raiseAttempts();
    if (rows.size() > 128)
    {
        std::erase_if(rows, [&](const auto& row) { return now - row.second.seen > raiseknown::kForgetMs; });
    }
    for (auto* PBody : bodies)
    {
        if (claimedBy(PChar, PBody->id, kRaiseClaim, tick))
        {
            continue; // another member's Raise is on its way
        }
        auto& row = rows[{ PChar->id, PBody->id }];
        if (row.casting && !PChar->PAI->IsCurrentState<CMagicState>())
        {
            const auto recast = [&](const xi::Spell id) { return PChar->PRecastContainer->HasRecast(xi::RecastType::Magic, static_cast<xi::Recast>(id), 0s); };
            raiseknown::castEnded(row, now, recast(xi::Spell::Raise) || recast(xi::Spell::RaiseIi));
        }
        step = raiseknown::step(row, now);
        if (step == raiseknown::Step::GiveUp)
        {
            PGaveUp = PBody;
        }
        if (step == raiseknown::Step::Go || step == raiseknown::Step::Stay)
        {
            return PBody;
        }
    }
    return nullptr;
}

} // namespace

// Walk to a dead real party member, then Raise. Tractor when the body is outside camp and this bot
// cannot raise (the two menus block each other, and a pending raise is the one the player needs).
// Strangers stay on deadToRaise. The party is not disbanded and the player is not homepointed.
auto raiseErrand(Bot& bot, PacketSystem& packets, const timer::time_point tick) -> bool
{
    auto* PChar = bot.entity();
    if (PChar == nullptr || PChar->PAI == nullptr || PChar->loc.zone == nullptr)
    {
        return false;
    }
    if (raiseKnownFixOn() && !raiseAttempts().empty() && PChar->PParty != nullptr)
    {
        for (const auto* PMember : PChar->PParty->members)
        {
            if (PMember != nullptr && PMember->health.hp > 0)
            {
                raiseAttempts().erase({ PChar->id, PMember->id }); // on their feet: the next death starts from nothing
            }
        }
    }
    auto* PDead = partyCorpse(PChar);
    if (PDead == nullptr)
    {
        return false;
    }

    const bool outside = bodyOutsideCamp(PChar, PDead);
    const bool raises  = canRaise(PChar);
    // Raise and Tractor each set a menu the other spell refuses. A pending raise is what the player needs,
    // so a Tractor bot waits when someone here can pay for Raise. A healer who only knows the spell, and
    // cannot cast it (no MP, silenced), does not count: Tractor may run, and this tick is left for rest.
    const bool raiserHere = PChar->PParty != nullptr && std::ranges::any_of(PChar->PParty->members, [&](CBattleEntity* PMember)
                                                                           {
                                                                               return PMember->loc.zone != nullptr && PMember->getZone() == PChar->getZone() &&
                                                                                      affordRaise(PMember);
                                                                           });
    // Tractor is parked: cast from beside the body it lands nowhere useful, and an accepted tractor
    // re-fired. Raise only for now.
    (void)raiserHere;
    const bool tractors    = false;
    const bool paysRaise   = raises && affordRaise(PChar);
    const bool paysTractor = tractors && affordSpell(PChar, xi::Spell::Tractor);
    if (!raises && !tractors)
    {
        if (!partyCanRecover(PChar, outside))
        {
            sayCantRaise(bot, PDead->id, tick);
        }
        return false;
    }

    // Cannot put the spell out. rest() and the echo drop in act() run this tick. Do not stand them up.
    if (!paysRaise && !paysTractor)
    {
        // Another bot that can pay now does it. A real player's healer may not, and this bot may have said it would.
        const bool botPays = std::ranges::any_of(PChar->PParty->members, [&](CBattleEntity* PMember)
                                                 { return PMember != PChar && isPoolChar(PMember->id) && PMember->getZone() == PChar->getZone() && affordRaise(PMember); });
        return !botPays && restBesideBody(bot, packets, PChar, PDead, tick);
    }

    // A cast already going out (the raise, or whatever was started): hold still, don't walk over it.
    if (!canAct(PChar))
    {
        if (PChar->PAI->PathFind != nullptr)
        {
            PChar->PAI->PathFind->Clear();
        }
        return true;
    }

    // The party is still fighting: heal and fight first, raise after. Walking off to a body mid-fight
    // left the tank uncured.
    if (PChar->PParty != nullptr && std::ranges::any_of(PChar->PParty->members, [&](CBattleEntity* PMember)
                                                         {
                                                             return PMember != nullptr && PMember != PDead && PMember->PAI != nullptr && !PMember->isDead() &&
                                                                    PMember->loc.zone != nullptr && PMember->getZone() == PChar->getZone() && PMember->PAI->IsEngaged();
                                                         }))
    {
        return false;
    }
    auto step = raiseknown::Step::Go;
    if (raiseKnownFixOn())
    {
        CCharEntity* PGaveUp = nullptr;
        PDead                = nextBody(PChar, tick, step, PGaveUp);
        if (PGaveUp != nullptr)
        {
            if (const auto call = gRaiseCalls.find(PChar->id); call != gRaiseCalls.end() && call->second.deadId == PGaveUp->id)
            {
                gRaiseCalls.erase(call);
            }
            partySay(bot, raiseknown::gaveUpLine(PGaveUp->getName()));
            ShowInfoFmt("bots: {} gives up raising {}", PChar->getName(), PGaveUp->getName());
        }
        if (PDead == nullptr)
        {
            return false;
        }
        if (PChar->StatusEffectContainer->HasStatusEffect(StatusEffect::Healing))
        {
            kneel(bot, packets, false); // rested enough: the server refuses a spell from the ground
            return true;
        }
    }
    else
    // A body this bot can't get to, or keeps failing to raise, is given up after 2 minutes; the
    // 'can't raise' line is the honest answer then.
    {
        static std::map<uint64, timer::time_point> started;
        const auto key = (static_cast<uint64>(PChar->id) << 32) | PDead->id;
        auto&      at  = started[key];
        if (at == timer::time_point{} || tick - at > std::chrono::minutes(10))
        {
            at = tick;
        }
        else if (tick - at > std::chrono::minutes(2))
        {
            return false;
        }
    }

    if (PChar->PAI->IsEngaged())
    {
        disengage(bot, packets);
    }
    if (bot.sitting)
    {
        setSitting(bot, packets, false);
    }

    if (distance(PChar->loc.p, PDead->loc.p) > kRaiseClose)
    {
        if (throttle(bot, kGoRaiseKey, PDead->id, std::chrono::minutes(5), tick))
        {
            ShowInfoFmt("bots: {} goes to raise {}", PChar->getName(), PDead->getName());
        }
        walkTo(PChar, PDead->loc.p, kRaiseStop, tick);
        return true;
    }

    if (PChar->PAI->PathFind != nullptr)
    {
        PChar->PAI->PathFind->Clear();
    }

    // One Raise per corpse per 2 minutes: a player who declines (to homepoint) is not asked again every recast.
    if (raiseKnownFixOn() && claimedBy(PChar, PDead->id, kRaiseClaim, tick))
    {
        return true; // another member's Raise is on its way
    }
    if (paysRaise && (raiseKnownFixOn() ? step == raiseknown::Step::Go : throttle(bot, kRaiseTryKey, PDead->id, std::chrono::minutes(2), tick)) &&
        castBest(bot, packets, { xi::Spell::RaiseIi, xi::Spell::Raise }, PDead, std::chrono::seconds(8), tick))
    {
        if (raiseKnownFixOn())
        {
            // Not casting after the packet: the server refused it. nextBody books that as an interrupted one.
            raiseknown::castStarted(raiseAttempts()[{ PChar->id, PDead->id }], partyLocalMs(tick));
            if (!PChar->PAI->IsCurrentState<CMagicState>())
            {
                return true;
            }
        }
        claimCast(PChar, PDead->id, kRaiseClaim, kRaiseHold, tick);
        ShowInfoFmt("bots: {} Raise >> {}", PChar->getName(), PDead->getName());
        callout(bot, fmt::format("Raise >> {}", PDead->getName()), false);
        return true;
    }

    // Outside camp, and Raise is not the spell this bot can land: pull the body to the caster.
    // The raise menu and the tractor menu block each other, so a bot who can raise does that.
    if (paysTractor && PDead->m_hasRaise == 0 && PDead->m_hasTractor == 0 &&
        tryCast(bot, packets, xi::Spell::Tractor, PDead, std::chrono::seconds(8), tick))
    {
        ShowInfoFmt("bots: {} tractors {}", PChar->getName(), PDead->getName());
        return true;
    }

    // In range and able to pay, but the spell is on recast or the 8s retry. Stay, so follow doesn't leave the body.
    return true;
}

// How far the puller can open from: a ranged attack or Dia from casting range, Provoke a little closer; 0 for melee only.
auto pullRange(CCharEntity* PChar) -> float
{
    if (canShoot(PChar) || spell::CanUseSpell(PChar, xi::Spell::Dia) || spell::CanUseSpell(PChar, xi::Spell::BattlefieldElegy) ||
        spell::CanUseSpell(PChar, xi::Spell::FoeRequiem))
    {
        return 18.0f;
    }
    return charutils::hasAbility(PChar, ABILITY_PROVOKE) ? 14.0f : 0.0f;
}

// Bards pull with Elegy: it lands from range and slows the monster on the way in; Requiem before it's learnt. Anyone
// carrying a bow, gun or thrown weapon shoots: a miss claims it too.
auto openPull(Bot& bot, PacketSystem& packets, CBattleEntity* PMob, const timer::time_point tick) -> bool
{
    const auto pullShot = [&]
    {
        auto* PChar = bot.entity();
        if (!canShoot(PChar) || (bot.directives.restraints & kNoRanged) || distance(PChar->loc.p, PMob->loc.p) > PChar->GetRangedAttackRange() ||
            !throttle(bot, kShootKey, PMob->id, std::chrono::seconds(1), tick))
        {
            return false;
        }
        rangedAttack(bot, packets, PMob);
        return true;
    };

    return castBest(bot, packets, { xi::Spell::CarnageElegy, xi::Spell::BattlefieldElegy, xi::Spell::FoeRequiemIii, xi::Spell::FoeRequiemIi, xi::Spell::FoeRequiem },
                    PMob, std::chrono::seconds(5), tick) ||
           pullShot() || tryAbility(bot, packets, ABILITY_PROVOKE, PMob, tick) ||
           tryCast(bot, packets, xi::Spell::Dia, PMob, std::chrono::seconds(5), tick) ||
           tryCast(bot, packets, xi::Spell::DiaIi, PMob, std::chrono::seconds(5), tick);
}

// A link on the way back goes to sleep and the puller keeps running; Foe Lullaby when it's next to the pulled one.
auto sleepLink(Bot& bot, PacketSystem& packets, CBattleEntity* PMob, const CBattleEntity* PBesides, const timer::time_point tick) -> bool
{
    return trySleep(bot, packets, PMob, PBesides != nullptr && distance(PMob->loc.p, PBesides->loc.p) < kHordeRadius ? SleepKind::Single : SleepKind::Area, tick);
}

// Chocobo Mazurka for the run out.
auto speedUp(Bot& bot, PacketSystem& packets, const timer::time_point tick) -> bool
{
    auto* PChar = bot.entity();
    return !PChar->StatusEffectContainer->HasStatusEffect(StatusEffect::Mazurka) &&
           tryCast(bot, packets, xi::Spell::ChocoboMazurka, PChar, std::chrono::seconds(30), tick);
}

// Worth standing up for: an add to sleep and the MP for the cheapest sleep this bot knows.
auto addNeedsSleep(CCharEntity* PChar, CBattleEntity* PTarget) -> bool
{
    if (findAdd(PChar, PTarget) == nullptr)
    {
        return false;
    }
    if (partySleepFixOn())
    {
        return true; // findAdd returned one this mage can sleep now
    }
    return std::ranges::any_of(std::array{ xi::Spell::FoeLullaby, xi::Spell::HordeLullaby, xi::Spell::Sleep, xi::Spell::SleepIi, xi::Spell::Sleepga },
                               [&](const xi::Spell id)
                               {
                                   const auto* PSpell = spell::GetSpell(id);
                                   return PSpell != nullptr && spell::CanUseSpell(PChar, id) && PChar->health.mp >= PSpell->getMPCost();
                               });
}

// Sneak and Invisible to match whoever the bot follows: the spell on itself if it knows it, else Silent Oil or Prism Powder.
auto conceal(Bot& bot, PacketSystem& packets, const CCharEntity* PGuide, const timer::time_point tick) -> bool
{
    auto* PChar = bot.entity();
    if (PGuide->getZone() != PChar->getZone() || PChar->PAI->IsEngaged())
    {
        return false;
    }

    for (const auto& [effect, spell, item] : { std::tuple{ StatusEffect::Sneak, xi::Spell::Sneak, kSilentOil }, std::tuple{ StatusEffect::Invisible, xi::Spell::Invisible, kPrismPowder } })
    {
        if (!PGuide->StatusEffectContainer->HasStatusEffect(effect) || PChar->StatusEffectContainer->HasStatusEffect(effect))
        {
            continue;
        }
        if (tryCast(bot, packets, spell, PChar, std::chrono::seconds(10), tick) || tryAbility(bot, packets, ABILITY_SPECTRAL_JIG, PChar, tick) ||
            (throttle(bot, kItemKey | item, PChar->id, std::chrono::seconds(10), tick) && useItem(bot, packets, item, PChar)))
        {
            return true;
        }
    }
    return false;
}

void forgetSleepTries(const uint32 mobId)
{
    if (!sleepTries.empty())
    {
        sleepTries.erase(mobId);
    }
}

auto knowsSleep(CCharEntity* PChar) -> bool
{
    return PChar != nullptr && std::ranges::any_of(kSleeps, [&](const xi::Spell id) { return spellReady(PChar, spell::GetSpell(id)); });
}

auto sleepsNow(CCharEntity* PChar) -> bool
{
    // A healer under its reserve keeps the MP for cures (sleepFor's test).
    if (PChar == nullptr || PChar->PAI == nullptr || PChar->isDead() || PChar->StatusEffectContainer->HasStatusEffect(StatusEffect::Silence) ||
        (keepsCureMp(PChar) && PChar->GetMPP() < healerMpReserve()))
    {
        return false;
    }
    return std::ranges::any_of(kSleeps, [&](const xi::Spell id)
                               {
                                   auto* PSpell = spell::GetSpell(id);
                                   return spellReady(PChar, PSpell) && PChar->health.mp >= PSpell->getMPCost();
                               });
}

auto asleep(const CBattleEntity* PEntity) -> bool
{
    return PEntity->StatusEffectContainer->HasStatusEffect({ StatusEffect::SleepI, StatusEffect::SleepIi, StatusEffect::Lullaby });
}

auto prettyName(const std::string& name) -> std::string
{
    return pretty(name);
}

auto raiserNearby(CCharEntity* PChar) -> bool
{
    return std::ranges::any_of(strangers(PChar, kNoticeRange), [](CCharEntity* POther)
                               { return canRaise(POther) && (!raiseKnownFixOn() || raiseReach(POther) == raiseknown::Reach::Now); }); // nobody rests for a stranger
}

auto throttle(Bot& bot, const uint32 key, const uint32 targetId, const timer::duration cooldown, const timer::time_point tick) -> bool
{
    auto& next = bot.attempts[(static_cast<uint64>(targetId) << 32) | key];
    if (tick < next)
    {
        return false;
    }

    next = tick + cooldown;
    return true;
}

namespace
{

// knowsNoSpells is asked several times a tick. The key is the job, the subjob, both levels, and the
// spell bits themselves, so a learn or a level-up misses and the GetSpell walk does not run again.
struct NoSpellMemo
{
    uint8                                             job{};
    uint8                                             sjob{};
    uint8                                             mlv{};
    uint8                                             slv{};
    std::array<uint8, xi::bitset<1024>::storage_size> spells{};
    bool                                              none{};
};

} // namespace

// A mage that knows no spells yet (NATURAL_MAGIC: spells come from scrolls) has nothing to cast, so it
// fights in melee like any other player until it learns one. Test server, Dec 2: all 124 pool BLMs sat at
// level 1, keeping caster range with auto-attack off and never landing a hit.
// A trust bit, or a spell this job cannot cast yet, is not a way to fight. Those used to fail the empty
// list check and leave a level-1 BLM at caster range.
auto knowsNoSpells(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr)
    {
        return false;
    }
    const auto job  = PChar->GetMJob();
    const auto sjob = PChar->GetSJob();
    const auto mlv  = PChar->GetMLevel();
    const auto slv  = PChar->GetSLevel();
    const auto jobU = static_cast<uint8>(job);
    const auto subU = static_cast<uint8>(sjob);

    static thread_local std::unordered_map<uint32, NoSpellMemo> memo;
    if (const auto it = memo.find(PChar->id); it != memo.end())
    {
        const auto& row = it->second;
        if (row.job == jobU && row.sjob == subU && row.mlv == mlv && row.slv == slv && row.spells == PChar->m_SpellList.data)
        {
            return row.none;
        }
    }

    bool none = true;
    if (!PChar->m_SpellList.none())
    {
        for (uint16 id = 1; id < MAX_SPELL_ID; ++id)
        {
            if (!PChar->m_SpellList.test(id))
            {
                continue;
            }
            auto* PSpell = spell::GetSpell(static_cast<xi::Spell>(id));
            if (PSpell == nullptr || PSpell->getSpellGroup() == xi::SpellGroup::Trust)
            {
                continue;
            }
            const auto need = PSpell->getJob(job);
            if (need > 0 && need <= mlv)
            {
                none = false;
                break;
            }
            if (slv > 0 && (PSpell->getRequirements() & xi::SpellRequirement::MainJobOnly) == xi::SpellRequirement::None) // S415 LSBUP: enum class
            {
                const auto sub = PSpell->getJob(sjob);
                if (sub > 0 && sub <= slv)
                {
                    none = false;
                    break;
                }
            }
        }
    }

    // A long-lived map of every character that ever asked. Past a few thousand, drop it and fill again.
    if (memo.size() >= 4096 && !memo.contains(PChar->id))
    {
        memo.clear();
    }
    memo.insert_or_assign(PChar->id, NoSpellMemo{ jobU, subU, mlv, slv, PChar->m_SpellList.data, none });
    return none;
}

// WHM, BLM, RDM, and the other casting jobs, with nothing they can cast. Prey and rest follow the
// melee lines, and the fight stays in melee. RDM is not isCaster, and still sits for MP until it has a spell.
auto spelllessMelee(const CCharEntity* PChar) -> bool
{
    if (!knowsNoSpells(PChar))
    {
        return false;
    }
    const auto job = PChar->GetMJob();
    return isCaster(job) || job == xi::Job::RDM;
}

namespace
{

// Damaging spells this job can cast right now. Stops at 3: the low-mage rule only cares about two or fewer.
// Level is part of the key, so a level-up does not reuse the old count.
auto offensiveSpellCount(const CCharEntity* PChar) -> int
{
    struct Row
    {
        uint8                                             job{};
        uint8                                             mlv{};
        std::array<uint8, xi::bitset<1024>::storage_size> spells{};
        int                                               count{};
    };
    static thread_local std::unordered_map<uint32, Row> memo;
    const auto                                          jobU = static_cast<uint8>(PChar->GetMJob());
    const auto                                          mlv  = PChar->GetMLevel();
    if (const auto it = memo.find(PChar->id); it != memo.end())
    {
        const auto& row = it->second;
        if (row.job == jobU && row.mlv == mlv && row.spells == PChar->m_SpellList.data)
        {
            return row.count;
        }
    }

    int count = 0;
    if (!PChar->m_SpellList.none())
    {
        const auto job = PChar->GetMJob();
        for (uint16 id = 1; id < MAX_SPELL_ID && count <= 2; ++id)
        {
            if (!PChar->m_SpellList.test(id))
            {
                continue;
            }
            auto* PSpell = spell::GetSpell(static_cast<xi::Spell>(id));
            if (PSpell == nullptr || !PSpell->dealsDamage() || PSpell->getSpellGroup() == xi::SpellGroup::Trust)
            {
                continue;
            }
            const auto need = PSpell->getJob(job);
            if (need > 0 && need <= mlv)
            {
                ++count;
            }
        }
    }
    if (memo.size() >= 4096 && !memo.contains(PChar->id))
    {
        memo.clear();
    }
    memo.insert_or_assign(PChar->id, Row{ jobU, mlv, PChar->m_SpellList.data, count });
    return count;
}

auto jobCanCast(const CCharEntity* PChar, CSpell* PSpell) -> bool
{
    if (PChar == nullptr || PSpell == nullptr || PSpell->getSpellGroup() == xi::SpellGroup::Trust)
    {
        return false;
    }
    // Job level is not enough. Water is also BLM 5, and a mage who only learned Stone must not open with it.
    const auto id = static_cast<uint16>(PSpell->getID());
    if (id == 0 || id >= MAX_SPELL_ID || !PChar->m_SpellList.test(id))
    {
        return false;
    }
    const auto need = PSpell->getJob(PChar->GetMJob());
    return need > 0 && need <= PChar->GetMLevel();
}

auto diaAlready(CBattleEntity* PTarget) -> bool
{
    return PTarget != nullptr && PTarget->StatusEffectContainer != nullptr && PTarget->StatusEffectContainer->HasStatusEffect(StatusEffect::Dia);
}

// WHM opens with Dia, then Banish once Dia is on the mob. BLM and RDM open with the strongest nuke
// they can pay for twice. A nuke they can pay for once is only the finisher, when the mob is at 30% or under.
auto openingSpell(const CCharEntity* PChar, CBattleEntity* PTarget) -> CSpell*
{
    if (PChar == nullptr)
    {
        return nullptr;
    }
    if (PChar->GetMJob() == xi::Job::WHM)
    {
        const bool skipDia = diaAlready(PTarget);
        for (const auto id : { xi::Spell::DiaIi, xi::Spell::Dia, xi::Spell::BanishIi, xi::Spell::Banish, xi::Spell::Banishga })
        {
            if (skipDia && (id == xi::Spell::Dia || id == xi::Spell::DiaIi))
            {
                continue;
            }
            auto* PSpell = spell::GetSpell(id);
            if (jobCanCast(PChar, PSpell))
            {
                return PSpell;
            }
        }
        return nullptr;
    }
    CSpell* once = nullptr;
    for (const auto id : kNukes)
    {
        auto* PSpell = spell::GetSpell(id);
        if (!jobCanCast(PChar, PSpell))
        {
            continue;
        }
        const auto cost = static_cast<int32>(PSpell->getMPCost());
        if (cost <= 0 || PChar->health.mp < cost)
        {
            continue;
        }
        if (PChar->health.mp >= cost * 2)
        {
            return PSpell;
        }
        if (once == nullptr)
        {
            once = PSpell;
        }
    }
    if (once != nullptr && PTarget != nullptr && PTarget->GetHPP() <= 30)
    {
        return once;
    }
    return nullptr;
}

auto openingReserve(const CCharEntity* PChar) -> int32
{
    if (PChar == nullptr)
    {
        return 0;
    }
    if (PChar->GetMJob() == xi::Job::WHM)
    {
        const auto* open = openingSpell(PChar, nullptr);
        return open != nullptr ? static_cast<int32>(open->getMPCost()) : 0;
    }
    int32 cheapest = 0;
    for (const auto id : kNukes)
    {
        auto* spell = spell::GetSpell(id);
        if (!jobCanCast(PChar, spell))
        {
            continue;
        }
        const auto cost = static_cast<int32>(spell->getMPCost());
        if (cost > 0 && (cheapest == 0 || cost < cheapest))
        {
            cheapest = cost;
        }
    }
    return cheapest;
}

} // namespace

// A mage who already has a spell, still learning the first few. The spell-less path is the other one.
auto lowLevelMage(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || knowsNoSpells(PChar))
    {
        return false;
    }
    const auto job = PChar->GetMJob();
    if (job != xi::Job::WHM && job != xi::Job::BLM && job != xi::Job::RDM)
    {
        return false;
    }
    if (PChar->GetMLevel() < 10)
    {
        return true;
    }
    return offensiveSpellCount(PChar) <= 2;
}

auto lowMageOpening(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->PParty != nullptr || !lowLevelMage(PChar))
    {
        return false;
    }
    const auto* PSpell = openingSpell(PChar);
    if (PSpell == nullptr)
    {
        return false;
    }
    const auto cost = static_cast<int32>(PSpell->getMPCost());
    return cost > 0 && PChar->health.mp >= cost * 2;
}

auto lowMageNeedsRest(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->PParty != nullptr || !lowLevelMage(PChar))
    {
        return false;
    }
    if (lowMageOpening(PChar))
    {
        return PChar->GetHPP() < kHuntHPP || (PChar->GetMaxMP() > 0 && PChar->GetMPP() < 50);
    }
    return PChar->GetHPP() < kRestHPP;
}

auto lowMageCast(Bot& bot, PacketSystem& packets, CBattleEntity* PTarget, const timer::time_point tick) -> bool
{
    auto* PChar = bot.entity();
    if (PChar == nullptr || PTarget == nullptr || PChar->PParty != nullptr || !lowLevelMage(PChar))
    {
        return false;
    }
    auto* PSpell = openingSpell(PChar, PTarget);
    if (PSpell == nullptr)
    {
        return false;
    }
    const auto cost = static_cast<int32>(PSpell->getMPCost());
    if (cost <= 0 || PChar->health.mp < cost)
    {
        return false;
    }
    // A second cast still in the pool, or the mob is low enough that this one finishes it.
    // Dia is not cast again once it is on the mob: openingSpell has already moved on to Banish.
    if (PChar->health.mp < cost * 2 && PTarget->GetHPP() > 30)
    {
        return false;
    }
    if ((PSpell->getID() == xi::Spell::Dia || PSpell->getID() == xi::Spell::DiaIi) && diaAlready(PTarget))
    {
        return false;
    }
    return tryCast(bot, packets, static_cast<xi::Spell>(PSpell->getID()), PTarget, std::chrono::seconds(6), tick);
}

void noteSoloCast(Bot& bot, CCharEntity* PChar, CSpell* PSpell, CBattleEntity* PTarget)
{
    if (!soloLogOn() || PChar == nullptr || PSpell == nullptr || PTarget == nullptr || PChar->PParty != nullptr || PChar->GetMLevel() >= 20)
    {
        return;
    }
    if (bot.soloMob != 0 && bot.soloCasts < 255)
    {
        ++bot.soloCasts;
    }
    const auto cost  = static_cast<int32>(PSpell->getMPCost());
    const auto after = std::max<int32>(0, PChar->health.mp - cost);
    const auto maxMp = PChar->GetMaxMP();
    const auto pct   = maxMp > 0 ? static_cast<int>(after * 100 / maxMp) : 0;
    ShowInfoFmt("bots: {} casts {} on {} mp after {}%", bot.name, PSpell->getName(), prettyName(PTarget->getName()), pct);
}

auto isCaster(const Job job) -> bool
{
    switch (job)
    {
        case Job::WHM:
        case Job::BLM:
        case Job::BRD:
        case Job::SMN:
        case Job::SCH:
        case Job::GEO:
            return true;
        default:
            return false;
    }
}

// Another living WHM, RDM, or SCH. rest() asks them for a cure instead of kneeling, and willRest uses the same test.
auto healerBeside(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return false;
    }
    return std::ranges::any_of(withTrusts(PChar),
                               [&](const CBattleEntity* PMember)
                               {
                                   const auto job = PMember->GetMJob();
                                   return PMember != PChar && !PMember->isDead() &&
                                          (job == xi::Job::WHM || job == xi::Job::RDM || job == xi::Job::SCH);
                               });
}

// True once a spell-less mage has been asking for 20s and the HP percent has not risen. The clock starts in askForCure.
auto cureUnanswered(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || !spelllessMelee(PChar))
    {
        return false;
    }
    const auto it = cureWaits.find(PChar->id);
    if (it == cureWaits.end() || it->second.since == timer::time_point{})
    {
        return false;
    }
    // Asks are renewed every tick while they are still waiting. A fight, zero TP, or a healer
    // who has been gone stops them. The old since would already be past 20s when the wait
    // resumes, and they would kneel on the first tick. A gap inside kAskLasts keeps the clock.
    // A short gap (act() busy, trailing the leader) keeps the clock. Only an ask that has really stopped
    // for 30 s ends it: kAskLasts alone reset the 20 s wait over and over, and the bot never knelt.
    if (const auto asked = cureAsks.find(PChar->id); asked == cureAsks.end() || timer::now() - asked->second > std::chrono::seconds(30))
    {
        cureWaits.erase(PChar->id);
        return false;
    }
    const auto hpp = PChar->GetHPP();
    if (hpp < it->second.floor)
    {
        it->second.floor = hpp;
    }
    else if (hpp >= static_cast<uint16>(it->second.floor) + kCureRise)
    {
        it->second.since = timer::now();
        it->second.floor = hpp;
        return false;
    }
    return timer::now() - it->second.since >= kCureWait;
}

// Out of a fight, rest() kneels on this. willRest is the same predicate, so a pull counts the sits rest() will actually take.
// Low HP when Signet or Sigil keeps the TP, or when nobody else can cure them. Low MP for a caster with no pet, or once TP is
// gone, or when nobody else can cure them. A spell-less mage next to a healer waits 20s for that cure, then kneels anyway.
// An order to rest is rest()'s own flag and is not part of this.
auto wantsRest(const CBattleEntity* PMember) -> bool
{
    const auto* PChar = dynamic_cast<const CCharEntity*>(PMember);
    if (PChar == nullptr)
    {
        return false;
    }
    // A solo low mage kneels under the bar its next fight uses, then rest() keeps it down until both are full.
    if (lowMageNeedsRest(PChar))
    {
        return true;
    }
    if (PChar->PParty == nullptr && lowLevelMage(PChar))
    {
        return false;
    }
    // A member lies here and this healer is short of the MP to raise it.
    if (restsToRaise(const_cast<CCharEntity*>(PChar)))
    {
        return true;
    }
    // A spell-less mage rests on HP, the same line a melee job uses. Sitting for MP with nothing to cast
    // is the "rests (mp 100%)" kneel on the sync41 log.
    const bool caster  = !spelllessMelee(PChar) && (isCaster(PChar->GetMJob()) || PChar->GetMJob() == xi::Job::RDM) && PChar->PPet == nullptr;
    const bool lowHP   = PChar->GetHPP() < kRestHPP;
    const bool lowMP   = PChar->GetMaxMP() > 0 && PChar->GetMPP() <= restMpPct();
    const bool keepsTP = signetWorks(PChar) || PChar->health.tp == 0;
    const bool healer  = healerBeside(PChar);
    const bool waiting = spelllessMelee(PChar) && lowHP && healer && !keepsTP;
    // Drop the clock once HP is back over the line. A healer that is missing for one tick must not
    // restart the 20s, or a busy cure would be waited out forever. An ask that has actually stopped
    // (a fight, no TP) is not that one tick: cureUnanswered drops it, and the next ask starts over.
    if (!spelllessMelee(PChar) || !lowHP)
    {
        cureWaits.erase(PChar->id);
    }
    const bool gaveUp = waiting && cureUnanswered(PChar);
    return (lowHP && (keepsTP || !healer || gaveUp)) || (lowMP && (caster || PChar->health.tp == 0 || !healer));
}

// A ranger with a bow or gun and something to fire from it.
auto isRanged(CCharEntity* PChar) -> bool
{
    if (PChar->GetMJob() != Job::RNG && PChar->GetMJob() != Job::COR)
    {
        return false;
    }

    const auto* PRanged = dynamic_cast<CItemWeapon*>(PChar->getEquip(SLOT_RANGED));
    return PRanged != nullptr && PChar->getEquip(SLOT_AMMO) != nullptr &&
           (PRanged->getSkillType() == xi::SkillType::Archery || PRanged->getSkillType() == xi::SkillType::Marksmanship);
}

// Something to fire, whatever the job: a bow or gun with ammunition, or a thrown weapon.
auto canShoot(CCharEntity* PChar) -> bool
{
    const auto* PRanged = dynamic_cast<CItemWeapon*>(PChar->getEquip(SLOT_RANGED));
    if (PRanged == nullptr)
    {
        return false;
    }
    const auto skill = PRanged->getSkillType();
    return skill == xi::SkillType::Throwing ||
           ((skill == xi::SkillType::Archery || skill == xi::SkillType::Marksmanship) && PChar->getEquip(SLOT_AMMO) != nullptr);
}

auto canAct(CCharEntity* PChar) -> bool
{
    auto* PController = static_cast<CPlayerController*>(PChar->PAI->GetController());
    return PChar->PAI->CanChangeState() && PController->canAct() && !PChar->StatusEffectContainer->HasPreventActionEffect();
}

// The line heal() will actually cast at. A backup only steps in at kDangerHPP while the main healer can still pay.
auto cureLine(CCharEntity* PChar, const uint8 threshold) -> uint8
{
    auto*      PHealer = partyHealer(PChar);
    const bool main    = PHealer == nullptr || PHealer == PChar;
    const bool cover   = PHealer != nullptr && PHealer != PChar && healerUnavailable(PHealer);
    return (!main && !cover) ? kDangerHPP : threshold;
}

// PARTY_SLEEP_FIX: a black mage casts nothing but nukes, so its Sleep has no skill behind it. Between nukes, with MP to spare,
// one cheap enfeeble on the monster the tank holds. The server gives skill only for one that lands.
auto trainEnfeebling(Bot& bot, PacketSystem& packets, CBattleEntity* PTarget, const timer::time_point tick) -> bool
{
    auto* PChar = bot.entity();
    if (!partySleepFixOn() || PTarget == nullptr)
    {
        return false;
    }
    sleepfix::TrainFacts f;
    f.blackMage = PChar->GetMJob() == Job::BLM;
    f.inParty   = PChar->PParty != nullptr;
    f.mpp       = PChar->GetMPP();
    f.mobHpp    = PTarget->GetHPP();
    f.skill     = PChar->GetSkill(xi::SkillType::EnfeeblingMagic);
    f.cap       = battleutils::GetMaxSkill(xi::SkillType::EnfeeblingMagic, PChar->GetMJob(), std::min(PChar->GetMLevel(), PTarget->GetMLevel()));
    f.tankHolds = true;
    if (!sleepfix::trains(f)) // the cheap half first
    {
        return false;
    }
    f.tankHolds = tankHoldsHate(PChar, PTarget);
    f.holdBack  = holdDamage(PChar, PTarget);
    f.cureOwed  = cureOwed(PChar, 60, tick);
    f.awake     = awakeOnParty(PChar);
    return sleepfix::trains(f) && (enfeeble(bot, packets, PTarget, StatusEffect::Poison, { xi::Spell::Poison }, tick) ||
                                   enfeeble(bot, packets, PTarget, StatusEffect::Blindness, { xi::Spell::Blind }, tick) ||
                                   enfeeble(bot, packets, PTarget, StatusEffect::Dia, { xi::Spell::Dia }, tick));
}

auto act(Bot& bot, PacketSystem& packets, CBattleEntity* PTarget, const bool travelling, const timer::time_point tick) -> bool
{
    auto* PChar = bot.entity();
    if (!canAct(PChar))
    {
        return false;
    }
    learnNuke(bot, PChar, tick);
    settleSleep(PChar, tick); // PARTY_SLEEP_FIX: no row without it
    directivesOf(bot);

    const auto members = partyMembers(PChar);
    const auto job     = PChar->GetMJob();

    // On the move out of a fight, a healer still cures at its own line. Other jobs only stop for an emergency.
    if (travelling && PTarget == nullptr)
    {
        switch (job)
        {
            case Job::WHM:
                return heal(bot, packets, members, kWhmCureHPP, tick);
            case Job::RDM:
            case Job::SCH:
                return heal(bot, packets, members, 60, tick);
            case Job::PLD:
                return heal(bot, packets, members, kEmergencyHPP, tick);
            case Job::GEO:
                return PChar->GetSJob() == Job::WHM && !partyHas(PChar, Job::WHM) && !partyHas(PChar, Job::RDM) && !partyHas(PChar, Job::SCH) &&
                       heal(bot, packets, members, 60, tick);
            default:
                if (PChar->GetSJob() == Job::WHM || PChar->GetSJob() == Job::RDM)
                {
                    return heal(bot, packets, members, kEmergencyHPP, tick);
                }
                return false;
        }
    }

    if (emergency(bot, packets, members, PTarget, tick))
    {
        return true;
    }

    if (PChar->GetMaxMP() > 0 && PChar->StatusEffectContainer->HasStatusEffect(StatusEffect::Silence) &&
        throttle(bot, kItemKey | kEchoDrops, PChar->id, std::chrono::seconds(5), tick) && useItem(bot, packets, kEchoDrops, PChar))
    {
        return true;
    }

    // Healing comes first for every job that can, in or out of a fight.
    switch (job)
    {
        case Job::WHM:
            if (heal(bot, packets, members, kWhmCureHPP, tick))
            {
                return true;
            }
            break;
        case Job::RDM:
        case Job::SCH:
            if (heal(bot, packets, members, 60, tick))
            {
                return true;
            }
            break;
        case Job::PLD:
            if (heal(bot, packets, members, 40, tick))
            {
                return true;
            }
            break;
        case Job::GEO:
            // /WHM is the backup healer when the party has no White Mage, Red Mage or Scholar, at the red mage's line.
            // Any other sub still only covers an emergency, the same as every other job.
            if (PChar->GetSJob() == Job::WHM && !partyHas(PChar, Job::WHM) && !partyHas(PChar, Job::RDM) && !partyHas(PChar, Job::SCH))
            {
                if (heal(bot, packets, members, 60, tick))
                {
                    return true;
                }
            }
            else if ((PChar->GetSJob() == Job::WHM || PChar->GetSJob() == Job::RDM) && heal(bot, packets, members, kEmergencyHPP, tick))
            {
                return true;
            }
            break;
        case Job::BLU:
            for (auto* PMember : members)
            {
                if (PMember == PChar ? PChar->GetHPP() < 50 : PMember->GetHPP() < kEmergencyHPP)
                {
                    const bool cured = PMember == PChar ? castBest(bot, packets, { xi::Spell::MagicFruit, xi::Spell::WildCarrot, xi::Spell::HealingBreeze, xi::Spell::Pollen }, PChar,
                                                                   std::chrono::seconds(4), tick)
                                                        : castBest(bot, packets, { xi::Spell::MagicFruit, xi::Spell::WildCarrot }, PMember, std::chrono::seconds(4), tick);
                    if (cured)
                    {
                        return true;
                    }
                }
            }
            break;
        default:
            if ((PChar->GetSJob() == Job::WHM || PChar->GetSJob() == Job::RDM) && heal(bot, packets, members, kEmergencyHPP, tick))
            {
                return true;
            }
            break;
    }

    if (waltz(bot, packets, members, tick))
    {
        return true;
    }

    if ((job == Job::WHM || job == Job::RDM || job == Job::SCH || job == Job::PLD) && cleanse(bot, packets, members, job == Job::WHM, tick))
    {
        return true;
    }

    // The dead first, in or out of a fight.
    if (PChar->PParty != nullptr)
    {
        for (auto* PMember : PChar->PParty->members)
        {
            if (PMember == PChar || PMember->PAI == nullptr || !PMember->isDead() || PMember->getZone() != PChar->getZone())
            {
                continue;
            }
            if (raiseKnownFixOn() && claimedBy(PChar, PMember->id, kRaiseClaim, tick))
            {
                continue;
            }
            // A real player's corpse is raiseErrand's walk. A menu already up is not cast on again.
            if (PMember->objtype == TYPE_PC)
            {
                const auto* PDown = static_cast<CCharEntity*>(PMember);
                if (!isPoolChar(PDown->id) || PDown->m_hasRaise != 0 || PDown->m_hasTractor != 0)
                {
                    continue;
                }
            }
            if (castBest(bot, packets, { xi::Spell::RaiseIi, xi::Spell::Raise }, PMember, std::chrono::seconds(15), tick))
            {
                claimCast(PChar, PMember->id, kRaiseClaim, kRaiseHold, tick);
                ShowInfoFmt("bots: {} Raise >> {}", PChar->getName(), PMember->getName());
                callout(bot, fmt::format("Raise >> {}", PMember->getName()), false);
                return true;
            }
        }
    }

    if (PTarget != nullptr && sleepAdds(bot, packets, PTarget, tick))
    {
        return true;
    }

    if (directed(bot, packets, members, PTarget, tick))
    {
        return true;
    }

    // Idle, and this caster is low on MP: sit. Buffs and enfeebles wait. A cure above already ran.
    // This used to return before directed(), so a keep-up the player had just asked for never cast.
    // An order still sitting on the bot is the same: followOrder did not finish it, and sitting must not swallow it.
    if (!bot.order && PTarget == nullptr && keepsCureMp(PChar) && wantsRest(PChar))
    {
        const bool fighting = (PChar->PAI != nullptr && (PChar->PAI->IsEngaged() || PChar->GetBattleTarget() != nullptr)) ||
                              (PChar->PParty != nullptr && std::ranges::any_of(withTrusts(PChar), [](const CBattleEntity* PMember)
                                                                              {
                                                                                  return PMember->PAI != nullptr && PMember->PAI->IsEngaged();
                                                                              }));
        if (!fighting)
        {
            return false;
        }
    }

    if (job == Job::BRD && sing(bot, packets, PTarget, tick))
    {
        return true;
    }

    if (upkeep(bot, packets, members, PTarget, tick))
    {
        return true;
    }

    if (pets(bot, packets, PTarget, tick))
    {
        return true;
    }

    if (PTarget == nullptr)
    {
        // Out of combat: keep the party protected.
        if ((job == Job::WHM || job == Job::RDM || job == Job::SCH) && support(bot, packets, members, nullptr, tick))
        {
            return true;
        }

        // Then anyone else around who could use a hand.
        return (job == Job::WHM || job == Job::RDM || job == Job::SCH || job == Job::PLD) && helpStrangers(bot, packets, tick);
    }

    if (shadows(bot, packets, tick) || interrupt(bot, packets, PTarget, tick))
    {
        return true;
    }

    if (!isCaster(job) && jobAbilities(bot, packets, PTarget, tick))
    {
        return true;
    }

    // A geomancer or a white mage with no party swings the club as well as casting. In a party each stays a caster.
    if ((!isCaster(job) || knowsNoSpells(PChar) || ((job == Job::GEO || job == Job::WHM) && PChar->PParty == nullptr)) && (PChar->PAI->IsEngaged() || isRanged(PChar)) &&
        tryWeaponSkill(bot, packets, PTarget, tick))
    {
        return true;
    }

    if (support(bot, packets, members, PTarget, tick))
    {
        return true;
    }

    switch (job)
    {
        case Job::RDM:
            // Dia and the rest of the enfeeble list wait while someone this bot would actually cure is still hurt.
            // A red mage behind a white mage only covers kDangerHPP, so a tank at 50% does not silence it.
            if (cureOwed(PChar, cureLine(PChar, 60), tick))
            {
                return false;
            }
            if (PChar->PParty == nullptr && lowLevelMage(PChar))
            {
                return lowMageCast(bot, packets, PTarget, tick);
            }
            // S415 R23 (PARTY_LOCAL_FIRST): a low-level red mage that is the party's healer keeps its MP for cures.
            if (!partyready::enfeebleOk(partyready::lowPace(partyLocalFirstOn(), partyHealer(PChar) == PChar, static_cast<int>(PChar->GetMLevel())),
                                        static_cast<int>(PChar->GetMPP())))
            {
                return false;
            }
            return debuff(bot, packets, PTarget, tick) || (PChar->GetMPP() > 50 && nuke(bot, packets, PTarget, std::chrono::seconds(15), tick));
        case Job::BRD:
            return elegy(bot, packets, PTarget, tick);
        case Job::WHM:
            // Dia, then Slow and Paralyze, only once HP is comfortable. A red mage owns Slow and Paralyze when one is here.
            if (cureOwed(PChar, cureLine(PChar, kWhmCureHPP), tick))
            {
                return false;
            }
            if (PChar->PParty == nullptr && lowLevelMage(PChar))
            {
                return lowMageCast(bot, packets, PTarget, tick);
            }
            {
                // S415 R23 (PARTY_LOCAL_FIRST): a low-level white mage that is the party's healer keeps its MP for
                // cures: Dia only at 70% MP or more, no Slow or Paralyze.
                const bool paced = partyready::lowPace(partyLocalFirstOn(), partyHealer(PChar) == PChar, static_cast<int>(PChar->GetMLevel()));
                if (!partyready::enfeebleOk(paced, static_cast<int>(PChar->GetMPP())))
                {
                    return false;
                }
                if (enfeeble(bot, packets, PTarget, StatusEffect::Dia, { xi::Spell::DiaIi, xi::Spell::Dia }, tick))
                {
                    return true;
                }
                if (paced)
                {
                    return false;
                }
            }
            if (partyHas(PChar, Job::RDM) || PChar->GetMPP() < 60)
            {
                return false;
            }
            return enfeeble(bot, packets, PTarget, StatusEffect::Slow, { xi::Spell::Slow }, tick) ||
                   enfeeble(bot, packets, PTarget, StatusEffect::Paralysis, { xi::Spell::Paralyze }, tick);
        case Job::SCH:
            // Nukes wait while someone this scholar would actually cure is still hurt.
            if (cureOwed(PChar, cureLine(PChar, 60), tick))
            {
                return false;
            }
            return nuke(bot, packets, PTarget, std::chrono::seconds(6), tick);
        case Job::GEO:
        {
            // Backup /WHM cures at the red mage line. Any other cure sub only covers an emergency.
            const bool backup = PChar->GetSJob() == Job::WHM && !partyHas(PChar, Job::WHM) && !partyHas(PChar, Job::RDM) && !partyHas(PChar, Job::SCH);
            const bool cureSub = PChar->GetSJob() == Job::WHM || PChar->GetSJob() == Job::RDM;
            if ((backup || cureSub) && cureOwed(PChar, cureLine(PChar, backup ? static_cast<uint8>(60) : kEmergencyHPP), tick))
            {
                return false;
            }
            return nuke(bot, packets, PTarget, std::chrono::seconds(6), tick);
        }
        case Job::BLM:
            if (PChar->PParty == nullptr && lowLevelMage(PChar))
            {
                return lowMageCast(bot, packets, PTarget, tick);
            }
            return nuke(bot, packets, PTarget, std::chrono::seconds(6), tick) || trainEnfeebling(bot, packets, PTarget, tick);
        case Job::BLU:
        {
            // Defence when it's being hit, then physical blue magic while hate allows and MP lasts.
            if (PTarget->GetBattleTarget() == PChar &&
                ((!PChar->StatusEffectContainer->HasStatusEffect(StatusEffect::DefenseBoost) && tryCast(bot, packets, xi::Spell::Cocoon, PChar, std::chrono::seconds(10), tick)) ||
                 (!PChar->StatusEffectContainer->HasStatusEffect(StatusEffect::Stoneskin) && tryCast(bot, packets, xi::Spell::MetallicBody, PChar, std::chrono::seconds(10), tick))))
            {
                return true;
            }
            if (holdDamage(PChar, PTarget) || !tankHoldsHate(PChar, PTarget) || PChar->GetMPP() < 25)
            {
                return false;
            }
            return castBest(bot, packets,
                            { xi::Spell::Disseverment, xi::Spell::HystericBarrage, xi::Spell::SickleSlash, xi::Spell::JetStream, xi::Spell::DeathRay, xi::Spell::Screwdriver,
                              xi::Spell::Bludgeon, xi::Spell::SoundBlast, xi::Spell::PowerAttack },
                            PTarget, std::chrono::seconds(8), tick);
        }
        case Job::DRK:
        {
            // Undead shrug off both.
            if (PTarget->m_EcoSystem == xi::Ecosystem::Undead)
            {
                return false;
            }
            const bool aspir = PChar->GetMPP() < 50 && PTarget->health.mp > 0;
            return (aspir && tryCast(bot, packets, xi::Spell::Aspir, PTarget, std::chrono::seconds(10), tick)) ||
                   (PChar->GetHPP() < 70 && !holdDamage(PChar, PTarget) && tankHoldsHate(PChar, PTarget) &&
                    tryCast(bot, packets, xi::Spell::Drain, PTarget, std::chrono::seconds(10), tick));
        }
        default:
            return shoot(bot, packets, PTarget, tick);
    }
}

// Whom to follow or assist, as kept on the bot: 0 stands for the party leader (and for itself).
auto partnerId(CCharEntity* PChar, const uint32 id) -> uint32
{
    if (PChar->PParty == nullptr || id == PChar->id || PChar->PParty->GetLeader() == nullptr || PChar->PParty->GetLeader()->id == id)
    {
        return 0;
    }
    return id;
}

// Carries out a request from chat. True while it holds the bot's attention, so nothing else casts over it.
auto followOrder(Bot& bot, PacketSystem& packets, const timer::time_point tick) -> bool
{
    if (!bot.order && !bot.queued.empty())
    {
        bot.order = bot.queued.front();
        bot.order->expires = tick + std::chrono::seconds(20);
        bot.queued.pop_front();
    }
    if (!bot.order)
    {
        return false;
    }

    auto& order = *bot.order;
    auto* PChar = bot.entity();
    if (tick > order.expires)
    {
        bot.order.reset();
        return false;
    }

    // "That monster" is whatever the person asking is fighting.
    CBattleEntity* PMonster = nullptr;
    if (auto* PSpeaker = zoneutils::GetChar(order.speakerId); PSpeaker != nullptr && PSpeaker->getZone() == PChar->getZone())
    {
        PMonster = PSpeaker->GetBattleTarget();
        if (PMonster != nullptr && (PMonster->objtype != TYPE_MOB || PMonster->isDead()))
        {
            PMonster = nullptr;
        }
    }

    switch (order.kind)
    {
        case OrderKind::Cast:
        {
            if (!canAct(PChar))
            {
                return true;
            }

            // A spoken cast is what the bot was told to do, so the buff owner and the MP reserve don't refuse it.
            const Directed directing(bot);
            const auto castAny = [&](CBattleEntity* PTarget)
            {
                return std::ranges::any_of(order.spells,
                                           [&](const xi::Spell id)
                                           {
                                               return tryCast(bot, packets, id, PTarget, 0s, tick);
                                           });
            };

            if (order.targets.empty())
            {
                if (PMonster != nullptr && castAny(PMonster))
                {
                    bot.order.reset();
                    return true;
                }
                return false;
            }

            for (auto it = order.targets.begin(); it != order.targets.end();)
            {
                auto* PTarget = zoneutils::GetChar(*it);
                if (PTarget == nullptr || PTarget->getZone() != PChar->getZone())
                {
                    it = order.targets.erase(it);
                    continue;
                }

                if (castAny(PTarget))
                {
                    order.targets.erase(it);
                    if (order.targets.empty())
                    {
                        bot.order.reset();
                    }
                    return true;
                }
                ++it;
            }

            if (order.targets.empty())
            {
                bot.order.reset();
            }
            return false;
        }
        case OrderKind::Provoke:
        {
            if (PMonster == nullptr)
            {
                return false;
            }
            if (!canAct(PChar))
            {
                return true;
            }
            if (tryAbility(bot, packets, ABILITY_PROVOKE, PMonster, tick) || tryCast(bot, packets, xi::Spell::Flash, PMonster, 0s, tick))
            {
                bot.order.reset();
                return true;
            }
            return false;
        }
        case OrderKind::Ability:
        {
            // On the monster if it's that kind of ability, else on itself; a recast still running waits until the order expires.
            auto*          PAbility = ability::GetAbility(order.ability);
            CBattleEntity* PTo      = PAbility != nullptr && (PAbility->getValidTarget() & xi::TargetType::Enemy) != xi::TargetType::None ? PMonster : PChar;
            if (PTo == nullptr)
            {
                return false;
            }
            if (!canAct(PChar))
            {
                return true;
            }
            const Directed directing(bot);
            if (tryAbility(bot, packets, order.ability, PTo, tick))
            {
                bot.order.reset();
                return true;
            }
            return false;
        }
        case OrderKind::Attack:
            if (PMonster != nullptr)
            {
                bot.focusTarget  = PMonster->id;
                bot.orderedFocus = PMonster->id;
                bot.holdTarget   = 0;
            }
            break;
        case OrderKind::Stop:
            bot.holdTarget  = PMonster ? PMonster->id : (PChar->GetBattleTarget() ? PChar->GetBattleTarget()->id : 0);
            bot.focusTarget = 0;
            break;
        case OrderKind::Rest:
            bot.restNow = true;
            break;
        case OrderKind::Stay:
            bot.stay     = true;
            bot.followId = 0;
            break;
        case OrderKind::Follow:
            bot.stay       = false;
            bot.holdTarget = 0;
            bot.followId   = partnerId(PChar, order.subject != 0 ? order.subject : order.speakerId);
            if (PChar->PParty != nullptr)
            {
                breakCamp(PChar->PParty->GetLeader());
            }
            break;
        case OrderKind::Assist:
            bot.holdTarget = 0;
            bot.assistId   = partnerId(PChar, order.subject != 0 ? order.subject : order.speakerId);
            break;
        case OrderKind::Pull:
            if (PChar->PParty != nullptr)
            {
                setPuller(PChar->PParty->GetLeader(), PChar->id);
            }
            break;
        case OrderKind::StopPull:
            if (PChar->PParty != nullptr)
            {
                stopPulling(PChar->PParty->GetLeader());
            }
            break;
        case OrderKind::Camp:
            if (PChar->PParty != nullptr)
            {
                setCamp(PChar->PParty->GetLeader());
            }
            break;
        case OrderKind::Charm:
            bot.bstAskedUntil = tick + std::chrono::minutes(3);
            if (PMonster != nullptr)
            {
                bot.focusTarget = PMonster->id;
                bot.holdTarget  = 0;
            }
            break;
        case OrderKind::HeadOut:
            askHeadOut(PChar);
            break;
    }

    bot.order.reset();
    return false;
}

auto familyName(const std::string& name) -> std::string
{
    std::string key;
    for (const char c : name)
    {
        if (c == ' ' || c == '-')
        {
            key += '_';
        }
        else if (c != '\'' && c != ':')
        {
            key += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
    }
    for (const std::string_view tier : { "_v", "_iv", "_iii", "_ii" })
    {
        if (key.ends_with(tier))
        {
            key.resize(key.size() - tier.size());
            break;
        }
    }
    return key;
}

auto canKeepUp(const xi::Spell id) -> bool
{
    const auto* PSpell = spell::GetSpell(id);
    return songOf(id) != nullptr || keptEffect(id).has_value() || (PSpell != nullptr && PSpell->getSpellGroup() == xi::SpellGroup::Summoning);
}

auto songDoes(const xi::Spell id) -> const char*
{
    const auto* song = songOf(id);
    const auto  it   = song != nullptr ? std::ranges::find(kSongDoes, song->effect, &std::pair<StatusEffect, const char*>::first) : kSongDoes.end();
    return it != kSongDoes.end() ? it->second : nullptr;
}

auto rollDoes(const uint16 abilityId) -> const char*
{
    // Fighter's Roll through Tactician's Roll, in ability order.
    static constexpr std::array<const char*, 25> does = {
        "double attack",    "subtle blow", "cure potency received", "magic attack", "magic accuracy", "critical hit rate", "defense",
        "attack",           "pet attack",  "less spell interruption", "accuracy",   "Store TP",       "evasion",           "pet accuracy",
        "refresh",          "magic defense", "experience points",    "pet magic attack", "regen",      "conserve MP",       "movement speed",
        "fast cast",        "snapshot",    "attack speed",          "regain",
    };
    return rollStatus(abilityId) ? does[abilityId - ABILITY_FIGHTERS_ROLL] : nullptr;
}

auto songsHeldBy(CCharEntity* PChar) -> int
{
    return songsHeld(PChar);
}

auto directivesOf(Bot& bot) -> Directives&
{
    const auto*  PChar   = bot.entity();
    const uint32 partyId = PChar != nullptr && PChar->PParty != nullptr ? PChar->PParty->GetPartyID() : 0;
    if (bot.directives.partyId != partyId)
    {
        bot.directives = Directives{ .partyId = partyId };
    }
    return bot.directives;
}

constexpr std::array<std::pair<uint16, const char*>, 11> kRestraintNames = { {
    { kNoNukes, "nukes" },        { kNoWeaponSkills, "weapon skills" }, { kNoEnfeebles, "enfeebles" }, { kNoSleeps, "sleep" },
    { kNoSongs, "songs" },        { kNoPets, "pets" },                  { kNoProvoke, "provoke" },     { kNoRanged, "ranged attacks" },
    { kNoAbilities, "job abilities" }, { kNoTwoHours, "two-hours" },    { kNoBuffs, "buffs" },
} };

auto restraintFor(const std::string& word) -> uint16
{
    static const std::map<std::string, uint16> words = [] {
        std::map<std::string, uint16> out;
        const auto add = [&](const uint16 flag, const std::initializer_list<const char*> names)
        {
            for (const auto* name : names)
            {
                out.emplace(familyName(name), flag);
            }
        };
        add(kNoNukes, { "nukes", "nuke", "nuking", "magic damage" });
        add(kNoWeaponSkills, { "weapon skills", "weapon skill", "weaponskills", "ws" });
        add(kNoEnfeebles, { "enfeebles", "enfeeble", "enfeebling", "debuffs", "debuff" });
        add(kNoSleeps, { "sleep", "sleeps", "sleeping", "sleeping adds" });
        add(kNoSongs, { "songs", "song", "singing" });
        add(kNoPets, { "pets", "pet", "avatar", "avatars", "wyvern" });
        add(kNoProvoke, { "provoke", "voke", "provoking" });
        add(kNoRanged, { "ranged attacks", "ranged attack", "ranged", "shooting", "shots" });
        add(kNoAbilities, { "job abilities", "job ability", "abilities", "ja" });
        add(kNoTwoHours, { "two-hours", "two hours", "two-hour", "2hr", "2hrs", "2 hour" });
        add(kNoBuffs, { "buffs", "buff", "buffing", "rolls" });
        return out;
    }();
    const auto it = words.find(familyName(word));
    return it != words.end() ? it->second : 0;
}

auto songLadder(const std::string& words) -> std::vector<xi::Spell>
{
    // The longest phrase found wins, so "attack speed" is a March and "ranged accuracy" a Prelude.
    static constexpr std::array<std::pair<const char*, StatusEffect>, 20> phrases = { {
        { "minuet", StatusEffect::Minuet },    { "attack", StatusEffect::Minuet },       { "march", StatusEffect::March },
        { "haste", StatusEffect::March },      { "attack speed", StatusEffect::March },  { "madrigal", StatusEffect::Madrigal },
        { "accuracy", StatusEffect::Madrigal }, { "acc", StatusEffect::Madrigal },      { "ballad", StatusEffect::Ballad },
        { "mp", StatusEffect::Ballad },        { "refresh", StatusEffect::Ballad },      { "paeon", StatusEffect::Paeon },
        { "regen", StatusEffect::Paeon },      { "minne", StatusEffect::Minne },         { "defense", StatusEffect::Minne },
        { "mambo", StatusEffect::Mambo },      { "evasion", StatusEffect::Mambo },       { "prelude", StatusEffect::Prelude },
        { "ranged accuracy", StatusEffect::Prelude }, { "racc", StatusEffect::Prelude },
    } };

    std::string text;
    for (const char c : words)
    {
        text += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    const auto said = [&](const std::string_view phrase)
    {
        for (auto at = text.find(phrase); at != std::string::npos; at = text.find(phrase, at + 1))
        {
            const bool startOk = at == 0 || !std::isalpha(static_cast<unsigned char>(text[at - 1]));
            const bool endOk   = at + phrase.size() >= text.size() || !std::isalpha(static_cast<unsigned char>(text[at + phrase.size()]));
            if (startOk && endOk)
            {
                return true;
            }
        }
        return false;
    };

    std::optional<StatusEffect> effect;
    std::size_t                 longest = 0;
    for (const auto& [phrase, kind] : phrases)
    {
        if (std::strlen(phrase) > longest && said(phrase))
        {
            longest = std::strlen(phrase);
            effect  = kind;
        }
    }

    std::vector<xi::Spell> ladder;
    for (const auto& song : kAllSongs)
    {
        if (effect && song.effect == *effect)
        {
            ladder.push_back(song.id);
        }
    }
    return ladder;
}

auto describeDirectives(const Bot& bot) -> std::string
{
    auto*       PChar = bot.entity();
    const auto& told  = bot.directives;

    const auto whom = [&](const KeepUp& keep) -> std::string
    {
        switch (keep.who)
        {
            case KeepFor::Self: return "itself";
            case KeepFor::Member:
            {
                const auto* PMember = zoneutils::GetChar(keep.memberId);
                return PMember != nullptr ? PMember->getName() : std::string("a party member");
            }
            case KeepFor::Melee: return "the melee";
            case KeepFor::Mages: return "the mages";
            case KeepFor::Everyone: return "everyone";
            case KeepFor::Monster: return "the monster";
        }
        return {};
    };

    std::vector<std::string> keeping;
    for (const auto& keep : told.keep)
    {
        if (keep.ability != 0)
        {
            keeping.push_back(keep.name);
        }
        else if (isAvatar(keep))
        {
            keeping.push_back(fmt::format("{} out", keep.name));
        }
        else
        {
            keeping.push_back(fmt::format("{} {} {}", keep.name, songOf(keep.ladder.front()) != nullptr ? "for" : "on", whom(keep)));
        }
    }
    std::vector<std::string> stopped;
    for (const auto& [flag, name] : kRestraintNames)
    {
        if (told.restraints & flag)
        {
            stopped.emplace_back(name);
        }
    }
    for (const auto& name : told.avoid)
    {
        stopped.push_back(pretty(name));
    }

    std::string out;
    if (!keeping.empty())
    {
        out += fmt::format(" Keeping up as asked: {}.", fmt::join(keeping, "; "));
    }
    if (!stopped.empty())
    {
        out += fmt::format(" Told not to use: {}.", fmt::join(stopped, ", "));
    }

    // A bard's songs as they stand: one set for everyone without Pianissimo, else the melee's and the mages'.
    if (PChar->GetMJob() == Job::BRD)
    {
        const int                held  = songsHeld(PChar);
        const bool               piano = charutils::hasAbility(PChar, ABILITY_PIANISSIMO);
        std::vector<const Song*> asked;
        const auto named = [](const std::vector<const Song*>& songs)
        {
            std::vector<std::string> names;
            for (const auto* song : songs)
            {
                names.push_back(fmt::format("{} ({})", pretty(spell::GetSpell(song->id)->getName()), songDoes(song->id)));
            }
            return fmt::format("{}", fmt::join(names, " and "));
        };

        std::vector<std::string> sets;
        const auto others = partyMembersAll(PChar);
        for (const bool mage : { false, true })
        {
            const auto it = std::ranges::find_if(others, [&](const CBattleEntity* PMember) { return PMember != PChar && isSquishy(PMember->GetMJob()) == mage; });
            if (it == others.end())
            {
                continue;
            }
            const auto songs = songsFor(bot, *it, mage, !piano, held, asked);
            if (!songs.empty())
            {
                sets.push_back(piano ? fmt::format("{} for the {}", named(songs), mage ? "mages" : "melee") : named(songs));
            }
            if (!piano)
            {
                break;
            }
        }
        if (!sets.empty())
        {
            out += fmt::format(" Songs kept up: {} ({} on each person at a time).", fmt::join(sets, "; "), held);
        }
    }
    return out;
}

} // namespace bots
