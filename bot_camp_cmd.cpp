//
// !botcamp. GM marks sit on top of the built camp spots.
//
// A mark joins every kCamps row in its zone whose level band overlaps the mark's band,
// and pickers take a free mark before a built spot of that row. CAMP_SPOTS false
// leaves the built list alone. The rows stay in bot_camp_spots either way.
//
// list and near count the crowd through campSpotCrowd: each solo, and one per camp key.
// A party claim counts while it is still pending on the walk and after arrival confirms it.
// remove and off drop the claim. The spot stops resolving, and the dry clock moves whoever
// still names it. on does not. Other map processes see the row through bot_camp_rev.
//
// Band when the GM does not pass one: the mobs whose spawn lies inside the radius.
// lo = weakest min level - 5, so a bot at lo still meets that mob at the top of the
// party window (L+1..L+5). hi = strongest max level - 1, so a bot at hi still has
// that mob at +1, which is the same window's XP floor. Both stay inside 1..99.
//

#include "bots.h"
#include "bot_band_camps.h"

#include "common/database.h"
#include "common/enum_traits.h"
#include "common/logging.h"
#include "common/utils.h"

#include "map/data/datasets/zones/mobs/dataset.h"
#include "map/data/datasets/zones/regions/dataset.h"
#include "map/data/loader.h"
#include "map/utils/zoneutils.h"
#include "map/zone.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <ctime>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace bots
{

namespace
{

constexpr float kMarkRadius = 40.0f;
constexpr float kRadiusMin  = 15.0f;
constexpr float kRadiusMax  = 120.0f;

struct Mark
{
    uint32      id{};
    uint16      zone{};
    float       x{};
    float       y{};
    float       z{};
    float       radius{ kMarkRadius };
    uint8       lo{};
    uint8       hi{};
    std::string name;
    bool        enabled{ true };
};

auto markList() -> std::vector<Mark>&
{
    static std::vector<Mark> marks;
    return marks;
}

auto offList() -> std::unordered_set<uint32>&
{
    static std::unordered_set<uint32> ids;
    return ids;
}

auto clampRadius(const float radius) -> float
{
    return std::clamp(radius, kRadiusMin, kRadiusMax);
}

auto toSpot(const Mark& mark, const uint16 row) -> camps::Spot
{
    camps::Spot spot;
    spot.id       = campGmRuntimeId(mark.id);
    spot.zone     = mark.zone;
    spot.row      = row;
    spot.index    = 0;
    spot.center.x = mark.x;
    spot.center.y = mark.y;
    spot.center.z = mark.z;
    spot.radius   = clampRadius(mark.radius);
    spot.targets  = 0;
    return spot;
}

auto zoneName(const uint16 zoneId) -> std::string
{
    const auto zone = static_cast<xi::ZoneId>(zoneId);
    if (auto* PZone = zoneutils::GetZone(zone))
    {
        const auto pretty = prettyName(PZone->getName());
        if (!pretty.empty())
        {
            return pretty;
        }
    }
    auto name = std::string(xi::data::EnumTraits<xi::ZoneId>::toName(zone));
    if (name.empty() || name == "<unknown>")
    {
        return fmt::format("zone {}", zoneId);
    }
    for (char& c : name)
    {
        if (c == '_')
        {
            c = ' ';
        }
    }
    return name;
}

auto normZone(std::string_view text) -> std::string
{
    std::string out;
    out.reserve(text.size());
    for (unsigned char c : text)
    {
        if (c == ' ' || c == '-')
        {
            c = '_';
        }
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

auto parseU32(const std::string_view token) -> std::optional<uint32>
{
    if (token.empty())
    {
        return std::nullopt;
    }
    uint32           value = 0;
    const auto* const end  = token.data() + token.size();
    const auto        got  = std::from_chars(token.data(), end, value);
    if (got.ec != std::errc{} || got.ptr != end)
    {
        return std::nullopt;
    }
    return value;
}

auto lowerToken(std::string_view token) -> std::string
{
    std::string out;
    out.reserve(token.size());
    for (unsigned char c : token)
    {
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

struct SpotRef
{
    bool   gm{};
    uint32 id{}; // db id for a mark, built spot id otherwise
};

auto parseSpotRef(const std::string_view token) -> std::optional<SpotRef>
{
    const auto lower = lowerToken(token);
    if (lower.starts_with("gm-"))
    {
        const auto id = parseU32(std::string_view(lower).substr(3));
        // Bit 31 is the runtime flag. A gm- id with it set is not a row id, and stripping it
        // would make gm-2147483651 and the bare number 2147483651 name different marks.
        if (!id || *id == 0 || *id >= kGmSpotBit)
        {
            return std::nullopt;
        }
        return SpotRef{ true, *id };
    }
    const auto id = parseU32(lower);
    if (!id || *id == 0)
    {
        return std::nullopt;
    }
    if (campSpotIsGm(*id))
    {
        return SpotRef{ true, campGmDbId(*id) };
    }
    return SpotRef{ false, *id };
}

auto tokensOf(const std::string_view line, bool& asJson) -> std::vector<std::string>
{
    std::vector<std::string> out;
    std::string              cur;
    const auto               push = [&]()
    {
        if (cur.empty())
        {
            return;
        }
        if (cur == "--json")
        {
            asJson = true;
        }
        else
        {
            out.push_back(cur);
        }
        cur.clear();
    };
    for (const char c : line)
    {
        if (c == ' ' || c == '\t')
        {
            push();
            continue;
        }
        cur.push_back(c);
    }
    push();
    return out;
}

// Bytes in one UTF-8 code point starting at i, or 0 when the byte is not a valid lead.
auto utf8Need(const std::string_view text, const std::size_t i) -> std::size_t
{
    if (i >= text.size())
    {
        return 0;
    }
    const auto lead = static_cast<unsigned char>(text[i]);
    std::size_t need = 0;
    if (lead < 0x80)
    {
        need = 1;
    }
    else if ((lead & 0xE0) == 0xC0 && lead >= 0xC2)
    {
        need = 2;
    }
    else if ((lead & 0xF0) == 0xE0)
    {
        need = 3;
    }
    else if ((lead & 0xF8) == 0xF0 && lead < 0xF5)
    {
        need = 4;
    }
    else
    {
        return 0;
    }
    if (i + need > text.size())
    {
        return 0;
    }
    for (std::size_t j = 1; j < need; ++j)
    {
        if ((static_cast<unsigned char>(text[i + j]) & 0xC0) != 0x80)
        {
            return 0;
        }
    }
    if (need == 3)
    {
        const auto mid = static_cast<unsigned char>(text[i + 1]);
        if ((lead == 0xE0 && mid < 0xA0) || (lead == 0xED && mid >= 0xA0))
        {
            return 0;
        }
    }
    if (need == 4)
    {
        const auto mid = static_cast<unsigned char>(text[i + 1]);
        if ((lead == 0xF0 && mid < 0x90) || (lead == 0xF4 && mid >= 0x90))
        {
            return 0;
        }
    }
    return need;
}

// Keep whole code points, and drop a byte that is not valid UTF-8. The column is utf8mb4.
auto clipUtf8(const std::string_view text, const std::size_t cap) -> std::string
{
    std::string out;
    out.reserve(std::min(text.size(), cap));
    for (std::size_t i = 0; i < text.size();)
    {
        const auto need = utf8Need(text, i);
        if (need == 0)
        {
            ++i;
            continue;
        }
        if (out.size() + need > cap)
        {
            break;
        }
        out.append(text.data() + i, need);
        i += need;
    }
    return out;
}

auto jsonString(const std::string_view text) -> std::string
{
    std::string out;
    out.reserve(text.size() + 2);
    out.push_back('"');
    for (std::size_t i = 0; i < text.size();)
    {
        const auto c = static_cast<unsigned char>(text[i]);
        if (c == '"' || c == '\\')
        {
            out.push_back('\\');
            out.push_back(static_cast<char>(c));
            ++i;
            continue;
        }
        if (c < 0x20)
        {
            out += fmt::format("\\u{:04x}", c);
            ++i;
            continue;
        }
        const auto need = utf8Need(text, i);
        if (need == 0)
        {
            // Shift-JIS from the client, or a split code point. One replacement, then the next byte.
            out += "\\uFFFD";
            ++i;
            continue;
        }
        out.append(text.data() + i, need);
        i += need;
    }
    out.push_back('"');
    return out;
}

struct SpotLine
{
    std::string op;
    std::string id;
    uint16      zone{};
    float       x{};
    float       y{};
    float       z{};
    float       r{};
    int         lo{};
    int         hi{};
    std::string name;
    std::string kind{ "gm" };
    bool        on{ true };
    float       dist{ -1.0f };
    int         bots{};
};

auto jsonOf(const SpotLine& spot) -> std::string
{
    const auto dist = spot.dist < 0.0f ? std::string("-1") : fmt::format("{:.1f}", spot.dist);
    return fmt::format(
        "{{\"op\":{},\"id\":{},\"zone\":{},\"x\":{:.1f},\"y\":{:.1f},\"z\":{:.1f},\"r\":{:.1f},"
        "\"lo\":{},\"hi\":{},\"name\":{},\"kind\":{},\"on\":{},\"dist\":{},\"bots\":{}}}",
        jsonString(spot.op), jsonString(spot.id), spot.zone, spot.x, spot.y, spot.z, spot.r, spot.lo, spot.hi,
        jsonString(spot.name), jsonString(spot.kind), spot.on ? "true" : "false", dist, spot.bots);
}

auto pushText(std::vector<std::string>& lines, const bool asJson, const std::string& op, const std::string& text) -> void
{
    lines.push_back(text);
    if (!asJson)
    {
        return;
    }
    SpotLine note;
    note.op   = op;
    note.name = text;
    note.kind = "gm";
    note.on   = false;
    note.dist = -1.0f;
    lines.push_back(std::string("BOTCAMP ") + jsonOf(note));
}

auto pushSpot(std::vector<std::string>& lines, const bool asJson, const std::string& text, const SpotLine& spot) -> void
{
    lines.push_back(text);
    if (asJson)
    {
        lines.push_back(std::string("BOTCAMP ") + jsonOf(spot));
    }
}

auto cleanName(std::string_view text) -> std::string
{
    std::string out;
    bool        gap = false;
    for (std::size_t i = 0; i < text.size();)
    {
        const auto c = static_cast<unsigned char>(text[i]);
        if (c < 0x20)
        {
            ++i;
            continue;
        }
        if (c == ' ')
        {
            gap = !out.empty();
            ++i;
            continue;
        }
        const auto need = utf8Need(text, i);
        if (need == 0)
        {
            ++i;
            continue;
        }
        if (out.size() + (gap ? 1 : 0) + need > 64)
        {
            break;
        }
        if (gap)
        {
            out.push_back(' ');
            gap = false;
        }
        out.append(text.data() + i, need);
        i += need;
    }
    return out;
}

auto whoOf(std::string name) -> std::string
{
    name = clipUtf8(name, 15);
    if (name.empty())
    {
        return "gm";
    }
    return name;
}

auto gmText(const uint32 dbId) -> std::string
{
    return fmt::format("gm-{}", dbId);
}

auto yardsBetween(const uint16 spotZone, const position_t& at, const uint16 here, const float x, const float y, const float z) -> float
{
    if (spotZone != here)
    {
        return -1.0f;
    }
    position_t from{};
    from.x = x;
    from.y = y;
    from.z = z;
    return distance(from, at);
}

auto markAt(const uint32 dbId) -> std::optional<std::size_t>
{
    const auto& list = markList();
    for (std::size_t i = 0; i < list.size(); ++i)
    {
        if (list[i].id == dbId)
        {
            return i;
        }
    }
    return std::nullopt;
}

auto optionalCampHidden(const camps::Spot& spot) -> bool
{
    if (campsGusgenOn() || spot.row >= camps::kAllCamps.size())
    {
        return false;
    }
    return camps::optionalRow(camps::kAllCamps[spot.row]);
}

// CAMP_TABLE_WIKI (review round): the kWikiCamps bands count too (kAllCamps), so a mark on a wiki-only band is kept.
auto overlapsBand(const uint16 zone, const uint8 lo, const uint8 hi) -> bool
{
    for (const auto& row : camps::kAllCamps)
    {
        if ((camps::optionalRow(row) && !campsGusgenOn()) || !bandcamps::rowOn(row, qufimBandCampsOn(), delkfuttBandCampsOn(), delkfuttTough26On()))
        {
            continue;
        }
        if (row.zone == zone && row.lo <= hi && lo <= row.hi)
        {
            return true;
        }
    }
    return false;
}

auto realPoint(const position_t& pos) -> bool
{
    if (!std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z))
    {
        return false;
    }
    return std::fabs(pos.x) >= 2.0f || std::fabs(pos.z) >= 2.0f;
}

struct MobBand
{
    int kinds{};
    int weak{};
    int strong{};
};

// Spawn samples inside the radius. Same filters the camp builder uses: normal templates,
// a real stand, and a level span of at most 12. Kinds are distinct template names.
auto mobsInRadius(const uint16 zoneId, const position_t& at, const float radius) -> MobBand
{
    MobBand    band;
    const auto zone = static_cast<xi::ZoneId>(zoneId);
    const auto mobs = xi::data::loadZoneFile<xi::data::datasets::zones::mobs::Dataset>(zone);
    if (!mobs)
    {
        return band;
    }
    std::unordered_map<std::string, position_t> regionAt;
    if (const auto regions = xi::data::loadZoneFile<xi::data::datasets::zones::regions::Dataset>(zone))
    {
        for (const auto& region : *regions)
        {
            if (region.Outer.empty())
            {
                continue;
            }
            float x = 0.0f;
            float y = 0.0f;
            float z = 0.0f;
            for (const auto& corner : region.Outer)
            {
                x += corner[0];
                y += corner[1];
                z += corner[2];
            }
            const auto n = static_cast<float>(region.Outer.size());
            position_t mid{};
            mid.x = x / n;
            mid.y = y / n;
            mid.z = z / n;
            regionAt.emplace(region.Name, mid);
        }
    }

    int                    weak   = 256;
    int                    strong = 0;
    std::unordered_set<std::string> names;
    for (const auto& spawn : mobs->Spawns)
    {
        if (!spawn.Placed || spawn.TemplateName.empty() || spawn.TemplateName.ends_with("_fished") ||
            spawn.TemplateName.find("Elemental") != std::string::npos)
        {
            continue;
        }
        if (spawn.MinLevel == 0 && spawn.MaxLevel == 0)
        {
            continue;
        }
        if (spawn.MaxLevel < spawn.MinLevel || static_cast<int>(spawn.MaxLevel) - static_cast<int>(spawn.MinLevel) > 12)
        {
            continue;
        }
        const auto tpl = mobs->Templates.find(spawn.TemplateName);
        if (tpl == mobs->Templates.end() || tpl->second.Type != xi::MobType::Normal)
        {
            continue;
        }

        std::optional<position_t> stood;
        if (!spawn.Regions.empty())
        {
            float x = 0.0f;
            float y = 0.0f;
            float z = 0.0f;
            int   n = 0;
            for (const auto& name : spawn.Regions)
            {
                const auto it = regionAt.find(name);
                if (it == regionAt.end())
                {
                    continue;
                }
                x += it->second.x;
                y += it->second.y;
                z += it->second.z;
                ++n;
            }
            if (n > 0)
            {
                position_t mid{};
                const auto count = static_cast<float>(n);
                mid.x = x / count;
                mid.y = y / count;
                mid.z = z / count;
                stood = mid;
            }
        }
        if (!stood && !spawn.Route.empty())
        {
            position_t mid{};
            for (const auto& point : spawn.Route)
            {
                mid.x += point.x;
                mid.y += point.y;
                mid.z += point.z;
            }
            const auto count = static_cast<float>(spawn.Route.size());
            mid.x = mid.x / count;
            mid.y = mid.y / count;
            mid.z = mid.z / count;
            stood = mid;
        }
        if (!stood && realPoint(spawn.Position))
        {
            stood = spawn.Position;
        }
        if (!stood || distance(*stood, at) > radius)
        {
            continue;
        }
        names.insert(spawn.TemplateName);
        weak   = std::min(weak, static_cast<int>(spawn.MinLevel));
        strong = std::max(strong, static_cast<int>(spawn.MaxLevel));
    }
    if (names.empty())
    {
        return band;
    }
    band.kinds  = static_cast<int>(names.size());
    band.weak   = weak;
    band.strong = strong;
    return band;
}

auto derivedBand(const MobBand& mobs) -> std::pair<uint8, uint8>
{
    const int lo = std::max(1, mobs.weak - 5);
    int       hi = mobs.strong - 1;
    if (hi < lo)
    {
        hi = lo;
    }
    if (hi > 99)
    {
        hi = 99;
    }
    return { static_cast<uint8>(lo), static_cast<uint8>(hi) };
}

auto lineFromMark(const Mark& mark, const std::string& op, const uint16 here, const float x, const float y, const float z) -> SpotLine
{
    SpotLine line;
    line.op   = op;
    line.id   = gmText(mark.id);
    line.zone = mark.zone;
    line.x    = mark.x;
    line.y    = mark.y;
    line.z    = mark.z;
    line.r    = clampRadius(mark.radius);
    line.lo   = mark.lo;
    line.hi   = mark.hi;
    line.name = mark.name;
    line.kind = "gm";
    line.on   = mark.enabled;
    position_t at{};
    at.x      = mark.x;
    at.y      = mark.y;
    at.z      = mark.z;
    line.dist = yardsBetween(mark.zone, at, here, x, y, z);
    line.bots = campSpotCrowd(campGmRuntimeId(mark.id));
    return line;
}

auto lineFromBuilt(const camps::Spot& spot, const std::string& op, const uint16 here, const float x, const float y, const float z) -> SpotLine
{
    const auto lo = spot.row < camps::kAllCamps.size() ? camps::kAllCamps[spot.row].lo : 0;
    const auto hi = spot.row < camps::kAllCamps.size() ? camps::kAllCamps[spot.row].hi : 0;
    SpotLine   line;
    line.op   = op;
    line.id   = fmt::format("{}", spot.id);
    line.zone = spot.zone;
    line.x    = spot.center.x;
    line.y    = spot.center.y;
    line.z    = spot.center.z;
    line.r    = spot.radius;
    line.lo   = lo;
    line.hi   = hi;
    line.name = fmt::format("{} spot {}", zoneName(spot.zone), static_cast<int>(spot.index) + 1);
    line.kind = "built";
    line.on   = !offList().contains(spot.id);
    line.dist = yardsBetween(spot.zone, spot.center, here, x, y, z);
    line.bots = campSpotCrowd(spot.id);
    return line;
}

auto humanSpot(const SpotLine& line, const bool near) -> std::string
{
    const auto dist  = line.dist < 0.0f ? std::string("other zone") : fmt::format("{}y", std::lround(line.dist));
    const auto state = line.on ? "on" : "off";
    if (!near)
    {
        return fmt::format("{}  {}  {}-{}  r{:.0f}  {}  {}  {}", line.id, line.name, line.lo, line.hi, line.r, dist, state, line.kind);
    }
    const auto place = line.dist >= 0.0f && line.dist <= line.r ? "inside" : "outside";
    return fmt::format("{}  {}  {}-{}  r{:.0f}  {}  {}  {}  {}", line.id, line.name, line.lo, line.hi, line.r, dist, place, state, line.kind);
}

auto usage(const bool asJson) -> std::vector<std::string>
{
    const std::array<const char*, 7> help = {
        "!botcamp add [lo hi] [name]",
        "!botcamp list [zone|all]",
        "!botcamp near",
        "!botcamp remove <id>",
        "!botcamp radius <id> <yalms>",
        "!botcamp off <id> / on <id>",
        "Add --json for a BOTCAMP line on each reply.",
    };
    std::vector<std::string> lines;
    for (const auto* text : help)
    {
        pushText(lines, asJson, "help", text);
    }
    return lines;
}

auto zoneByName(const std::string_view text) -> std::optional<uint16>
{
    const auto want = normZone(text);
    if (want.empty())
    {
        return std::nullopt;
    }
    if (std::ranges::all_of(want, [](const unsigned char c) { return std::isdigit(c) != 0; }))
    {
        const auto id = parseU32(want);
        if (id && *id <= 65535)
        {
            return static_cast<uint16>(*id);
        }
    }
    for (uint16 id = 0; id < 1024; ++id)
    {
        const auto raw = std::string(xi::data::EnumTraits<xi::ZoneId>::toName(static_cast<xi::ZoneId>(id)));
        if (!raw.empty() && raw != "<unknown>" && normZone(raw) == want)
        {
            return id;
        }
    }
    return std::nullopt;
}

auto findBuilt(const uint32 id) -> std::optional<camps::Spot>
{
    for (const auto& spot : campBuiltSpots())
    {
        if (spot.id == id)
        {
            return spot;
        }
    }
    return std::nullopt;
}

auto switchNote(std::vector<std::string>& lines, const bool asJson, const std::string& op) -> void
{
    if (campSpotsOn())
    {
        return;
    }
    pushText(lines, asJson, op, "CAMP_SPOTS is off. Bots are using the built spots only.");
}

auto campRevSeen() -> uint32&
{
    static uint32 rev = 0;
    return rev;
}

auto readCampRev() -> std::optional<uint32>
{
    BotDbTimer t;
    const auto rset = db::preparedStmt("SELECT rev FROM bot_camp_rev WHERE id = 1");
    if (!rset || !rset->next())
    {
        return std::nullopt;
    }
    return rset->get<uint32>("rev");
}

// After the row write. Other map processes reload when this moves.
void touchCampRev()
{
    BotDbTimer t;
    db::preparedStmt("INSERT INTO bot_camp_rev (id, rev) VALUES (1, 1) ON DUPLICATE KEY UPDATE rev = rev + 1");
}

} // namespace

auto campMarkSpots(const uint16 zone, const uint16 row, const uint8 lo, const uint8 hi) -> std::vector<camps::Spot>
{
    std::vector<camps::Spot> out;
    if (!campSpotsOn())
    {
        return out;
    }
    for (const auto& mark : markList())
    {
        if (!mark.enabled || mark.zone != zone || mark.lo > hi || lo > mark.hi)
        {
            continue;
        }
        out.push_back(toSpot(mark, row));
    }
    std::ranges::sort(out, [](const camps::Spot& a, const camps::Spot& b) { return a.id < b.id; });
    return out;
}

auto campMarkByRuntime(const uint32 runtimeId) -> std::optional<camps::Spot>
{
    if (!campSpotsOn() || !campSpotIsGm(runtimeId))
    {
        return std::nullopt;
    }
    const auto at = markAt(campGmDbId(runtimeId));
    if (!at || !markList()[*at].enabled)
    {
        return std::nullopt;
    }
    return toSpot(markList()[*at], 0);
}

auto campMarkLabel(const uint32 runtimeId) -> std::string
{
    if (!campSpotIsGm(runtimeId))
    {
        return {};
    }
    const auto at = markAt(campGmDbId(runtimeId));
    if (!at)
    {
        return {};
    }
    return markList()[*at].name;
}

auto builtSpotOff(const uint32 spotId) -> bool
{
    return campSpotsOn() && offList().contains(spotId);
}

void syncCampClaims()
{
    auto&                          claims = campClaims();
    std::unordered_set<uint32>     liveMarks;
    for (const auto& mark : markList())
    {
        const auto id = campGmRuntimeId(mark.id);
        claims.upsert(id, mark.zone, true);
        claims.setRemovedFlag(id, false);
        claims.setOffFlag(id, !mark.enabled);
        liveMarks.insert(id);
    }
    for (const auto& [id, zone] : builtCampSpotIds())
    {
        claims.upsert(id, zone, false);
        claims.setRemovedFlag(id, false);
        claims.setOffFlag(id, offList().contains(id));
    }
    claims.dropMarksExcept(liveMarks);
    claims.setFeature(campSpotsOn());
}

void loadCampMarks()
{
    const auto                  before = readCampRev();
    std::vector<Mark>           marks;
    std::unordered_set<uint32>  offs;
    {
        BotDbTimer t;
        const auto rset = db::preparedStmt("SELECT id, zone, x, y, z, radius, lo, hi, name, enabled FROM bot_camp_spots ORDER BY id");
        if (!rset)
        {
            ShowError("bots: camp marks: could not read bot_camp_spots");
            return;
        }
        while (rset->next())
        {
            Mark mark;
            mark.id      = rset->get<uint32>("id");
            mark.zone    = rset->get<uint16>("zone");
            mark.x       = rset->get<float>("x");
            mark.y       = rset->get<float>("y");
            mark.z       = rset->get<float>("z");
            mark.radius  = clampRadius(rset->get<float>("radius"));
            mark.lo      = rset->get<uint8>("lo");
            mark.hi      = rset->get<uint8>("hi");
            mark.name    = rset->get<std::string>("name");
            mark.enabled = rset->get<uint8>("enabled") != 0;
            if (mark.lo > mark.hi)
            {
                std::swap(mark.lo, mark.hi);
            }
            if (mark.id != 0 && (mark.id & kGmSpotBit) == 0)
            {
                marks.push_back(std::move(mark));
            }
        }
    }
    {
        BotDbTimer t;
        const auto rset = db::preparedStmt("SELECT spot_id FROM bot_camp_built_off");
        if (!rset)
        {
            ShowError("bots: camp marks: could not read bot_camp_built_off");
            return;
        }
        while (rset->next())
        {
            offs.insert(rset->get<uint32>("spot_id"));
        }
    }
    const auto after = readCampRev();
    // A bump between the row read and this read means the rows may already be stale.
    // Leave the seen counter unset so the next poll loads again.
    if (before && after && *before == *after)
    {
        campRevSeen() = *after;
    }
    else
    {
        campRevSeen() = 0;
    }
    markList() = std::move(marks);
    offList()  = std::move(offs);
    ShowInfoFmt("bots: camp marks: {} gm, {} built off", markList().size(), offList().size());
    syncCampClaims();
}

void refreshCampMarks()
{
    const auto now = std::chrono::steady_clock::now();
    static auto next = std::chrono::steady_clock::time_point{};
    if (now < next)
    {
        return;
    }
    next = now + std::chrono::seconds(30);
    const auto rev = readCampRev();
    if (rev && *rev == campRevSeen() && campRevSeen() != 0)
    {
        return;
    }
    loadCampMarks();
}

namespace
{

auto note(const bool asJson, const std::string& op, const std::string& text) -> std::vector<std::string>
{
    std::vector<std::string> lines;
    pushText(lines, asJson, op, text);
    return lines;
}

} // namespace

auto botCampLines(const std::string& charName, const uint16 zone, const float x, const float y, const float z, const std::string& line) -> std::vector<std::string>
{
    bool asJson = false;
    auto args   = tokensOf(line, asJson);
    if (args.empty())
    {
        return usage(asJson);
    }
    const auto op = lowerToken(args.front());
    args.erase(args.begin());

    if (op == "add")
    {
        if (zone == 0 || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z))
        {
            return note(asJson, op, "Stand in a zone first.");
        }
        std::optional<int> bandLo;
        std::optional<int> bandHi;
        std::size_t        nameAt = 0;
        if (!args.empty() && parseU32(args.front()))
        {
            if (args.size() < 2 || !parseU32(args[1]))
            {
                return note(asJson, op, "Pass both lo and hi, or neither.");
            }
            const auto lo = parseU32(args[0]);
            const auto hi = parseU32(args[1]);
            if (!lo || !hi || *lo < 1 || *hi < 1 || *lo > 99 || *hi > 99 || *lo > *hi)
            {
                return note(asJson, op, "lo and hi are levels from 1 to 99, lo then hi.");
            }
            bandLo = static_cast<int>(*lo);
            bandHi = static_cast<int>(*hi);
            nameAt = 2;
        }
        std::string given;
        for (std::size_t i = nameAt; i < args.size(); ++i)
        {
            if (!given.empty())
            {
                given.push_back(' ');
            }
            given += args[i];
        }
        given = cleanName(given);

        position_t at{};
        at.x          = x;
        at.y          = y;
        at.z          = z;
        const auto mobs = mobsInRadius(zone, at, kMarkRadius);
        if (!bandLo)
        {
            if (mobs.kinds == 0)
            {
                return note(asJson, op, "No mobs within 40 yalms. Pass lo and hi to mark it anyway.");
            }
            const auto band = derivedBand(mobs);
            bandLo          = band.first;
            bandHi          = band.second;
        }
        if (given.empty())
        {
            int n = 1;
            for (const auto& mark : markList())
            {
                if (mark.zone == zone)
                {
                    ++n;
                }
            }
            given = cleanName(fmt::format("{} camp {}", zoneName(zone), n));
        }

        const auto who     = whoOf(charName);
        const auto created = static_cast<uint32>(std::time(nullptr));
        {
            BotDbTimer t;
            if (!db::preparedStmt("INSERT INTO bot_camp_spots (zone, x, y, z, radius, lo, hi, name, created_by, created, enabled) "
                                  "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 1)",
                                  zone, x, y, z, kMarkRadius, static_cast<uint8>(*bandLo), static_cast<uint8>(*bandHi), given, who, created))
            {
                return note(asJson, op, "Could not save the camp spot.");
            }
            touchCampRev();
        }
        uint32 id = 0;
        {
            BotDbTimer t;
            if (const auto rset = db::preparedStmt("SELECT LAST_INSERT_ID() AS id"); rset && rset->next())
            {
                id = rset->get<uint32>("id");
            }
        }
        if (id == 0)
        {
            BotDbTimer t;
            if (const auto rset = db::preparedStmt("SELECT id FROM bot_camp_spots WHERE zone = ? AND name = ? ORDER BY id DESC LIMIT 1", zone, given);
                rset && rset->next())
            {
                id = rset->get<uint32>("id");
            }
        }
        if (id == 0)
        {
            return note(asJson, op, "Could not save the camp spot.");
        }
        Mark mark;
        mark.id      = id;
        mark.zone    = zone;
        mark.x       = x;
        mark.y       = y;
        mark.z       = z;
        mark.radius  = kMarkRadius;
        mark.lo      = static_cast<uint8>(*bandLo);
        mark.hi      = static_cast<uint8>(*bandHi);
        mark.name    = given;
        mark.enabled = true;
        markList().push_back(mark);
        syncCampClaims();
        ShowInfoFmt("bots: camp spot {} added by {}", gmText(id), who);

        const auto spot = lineFromMark(mark, op, zone, x, y, z);
        auto       text = fmt::format("{}  {}  {}  {}-{}  r{:.0f}  {} mob kinds", spot.id, zoneName(mark.zone), spot.name, spot.lo, spot.hi, spot.r, mobs.kinds);
        if (!overlapsBand(zone, mark.lo, mark.hi))
        {
            text += "  (no camp band in this zone)";
        }
        std::vector<std::string> lines;
        switchNote(lines, asJson, op);
        pushSpot(lines, asJson, text, spot);
        return lines;
    }

    if (op == "list")
    {
        bool        all    = false;
        uint16      filter = zone;
        std::string query;
        for (const auto& part : args)
        {
            if (!query.empty())
            {
                query.push_back(' ');
            }
            query += part;
        }
        if (!query.empty())
        {
            if (lowerToken(query) == "all")
            {
                all = true;
            }
            else
            {
                const auto found = zoneByName(query);
                if (!found)
                {
                    return note(asJson, op, "No zone by that name.");
                }
                filter = *found;
            }
        }

        struct Row
        {
            SpotLine line;
            int      gmFirst{};
            uint32   sort{};
        };
        std::vector<Row> rows;
        for (const auto& mark : markList())
        {
            if (!all && mark.zone != filter)
            {
                continue;
            }
            Row row;
            row.line    = lineFromMark(mark, op, zone, x, y, z);
            row.gmFirst = 0;
            row.sort    = mark.id;
            rows.push_back(std::move(row));
        }
        for (const auto& spot : campBuiltSpots())
        {
            if (optionalCampHidden(spot))
            {
                continue;
            }
            if (!all && spot.zone != filter)
            {
                continue;
            }
            Row row;
            row.line    = lineFromBuilt(spot, op, zone, x, y, z);
            row.gmFirst = 1;
            row.sort    = spot.id;
            rows.push_back(std::move(row));
        }
        std::ranges::sort(rows, [](const Row& a, const Row& b)
                          {
                              if (a.line.zone != b.line.zone)
                              {
                                  return a.line.zone < b.line.zone;
                              }
                              if (a.gmFirst != b.gmFirst)
                              {
                                  return a.gmFirst < b.gmFirst;
                              }
                              return a.sort < b.sort;
                          });
        std::vector<std::string> lines;
        switchNote(lines, asJson, op);
        if (rows.empty())
        {
            pushText(lines, asJson, op, all ? std::string("No camp spots.") : fmt::format("No camp spots in {}.", zoneName(filter)));
            return lines;
        }
        for (const auto& row : rows)
        {
            pushSpot(lines, asJson, humanSpot(row.line, false), row.line);
        }
        return lines;
    }

    if (op == "near")
    {
        std::optional<SpotLine> best;
        const auto              consider = [&](SpotLine candidate)
        {
            if (candidate.zone != zone || candidate.dist < 0.0f)
            {
                return;
            }
            const bool closer = !best || candidate.dist < best->dist;
            const bool tieGm  = best && candidate.dist == best->dist && candidate.kind == "gm" && best->kind != "gm";
            if (closer || tieGm)
            {
                best = std::move(candidate);
            }
        };
        for (const auto& mark : markList())
        {
            if (mark.zone == zone)
            {
                consider(lineFromMark(mark, op, zone, x, y, z));
            }
        }
        for (const auto& spot : campBuiltSpots())
        {
            if (spot.zone == zone && !optionalCampHidden(spot))
            {
                consider(lineFromBuilt(spot, op, zone, x, y, z));
            }
        }
        if (!best)
        {
            return note(asJson, op, "No camp spot in this zone.");
        }
        std::vector<std::string> lines;
        pushSpot(lines, asJson, humanSpot(*best, true), *best);
        return lines;
    }

    if (op == "remove" || op == "radius" || op == "off" || op == "on")
    {
        if (args.empty())
        {
            return note(asJson, op, "Need a spot id.");
        }
        const auto ref = parseSpotRef(args.front());
        if (!ref)
        {
            return note(asJson, op, "Spot ids look like gm-3 or the built id from list.");
        }

        if (op == "remove")
        {
            if (!ref->gm)
            {
                return note(asJson, op, "Built spots stay. Use off to disable one.");
            }
            const auto at = markAt(ref->id);
            if (!at)
            {
                return note(asJson, op, fmt::format("No spot {}.", gmText(ref->id)));
            }
            {
                BotDbTimer t;
                if (!db::preparedStmt("DELETE FROM bot_camp_spots WHERE id = ?", ref->id))
                {
                    return note(asJson, op, "Could not remove the camp spot.");
                }
                touchCampRev();
            }
            const auto mark = markList()[*at];
            markList().erase(markList().begin() + static_cast<std::ptrdiff_t>(*at));
            campClaims().markRemoved(campGmRuntimeId(mark.id));
            dropRemovedCampSpot(campGmRuntimeId(mark.id));
            const auto who = whoOf(charName);
            ShowInfoFmt("bots: camp spot {} removed by {}", gmText(mark.id), who);
            auto spot = lineFromMark(mark, op, zone, x, y, z);
            spot.on   = false;
            std::vector<std::string> lines;
            pushSpot(lines, asJson, fmt::format("{} removed", gmText(mark.id)), spot);
            return lines;
        }

        if (op == "radius")
        {
            if (!ref->gm)
            {
                return note(asJson, op, "Built spots keep their radius.");
            }
            if (args.size() < 2)
            {
                return note(asJson, op, "radius <id> <yalms>, from 15 to 120.");
            }
            const auto yalms = parseU32(args[1]);
            if (!yalms)
            {
                return note(asJson, op, "Radius is a number of yalms.");
            }
            const auto at = markAt(ref->id);
            if (!at)
            {
                return note(asJson, op, fmt::format("No spot {}.", gmText(ref->id)));
            }
            const float radius = clampRadius(static_cast<float>(*yalms));
            {
                BotDbTimer t;
                if (!db::preparedStmt("UPDATE bot_camp_spots SET radius = ? WHERE id = ?", radius, ref->id))
                {
                    return note(asJson, op, "Could not save the radius.");
                }
                touchCampRev();
            }
            markList()[*at].radius = radius;
            const auto               spot  = lineFromMark(markList()[*at], op, zone, x, y, z);
            std::vector<std::string> lines;
            pushSpot(lines, asJson, fmt::format("{} radius {:.0f}", spot.id, spot.r), spot);
            return lines;
        }

        const bool enable = op == "on";
        if (ref->gm)
        {
            const auto at = markAt(ref->id);
            if (!at)
            {
                return note(asJson, op, fmt::format("No spot {}.", gmText(ref->id)));
            }
            {
                BotDbTimer t;
                if (!db::preparedStmt("UPDATE bot_camp_spots SET enabled = ? WHERE id = ?", enable ? 1 : 0, ref->id))
                {
                    return note(asJson, op, "Could not save the camp spot.");
                }
                touchCampRev();
            }
            markList()[*at].enabled = enable;
            const auto runtime = campGmRuntimeId(ref->id);
            campClaims().upsert(runtime, markList()[*at].zone, true);
            if (!enable)
            {
                campClaims().markOff(runtime);
                dropRemovedCampSpot(runtime);
            }
            else
            {
                campClaims().setRemovedFlag(runtime, false);
                campClaims().markOn(runtime);
            }
            const auto               spot  = lineFromMark(markList()[*at], op, zone, x, y, z);
            std::vector<std::string> lines;
            switchNote(lines, asJson, op);
            pushSpot(lines, asJson, fmt::format("{} {}", spot.id, spot.on ? "on" : "off"), spot);
            return lines;
        }

        const auto built = findBuilt(ref->id);
        if (!built)
        {
            return note(asJson, op, fmt::format("No spot {}.", ref->id));
        }
        if (enable)
        {
            if (offList().contains(ref->id))
            {
                BotDbTimer t;
                if (!db::preparedStmt("DELETE FROM bot_camp_built_off WHERE spot_id = ?", ref->id))
                {
                    return note(asJson, op, "Could not save the camp spot.");
                }
                touchCampRev();
                offList().erase(ref->id);
                campClaims().markOn(ref->id);
            }
        }
        else if (!offList().contains(ref->id))
        {
            BotDbTimer t;
            if (!db::preparedStmt("INSERT INTO bot_camp_built_off (spot_id) VALUES (?)", ref->id))
            {
                return note(asJson, op, "Could not save the camp spot.");
            }
            touchCampRev();
            offList().insert(ref->id);
            // With CAMP_SPOTS off the command only saves: live claims stay as they are (and the other map
            // processes, which reload through syncCampClaims, agree). The off list applies when the switch is on.
            if (campSpotsOn())
            {
                campClaims().markOff(ref->id);
                dropRemovedCampSpot(ref->id);
            }
        }
        const auto               spot  = lineFromBuilt(*built, op, zone, x, y, z);
        std::vector<std::string> lines;
        switchNote(lines, asJson, op);
        pushSpot(lines, asJson, fmt::format("{} {}", spot.id, spot.on ? "on" : "off"), spot);
        return lines;
    }

    return usage(asJson);
}

} // namespace bots
