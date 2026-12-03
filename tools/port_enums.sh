#!/usr/bin/env bash
# Rewrite bot sources from the pre-YAML enum names onto current Freetail.
# Names and casts only. Idempotent: a second run leaves a ported file alone.
# Usage: tools/port_enums.sh FILE [FILE...]
set -euo pipefail

if [[ $# -lt 1 ]]; then
    echo "usage: tools/port_enums.sh FILE [FILE...]" >&2
    exit 1
fi

self=$(readlink -f "$0")
for f in "$@"; do
    if [[ $(readlink -f "$f") == "$self" ]]; then
        echo "port_enums.sh: refusing to edit itself" >&2
        exit 1
    fi
done

perl - "$@" << 'END_PERL'
use strict;
use warnings;

# Old enumerator => new enumerator. Same numeric value. Unchanged MsgBasic
# names are not listed; they only move into the xi:: namespace below.
my %msg = (
        AttackHits => 'HitDmg',
        MagicDamage => 'MagicDmg',
        MagicRecoversHP => 'MagicRecoversHp',
        FallsToGround => 'FallToGround',
        TargetRecoversHPSimple => 'RecoversHp',
        ItemUse => 'ItemUses',
        NotEnoughMP => 'NotEnoughMp',
        ReadiesWeaponskill => 'ReadiesWs',
        UnableToUseItem => 'ItemUnableToUse2',
        CannotPerformAction => 'CannotPerform',
        MagicResisted => 'MagicResist',
        UnableToUseJobAbility => 'UnableToUseJa',
        UnableToUseJobAbility2 => 'UnableToUseJa2',
        CannotUseItemOn => 'ItemCannotUseOn',
        UsesJobAbility => 'UsesJa',
        UsesJobAbility2 => 'Uses',
        UsesRecoversHP => 'JaRecoversHp',
        SkillRecoversHP => 'SkillRecoversHp',
        UsesAbilityTakesDamage => 'JaDamage',
        SpikesEffectHPDrain => 'SpikesEffectHpDrain',
        CannotOnThatTarget => 'CannotOnThatTarg',
        AbilityMisses => 'JaMiss',
        AddEffectHPDrained => 'AddEffectHpDrain',
        AddEffectMPDrained => 'AddEffectMpDrain',
        UsesSkillTakesDamage => 'Damage',
        UsesSkillGainsEffect => 'SkillGainEffect',
        UsesSkillHPDrained => 'UsesSkillHpDrained',
        UsesSkillMisses => 'SkillMiss',
        UsesSkillNoEffect => 'SkillNoEffect',
        NotEnoughTP => 'NotEnoughTp',
        UsesSkillRecoversMP => 'SkillRecoversMp',
        UsesSkillMPDrained => 'SkillDrainMp',
        UsesSkillTPDrained => 'UsesSkillTpDrained',
        MagicDrainsHP => 'MagicDrainsHp',
        MagicGainsEffect => 'MagicGainEffect',
        MagicStatus => 'MagicEnfeebIs',
        MagicReceivesEffect => 'MagicEnfeeb',
        UsesSkillRecoversHPAreaOfEffect => 'UsesSkillRecoversHpAreaOfEffect',
        UsesSkillStatus => 'SkillEnfeebIs',
        UsesSkillReceivesEffect => 'SkillEnfeeb',
        TargetRecoversHP2 => 'SelfHealSecondary',
        TargetGainsEffect => 'JaGainEffect',
        TargetReceivesEffectAbility => 'JaReceivesEffect',
        MagicBurstDrainsHP => 'MagicBurstDrainsHp',
        TargetRecoversMP => 'TargetRecoversMp',
        TargetHPDrained => 'TargetHpDrained',
        TargetNoEffect => 'NoEffect',
        UsesItemRecoversHPAreaOfEffect => 'UsesItemRecoversHpAreaOfEffect',
        Needs2HWeapon => 'Needs2hWeapon',
        CannotUseInArea => 'CantBeUsedInArea',
        UsesJobAbilityTakeDamage => 'UsesJaTakeDamage',
        UsesItemRecoversHPAreaOfEffect2 => 'JaRecoversHp2',
        UsesAbilityReceivesEffect => 'JaReceivesEffect2',
        UsesAbilityNoEffect => 'JaNoEffect2',
        UsesButMisses => 'JaMiss2',
        ReadiesSkill => 'ReadiesSkill2',
        StartsCastingTarget => 'MagicStartsCastingTarget',
        TooFarAwayRed => 'TooFarAway2',
        UsesSkillTPReduced => 'TpReduced',
        TargetTPReduced => 'TargetTpReduced',
        TargetMPDrained => 'TargetMpDrained',
        TargetRecoversHP => 'TargetRecoversHp',
        UsesSkillEffectDrained => 'EffectDrained',
        UsesAbilityDispel => 'ItemEffectDisappears',
        AddEffectRecoversHP => 'AddEffectRecoversHp',
        UsesAbilityRechargeTP => 'UsesAbilityRechargeTp',
        TargetRechargedTP => 'TargetRechargedTp',
        UsesAbilityRechargeMP => 'UsesAbilityRechargeMp',
        TargetRechargedMP => 'TargetRechargedMp',
        NoFinishingMoves => 'NoFinishingmoves',
        PetNotEnoughTP => 'PetNotEnoughTp',
        TargetRegainsHP => 'TargetRegainsHp',
        TargetRegainsMP => 'TargetRegainsMp',
        LuopanHPRateDown => 'LuopanHpRateDown',
        LuopanHPRateUp => 'LuopanHpRateUp',
        ROERecord => 'RoeRecord',
        ROEProgress => 'RoeProgress',
        ROEStart => 'RoeStart',
        ROETimed => 'RoeTimed',
        TrustNoCallAlterEgos => 'TrustNoCallAe',
        ROEUnable => 'RoeUnable',
);

my %token = (
    LOC_INVENTORY    => 'xi::Container::Inventory',
    LOC_MOGSAFE      => 'xi::Container::MogSafe',
    LOC_STORAGE      => 'xi::Container::Storage',
    LOC_TEMPITEMS    => 'xi::Container::TempItems',
    LOC_MOGLOCKER    => 'xi::Container::MogLocker',
    LOC_MOGSATCHEL   => 'xi::Container::MogSatchel',
    LOC_MOGSACK      => 'xi::Container::MogSack',
    LOC_MOGCASE      => 'xi::Container::MogCase',
    LOC_WARDROBE     => 'xi::Container::Wardrobe',
    LOC_MOGSAFE2     => 'xi::Container::MogSafe2',
    LOC_WARDROBE2    => 'xi::Container::Wardrobe2',
    LOC_WARDROBE3    => 'xi::Container::Wardrobe3',
    LOC_WARDROBE4    => 'xi::Container::Wardrobe4',
    LOC_WARDROBE5    => 'xi::Container::Wardrobe5',
    LOC_WARDROBE6    => 'xi::Container::Wardrobe6',
    LOC_WARDROBE7    => 'xi::Container::Wardrobe7',
    LOC_WARDROBE8    => 'xi::Container::Wardrobe8',
    LOC_RECYCLEBIN   => 'xi::Container::RecycleBin',
    CONTAINER_ID     => 'xi::Container',

    TARGET_NONE                    => 'xi::TargetType::None',
    TARGET_SELF                    => 'xi::TargetType::Self',
    TARGET_PLAYER_PARTY            => 'xi::TargetType::PlayerParty',
    TARGET_ENEMY                   => 'xi::TargetType::Enemy',
    TARGET_PLAYER_ALLIANCE         => 'xi::TargetType::PlayerAlliance',
    TARGET_PLAYER                  => 'xi::TargetType::Player',
    TARGET_PLAYER_DEAD             => 'xi::TargetType::PlayerDead',
    TARGET_NPC                     => 'xi::TargetType::Npc',
    TARGET_PLAYER_PARTY_PIANISSIMO => 'xi::TargetType::PlayerPartyPianissimo',
    TARGET_PET                     => 'xi::TargetType::Pet',
    TARGET_PLAYER_PARTY_ENTRUST    => 'xi::TargetType::PlayerPartyEntrust',
    TARGET_IGNORE_BATTLEID         => 'xi::TargetType::IgnoreBattleid',
    TARGET_ANY_ALLEGIANCE          => 'xi::TargetType::AnyAllegiance',
    TARGETTYPE                     => 'xi::TargetType',

    # MOUNT_RAM / MOUNT_DHAMEL / MOUNT_CRACKLAW are the old spellings of the same values.
    # MOUNT_MAX was a count, not a mount. It is left untouched (38 is now Alicorn).
    MOUNT_CHOCOBO        => 'xi::Mount::Chocobo',
    MOUNT_QUEST_RAPTOR   => 'xi::Mount::QuestRaptor',
    MOUNT_RAPTOR         => 'xi::Mount::Raptor',
    MOUNT_TIGER          => 'xi::Mount::Tiger',
    MOUNT_CRAB           => 'xi::Mount::Crab',
    MOUNT_RED_CRAB       => 'xi::Mount::RedCrab',
    MOUNT_BOMB           => 'xi::Mount::Bomb',
    MOUNT_RAM            => 'xi::Mount::Sheep',
    MOUNT_MORBOL         => 'xi::Mount::Morbol',
    MOUNT_CRAWLER        => 'xi::Mount::Crawler',
    MOUNT_FENRIR         => 'xi::Mount::Fenrir',
    MOUNT_BEETLE         => 'xi::Mount::Beetle',
    MOUNT_MOOGLE         => 'xi::Mount::Moogle',
    MOUNT_MAGIC_POT      => 'xi::Mount::MagicPot',
    MOUNT_TULFAIRE       => 'xi::Mount::Tulfaire',
    MOUNT_WARMACHINE     => 'xi::Mount::Warmachine',
    MOUNT_XZOMIT         => 'xi::Mount::Xzomit',
    MOUNT_HIPPOGRYPH     => 'xi::Mount::Hippogryph',
    MOUNT_SPECTRAL_CHAIR => 'xi::Mount::SpectralChair',
    MOUNT_SPHEROID       => 'xi::Mount::Spheroid',
    MOUNT_OMEGA          => 'xi::Mount::Omega',
    MOUNT_COEURL         => 'xi::Mount::Coeurl',
    MOUNT_GOOBBUE        => 'xi::Mount::Goobbue',
    MOUNT_RAAZ           => 'xi::Mount::Raaz',
    MOUNT_LEVITUS        => 'xi::Mount::Levitus',
    MOUNT_ADAMANTOISE    => 'xi::Mount::Adamantoise',
    MOUNT_DHAMEL         => 'xi::Mount::Dhalmel',
    MOUNT_DOLL           => 'xi::Mount::Doll',
    MOUNT_GOLDEN_BOMB    => 'xi::Mount::GoldenBomb',
    MOUNT_BUFFALO        => 'xi::Mount::Buffalo',
    MOUNT_WIVRE          => 'xi::Mount::Wivre',
    MOUNT_RED_RAPTOR     => 'xi::Mount::RedRaptor',
    MOUNT_IRON_GIANT     => 'xi::Mount::IronGiant',
    MOUNT_BYAKKO         => 'xi::Mount::Byakko',
    MOUNT_NOBLE_CHOCOBO  => 'xi::Mount::NobleChocobo',
    MOUNT_IXION          => 'xi::Mount::Ixion',
    MOUNT_PHUABO         => 'xi::Mount::Phuabo',
    MOUNT_CRACKLAW       => 'xi::Mount::Craklaw',
    MOUNTTYPE            => 'xi::Mount',
);

my $token_alt = join '|', sort { length($b) <=> length($a) } keys %token;
my $msg_alt   = join '|', sort { length($b) <=> length($a) } keys %msg;

sub replace_tokens {
    my ($s) = @_;
    $s =~ s/\b($token_alt)\b/$token{$1}/g;
    # Renamed enumerators first, so MsgBasic::AttackHits does not become xi::MsgBasic::AttackHits.
    $s =~ s/(?<![\w:])(?:xi::)?MsgBasic::($msg_alt)\b/'xi::MsgBasic::' . $msg{$1}/ge;
    $s =~ s/(?<!xi::)\bMsgBasic\b/xi::MsgBasic/g;
    return $s;
}

# xi::Container does not convert to an integer. Cast where a number is required.
# getStorage / EquipItem / MoveItem / DropItem take the enum and are left alone.
# A cast that is already written is left alone.
sub cast_width {
    my ($lines, $i) = @_;
    # Only the assignment's own line. A nearby packet of the other width would
    # otherwise put a uint32 cast on a uint8 field. uint8 still assigns to the
    # uint32 Category fields (item use, item stack, subcontainer).
    my $line = $lines->[$i];
    if ($line =~ /GP_CLI_COMMAND_ITEM_USE|GP_CLI_COMMAND_ITEM_STACK|GP_CLI_COMMAND_SUBCONTAINER|0x037_item_use|0x03a_item_stack|0x03b_subcontainer/) {
        return 'uint32';
    }
    return 'uint8';
}

sub fix_container_casts {
    my ($s) = @_;
    $s =~ s{\[\s*(xi::Container::\w+)\s*\]}{[static_cast<uint8>($1)]}g;
    $s =~ s{(changeContainerSize\(\s*)(?!static_cast\b)(xi::Container::\w+)}{${1}static_cast<uint8>($2)}g;
    # The lua call is formatted as a number. format_as would also print it; the cast matches Cat.
    $s =~ s{(fmt::format\([^;\n]*?,\s*)(?!static_cast\b)(xi::Container::\w+)}{${1}static_cast<uint8>($2)}g;
    $s =~ s/(xi::Container::\w+)\s*(==|!=)\s*(\d+)\b/static_cast<uint8>($1) $2 $3/g;
    $s =~ s/(\d+)\b\s*(==|!=)\s*(xi::Container::\w+)/$1 $2 static_cast<uint8>($3)/g;

    my @lines = split /\n/, $s, -1;
    for (my $i = 0; $i < @lines; $i++) {
        my $width = cast_width(\@lines, $i);
        $lines[$i] =~ s{
            ((?:ItemCategory|Category\d?)\s*=\s*)
            (?!static_cast\b)
            (xi::Container::\w+)
        }{ $1 . "static_cast<$width>(" . $2 . ')' }egx;
    }
    return join("\n", @lines);
}

# ( ... xi::TargetType:: ... ) != 0   =>   != xi::TargetType::None
# Equality binds tighter than &, so the parentheses have to stay.
sub fix_target_zeros {
    my ($s) = @_;
    my @hits;
    while ($s =~ /\)\s*(?:!=|==)\s*0\b/g) {
        my ($start, $end) = ($-[0], $+[0]);
        my $depth = 0;
        my $open  = -1;
        for (my $j = $start; $j >= 0; $j--) {
            my $ch = substr($s, $j, 1);
            if ($ch eq ')') { $depth++; }
            elsif ($ch eq '(') {
                $depth--;
                if ($depth == 0) { $open = $j; last; }
            }
        }
        next if $open < 0;
        my $inside = substr($s, $open, $start - $open);
        next unless $inside =~ /xi::TargetType::/;
        push @hits, [$start, $end];
    }
    for my $hit (reverse @hits) {
        my ($a, $b) = @$hit;
        my $chunk = substr($s, $a, $b - $a);
        $chunk =~ s/0\b/xi::TargetType::None/;
        substr($s, $a, $b - $a, $chunk);
    }
    $s =~ s/(getValidTargets?\(\))\s*(!=|==)\s*0\b/$1 $2 xi::TargetType::None/g;
    return $s;
}

# One top-level bitwise & whose expression mentions xi::TargetType, and no comparison yet.
sub single_target_and {
    my ($inner) = @_;
    return 0 if $inner =~ /!=|==/;
    my @c     = split //, $inner;
    my $depth = 0;
    my $amps  = 0;
    for (my $i = 0; $i < @c; $i++) {
        my $ch = $c[$i];
        if ($ch eq '(') { $depth++; next; }
        if ($ch eq ')') { $depth--; next; }
        next if $depth != 0;
        return 0 if $ch eq ',';
        if ($ch eq '&') {
            my $prev = $i ? $c[$i - 1] : '';
            my $nxt  = ($i + 1 < @c) ? $c[$i + 1] : '';
            return 0 if $prev eq '&' || $nxt eq '&' || $nxt eq '=';
            $amps++;
        }
        if ($ch eq '|' && $i + 1 < @c && $c[$i + 1] eq '|') { return 0; }
    }
    return $amps == 1 && $inner =~ /xi::TargetType::/;
}

# if (expr & TARGET_ENEMY) and (expr & TARGET_ENEMY) ? / && / || need an explicit None test.
# Enum class flags do not convert to bool, and != binds tighter than &.
sub fix_target_bools {
    my ($s) = @_;
    for (my $guard = 0; $guard < 400; $guard++) {
        my @stack;
        my @groups;
        for (my $i = 0; $i < length($s); $i++) {
            my $ch = substr($s, $i, 1);
            if ($ch eq '(') { push @stack, $i; }
            elsif ($ch eq ')' && @stack) { push @groups, [pop(@stack), $i]; }
        }
        @groups = sort { ($a->[1] - $a->[0]) <=> ($b->[1] - $b->[0]) } @groups;
        my $changed = 0;
        for my $g (@groups) {
            my ($o, $c) = @$g;
            my $inner = substr($s, $o + 1, $c - $o - 1);
            next unless single_target_and($inner);
            my $after = substr($s, $c + 1);
            next if $after =~ /^\s*(?:!=|==)/;
            my $before = substr($s, 0, $o);
            if ($before =~ /(?:\bif|\bwhile)\s*$/) {
                substr($s, $o, $c - $o + 1, "((" . $inner . ") != xi::TargetType::None)");
                $changed = 1;
                last;
            }
            if ($after =~ /^\s*(?:\?|&&|\|\||\)|;)/) {
                substr($s, $c + 1, 0, " != xi::TargetType::None");
                $changed = 1;
                last;
            }
        }
        next if $changed;
        $s = fix_bare_target_and($s);
        return $s;
    }
    die "target-type comparison rewrite did not settle\n";
}

sub lhs_start {
    my ($s, $amp) = @_;
    my $depth = 0;
    my $i     = $amp - 1;
    while ($i >= 0) {
        my $ch = substr($s, $i, 1);
        if ($ch eq ')') { $depth++; $i--; next; }
        if ($ch eq '(') {
            return $i + 1 if $depth == 0;
            $depth--;
            $i--;
            next;
        }
        if ($depth == 0) {
            my $prev = $i ? substr($s, $i - 1, 1) : '';
            if ($ch eq '&' && $prev eq '&') { return $i + 1; }
            if ($ch eq '|' && $prev eq '|') { return $i + 1; }
            if ($ch eq '?' || $ch eq ':' || $ch eq ',' || $ch eq ';') { return $i + 1; }
            if ($ch eq '=' && $prev =~ /[=!<>]/) { return $i + 1; }
            if ($ch eq '=')                      { return $i + 1; }
        }
        $i--;
    }
    return 0;
}

# A flag test mixed into a larger condition, without its own parentheses:
#   if (p != nullptr && getValidTarget() & xi::TargetType::Enemy)
sub fix_bare_target_and {
    my ($s) = @_;
    my $flag  = qr/xi::TargetType::[A-Za-z0-9_]+/;
    my $rhsre = qr/\s*(?:$flag|\(\s*$flag(?:\s*\|\s*$flag)*\s*\))/;
    for (my $guard = 0; $guard < 200; $guard++) {
        my $changed = 0;
        while ($s =~ /(?<!&)&(?!&)$rhsre/gp) {
            my ($amp, $rhs_end) = ($-[0], $+[0]);
            my $after = substr($s, $rhs_end);
            if ($after =~ /^\s*\)*\s*(?:!=|==)/) { next; }
            my $at  = lhs_start($s, $amp);
            my $lhs = substr($s, $at, $amp - $at);
            my $rhs = substr($s, $amp, $rhs_end - $amp);
            my ($lead, $body) = $lhs =~ /^(\s*)(.*)$/s;
            next if !defined $body || $body eq '';
            my $repl = $lead . '(' . $body . $rhs . ') != xi::TargetType::None';
            substr($s, $at, $rhs_end - $at, $repl);
            $changed = 1;
            last;
        }
        return $s unless $changed;
    }
    die "bare target-type comparison rewrite did not settle\n";
}

sub port {
    my ($s) = @_;
    $s = replace_tokens($s);
    $s = fix_container_casts($s);
    $s = fix_target_zeros($s);
    $s = fix_target_bools($s);
    return $s;
}

for my $path (@ARGV) {
    open my $in, '<:raw', $path or die "open $path: $!";
    local $/;
    my $src = <$in>;
    close $in;
    my $out = port($src);
    if ($out eq $src) {
        print "unchanged $path\n";
        next;
    }
    open my $fh, '>:raw', $path or die "write $path: $!";
    print $fh $out;
    close $fh;
    print "updated $path\n";
}
END_PERL
