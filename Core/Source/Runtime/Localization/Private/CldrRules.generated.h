// Generated file. Do not edit by hand: Rocks.ToolTests cldr-tables --root . --write
// CLDR 49, generator version 1. Source SHA-256:
//   cldr-core/availableLocales.json
//     f96e42e059182a3ae1329f7e5d380442e84753c2a2c12119cc1c5c468ff6f620
//   cldr-core/coverageLevels.json
//     1240d0aec58ef119e7b941ca400b9ee9033dd4813f7dc50ec872b70d194d2dcd
//   cldr-core/supplemental/aliases.json
//     ee30563c98bb6217adebbdc97b0ca7a0ff834973011a6890cddfd83c6250e729
//   cldr-core/supplemental/likelySubtags.json
//     95447c75a7e54f7f9900f696ca96881aa2f6fab26d3c1f897f5f3c2a21e876fb
//   cldr-core/supplemental/numberingSystems.json
//     4ad27e2439638ffb5344772c8d3dc8502c94f3c898b9bf9ce1a2fe092ce082d8
//   cldr-core/supplemental/ordinals.json
//     3d2b2e70009e0d655f459683d1a32a124b13e75438c7ddc084e6597d3b460e6a
//   cldr-core/supplemental/parentLocales.json
//     e6d0da73b9e49dec3d9b94ed0bc16e7704b2efb769b7094c9c238cd654afb191
//   cldr-core/supplemental/plurals.json
//     166cc4c4d7f45a3888c781e4e48974aab40f50bd42e592eacdcc79419f280353
//   cldr-numbers-full/main/*/numbers.json (428 files; SHA-256 of the sorted "name hash" lines)
//     2bfae3bf7d8455d05a37688d238382a799152682669cdb71040ff1025fd12c27
// Cardinal rule sets 39 for 219 keys (2 languages without likely subtags left out),
// ordinal rule sets 28 for 106 keys (0 left out),
// number profiles 60 for 417 keys.
#pragma once

#include <Base/Types.h>
#include <Localization/CultureRules.h>

namespace rocks::detail::cldr {

// clang-format off
// CLDR plural operands of the shown number (UTS #35); e = c = 0 because Rocks has no exponent form.
struct PluralOperands {
    uint64 i;     // integer digits, saturated at the uint64 maximum
    uint64 iLow;  // integer digits modulo 10^18 (every rule divisor divides it)
    uint64 v;     // shown fraction digits
    uint64 w;     // shown fraction digits without trailing zeros
    uint64 f;     // shown fraction digits as a number
    uint64 t;     // shown fraction digits without trailing zeros as a number
    bool integer; // f == 0 (n is an integer)
};

using PluralRule = PluralCategory (*)(const PluralOperands&) noexcept;

struct PluralRuleSet {
    PluralRule rule;
    const PluralCategory* categories;
    uint8 categoryCount;
};

// Sorted by key bytes. The key is the CLDR id in match form (CultureMatchForm).
struct LocaleIndex {
    const char* key;
    uint16 index;
};

// Digits are ten UTF-8 sequences of digitBytes bytes each, zero first.
struct NumberProfile {
    const char* digits;
    uint8 digitBytes;
    uint8 primaryGrouping;
    uint8 secondaryGrouping;
    uint8 minimumGroupingDigits;
    const char* decimal;
    const char* group;
    const char* minus;
    const char* timeSeparator;
    const char* nan;
    const char* infinity;
    const char* percentPrefix;
    const char* percentSuffix;
    uint8 percentPrimaryGrouping;
    uint8 percentSecondaryGrouping;
};

inline constexpr PluralCategory CardinalCategories0[] = {PluralCategory::Other};
inline PluralCategory CardinalRule0(const PluralOperands&) noexcept {
    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories1[] = {PluralCategory::One, PluralCategory::Other};
inline PluralCategory CardinalRule1(const PluralOperands& o) noexcept {
    // n = 1
    if ((o.integer && o.i == 1u)) {
        return PluralCategory::One;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories2[] = {PluralCategory::One, PluralCategory::Other};
inline PluralCategory CardinalRule2(const PluralOperands& o) noexcept {
    // n = 0 .. 1
    if ((o.integer && o.i <= 1u)) {
        return PluralCategory::One;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories3[] = {PluralCategory::One, PluralCategory::Other};
inline PluralCategory CardinalRule3(const PluralOperands& o) noexcept {
    // i = 0 or n = 1
    if (o.i == 0u || (o.integer && o.i == 1u)) {
        return PluralCategory::One;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories4[] = {PluralCategory::Zero, PluralCategory::One, PluralCategory::Two, PluralCategory::Few, PluralCategory::Many, PluralCategory::Other};
inline PluralCategory CardinalRule4(const PluralOperands& o) noexcept {
    // n = 0
    if ((o.integer && o.i == 0u)) {
        return PluralCategory::Zero;
    }

    // n = 1
    if ((o.integer && o.i == 1u)) {
        return PluralCategory::One;
    }

    // n = 2
    if ((o.integer && o.i == 2u)) {
        return PluralCategory::Two;
    }

    // n % 100 = 3 .. 10
    if ((o.integer && (o.iLow % 100u >= 3u && o.iLow % 100u <= 10u))) {
        return PluralCategory::Few;
    }

    // n % 100 = 11 .. 99
    if ((o.integer && (o.iLow % 100u >= 11u && o.iLow % 100u <= 99u))) {
        return PluralCategory::Many;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories5[] = {PluralCategory::One, PluralCategory::Other};
inline PluralCategory CardinalRule5(const PluralOperands& o) noexcept {
    // i = 1 and v = 0
    if ((o.i == 1u && o.v == 0u)) {
        return PluralCategory::One;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories6[] = {PluralCategory::One, PluralCategory::Few, PluralCategory::Many, PluralCategory::Other};
inline PluralCategory CardinalRule6(const PluralOperands& o) noexcept {
    // n % 10 = 1 and n % 100 != 11
    if (((o.integer && o.iLow % 10u == 1u) && !(o.integer && o.iLow % 100u == 11u))) {
        return PluralCategory::One;
    }

    // n % 10 = 2 .. 4 and n % 100 != 12 .. 14
    if (((o.integer && (o.iLow % 10u >= 2u && o.iLow % 10u <= 4u)) && !(o.integer && (o.iLow % 100u >= 12u && o.iLow % 100u <= 14u)))) {
        return PluralCategory::Few;
    }

    // n % 10 = 0 or n % 10 = 5 .. 9 or n % 100 = 11 .. 14
    if ((o.integer && o.iLow % 10u == 0u) || (o.integer && (o.iLow % 10u >= 5u && o.iLow % 10u <= 9u)) || (o.integer && (o.iLow % 100u >= 11u && o.iLow % 100u <= 14u))) {
        return PluralCategory::Many;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories7[] = {PluralCategory::Zero, PluralCategory::One, PluralCategory::Other};
inline PluralCategory CardinalRule7(const PluralOperands& o) noexcept {
    // n = 0
    if ((o.integer && o.i == 0u)) {
        return PluralCategory::Zero;
    }

    // n = 1
    if ((o.integer && o.i == 1u)) {
        return PluralCategory::One;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories8[] = {PluralCategory::One, PluralCategory::Two, PluralCategory::Few, PluralCategory::Many, PluralCategory::Other};
inline PluralCategory CardinalRule8(const PluralOperands& o) noexcept {
    // n % 10 = 1 and n % 100 != 11 , 71 , 91
    if (((o.integer && o.iLow % 10u == 1u) && !(o.integer && (o.iLow % 100u == 11u || o.iLow % 100u == 71u || o.iLow % 100u == 91u)))) {
        return PluralCategory::One;
    }

    // n % 10 = 2 and n % 100 != 12 , 72 , 92
    if (((o.integer && o.iLow % 10u == 2u) && !(o.integer && (o.iLow % 100u == 12u || o.iLow % 100u == 72u || o.iLow % 100u == 92u)))) {
        return PluralCategory::Two;
    }

    // n % 10 = 3 .. 4 , 9 and n % 100 != 10 .. 19 , 70 .. 79 , 90 .. 99
    if (((o.integer && ((o.iLow % 10u >= 3u && o.iLow % 10u <= 4u) || o.iLow % 10u == 9u)) && !(o.integer && ((o.iLow % 100u >= 10u && o.iLow % 100u <= 19u) || (o.iLow % 100u >= 70u && o.iLow % 100u <= 79u) || (o.iLow % 100u >= 90u && o.iLow % 100u <= 99u))))) {
        return PluralCategory::Few;
    }

    // n != 0 and n % 1000000 = 0
    if ((!(o.integer && o.i == 0u) && (o.integer && o.iLow % 1000000u == 0u))) {
        return PluralCategory::Many;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories9[] = {PluralCategory::One, PluralCategory::Few, PluralCategory::Other};
inline PluralCategory CardinalRule9(const PluralOperands& o) noexcept {
    // v = 0 and i % 10 = 1 and i % 100 != 11 or f % 10 = 1 and f % 100 != 11
    if ((o.v == 0u && o.iLow % 10u == 1u && !(o.iLow % 100u == 11u)) || (o.f % 10u == 1u && !(o.f % 100u == 11u))) {
        return PluralCategory::One;
    }

    // v = 0 and i % 10 = 2 .. 4 and i % 100 != 12 .. 14 or f % 10 = 2 .. 4 and f % 100 != 12 .. 14
    if ((o.v == 0u && (o.iLow % 10u >= 2u && o.iLow % 10u <= 4u) && !(o.iLow % 100u >= 12u && o.iLow % 100u <= 14u)) || ((o.f % 10u >= 2u && o.f % 10u <= 4u) && !(o.f % 100u >= 12u && o.f % 100u <= 14u))) {
        return PluralCategory::Few;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories10[] = {PluralCategory::One, PluralCategory::Many, PluralCategory::Other};
inline PluralCategory CardinalRule10(const PluralOperands& o) noexcept {
    // i = 1 and v = 0
    if ((o.i == 1u && o.v == 0u)) {
        return PluralCategory::One;
    }

    // e = 0 and i != 0 and i % 1000000 = 0 and v = 0 or e != 0 .. 5
    if ((!(o.i == 0u) && o.iLow % 1000000u == 0u && o.v == 0u)) {
        return PluralCategory::Many;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories11[] = {PluralCategory::One, PluralCategory::Other};
inline PluralCategory CardinalRule11(const PluralOperands& o) noexcept {
    // v = 0 and i = 1 , 2 , 3 or v = 0 and i % 10 != 4 , 6 , 9 or v != 0 and f % 10 != 4 , 6 , 9
    if ((o.v == 0u && (o.i == 1u || o.i == 2u || o.i == 3u)) || (o.v == 0u && !(o.iLow % 10u == 4u || o.iLow % 10u == 6u || o.iLow % 10u == 9u)) || (!(o.v == 0u) && !(o.f % 10u == 4u || o.f % 10u == 6u || o.f % 10u == 9u))) {
        return PluralCategory::One;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories12[] = {PluralCategory::One, PluralCategory::Few, PluralCategory::Many, PluralCategory::Other};
inline PluralCategory CardinalRule12(const PluralOperands& o) noexcept {
    // i = 1 and v = 0
    if ((o.i == 1u && o.v == 0u)) {
        return PluralCategory::One;
    }

    // i = 2 .. 4 and v = 0
    if (((o.i >= 2u && o.i <= 4u) && o.v == 0u)) {
        return PluralCategory::Few;
    }

    // v != 0
    if (!(o.v == 0u)) {
        return PluralCategory::Many;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories13[] = {PluralCategory::Zero, PluralCategory::One, PluralCategory::Two, PluralCategory::Few, PluralCategory::Many, PluralCategory::Other};
inline PluralCategory CardinalRule13(const PluralOperands& o) noexcept {
    // n = 0
    if ((o.integer && o.i == 0u)) {
        return PluralCategory::Zero;
    }

    // n = 1
    if ((o.integer && o.i == 1u)) {
        return PluralCategory::One;
    }

    // n = 2
    if ((o.integer && o.i == 2u)) {
        return PluralCategory::Two;
    }

    // n = 3
    if ((o.integer && o.i == 3u)) {
        return PluralCategory::Few;
    }

    // n = 6
    if ((o.integer && o.i == 6u)) {
        return PluralCategory::Many;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories14[] = {PluralCategory::One, PluralCategory::Other};
inline PluralCategory CardinalRule14(const PluralOperands& o) noexcept {
    // n = 1 or t != 0 and i = 0 , 1
    if ((o.integer && o.i == 1u) || (!(o.t == 0u) && (o.i == 0u || o.i == 1u))) {
        return PluralCategory::One;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories15[] = {PluralCategory::One, PluralCategory::Two, PluralCategory::Few, PluralCategory::Other};
inline PluralCategory CardinalRule15(const PluralOperands& o) noexcept {
    // v = 0 and i % 100 = 1 or f % 100 = 1
    if ((o.v == 0u && o.iLow % 100u == 1u) || o.f % 100u == 1u) {
        return PluralCategory::One;
    }

    // v = 0 and i % 100 = 2 or f % 100 = 2
    if ((o.v == 0u && o.iLow % 100u == 2u) || o.f % 100u == 2u) {
        return PluralCategory::Two;
    }

    // v = 0 and i % 100 = 3 .. 4 or f % 100 = 3 .. 4
    if ((o.v == 0u && (o.iLow % 100u >= 3u && o.iLow % 100u <= 4u)) || (o.f % 100u >= 3u && o.f % 100u <= 4u)) {
        return PluralCategory::Few;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories16[] = {PluralCategory::One, PluralCategory::Many, PluralCategory::Other};
inline PluralCategory CardinalRule16(const PluralOperands& o) noexcept {
    // n = 1
    if ((o.integer && o.i == 1u)) {
        return PluralCategory::One;
    }

    // e = 0 and i != 0 and i % 1000000 = 0 and v = 0 or e != 0 .. 5
    if ((!(o.i == 0u) && o.iLow % 1000000u == 0u && o.v == 0u)) {
        return PluralCategory::Many;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories17[] = {PluralCategory::One, PluralCategory::Other};
inline PluralCategory CardinalRule17(const PluralOperands& o) noexcept {
    // i = 0 , 1
    if ((o.i == 0u || o.i == 1u)) {
        return PluralCategory::One;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories18[] = {PluralCategory::One, PluralCategory::Many, PluralCategory::Other};
inline PluralCategory CardinalRule18(const PluralOperands& o) noexcept {
    // i = 0 .. 1
    if (o.i <= 1u) {
        return PluralCategory::One;
    }

    // e = 0 and i != 0 and i % 1000000 = 0 and v = 0 or e != 0 .. 5
    if ((!(o.i == 0u) && o.iLow % 1000000u == 0u && o.v == 0u)) {
        return PluralCategory::Many;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories19[] = {PluralCategory::One, PluralCategory::Two, PluralCategory::Few, PluralCategory::Many, PluralCategory::Other};
inline PluralCategory CardinalRule19(const PluralOperands& o) noexcept {
    // n = 1
    if ((o.integer && o.i == 1u)) {
        return PluralCategory::One;
    }

    // n = 2
    if ((o.integer && o.i == 2u)) {
        return PluralCategory::Two;
    }

    // n = 3 .. 6
    if ((o.integer && (o.i >= 3u && o.i <= 6u))) {
        return PluralCategory::Few;
    }

    // n = 7 .. 10
    if ((o.integer && (o.i >= 7u && o.i <= 10u))) {
        return PluralCategory::Many;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories20[] = {PluralCategory::One, PluralCategory::Two, PluralCategory::Few, PluralCategory::Other};
inline PluralCategory CardinalRule20(const PluralOperands& o) noexcept {
    // n = 1 , 11
    if ((o.integer && (o.i == 1u || o.i == 11u))) {
        return PluralCategory::One;
    }

    // n = 2 , 12
    if ((o.integer && (o.i == 2u || o.i == 12u))) {
        return PluralCategory::Two;
    }

    // n = 3 .. 10 , 13 .. 19
    if ((o.integer && ((o.i >= 3u && o.i <= 10u) || (o.i >= 13u && o.i <= 19u)))) {
        return PluralCategory::Few;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories21[] = {PluralCategory::One, PluralCategory::Two, PluralCategory::Few, PluralCategory::Many, PluralCategory::Other};
inline PluralCategory CardinalRule21(const PluralOperands& o) noexcept {
    // v = 0 and i % 10 = 1
    if ((o.v == 0u && o.iLow % 10u == 1u)) {
        return PluralCategory::One;
    }

    // v = 0 and i % 10 = 2
    if ((o.v == 0u && o.iLow % 10u == 2u)) {
        return PluralCategory::Two;
    }

    // v = 0 and i % 100 = 0 , 20 , 40 , 60 , 80
    if ((o.v == 0u && (o.iLow % 100u == 0u || o.iLow % 100u == 20u || o.iLow % 100u == 40u || o.iLow % 100u == 60u || o.iLow % 100u == 80u))) {
        return PluralCategory::Few;
    }

    // v != 0
    if (!(o.v == 0u)) {
        return PluralCategory::Many;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories22[] = {PluralCategory::One, PluralCategory::Two, PluralCategory::Other};
inline PluralCategory CardinalRule22(const PluralOperands& o) noexcept {
    // i = 1 and v = 0 or i = 0 and v != 0
    if ((o.i == 1u && o.v == 0u) || (o.i == 0u && !(o.v == 0u))) {
        return PluralCategory::One;
    }

    // i = 2 and v = 0
    if ((o.i == 2u && o.v == 0u)) {
        return PluralCategory::Two;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories23[] = {PluralCategory::One, PluralCategory::Other};
inline PluralCategory CardinalRule23(const PluralOperands& o) noexcept {
    // t = 0 and i % 10 = 1 and i % 100 != 11 or t % 10 = 1 and t % 100 != 11
    if ((o.t == 0u && o.iLow % 10u == 1u && !(o.iLow % 100u == 11u)) || (o.t % 10u == 1u && !(o.t % 100u == 11u))) {
        return PluralCategory::One;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories24[] = {PluralCategory::One, PluralCategory::Two, PluralCategory::Other};
inline PluralCategory CardinalRule24(const PluralOperands& o) noexcept {
    // n = 1
    if ((o.integer && o.i == 1u)) {
        return PluralCategory::One;
    }

    // n = 2
    if ((o.integer && o.i == 2u)) {
        return PluralCategory::Two;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories25[] = {PluralCategory::Zero, PluralCategory::One, PluralCategory::Two, PluralCategory::Few, PluralCategory::Many, PluralCategory::Other};
inline PluralCategory CardinalRule25(const PluralOperands& o) noexcept {
    // n = 0
    if ((o.integer && o.i == 0u)) {
        return PluralCategory::Zero;
    }

    // n = 1
    if ((o.integer && o.i == 1u)) {
        return PluralCategory::One;
    }

    // n % 100 = 2 , 22 , 42 , 62 , 82 or n % 1000 = 0 and n % 100000 = 1000 .. 20000 , 40000 , 60000 , 80000 or n != 0 and n % 1000000 = 100000
    if ((o.integer && (o.iLow % 100u == 2u || o.iLow % 100u == 22u || o.iLow % 100u == 42u || o.iLow % 100u == 62u || o.iLow % 100u == 82u)) || ((o.integer && o.iLow % 1000u == 0u) && (o.integer && ((o.iLow % 100000u >= 1000u && o.iLow % 100000u <= 20000u) || o.iLow % 100000u == 40000u || o.iLow % 100000u == 60000u || o.iLow % 100000u == 80000u))) || (!(o.integer && o.i == 0u) && (o.integer && o.iLow % 1000000u == 100000u))) {
        return PluralCategory::Two;
    }

    // n % 100 = 3 , 23 , 43 , 63 , 83
    if ((o.integer && (o.iLow % 100u == 3u || o.iLow % 100u == 23u || o.iLow % 100u == 43u || o.iLow % 100u == 63u || o.iLow % 100u == 83u))) {
        return PluralCategory::Few;
    }

    // n != 1 and n % 100 = 1 , 21 , 41 , 61 , 81
    if ((!(o.integer && o.i == 1u) && (o.integer && (o.iLow % 100u == 1u || o.iLow % 100u == 21u || o.iLow % 100u == 41u || o.iLow % 100u == 61u || o.iLow % 100u == 81u)))) {
        return PluralCategory::Many;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories26[] = {PluralCategory::Zero, PluralCategory::One, PluralCategory::Other};
inline PluralCategory CardinalRule26(const PluralOperands& o) noexcept {
    // n = 0
    if ((o.integer && o.i == 0u)) {
        return PluralCategory::Zero;
    }

    // i = 0 , 1 and n != 0
    if (((o.i == 0u || o.i == 1u) && !(o.integer && o.i == 0u))) {
        return PluralCategory::One;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories27[] = {PluralCategory::One, PluralCategory::Few, PluralCategory::Many, PluralCategory::Other};
inline PluralCategory CardinalRule27(const PluralOperands& o) noexcept {
    // n % 10 = 1 and n % 100 != 11 .. 19
    if (((o.integer && o.iLow % 10u == 1u) && !(o.integer && (o.iLow % 100u >= 11u && o.iLow % 100u <= 19u)))) {
        return PluralCategory::One;
    }

    // n % 10 = 2 .. 9 and n % 100 != 11 .. 19
    if (((o.integer && (o.iLow % 10u >= 2u && o.iLow % 10u <= 9u)) && !(o.integer && (o.iLow % 100u >= 11u && o.iLow % 100u <= 19u)))) {
        return PluralCategory::Few;
    }

    // f != 0
    if (!(o.f == 0u)) {
        return PluralCategory::Many;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories28[] = {PluralCategory::Zero, PluralCategory::One, PluralCategory::Other};
inline PluralCategory CardinalRule28(const PluralOperands& o) noexcept {
    // n % 10 = 0 or n % 100 = 11 .. 19 or v = 2 and f % 100 = 11 .. 19
    if ((o.integer && o.iLow % 10u == 0u) || (o.integer && (o.iLow % 100u >= 11u && o.iLow % 100u <= 19u)) || (o.v == 2u && (o.f % 100u >= 11u && o.f % 100u <= 19u))) {
        return PluralCategory::Zero;
    }

    // n % 10 = 1 and n % 100 != 11 or v = 2 and f % 10 = 1 and f % 100 != 11 or v != 2 and f % 10 = 1
    if (((o.integer && o.iLow % 10u == 1u) && !(o.integer && o.iLow % 100u == 11u)) || (o.v == 2u && o.f % 10u == 1u && !(o.f % 100u == 11u)) || (!(o.v == 2u) && o.f % 10u == 1u)) {
        return PluralCategory::One;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories29[] = {PluralCategory::One, PluralCategory::Other};
inline PluralCategory CardinalRule29(const PluralOperands& o) noexcept {
    // v = 0 and i % 10 = 1 and i % 100 != 11 or f % 10 = 1 and f % 100 != 11
    if ((o.v == 0u && o.iLow % 10u == 1u && !(o.iLow % 100u == 11u)) || (o.f % 10u == 1u && !(o.f % 100u == 11u))) {
        return PluralCategory::One;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories30[] = {PluralCategory::One, PluralCategory::Few, PluralCategory::Other};
inline PluralCategory CardinalRule30(const PluralOperands& o) noexcept {
    // i = 1 and v = 0
    if ((o.i == 1u && o.v == 0u)) {
        return PluralCategory::One;
    }

    // v != 0 or n = 0 or n != 1 and n % 100 = 1 .. 19
    if (!(o.v == 0u) || (o.integer && o.i == 0u) || (!(o.integer && o.i == 1u) && (o.integer && (o.iLow % 100u >= 1u && o.iLow % 100u <= 19u)))) {
        return PluralCategory::Few;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories31[] = {PluralCategory::One, PluralCategory::Two, PluralCategory::Few, PluralCategory::Many, PluralCategory::Other};
inline PluralCategory CardinalRule31(const PluralOperands& o) noexcept {
    // n = 1
    if ((o.integer && o.i == 1u)) {
        return PluralCategory::One;
    }

    // n = 2
    if ((o.integer && o.i == 2u)) {
        return PluralCategory::Two;
    }

    // n = 0 or n % 100 = 3 .. 10
    if ((o.integer && o.i == 0u) || (o.integer && (o.iLow % 100u >= 3u && o.iLow % 100u <= 10u))) {
        return PluralCategory::Few;
    }

    // n % 100 = 11 .. 19
    if ((o.integer && (o.iLow % 100u >= 11u && o.iLow % 100u <= 19u))) {
        return PluralCategory::Many;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories32[] = {PluralCategory::One, PluralCategory::Few, PluralCategory::Many, PluralCategory::Other};
inline PluralCategory CardinalRule32(const PluralOperands& o) noexcept {
    // i = 1 and v = 0
    if ((o.i == 1u && o.v == 0u)) {
        return PluralCategory::One;
    }

    // v = 0 and i % 10 = 2 .. 4 and i % 100 != 12 .. 14
    if ((o.v == 0u && (o.iLow % 10u >= 2u && o.iLow % 10u <= 4u) && !(o.iLow % 100u >= 12u && o.iLow % 100u <= 14u))) {
        return PluralCategory::Few;
    }

    // v = 0 and i != 1 and i % 10 = 0 .. 1 or v = 0 and i % 10 = 5 .. 9 or v = 0 and i % 100 = 12 .. 14
    if ((o.v == 0u && !(o.i == 1u) && o.iLow % 10u <= 1u) || (o.v == 0u && (o.iLow % 10u >= 5u && o.iLow % 10u <= 9u)) || (o.v == 0u && (o.iLow % 100u >= 12u && o.iLow % 100u <= 14u))) {
        return PluralCategory::Many;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories33[] = {PluralCategory::One, PluralCategory::Few, PluralCategory::Many, PluralCategory::Other};
inline PluralCategory CardinalRule33(const PluralOperands& o) noexcept {
    // v = 0 and i % 10 = 1 and i % 100 != 11
    if ((o.v == 0u && o.iLow % 10u == 1u && !(o.iLow % 100u == 11u))) {
        return PluralCategory::One;
    }

    // v = 0 and i % 10 = 2 .. 4 and i % 100 != 12 .. 14
    if ((o.v == 0u && (o.iLow % 10u >= 2u && o.iLow % 10u <= 4u) && !(o.iLow % 100u >= 12u && o.iLow % 100u <= 14u))) {
        return PluralCategory::Few;
    }

    // v = 0 and i % 10 = 0 or v = 0 and i % 10 = 5 .. 9 or v = 0 and i % 100 = 11 .. 14
    if ((o.v == 0u && o.iLow % 10u == 0u) || (o.v == 0u && (o.iLow % 10u >= 5u && o.iLow % 10u <= 9u)) || (o.v == 0u && (o.iLow % 100u >= 11u && o.iLow % 100u <= 14u))) {
        return PluralCategory::Many;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories34[] = {PluralCategory::One, PluralCategory::Two, PluralCategory::Few, PluralCategory::Many, PluralCategory::Other};
inline PluralCategory CardinalRule34(const PluralOperands& o) noexcept {
    // n % 10 = 1 and n % 100 != 11
    if (((o.integer && o.iLow % 10u == 1u) && !(o.integer && o.iLow % 100u == 11u))) {
        return PluralCategory::One;
    }

    // n = 2
    if ((o.integer && o.i == 2u)) {
        return PluralCategory::Two;
    }

    // n != 2 and n % 10 = 2 .. 9 and n % 100 != 11 .. 19
    if ((!(o.integer && o.i == 2u) && (o.integer && (o.iLow % 10u >= 2u && o.iLow % 10u <= 9u)) && !(o.integer && (o.iLow % 100u >= 11u && o.iLow % 100u <= 19u)))) {
        return PluralCategory::Few;
    }

    // f != 0
    if (!(o.f == 0u)) {
        return PluralCategory::Many;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories35[] = {PluralCategory::One, PluralCategory::Few, PluralCategory::Other};
inline PluralCategory CardinalRule35(const PluralOperands& o) noexcept {
    // i = 0 or n = 1
    if (o.i == 0u || (o.integer && o.i == 1u)) {
        return PluralCategory::One;
    }

    // n = 2 .. 10
    if ((o.integer && (o.i >= 2u && o.i <= 10u))) {
        return PluralCategory::Few;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories36[] = {PluralCategory::One, PluralCategory::Other};
inline PluralCategory CardinalRule36(const PluralOperands& o) noexcept {
    // n = 0 , 1 or i = 0 and f = 1
    if ((o.integer && (o.i == 0u || o.i == 1u)) || (o.i == 0u && o.f == 1u)) {
        return PluralCategory::One;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories37[] = {PluralCategory::One, PluralCategory::Two, PluralCategory::Few, PluralCategory::Other};
inline PluralCategory CardinalRule37(const PluralOperands& o) noexcept {
    // v = 0 and i % 100 = 1
    if ((o.v == 0u && o.iLow % 100u == 1u)) {
        return PluralCategory::One;
    }

    // v = 0 and i % 100 = 2
    if ((o.v == 0u && o.iLow % 100u == 2u)) {
        return PluralCategory::Two;
    }

    // v = 0 and i % 100 = 3 .. 4 or v != 0
    if ((o.v == 0u && (o.iLow % 100u >= 3u && o.iLow % 100u <= 4u)) || !(o.v == 0u)) {
        return PluralCategory::Few;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory CardinalCategories38[] = {PluralCategory::One, PluralCategory::Other};
inline PluralCategory CardinalRule38(const PluralOperands& o) noexcept {
    // n = 0 .. 1 or n = 11 .. 99
    if ((o.integer && o.i <= 1u) || (o.integer && (o.i >= 11u && o.i <= 99u))) {
        return PluralCategory::One;
    }

    return PluralCategory::Other;
}

inline constexpr PluralRuleSet CardinalRuleSets[] = {
    {CardinalRule0, CardinalCategories0, 1},
    {CardinalRule1, CardinalCategories1, 2},
    {CardinalRule2, CardinalCategories2, 2},
    {CardinalRule3, CardinalCategories3, 2},
    {CardinalRule4, CardinalCategories4, 6},
    {CardinalRule5, CardinalCategories5, 2},
    {CardinalRule6, CardinalCategories6, 4},
    {CardinalRule7, CardinalCategories7, 3},
    {CardinalRule8, CardinalCategories8, 5},
    {CardinalRule9, CardinalCategories9, 3},
    {CardinalRule10, CardinalCategories10, 3},
    {CardinalRule11, CardinalCategories11, 2},
    {CardinalRule12, CardinalCategories12, 4},
    {CardinalRule13, CardinalCategories13, 6},
    {CardinalRule14, CardinalCategories14, 2},
    {CardinalRule15, CardinalCategories15, 4},
    {CardinalRule16, CardinalCategories16, 3},
    {CardinalRule17, CardinalCategories17, 2},
    {CardinalRule18, CardinalCategories18, 3},
    {CardinalRule19, CardinalCategories19, 5},
    {CardinalRule20, CardinalCategories20, 4},
    {CardinalRule21, CardinalCategories21, 5},
    {CardinalRule22, CardinalCategories22, 3},
    {CardinalRule23, CardinalCategories23, 2},
    {CardinalRule24, CardinalCategories24, 3},
    {CardinalRule25, CardinalCategories25, 6},
    {CardinalRule26, CardinalCategories26, 3},
    {CardinalRule27, CardinalCategories27, 4},
    {CardinalRule28, CardinalCategories28, 3},
    {CardinalRule29, CardinalCategories29, 2},
    {CardinalRule30, CardinalCategories30, 3},
    {CardinalRule31, CardinalCategories31, 5},
    {CardinalRule32, CardinalCategories32, 4},
    {CardinalRule33, CardinalCategories33, 4},
    {CardinalRule34, CardinalCategories34, 5},
    {CardinalRule35, CardinalCategories35, 3},
    {CardinalRule36, CardinalCategories36, 2},
    {CardinalRule37, CardinalCategories37, 4},
    {CardinalRule38, CardinalCategories38, 2},
};
inline constexpr usize CardinalRuleSetsCount = 39;

inline constexpr PluralCategory OrdinalCategories0[] = {PluralCategory::Other};
inline PluralCategory OrdinalRule0(const PluralOperands&) noexcept {
    return PluralCategory::Other;
}

inline constexpr PluralCategory OrdinalCategories1[] = {PluralCategory::Few, PluralCategory::Other};
inline PluralCategory OrdinalRule1(const PluralOperands& o) noexcept {
    // i % 100 = 2 .. 19
    if ((o.iLow % 100u >= 2u && o.iLow % 100u <= 19u)) {
        return PluralCategory::Few;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory OrdinalCategories2[] = {PluralCategory::One, PluralCategory::Two, PluralCategory::Few, PluralCategory::Many, PluralCategory::Other};
inline PluralCategory OrdinalRule2(const PluralOperands& o) noexcept {
    // n = 1 , 5 , 7 , 8 , 9 , 10
    if ((o.integer && (o.i == 1u || o.i == 5u || o.i == 7u || o.i == 8u || o.i == 9u || o.i == 10u))) {
        return PluralCategory::One;
    }

    // n = 2 , 3
    if ((o.integer && (o.i == 2u || o.i == 3u))) {
        return PluralCategory::Two;
    }

    // n = 4
    if ((o.integer && o.i == 4u)) {
        return PluralCategory::Few;
    }

    // n = 6
    if ((o.integer && o.i == 6u)) {
        return PluralCategory::Many;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory OrdinalCategories3[] = {PluralCategory::One, PluralCategory::Few, PluralCategory::Many, PluralCategory::Other};
inline PluralCategory OrdinalRule3(const PluralOperands& o) noexcept {
    // i % 10 = 1 , 2 , 5 , 7 , 8 or i % 100 = 20 , 50 , 70 , 80
    if ((o.iLow % 10u == 1u || o.iLow % 10u == 2u || o.iLow % 10u == 5u || o.iLow % 10u == 7u || o.iLow % 10u == 8u) || (o.iLow % 100u == 20u || o.iLow % 100u == 50u || o.iLow % 100u == 70u || o.iLow % 100u == 80u)) {
        return PluralCategory::One;
    }

    // i % 10 = 3 , 4 or i % 1000 = 100 , 200 , 300 , 400 , 500 , 600 , 700 , 800 , 900
    if ((o.iLow % 10u == 3u || o.iLow % 10u == 4u) || (o.iLow % 1000u == 100u || o.iLow % 1000u == 200u || o.iLow % 1000u == 300u || o.iLow % 1000u == 400u || o.iLow % 1000u == 500u || o.iLow % 1000u == 600u || o.iLow % 1000u == 700u || o.iLow % 1000u == 800u || o.iLow % 1000u == 900u)) {
        return PluralCategory::Few;
    }

    // i = 0 or i % 10 = 6 or i % 100 = 40 , 60 , 90
    if (o.i == 0u || o.iLow % 10u == 6u || (o.iLow % 100u == 40u || o.iLow % 100u == 60u || o.iLow % 100u == 90u)) {
        return PluralCategory::Many;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory OrdinalCategories4[] = {PluralCategory::One, PluralCategory::Other};
inline PluralCategory OrdinalRule4(const PluralOperands& o) noexcept {
    // n = 1
    if ((o.integer && o.i == 1u)) {
        return PluralCategory::One;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory OrdinalCategories5[] = {PluralCategory::Few, PluralCategory::Other};
inline PluralCategory OrdinalRule5(const PluralOperands& o) noexcept {
    // n % 10 = 2 , 3 and n % 100 != 12 , 13
    if (((o.integer && (o.iLow % 10u == 2u || o.iLow % 10u == 3u)) && !(o.integer && (o.iLow % 100u == 12u || o.iLow % 100u == 13u)))) {
        return PluralCategory::Few;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory OrdinalCategories6[] = {PluralCategory::One, PluralCategory::Two, PluralCategory::Few, PluralCategory::Other};
inline PluralCategory OrdinalRule6(const PluralOperands& o) noexcept {
    // i % 10 = 1 and i % 100 != 11
    if ((o.iLow % 10u == 1u && !(o.iLow % 100u == 11u))) {
        return PluralCategory::One;
    }

    // i % 10 = 2 and i % 100 != 12
    if ((o.iLow % 10u == 2u && !(o.iLow % 100u == 12u))) {
        return PluralCategory::Two;
    }

    // i % 10 = 3 , 4 and i % 100 != 13 , 14
    if (((o.iLow % 10u == 3u || o.iLow % 10u == 4u) && !(o.iLow % 100u == 13u || o.iLow % 100u == 14u))) {
        return PluralCategory::Few;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory OrdinalCategories7[] = {PluralCategory::Zero, PluralCategory::One, PluralCategory::Few, PluralCategory::Other};
inline PluralCategory OrdinalRule7(const PluralOperands& o) noexcept {
    // i = 0
    if (o.i == 0u) {
        return PluralCategory::Zero;
    }

    // i = 1
    if (o.i == 1u) {
        return PluralCategory::One;
    }

    // i = 2 , 3 , 4 , 5 , 6
    if ((o.i == 2u || o.i == 3u || o.i == 4u || o.i == 5u || o.i == 6u)) {
        return PluralCategory::Few;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory OrdinalCategories8[] = {PluralCategory::One, PluralCategory::Two, PluralCategory::Few, PluralCategory::Other};
inline PluralCategory OrdinalRule8(const PluralOperands& o) noexcept {
    // n = 1 , 3
    if ((o.integer && (o.i == 1u || o.i == 3u))) {
        return PluralCategory::One;
    }

    // n = 2
    if ((o.integer && o.i == 2u)) {
        return PluralCategory::Two;
    }

    // n = 4
    if ((o.integer && o.i == 4u)) {
        return PluralCategory::Few;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory OrdinalCategories9[] = {PluralCategory::Zero, PluralCategory::One, PluralCategory::Two, PluralCategory::Few, PluralCategory::Many, PluralCategory::Other};
inline PluralCategory OrdinalRule9(const PluralOperands& o) noexcept {
    // n = 0 , 7 , 8 , 9
    if ((o.integer && (o.i == 0u || o.i == 7u || o.i == 8u || o.i == 9u))) {
        return PluralCategory::Zero;
    }

    // n = 1
    if ((o.integer && o.i == 1u)) {
        return PluralCategory::One;
    }

    // n = 2
    if ((o.integer && o.i == 2u)) {
        return PluralCategory::Two;
    }

    // n = 3 , 4
    if ((o.integer && (o.i == 3u || o.i == 4u))) {
        return PluralCategory::Few;
    }

    // n = 5 , 6
    if ((o.integer && (o.i == 5u || o.i == 6u))) {
        return PluralCategory::Many;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory OrdinalCategories10[] = {PluralCategory::One, PluralCategory::Two, PluralCategory::Few, PluralCategory::Other};
inline PluralCategory OrdinalRule10(const PluralOperands& o) noexcept {
    // n % 10 = 1 and n % 100 != 11
    if (((o.integer && o.iLow % 10u == 1u) && !(o.integer && o.iLow % 100u == 11u))) {
        return PluralCategory::One;
    }

    // n % 10 = 2 and n % 100 != 12
    if (((o.integer && o.iLow % 10u == 2u) && !(o.integer && o.iLow % 100u == 12u))) {
        return PluralCategory::Two;
    }

    // n % 10 = 3 and n % 100 != 13
    if (((o.integer && o.iLow % 10u == 3u) && !(o.integer && o.iLow % 100u == 13u))) {
        return PluralCategory::Few;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory OrdinalCategories11[] = {PluralCategory::One, PluralCategory::Other};
inline PluralCategory OrdinalRule11(const PluralOperands& o) noexcept {
    // n % 10 = 1 , 3 and n % 100 != 11
    if (((o.integer && (o.iLow % 10u == 1u || o.iLow % 10u == 3u)) && !(o.integer && o.iLow % 100u == 11u))) {
        return PluralCategory::One;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory OrdinalCategories12[] = {PluralCategory::One, PluralCategory::Two, PluralCategory::Few, PluralCategory::Other};
inline PluralCategory OrdinalRule12(const PluralOperands& o) noexcept {
    // n = 1 , 11
    if ((o.integer && (o.i == 1u || o.i == 11u))) {
        return PluralCategory::One;
    }

    // n = 2 , 12
    if ((o.integer && (o.i == 2u || o.i == 12u))) {
        return PluralCategory::Two;
    }

    // n = 3 , 13
    if ((o.integer && (o.i == 3u || o.i == 13u))) {
        return PluralCategory::Few;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory OrdinalCategories13[] = {PluralCategory::One, PluralCategory::Two, PluralCategory::Few, PluralCategory::Many, PluralCategory::Other};
inline PluralCategory OrdinalRule13(const PluralOperands& o) noexcept {
    // n = 1
    if ((o.integer && o.i == 1u)) {
        return PluralCategory::One;
    }

    // n = 2 , 3
    if ((o.integer && (o.i == 2u || o.i == 3u))) {
        return PluralCategory::Two;
    }

    // n = 4
    if ((o.integer && o.i == 4u)) {
        return PluralCategory::Few;
    }

    // n = 6
    if ((o.integer && o.i == 6u)) {
        return PluralCategory::Many;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory OrdinalCategories14[] = {PluralCategory::One, PluralCategory::Other};
inline PluralCategory OrdinalRule14(const PluralOperands& o) noexcept {
    // n = 1 , 5
    if ((o.integer && (o.i == 1u || o.i == 5u))) {
        return PluralCategory::One;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory OrdinalCategories15[] = {PluralCategory::Many, PluralCategory::Other};
inline PluralCategory OrdinalRule15(const PluralOperands& o) noexcept {
    // n = 11 , 8 , 80 , 800
    if ((o.integer && (o.i == 11u || o.i == 8u || o.i == 80u || o.i == 800u))) {
        return PluralCategory::Many;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory OrdinalCategories16[] = {PluralCategory::One, PluralCategory::Many, PluralCategory::Other};
inline PluralCategory OrdinalRule16(const PluralOperands& o) noexcept {
    // i = 1
    if (o.i == 1u) {
        return PluralCategory::One;
    }

    // i = 0 or i % 100 = 2 .. 20 , 40 , 60 , 80
    if (o.i == 0u || ((o.iLow % 100u >= 2u && o.iLow % 100u <= 20u) || o.iLow % 100u == 40u || o.iLow % 100u == 60u || o.iLow % 100u == 80u)) {
        return PluralCategory::Many;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory OrdinalCategories17[] = {PluralCategory::Many, PluralCategory::Other};
inline PluralCategory OrdinalRule17(const PluralOperands& o) noexcept {
    // n % 10 = 6 or n % 10 = 9 or n % 10 = 0 and n != 0
    if ((o.integer && o.iLow % 10u == 6u) || (o.integer && o.iLow % 10u == 9u) || ((o.integer && o.iLow % 10u == 0u) && !(o.integer && o.i == 0u))) {
        return PluralCategory::Many;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory OrdinalCategories18[] = {PluralCategory::One, PluralCategory::Two, PluralCategory::Few, PluralCategory::Other};
inline PluralCategory OrdinalRule18(const PluralOperands& o) noexcept {
    // n = 1
    if ((o.integer && o.i == 1u)) {
        return PluralCategory::One;
    }

    // n = 2 , 3
    if ((o.integer && (o.i == 2u || o.i == 3u))) {
        return PluralCategory::Two;
    }

    // n = 4
    if ((o.integer && o.i == 4u)) {
        return PluralCategory::Few;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory OrdinalCategories19[] = {PluralCategory::One, PluralCategory::Many, PluralCategory::Other};
inline PluralCategory OrdinalRule19(const PluralOperands& o) noexcept {
    // n = 1 .. 4 or n % 100 = 1 .. 4 , 21 .. 24 , 41 .. 44 , 61 .. 64 , 81 .. 84
    if ((o.integer && (o.i >= 1u && o.i <= 4u)) || (o.integer && ((o.iLow % 100u >= 1u && o.iLow % 100u <= 4u) || (o.iLow % 100u >= 21u && o.iLow % 100u <= 24u) || (o.iLow % 100u >= 41u && o.iLow % 100u <= 44u) || (o.iLow % 100u >= 61u && o.iLow % 100u <= 64u) || (o.iLow % 100u >= 81u && o.iLow % 100u <= 84u)))) {
        return PluralCategory::One;
    }

    // n = 5 or n % 100 = 5
    if ((o.integer && o.i == 5u) || (o.integer && o.iLow % 100u == 5u)) {
        return PluralCategory::Many;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory OrdinalCategories20[] = {PluralCategory::Many, PluralCategory::Other};
inline PluralCategory OrdinalRule20(const PluralOperands& o) noexcept {
    // n = 11 , 8 , 80 .. 89 , 800 .. 899
    if ((o.integer && (o.i == 11u || o.i == 8u || (o.i >= 80u && o.i <= 89u) || (o.i >= 800u && o.i <= 899u)))) {
        return PluralCategory::Many;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory OrdinalCategories21[] = {PluralCategory::One, PluralCategory::Two, PluralCategory::Many, PluralCategory::Other};
inline PluralCategory OrdinalRule21(const PluralOperands& o) noexcept {
    // i % 10 = 1 and i % 100 != 11
    if ((o.iLow % 10u == 1u && !(o.iLow % 100u == 11u))) {
        return PluralCategory::One;
    }

    // i % 10 = 2 and i % 100 != 12
    if ((o.iLow % 10u == 2u && !(o.iLow % 100u == 12u))) {
        return PluralCategory::Two;
    }

    // i % 10 = 7 , 8 and i % 100 != 17 , 18
    if (((o.iLow % 10u == 7u || o.iLow % 10u == 8u) && !(o.iLow % 100u == 17u || o.iLow % 100u == 18u))) {
        return PluralCategory::Many;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory OrdinalCategories22[] = {PluralCategory::One, PluralCategory::Other};
inline PluralCategory OrdinalRule22(const PluralOperands& o) noexcept {
    // n = 1 .. 4
    if ((o.integer && (o.i >= 1u && o.i <= 4u))) {
        return PluralCategory::One;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory OrdinalCategories23[] = {PluralCategory::One, PluralCategory::Two, PluralCategory::Few, PluralCategory::Many, PluralCategory::Other};
inline PluralCategory OrdinalRule23(const PluralOperands& o) noexcept {
    // n = 1 , 5 , 7 .. 9
    if ((o.integer && (o.i == 1u || o.i == 5u || (o.i >= 7u && o.i <= 9u)))) {
        return PluralCategory::One;
    }

    // n = 2 , 3
    if ((o.integer && (o.i == 2u || o.i == 3u))) {
        return PluralCategory::Two;
    }

    // n = 4
    if ((o.integer && o.i == 4u)) {
        return PluralCategory::Few;
    }

    // n = 6
    if ((o.integer && o.i == 6u)) {
        return PluralCategory::Many;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory OrdinalCategories24[] = {PluralCategory::One, PluralCategory::Many, PluralCategory::Other};
inline PluralCategory OrdinalRule24(const PluralOperands& o) noexcept {
    // n = 1
    if ((o.integer && o.i == 1u)) {
        return PluralCategory::One;
    }

    // n % 10 = 4 and n % 100 != 14
    if (((o.integer && o.iLow % 10u == 4u) && !(o.integer && o.iLow % 100u == 14u))) {
        return PluralCategory::Many;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory OrdinalCategories25[] = {PluralCategory::One, PluralCategory::Other};
inline PluralCategory OrdinalRule25(const PluralOperands& o) noexcept {
    // n % 10 = 1 , 2 and n % 100 != 11 , 12
    if (((o.integer && (o.iLow % 10u == 1u || o.iLow % 10u == 2u)) && !(o.integer && (o.iLow % 100u == 11u || o.iLow % 100u == 12u)))) {
        return PluralCategory::One;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory OrdinalCategories26[] = {PluralCategory::Few, PluralCategory::Other};
inline PluralCategory OrdinalRule26(const PluralOperands& o) noexcept {
    // n % 10 = 6 , 9 or n = 10
    if ((o.integer && (o.iLow % 10u == 6u || o.iLow % 10u == 9u)) || (o.integer && o.i == 10u)) {
        return PluralCategory::Few;
    }

    return PluralCategory::Other;
}

inline constexpr PluralCategory OrdinalCategories27[] = {PluralCategory::Few, PluralCategory::Other};
inline PluralCategory OrdinalRule27(const PluralOperands& o) noexcept {
    // n % 10 = 3 and n % 100 != 13
    if (((o.integer && o.iLow % 10u == 3u) && !(o.integer && o.iLow % 100u == 13u))) {
        return PluralCategory::Few;
    }

    return PluralCategory::Other;
}

inline constexpr PluralRuleSet OrdinalRuleSets[] = {
    {OrdinalRule0, OrdinalCategories0, 1},
    {OrdinalRule1, OrdinalCategories1, 2},
    {OrdinalRule2, OrdinalCategories2, 5},
    {OrdinalRule3, OrdinalCategories3, 4},
    {OrdinalRule4, OrdinalCategories4, 2},
    {OrdinalRule5, OrdinalCategories5, 2},
    {OrdinalRule6, OrdinalCategories6, 4},
    {OrdinalRule7, OrdinalCategories7, 4},
    {OrdinalRule8, OrdinalCategories8, 4},
    {OrdinalRule9, OrdinalCategories9, 6},
    {OrdinalRule10, OrdinalCategories10, 4},
    {OrdinalRule11, OrdinalCategories11, 2},
    {OrdinalRule12, OrdinalCategories12, 4},
    {OrdinalRule13, OrdinalCategories13, 5},
    {OrdinalRule14, OrdinalCategories14, 2},
    {OrdinalRule15, OrdinalCategories15, 2},
    {OrdinalRule16, OrdinalCategories16, 3},
    {OrdinalRule17, OrdinalCategories17, 2},
    {OrdinalRule18, OrdinalCategories18, 4},
    {OrdinalRule19, OrdinalCategories19, 3},
    {OrdinalRule20, OrdinalCategories20, 2},
    {OrdinalRule21, OrdinalCategories21, 4},
    {OrdinalRule22, OrdinalCategories22, 2},
    {OrdinalRule23, OrdinalCategories23, 5},
    {OrdinalRule24, OrdinalCategories24, 3},
    {OrdinalRule25, OrdinalCategories25, 2},
    {OrdinalRule26, OrdinalCategories26, 2},
    {OrdinalRule27, OrdinalCategories27, 2},
};
inline constexpr usize OrdinalRuleSetsCount = 28;

inline constexpr LocaleIndex CardinalLocales[] = {
    {"af-Latn", 1},
    {"ak-Latn", 2},
    {"am-Ethi", 3},
    {"an-Latn", 1},
    {"ar-Arab", 4},
    {"ars-Arab", 4},
    {"as-Beng", 3},
    {"asa-Latn", 1},
    {"ast-Latn", 5},
    {"az-Latn", 1},
    {"bal-Arab", 1},
    {"be-Cyrl", 6},
    {"bem-Latn", 1},
    {"bez-Latn", 1},
    {"bg-Cyrl", 1},
    {"bho-Deva", 2},
    {"blo-Latn", 7},
    {"bm-Latn", 0},
    {"bn-Beng", 3},
    {"bo-Tibt", 0},
    {"br-Latn", 8},
    {"brx-Deva", 1},
    {"bs-Latn", 9},
    {"ca-Latn", 10},
    {"ce-Cyrl", 1},
    {"ceb-Latn", 11},
    {"cgg-Latn", 1},
    {"chr-Cher", 1},
    {"ckb-Arab", 1},
    {"cs-Latn", 12},
    {"csw-Cans", 2},
    {"cv-Cyrl", 7},
    {"cy-Latn", 13},
    {"da-Latn", 14},
    {"de-Latn", 5},
    {"doi-Deva", 3},
    {"dsb-Latn", 15},
    {"dv-Thaa", 1},
    {"dz-Tibt", 0},
    {"ee-Latn", 1},
    {"el-Grek", 1},
    {"en-Latn", 5},
    {"eo-Latn", 1},
    {"es-Latn", 16},
    {"et-Latn", 5},
    {"eu-Latn", 1},
    {"fa-Arab", 3},
    {"ff-Latn", 17},
    {"fi-Latn", 5},
    {"fil-Latn", 11},
    {"fo-Latn", 1},
    {"fr-Latn", 18},
    {"fur-Latn", 1},
    {"fy-Latn", 5},
    {"ga-Latn", 19},
    {"gd-Latn", 20},
    {"gl-Latn", 10},
    {"gsw-Latn", 1},
    {"gu-Gujr", 3},
    {"guw-Latn", 2},
    {"gv-Latn", 21},
    {"ha-Latn", 1},
    {"haw-Latn", 1},
    {"he-Hebr", 22},
    {"hi-Deva", 3},
    {"hnj-Hmnp", 0},
    {"hr-Latn", 9},
    {"hsb-Latn", 15},
    {"hu-Latn", 1},
    {"hy-Armn", 17},
    {"ia-Latn", 5},
    {"id-Latn", 0},
    {"ie-Latn", 5},
    {"ig-Latn", 0},
    {"ii-Yiii", 0},
    {"io-Latn", 5},
    {"is-Latn", 23},
    {"it-Latn", 10},
    {"iu-Cans", 24},
    {"ja-Jpan", 0},
    {"jbo-Latn", 0},
    {"jgo-Latn", 1},
    {"jmc-Latn", 1},
    {"jv-Latn", 0},
    {"ka-Geor", 1},
    {"kab-Latn", 17},
    {"kaj-Latn", 1},
    {"kcg-Latn", 1},
    {"kde-Latn", 0},
    {"kea-Latn", 0},
    {"kk-Cyrl", 1},
    {"kkj-Latn", 1},
    {"kl-Latn", 1},
    {"km-Khmr", 0},
    {"kn-Knda", 3},
    {"ko-Kore", 0},
    {"kok-Deva", 3},
    {"kok-Latn", 3},
    {"ks-Arab", 1},
    {"ksb-Latn", 1},
    {"ksh-Latn", 7},
    {"ku-Latn", 1},
    {"kw-Latn", 25},
    {"ky-Cyrl", 1},
    {"lag-Latn", 26},
    {"lb-Latn", 1},
    {"lg-Latn", 1},
    {"lij-Latn", 5},
    {"lkt-Latn", 0},
    {"lld-Latn", 10},
    {"ln-Latn", 2},
    {"lo-Laoo", 0},
    {"lt-Latn", 27},
    {"lv-Latn", 28},
    {"mas-Latn", 1},
    {"mg-Latn", 2},
    {"mgo-Latn", 1},
    {"mk-Cyrl", 29},
    {"ml-Mlym", 1},
    {"mn-Cyrl", 1},
    {"mr-Deva", 1},
    {"ms-Latn", 0},
    {"mt-Latn", 31},
    {"my-Mymr", 0},
    {"naq-Latn", 24},
    {"nb-Latn", 1},
    {"nd-Latn", 1},
    {"ne-Deva", 1},
    {"nl-Latn", 5},
    {"nn-Latn", 1},
    {"nnh-Latn", 1},
    {"no-Latn", 1},
    {"nqo-Nkoo", 0},
    {"nr-Latn", 1},
    {"nso-Latn", 2},
    {"ny-Latn", 1},
    {"nyn-Latn", 1},
    {"om-Latn", 1},
    {"or-Orya", 1},
    {"os-Cyrl", 1},
    {"osa-Osge", 0},
    {"pa-Guru", 2},
    {"pap-Latn", 1},
    {"pcm-Latn", 3},
    {"pl-Latn", 32},
    {"prg-Latn", 28},
    {"ps-Arab", 1},
    {"pt-Latn", 18},
    {"pt-Latn-PT", 10},
    {"rm-Latn", 1},
    {"ro-Latn", 30},
    {"rof-Latn", 1},
    {"ru-Cyrl", 33},
    {"rwk-Latn", 1},
    {"sah-Cyrl", 0},
    {"saq-Latn", 1},
    {"sat-Olck", 24},
    {"sc-Latn", 5},
    {"scn-Latn", 10},
    {"sd-Arab", 1},
    {"sdh-Arab", 1},
    {"se-Latn", 24},
    {"seh-Latn", 1},
    {"ses-Latn", 0},
    {"sg-Latn", 0},
    {"sgs-Latn", 34},
    {"shi-Tfng", 35},
    {"si-Sinh", 36},
    {"sk-Latn", 12},
    {"sl-Latn", 37},
    {"sma-Latn", 24},
    {"smj-Latn", 24},
    {"smn-Latn", 24},
    {"sms-Latn", 24},
    {"sn-Latn", 1},
    {"so-Latn", 1},
    {"sq-Latn", 1},
    {"sr-Cyrl", 9},
    {"sr-Latn", 9},
    {"ss-Latn", 1},
    {"ssy-Latn", 1},
    {"st-Latn", 1},
    {"su-Latn", 0},
    {"sv-Latn", 5},
    {"sw-Latn", 5},
    {"syr-Syrc", 1},
    {"ta-Taml", 1},
    {"te-Telu", 1},
    {"teo-Latn", 1},
    {"tg-Cyrl", 3},
    {"th-Thai", 0},
    {"ti-Ethi", 2},
    {"tig-Ethi", 1},
    {"tk-Latn", 1},
    {"tn-Latn", 1},
    {"to-Latn", 0},
    {"tpi-Latn", 0},
    {"tr-Latn", 1},
    {"ts-Latn", 1},
    {"tzm-Latn", 38},
    {"ug-Arab", 1},
    {"uk-Cyrl", 33},
    {"ur-Arab", 5},
    {"uz-Latn", 1},
    {"ve-Latn", 1},
    {"vec-Latn", 10},
    {"vi-Latn", 3},
    {"vo-Latn", 1},
    {"vun-Latn", 1},
    {"wa-Latn", 2},
    {"wae-Latn", 1},
    {"wo-Latn", 0},
    {"xh-Latn", 1},
    {"xog-Latn", 1},
    {"yi-Hebr", 5},
    {"yo-Latn", 0},
    {"yue-Hant", 0},
    {"zh-Hans", 0},
    {"zu-Latn", 3},
};
inline constexpr usize CardinalLocalesCount = 219;

inline constexpr LocaleIndex OrdinalLocales[] = {
    {"af-Latn", 1},
    {"am-Ethi", 0},
    {"an-Latn", 0},
    {"ar-Arab", 0},
    {"as-Beng", 2},
    {"ast-Latn", 0},
    {"az-Latn", 3},
    {"bal-Arab", 4},
    {"be-Cyrl", 5},
    {"bg-Cyrl", 6},
    {"blo-Latn", 7},
    {"bn-Beng", 2},
    {"bs-Latn", 0},
    {"ca-Latn", 8},
    {"ce-Cyrl", 0},
    {"cs-Latn", 0},
    {"cv-Cyrl", 0},
    {"cy-Latn", 9},
    {"da-Latn", 0},
    {"de-Latn", 0},
    {"dsb-Latn", 0},
    {"el-Grek", 0},
    {"en-Latn", 10},
    {"es-Latn", 11},
    {"et-Latn", 0},
    {"eu-Latn", 0},
    {"fa-Arab", 0},
    {"fi-Latn", 0},
    {"fil-Latn", 4},
    {"fr-Latn", 4},
    {"fy-Latn", 0},
    {"ga-Latn", 4},
    {"gd-Latn", 12},
    {"gl-Latn", 0},
    {"gsw-Latn", 0},
    {"gu-Gujr", 13},
    {"he-Hebr", 0},
    {"hi-Deva", 13},
    {"hr-Latn", 0},
    {"hsb-Latn", 0},
    {"hu-Latn", 14},
    {"hy-Armn", 4},
    {"ia-Latn", 0},
    {"id-Latn", 0},
    {"ie-Latn", 0},
    {"is-Latn", 0},
    {"it-Latn", 15},
    {"ja-Jpan", 0},
    {"ka-Geor", 16},
    {"kk-Cyrl", 17},
    {"km-Khmr", 0},
    {"kn-Knda", 0},
    {"ko-Kore", 0},
    {"kok-Deva", 18},
    {"kok-Latn", 18},
    {"kw-Latn", 19},
    {"ky-Cyrl", 0},
    {"lij-Latn", 20},
    {"lld-Latn", 15},
    {"lo-Laoo", 4},
    {"lt-Latn", 0},
    {"lv-Latn", 0},
    {"mk-Cyrl", 21},
    {"ml-Mlym", 0},
    {"mn-Cyrl", 0},
    {"mr-Deva", 18},
    {"ms-Latn", 4},
    {"my-Mymr", 0},
    {"nb-Latn", 0},
    {"ne-Deva", 22},
    {"nl-Latn", 0},
    {"no-Latn", 0},
    {"or-Orya", 23},
    {"pa-Guru", 0},
    {"pl-Latn", 0},
    {"prg-Latn", 0},
    {"ps-Arab", 0},
    {"pt-Latn", 0},
    {"ro-Latn", 4},
    {"ru-Cyrl", 0},
    {"sc-Latn", 15},
    {"scn-Latn", 20},
    {"sd-Arab", 0},
    {"si-Sinh", 0},
    {"sk-Latn", 0},
    {"sl-Latn", 0},
    {"sq-Latn", 24},
    {"sr-Cyrl", 0},
    {"sr-Latn", 0},
    {"sv-Latn", 25},
    {"sw-Latn", 0},
    {"ta-Taml", 0},
    {"te-Telu", 0},
    {"tg-Cyrl", 0},
    {"th-Thai", 0},
    {"tk-Latn", 26},
    {"tpi-Latn", 0},
    {"tr-Latn", 0},
    {"uk-Cyrl", 27},
    {"ur-Arab", 0},
    {"uz-Latn", 0},
    {"vec-Latn", 15},
    {"vi-Latn", 4},
    {"yue-Hant", 0},
    {"zh-Hans", 0},
    {"zu-Latn", 0},
};
inline constexpr usize OrdinalLocalesCount = 106;

// Index 0 is the root (und) profile.
inline constexpr NumberProfile NumberProfiles[] = {
    {"0123456789", 1, 3, 3, 1, ".", ",", "-", ":", "NaN", "\342\210\236", "", "%", 3, 3},
    {"0123456789", 1, 3, 3, 1, ",", "\302\240", "-", ":", "NaN", "\342\210\236", "", "%", 3, 3},
    {"0123456789", 1, 3, 3, 1, ".", ",", "-", ":", "\341\211\240\341\211\201\341\214\245\341\210\255\302\240\341\210\212\341\214\210\341\210\210\341\214\275\302\240\341\213\250\341\210\233\341\213\255\341\211\275\341\210\215", "\342\210\236", "", "%", 3, 3},
    {"0123456789", 1, 3, 3, 1, ".", ",", "\342\200\216-", ":", "\331\204\331\212\330\263\302\240\330\261\331\202\331\205\331\213\330\247", "\342\210\236", "", "\342\200\216%\342\200\216", 3, 3},
    {"\331\240\331\241\331\242\331\243\331\244\331\245\331\246\331\247\331\250\331\251", 2, 3, 3, 1, "\331\253", "\331\254", "\330\234-", ":", "\331\204\331\212\330\263\302\240\330\261\331\202\331\205\331\213\330\247", "\342\210\236", "", "\331\252\330\234", 3, 3},
    {"0123456789", 1, 3, 3, 1, ",", ".", "\342\200\216-", ":", "\331\204\331\212\330\263\302\240\330\261\331\202\331\205\331\213\330\247", "\342\210\236", "", "\342\200\216%\342\200\216", 3, 3},
    {"\340\247\246\340\247\247\340\247\250\340\247\251\340\247\252\340\247\253\340\247\254\340\247\255\340\247\256\340\247\257", 3, 3, 2, 1, ".", ",", "-", ":", "NaN", "\342\210\236", "", "%", 3, 2},
    {"0123456789", 1, 3, 3, 1, ",", ".", "-", ":", "NaN", "\342\210\236", "", "%", 3, 3},
    {"0123456789", 1, 3, 3, 2, ",", "\302\240", "-", ":", "NaN", "\342\210\236", "", "\302\240%", 3, 3},
    {"0123456789", 1, 3, 3, 2, ",", "\302\240", "-", ":", "NaN", "\342\210\236", "", "%", 3, 3},
    {"\340\247\246\340\247\247\340\247\250\340\247\251\340\247\252\340\247\253\340\247\254\340\247\255\340\247\256\340\247\257", 3, 3, 2, 1, ".", ",", "-", ":", "NaN", "\342\210\236", "", "%", 3, 3},
    {"0123456789", 1, 3, 2, 1, ".", ",", "-", ":", "NaN", "\342\210\236", "", "%", 3, 2},
    {"0123456789", 1, 3, 3, 1, ",", ".", "-", ":", "NaN", "\342\210\236", "", "\302\240%", 3, 3},
    {"0123456789", 1, 3, 3, 1, ",", "\302\240", "-", ":", "NaN", "\342\210\236", "", "\302\240%", 3, 3},
    {"0123456789", 1, 3, 3, 1, ",", "\302\240", "-", ":", "\321\205\320\270\321\201\320\265\320\277\302\240\320\274\320\260\321\200", "\342\210\236", "", "\302\240%", 3, 3},
    {"0123456789", 1, 3, 3, 1, ",", ".", "-", ".", "NaN", "\342\210\236", "", "\302\240%", 3, 3},
    {"0123456789", 1, 3, 3, 1, ".", "'", "-", ":", "NaN", "\342\210\236", "", "%", 3, 3},
    {"0123456789", 1, 3, 3, 1, ",", "\302\240", "-", ".", "NaN", "\342\210\236", "", "\302\240%", 3, 3},
    {"0123456789", 1, 3, 3, 1, ",", "\342\200\257", "-", ":", "NaN", "\342\210\236", "", "%", 3, 3},
    {"0123456789", 1, 3, 3, 2, ",", ".", "-", ":", "NaN", "\342\210\236", "", "\302\240%", 3, 3},
    {"0123456789", 1, 3, 3, 2, ",", "\302\240", "\342\210\222", ":", "NaN", "\342\210\236", "", "%", 3, 3},
    {"0123456789", 1, 3, 3, 1, ",", ".", "\342\210\222", ":", "NaN", "\342\210\236", "%\302\240", "", 3, 3},
    {"\333\260\333\261\333\262\333\263\333\264\333\265\333\266\333\267\333\270\333\271", 2, 3, 3, 1, "\331\253", "\331\254", "\342\200\216\342\210\222", ":", "\331\206\330\247\330\271\330\257\330\257", "\342\210\236", "", "\331\252", 3, 3},
    {"0123456789", 1, 3, 3, 1, ",", "\302\240", "\342\210\222", ".", "ep\303\244luku", "\342\210\236", "", "\302\240%", 3, 3},
    {"0123456789", 1, 3, 3, 1, ",", "\342\200\257", "-", ":", "NaN", "\342\210\236", "", "\302\240%", 3, 3},
    {"0123456789", 1, 3, 3, 1, ",", "'", "-", ":", "NaN", "\342\210\236", "", "%", 3, 3},
    {"0123456789", 1, 3, 3, 1, ".", ",", "-", ":", "NaN", "\342\210\236", "", "\302\240%", 3, 3},
    {"0123456789", 1, 3, 3, 1, ".", ",", "-", ":", "Nuimh", "\342\210\236", "", "%", 3, 3},
    {"0123456789", 1, 3, 3, 1, ".", ",", "\342\200\216-", ":", "NaN", "\342\210\236", "", "%", 3, 3},
    {"0123456789", 1, 3, 3, 1, ",", ".", "\342\210\222", ":", "NaN", "\342\210\236", "", "\302\240%", 3, 3},
    {"0123456789", 1, 3, 3, 2, ",", "\302\240", "-", ":", "\325\210\325\271\324\271", "\342\210\236", "", "%", 3, 3},
    {"0123456789", 1, 3, 3, 1, ",", ".", "-", ".", "NaN", "\342\210\236", "", "%", 3, 3},
    {"0123456789", 1, 3, 3, 2, ",", ".", "-", ":", "NaN", "\342\210\236", "", "%", 3, 3},
    {"0123456789", 1, 3, 3, 2, ".", "'", "-", ":", "NaN", "\342\210\236", "", "%", 3, 3},
    {"0123456789", 1, 3, 3, 2, ",", "\302\240", "-", ":", "\341\203\220\341\203\240\302\240\341\203\220\341\203\240\341\203\230\341\203\241\302\240\341\203\240\341\203\230\341\203\252\341\203\256\341\203\225\341\203\230", "\342\210\236", "", "%", 3, 3},
    {"0123456789", 1, 3, 3, 1, ".", "\302\240", "-", ":", "\330\263\330\247\331\206\302\240\333\225\331\205\333\225\330\263", "\342\210\236", "", "%", 3, 3},
    {"0123456789", 1, 3, 3, 1, ",", "\302\240", "-", ":", "\321\201\320\260\320\275\302\240\320\265\320\274\320\265\321\201", "\342\210\236", "", "%", 3, 3},
    {"0123456789", 1, 3, 2, 1, ".", ",", "-", ":", "NaN", "\342\210\236", "", "%", 3, 3},
    {"0123456789", 1, 3, 3, 1, ",", "\302\240", "-", ":", "\321\201\320\260\320\275\302\240\321\215\320\274\320\265\321\201", "\342\210\236", "", "%", 3, 3},
    {"0123456789", 1, 3, 3, 1, ",", ".", "-", ":", "\340\272\232\340\273\215\340\273\210\342\200\213\340\273\201\340\272\241\340\273\210\340\272\231\342\200\213\340\273\202\340\272\225\342\200\213\340\273\200\340\272\245\340\272\201", "\342\210\236", "", "%", 3, 3},
    {"0123456789", 1, 3, 3, 1, ",", "\302\240", "\342\210\222", ":", "NaN", "\342\210\236", "", "\302\240%", 3, 3},
    {"0123456789", 1, 3, 3, 2, ",", "\302\240", "-", ":", "NS", "\342\210\236", "", "%", 3, 3},
    {"\340\245\246\340\245\247\340\245\250\340\245\251\340\245\252\340\245\253\340\245\254\340\245\255\340\245\256\340\245\257", 3, 3, 2, 1, ".", ",", "-", ":", "NaN", "\342\210\236", "", "%", 3, 3},
    {"\341\201\200\341\201\201\341\201\202\341\201\203\341\201\204\341\201\205\341\201\206\341\201\207\341\201\210\341\201\211", 3, 3, 3, 1, ".", ",", "-", ":", "\341\200\202\341\200\217\341\200\224\341\200\272\341\200\270\341\200\231\341\200\237\341\200\257\341\200\220\341\200\272\341\200\236\341\200\261\341\200\254", "\342\210\236", "", "%", 3, 3},
    {"\340\245\246\340\245\247\340\245\250\340\245\251\340\245\252\340\245\253\340\245\254\340\245\255\340\245\256\340\245\257", 3, 3, 2, 1, ".", ",", "-", ":", "NaN", "\342\210\236", "", "%", 3, 2},
    {"\333\260\333\261\333\262\333\263\333\264\333\265\333\266\333\267\333\270\333\271", 2, 3, 3, 1, "\331\253", "\331\254", "\342\200\216-\342\200\216", ":", "NaN", "\342\210\236", "", "\331\252", 3, 3},
    {"0123456789", 1, 3, 3, 1, ",", "\302\240", "-", ":", "\320\275\320\265\302\240\321\207\320\270\321\201\320\273\320\276", "\342\210\236", "", "\302\240%", 3, 3},
    {"0123456789", 1, 3, 3, 2, ",", "\302\240", "-", ":", "\320\275\320\265\302\240\321\207\320\270\321\201\320\273\320\276", "\342\210\236", "", "\302\240%", 3, 3},
    {"\331\240\331\241\331\242\331\243\331\244\331\245\331\246\331\247\331\250\331\251", 2, 3, 3, 1, ".", "\331\254", "\330\234-", ":", "NaN", "\342\210\236", "", "\331\252\330\234", 3, 3},
    {"0123456789", 1, 3, 3, 2, ",", ".", "\342\210\222", ":", "NaN", "\342\210\236", "", "\302\240%", 3, 3},
    {"0123456789", 1, 3, 3, 1, ".", ",", "-", ":", "MaL", "\342\210\236", "", "%", 3, 3},
    {"0123456789", 1, 3, 3, 1, ",", "\302\240", "\342\210\222", ".", "NaN", "\342\210\236", "", "\302\240%", 3, 3},
    {"0123456789", 1, 3, 3, 1, ",", "\302\240", "-", ":", "san\302\240d\303\244l", "\342\210\236", "", "\302\240%", 3, 3},
    {"0123456789", 1, 3, 3, 1, ",", ".", "-", ":", "NaN", "\342\210\236", "%", "", 3, 3},
    {"0123456789", 1, 3, 3, 1, ".", ",", "\342\200\216-", ":", "NaN", "\342\210\236", "", "\331\252", 3, 3},
    {"\333\260\333\261\333\262\333\263\333\264\333\265\333\266\333\267\333\270\333\271", 2, 3, 3, 1, "\331\253", "\331\254", "\342\200\216-\342\200\216", "\331\253", "NaN", "\342\210\236", "", "\331\252", 3, 3},
    {"0123456789", 1, 3, 3, 1, ",", "\302\240", "-", ":", "\322\263\320\260\322\233\320\270\322\233\320\270\320\271\302\240\321\201\320\276\320\275\302\240\321\215\320\274\320\260\321\201", "\342\210\236", "", "%", 3, 3},
    {"0123456789", 1, 3, 3, 1, ",", "\302\240", "-", ":", "son\302\240emas", "\342\210\236", "", "%", 3, 3},
    {"0123456789", 1, 3, 3, 1, ".", ",", "-", ":", "\351\235\236\346\225\260\345\200\274", "\342\210\236", "", "%", 3, 3},
    {"0123456789", 1, 3, 3, 1, ".", ",", "-", ":", "\351\235\236\346\225\270\345\200\274", "\342\210\236", "", "%", 3, 3},
};
inline constexpr usize NumberProfilesCount = 60;

inline constexpr LocaleIndex NumberLocales[] = {
    {"af-Latn", 1},
    {"af-Latn-NA", 1},
    {"ak-Latn", 0},
    {"am-Ethi", 2},
    {"ar-Arab", 3},
    {"ar-Arab-AE", 3},
    {"ar-Arab-BH", 4},
    {"ar-Arab-DJ", 4},
    {"ar-Arab-DZ", 5},
    {"ar-Arab-EG", 4},
    {"ar-Arab-EH", 3},
    {"ar-Arab-ER", 4},
    {"ar-Arab-IL", 4},
    {"ar-Arab-IQ", 4},
    {"ar-Arab-JO", 4},
    {"ar-Arab-KM", 4},
    {"ar-Arab-KW", 4},
    {"ar-Arab-LB", 4},
    {"ar-Arab-LY", 5},
    {"ar-Arab-MA", 5},
    {"ar-Arab-MR", 4},
    {"ar-Arab-OM", 4},
    {"ar-Arab-PS", 4},
    {"ar-Arab-QA", 4},
    {"ar-Arab-SA", 4},
    {"ar-Arab-SD", 4},
    {"ar-Arab-SO", 4},
    {"ar-Arab-SS", 4},
    {"ar-Arab-SY", 4},
    {"ar-Arab-TD", 4},
    {"ar-Arab-TN", 5},
    {"ar-Arab-YE", 4},
    {"as-Beng", 6},
    {"az-Cyrl", 7},
    {"az-Latn", 7},
    {"be-Cyrl", 8},
    {"be-Cyrl-tarask", 8},
    {"bg-Cyrl", 9},
    {"bn-Beng", 10},
    {"bn-Beng-IN", 11},
    {"bs-Cyrl", 7},
    {"bs-Latn", 7},
    {"ca-Latn", 12},
    {"ca-Latn-AD", 12},
    {"ca-Latn-ES-valencia", 12},
    {"ca-Latn-FR", 12},
    {"ca-Latn-IT", 12},
    {"chr-Cher", 0},
    {"cs-Latn", 13},
    {"cv-Cyrl", 14},
    {"cy-Latn", 0},
    {"da-Latn", 15},
    {"da-Latn-GL", 15},
    {"de-Latn", 12},
    {"de-Latn-AT", 13},
    {"de-Latn-BE", 12},
    {"de-Latn-CH", 16},
    {"de-Latn-IT", 12},
    {"de-Latn-LI", 16},
    {"de-Latn-LU", 12},
    {"dsb-Latn", 12},
    {"el-Grek", 7},
    {"el-Grek-CY", 7},
    {"el-Grek-polyton", 7},
    {"en-Latn", 0},
    {"en-Latn-001", 0},
    {"en-Latn-150", 0},
    {"en-Latn-AE", 0},
    {"en-Latn-AG", 0},
    {"en-Latn-AI", 0},
    {"en-Latn-AS", 0},
    {"en-Latn-AT", 12},
    {"en-Latn-AU", 0},
    {"en-Latn-BB", 0},
    {"en-Latn-BE", 7},
    {"en-Latn-BI", 0},
    {"en-Latn-BM", 0},
    {"en-Latn-BS", 0},
    {"en-Latn-BW", 0},
    {"en-Latn-BZ", 0},
    {"en-Latn-CA", 0},
    {"en-Latn-CC", 0},
    {"en-Latn-CH", 16},
    {"en-Latn-CK", 0},
    {"en-Latn-CM", 0},
    {"en-Latn-CX", 0},
    {"en-Latn-CY", 0},
    {"en-Latn-CZ", 1},
    {"en-Latn-DE", 12},
    {"en-Latn-DG", 0},
    {"en-Latn-DK", 15},
    {"en-Latn-DM", 0},
    {"en-Latn-EE", 1},
    {"en-Latn-ER", 0},
    {"en-Latn-ES", 7},
    {"en-Latn-FI", 17},
    {"en-Latn-FJ", 0},
    {"en-Latn-FK", 0},
    {"en-Latn-FM", 0},
    {"en-Latn-FR", 18},
    {"en-Latn-GB", 0},
    {"en-Latn-GD", 0},
    {"en-Latn-GE", 18},
    {"en-Latn-GG", 0},
    {"en-Latn-GH", 0},
    {"en-Latn-GI", 0},
    {"en-Latn-GM", 0},
    {"en-Latn-GS", 0},
    {"en-Latn-GU", 0},
    {"en-Latn-GY", 0},
    {"en-Latn-HK", 0},
    {"en-Latn-HU", 1},
    {"en-Latn-ID", 7},
    {"en-Latn-IE", 0},
    {"en-Latn-IL", 0},
    {"en-Latn-IM", 0},
    {"en-Latn-IN", 11},
    {"en-Latn-IO", 0},
    {"en-Latn-IT", 7},
    {"en-Latn-JE", 0},
    {"en-Latn-JM", 0},
    {"en-Latn-JP", 0},
    {"en-Latn-KE", 0},
    {"en-Latn-KI", 0},
    {"en-Latn-KN", 0},
    {"en-Latn-KY", 0},
    {"en-Latn-LC", 0},
    {"en-Latn-LR", 0},
    {"en-Latn-LS", 0},
    {"en-Latn-LT", 1},
    {"en-Latn-LV", 1},
    {"en-Latn-MG", 0},
    {"en-Latn-MH", 0},
    {"en-Latn-MO", 0},
    {"en-Latn-MP", 0},
    {"en-Latn-MS", 0},
    {"en-Latn-MT", 0},
    {"en-Latn-MU", 0},
    {"en-Latn-MV", 0},
    {"en-Latn-MW", 0},
    {"en-Latn-MY", 0},
    {"en-Latn-NA", 0},
    {"en-Latn-NF", 0},
    {"en-Latn-NG", 0},
    {"en-Latn-NL", 7},
    {"en-Latn-NO", 13},
    {"en-Latn-NR", 0},
    {"en-Latn-NU", 0},
    {"en-Latn-NZ", 0},
    {"en-Latn-PG", 0},
    {"en-Latn-PH", 0},
    {"en-Latn-PK", 0},
    {"en-Latn-PL", 7},
    {"en-Latn-PN", 0},
    {"en-Latn-PR", 0},
    {"en-Latn-PT", 1},
    {"en-Latn-PW", 0},
    {"en-Latn-RO", 7},
    {"en-Latn-RW", 0},
    {"en-Latn-SB", 0},
    {"en-Latn-SC", 0},
    {"en-Latn-SD", 0},
    {"en-Latn-SE", 13},
    {"en-Latn-SG", 0},
    {"en-Latn-SH", 0},
    {"en-Latn-SI", 7},
    {"en-Latn-SK", 1},
    {"en-Latn-SL", 0},
    {"en-Latn-SS", 0},
    {"en-Latn-SX", 0},
    {"en-Latn-SZ", 0},
    {"en-Latn-TC", 0},
    {"en-Latn-TK", 0},
    {"en-Latn-TO", 0},
    {"en-Latn-TT", 0},
    {"en-Latn-TV", 0},
    {"en-Latn-TZ", 0},
    {"en-Latn-UA", 1},
    {"en-Latn-UG", 0},
    {"en-Latn-UM", 0},
    {"en-Latn-VC", 0},
    {"en-Latn-VG", 0},
    {"en-Latn-VI", 0},
    {"en-Latn-VU", 0},
    {"en-Latn-WS", 0},
    {"en-Latn-ZA", 1},
    {"en-Latn-ZM", 0},
    {"en-Latn-ZW", 0},
    {"es-Latn", 19},
    {"es-Latn-419", 0},
    {"es-Latn-AR", 7},
    {"es-Latn-BO", 7},
    {"es-Latn-BR", 0},
    {"es-Latn-BZ", 0},
    {"es-Latn-CL", 7},
    {"es-Latn-CO", 7},
    {"es-Latn-CR", 1},
    {"es-Latn-CU", 0},
    {"es-Latn-DO", 0},
    {"es-Latn-EA", 19},
    {"es-Latn-EC", 7},
    {"es-Latn-GQ", 19},
    {"es-Latn-GT", 0},
    {"es-Latn-HN", 0},
    {"es-Latn-IC", 19},
    {"es-Latn-MX", 0},
    {"es-Latn-NI", 0},
    {"es-Latn-PA", 0},
    {"es-Latn-PE", 0},
    {"es-Latn-PH", 19},
    {"es-Latn-PR", 0},
    {"es-Latn-PY", 7},
    {"es-Latn-SV", 0},
    {"es-Latn-US", 0},
    {"es-Latn-UY", 7},
    {"es-Latn-VE", 7},
    {"et-Latn", 20},
    {"eu-Latn", 21},
    {"fa-Arab", 22},
    {"fa-Arab-AF", 22},
    {"fi-Latn", 23},
    {"fil-Latn", 0},
    {"fr-Latn", 24},
    {"fr-Latn-BE", 24},
    {"fr-Latn-BF", 24},
    {"fr-Latn-BI", 24},
    {"fr-Latn-BJ", 24},
    {"fr-Latn-BL", 24},
    {"fr-Latn-CA", 13},
    {"fr-Latn-CD", 24},
    {"fr-Latn-CF", 24},
    {"fr-Latn-CG", 24},
    {"fr-Latn-CH", 25},
    {"fr-Latn-CI", 24},
    {"fr-Latn-CM", 24},
    {"fr-Latn-DJ", 24},
    {"fr-Latn-DZ", 24},
    {"fr-Latn-GA", 24},
    {"fr-Latn-GF", 24},
    {"fr-Latn-GN", 24},
    {"fr-Latn-GP", 24},
    {"fr-Latn-GQ", 24},
    {"fr-Latn-HT", 24},
    {"fr-Latn-KM", 24},
    {"fr-Latn-LU", 12},
    {"fr-Latn-MA", 12},
    {"fr-Latn-MC", 24},
    {"fr-Latn-MF", 24},
    {"fr-Latn-MG", 24},
    {"fr-Latn-ML", 24},
    {"fr-Latn-MQ", 24},
    {"fr-Latn-MR", 24},
    {"fr-Latn-MU", 24},
    {"fr-Latn-NC", 24},
    {"fr-Latn-NE", 24},
    {"fr-Latn-PF", 24},
    {"fr-Latn-PM", 24},
    {"fr-Latn-RE", 24},
    {"fr-Latn-RW", 26},
    {"fr-Latn-SC", 24},
    {"fr-Latn-SN", 24},
    {"fr-Latn-SY", 24},
    {"fr-Latn-TD", 24},
    {"fr-Latn-TG", 24},
    {"fr-Latn-TN", 24},
    {"fr-Latn-VU", 24},
    {"fr-Latn-WF", 24},
    {"fr-Latn-YT", 24},
    {"ga-Latn", 27},
    {"ga-Latn-GB", 27},
    {"gd-Latn", 0},
    {"gl-Latn", 13},
    {"gu-Gujr", 11},
    {"ha-Latn", 0},
    {"ha-Latn-GH", 0},
    {"ha-Latn-NE", 0},
    {"he-Hebr", 28},
    {"hi-Deva", 11},
    {"hi-Latn", 11},
    {"hr-Latn", 29},
    {"hr-Latn-BA", 29},
    {"hsb-Latn", 12},
    {"hu-Latn", 9},
    {"hy-Armn", 30},
    {"id-Latn", 31},
    {"ig-Latn", 0},
    {"is-Latn", 7},
    {"it-Latn", 32},
    {"it-Latn-CH", 33},
    {"it-Latn-SM", 32},
    {"it-Latn-VA", 32},
    {"ja-Jpan", 0},
    {"jv-Latn", 7},
    {"ka-Geor", 34},
    {"kk-Arab", 35},
    {"kk-Cyrl", 36},
    {"kk-Cyrl-KZ", 36},
    {"km-Khmr", 0},
    {"kn-Knda", 0},
    {"ko-Kore", 0},
    {"ko-Kore-CN", 0},
    {"ko-Kore-KP", 0},
    {"kok-Deva", 37},
    {"kok-Latn", 37},
    {"ky-Cyrl", 38},
    {"lo-Laoo", 39},
    {"lt-Latn", 40},
    {"lv-Latn", 41},
    {"mk-Cyrl", 12},
    {"ml-Mlym", 37},
    {"mn-Cyrl", 0},
    {"mr-Deva", 42},
    {"ms-Latn", 0},
    {"ms-Latn-BN", 7},
    {"ms-Latn-ID", 31},
    {"ms-Latn-SG", 0},
    {"my-Mymr", 43},
    {"ne-Deva", 44},
    {"ne-Deva-IN", 44},
    {"nl-Latn", 7},
    {"nl-Latn-AW", 7},
    {"nl-Latn-BE", 7},
    {"nl-Latn-BQ", 7},
    {"nl-Latn-CW", 7},
    {"nl-Latn-SR", 7},
    {"nl-Latn-SX", 7},
    {"nn-Latn", 40},
    {"no-Latn", 40},
    {"or-Orya", 37},
    {"pa-Arab", 45},
    {"pa-Guru", 11},
    {"pcm-Latn", 0},
    {"pl-Latn", 9},
    {"ps-Arab", 45},
    {"ps-Arab-PK", 45},
    {"pt-Latn", 7},
    {"pt-Latn-AO", 1},
    {"pt-Latn-CH", 9},
    {"pt-Latn-CV", 9},
    {"pt-Latn-GQ", 9},
    {"pt-Latn-GW", 9},
    {"pt-Latn-LU", 9},
    {"pt-Latn-MO", 9},
    {"pt-Latn-MZ", 9},
    {"pt-Latn-PT", 9},
    {"pt-Latn-ST", 9},
    {"pt-Latn-TL", 9},
    {"qu-Latn", 26},
    {"qu-Latn-BO", 12},
    {"qu-Latn-EC", 26},
    {"ro-Latn", 12},
    {"ro-Latn-MD", 12},
    {"ru-Cyrl", 46},
    {"ru-Cyrl-BY", 46},
    {"ru-Cyrl-KG", 46},
    {"ru-Cyrl-KZ", 46},
    {"ru-Cyrl-MD", 46},
    {"ru-Cyrl-UA", 47},
    {"sd-Arab", 48},
    {"sd-Deva", 0},
    {"si-Sinh", 0},
    {"sk-Latn", 13},
    {"sl-Latn", 49},
    {"so-Latn", 50},
    {"so-Latn-DJ", 50},
    {"so-Latn-ET", 50},
    {"so-Latn-KE", 50},
    {"sq-Latn", 9},
    {"sq-Latn-MK", 9},
    {"sq-Latn-XK", 9},
    {"sr-Cyrl", 7},
    {"sr-Cyrl-BA", 7},
    {"sr-Cyrl-ME", 7},
    {"sr-Cyrl-XK", 7},
    {"sr-Latn", 7},
    {"sr-Latn-BA", 7},
    {"sr-Latn-ME", 7},
    {"sr-Latn-XK", 7},
    {"sv-Latn", 40},
    {"sv-Latn-AX", 40},
    {"sv-Latn-FI", 51},
    {"sw-Latn", 0},
    {"sw-Latn-CD", 7},
    {"sw-Latn-KE", 0},
    {"sw-Latn-UG", 0},
    {"ta-Taml", 11},
    {"ta-Taml-LK", 11},
    {"ta-Taml-MY", 0},
    {"ta-Taml-SG", 0},
    {"te-Telu", 37},
    {"th-Thai", 0},
    {"tk-Latn", 52},
    {"tr-Latn", 53},
    {"tr-Latn-CY", 53},
    {"uk-Cyrl", 1},
    {"ur-Arab", 54},
    {"ur-Arab-IN", 55},
    {"uz-Arab", 45},
    {"uz-Cyrl", 56},
    {"uz-Latn", 57},
    {"vi-Latn", 7},
    {"yo-Latn", 0},
    {"yo-Latn-BJ", 0},
    {"yue-Hans", 58},
    {"yue-Hant", 59},
    {"yue-Hant-CN", 59},
    {"yue-Hant-MO", 59},
    {"zh-Hans", 0},
    {"zh-Hans-HK", 0},
    {"zh-Hans-MO", 0},
    {"zh-Hans-MY", 0},
    {"zh-Hans-SG", 0},
    {"zh-Hant", 59},
    {"zh-Hant-HK", 59},
    {"zh-Hant-MO", 59},
    {"zh-Hant-MY", 59},
    {"zu-Latn", 0},
};
inline constexpr usize NumberLocalesCount = 417;

// clang-format on

} // namespace rocks::detail::cldr
