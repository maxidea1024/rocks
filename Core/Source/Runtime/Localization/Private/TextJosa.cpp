#include "LocalizationInternal.h"

#include <Core/Text/Unicode.h>
#include <Platform/Fatal.h>

// josa가 보는 끝소리다(Docs/Design/Localization 5.4절 "LZ4c 구현 규칙"). 해석(TextResolve.cpp)이
// 인자 값의 끝소리로 조사 쌍의 형태를 고른다.
namespace rocks::detail {

namespace {

// 한글 음절 블록이다(U+AC00 가 – U+D7A3 힣). 음절마다 종성 28개(0은 종성 없음)다.
constexpr char32_t TextJosaSyllableFirst = 0xAC00;
constexpr char32_t TextJosaSyllableLast = 0xD7A3;
constexpr char32_t TextJosaFinalCount = 28;
constexpr char32_t TextJosaFinalRieul = 8;
// 첫가끝 조합형 현대 중성(U+1161–U+1175)과 현대 종성(U+11A8–U+11C2, U+11AF가 ㄹ)이다.
constexpr char32_t TextJosaMedialFirst = 0x1161;
constexpr char32_t TextJosaMedialLast = 0x1175;
constexpr char32_t TextJosaTrailingFirst = 0x11A8;
constexpr char32_t TextJosaTrailingLast = 0x11C2;
constexpr char32_t TextJosaTrailingRieul = 0x11AF;
// 전각 숫자(U+FF10 ０ – U+FF19 ９)와 전각 곧은 따옴표다.
constexpr char32_t TextJosaFullwidthZero = 0xFF10;
constexpr char32_t TextJosaFullwidthNine = 0xFF19;
constexpr char32_t TextJosaFullwidthQuote = 0xFF02;
constexpr char32_t TextJosaFullwidthApostrophe = 0xFF07;
// White_Space 중 General_Category가 Z*가 아닌 것이다(U+0009–U+000D, U+0085).
constexpr char32_t TextJosaControlSpaceFirst = 0x0009;
constexpr char32_t TextJosaControlSpaceLast = 0x000D;
constexpr char32_t TextJosaNextLine = 0x0085;
// 숫자 사이의 묶음 기호 후보 중 ASCII가 아닌 것이다(CLDR 묶음 기호 — NBSP·NNBSP·굽은 작은따옴표).
constexpr char32_t TextJosaNoBreakSpace = 0x00A0;
constexpr char32_t TextJosaNarrowNoBreakSpace = 0x202F;
constexpr char32_t TextJosaRightSingleQuote = 0x2019;
// 묶음 기호가 나누는 숫자 수다(맨 오른쪽 묶음은 꼭 이만큼, 그 왼쪽 묶음은 이 이하 — 인도식 두
// 자리 묶음도 받는다).
constexpr usize TextJosaGroupDigits = 3;
// 끝 0 넷마다 오르는 단위다. 0번은 넷 미만(십·백·천 — 모두 ㄹ 아닌 받침)이고 1번부터 만·억·조·경·
// 해·자·양·구·간·정·재·극이다. 극(10^48) 위는 정하지 않는다(Other).
constexpr usize TextJosaUnitDigits = 4;
constexpr TextJosaSound TextJosaUnitSounds[] = {
    TextJosaSound::Consonant, // 십·백·천
    TextJosaSound::Consonant, // 만
    TextJosaSound::Consonant, // 억
    TextJosaSound::Vowel,     // 조
    TextJosaSound::Consonant, // 경
    TextJosaSound::Vowel,     // 해
    TextJosaSound::Vowel,     // 자
    TextJosaSound::Consonant, // 양
    TextJosaSound::Vowel,     // 구
    TextJosaSound::Consonant, // 간
    TextJosaSound::Consonant, // 정
    TextJosaSound::Vowel,     // 재
    TextJosaSound::Consonant, // 극
};
constexpr usize TextJosaUnitCount = sizeof(TextJosaUnitSounds) / sizeof(TextJosaUnitSounds[0]);
// 낱 숫자 0–9의 소리다(영·일·이·삼·사·오·육·칠·팔·구).
constexpr TextJosaSound TextJosaDigitSounds[] = {
    TextJosaSound::Consonant, TextJosaSound::Rieul, TextJosaSound::Vowel,
    TextJosaSound::Consonant, TextJosaSound::Vowel, TextJosaSound::Vowel,
    TextJosaSound::Consonant, TextJosaSound::Rieul, TextJosaSound::Rieul,
    TextJosaSound::Vowel,
};
constexpr uint8 TextJosaDigitCount = sizeof(TextJosaDigitSounds) / sizeof(TextJosaDigitSounds[0]);

constexpr uint8 TextJosaUtf8ContinuationMask = 0xC0;
constexpr uint8 TextJosaUtf8Continuation = 0x80;

// shown[0, end)의 마지막 code point를 읽고 end를 그 시작으로 옮긴다(shown은 해석 출력이라 유효한
// UTF-8이다 — 아니면 계약 위반 Fatal).
char32_t TextJosaPreviousCodePoint(StringView shown, usize& end) noexcept {
    usize start = end - 1;
    while (start > 0 && (static_cast<uint8>(shown.Data()[start]) & TextJosaUtf8ContinuationMask) ==
                            TextJosaUtf8Continuation) {
        --start;
    }

    auto points = StringView(shown.Data() + start, end - start).TryCodePoints();
    if (!points) {
        platform::Fatal("Resolved text for a josa argument is not valid UTF-8");
    }

    end = start;
    return *points.Value().begin();
}

// 끝 글자를 고를 때 건너뛰는 글자다(공백·닫는 괄호·닫는 따옴표·곧은 따옴표·보이지 않는 글자).
bool TextJosaSkipped(char32_t point) noexcept {
    if ((point >= TextJosaControlSpaceFirst && point <= TextJosaControlSpaceLast) ||
        point == TextJosaNextLine || point == '"' || point == '\'' ||
        point == TextJosaFullwidthQuote || point == TextJosaFullwidthApostrophe) {
        return true;
    }

    switch (GetGeneralCategory(point)) {
    case GeneralCategory::Zs:
    case GeneralCategory::Zl:
    case GeneralCategory::Zp:
    case GeneralCategory::Pe:
    case GeneralCategory::Pf:
        return true;
    default:
        break;
    }

    return IsDefaultIgnorable(point);
}

// 숫자 글자(ASCII·전각)의 값이다. 숫자가 아니면 TextJosaNoDigit이다.
uint8 TextJosaDigitValue(char32_t point) noexcept {
    if (point >= '0' && point <= '9') {
        return static_cast<uint8>(point - '0');
    }

    if (point >= TextJosaFullwidthZero && point <= TextJosaFullwidthNine) {
        return static_cast<uint8>(point - TextJosaFullwidthZero);
    }

    return TextJosaNoDigit;
}

// 숫자 사이에 오면 묶음 기호일 수 있는 글자다(쉼표·마침표·작은따옴표·NBSP·NNBSP).
bool TextJosaGroupSeparator(char32_t point) noexcept {
    return point == ',' || point == '.' || point == '\'' || point == TextJosaNoBreakSpace ||
           point == TextJosaNarrowNoBreakSpace || point == TextJosaRightSingleQuote;
}

// shown[0, end) 끝의 숫자 묶음(끝 숫자 last는 이미 읽음)을 정수로 읽은 끝소리다. 숫자 사이의 묶음
// 기호는 넘어 읽는다: 맨 오른쪽 묶음이 꼭 세 자리, 그 왼쪽 묶음이 세 자리 이하이고 기호가 모두 같을
// 때만 묶음 기호다. 아니면 맨 오른쪽 기호는 소수점이고, 소수는 한 자리씩 읽으므로 끝 숫자 하나다.
TextJosaSound TextJosaSoundOfDigitRun(StringView shown, usize end, uint8 last) noexcept {
    if (last != 0) {
        return TextJosaSoundOfDigit(last);
    }

    usize zeros = 0;
    uint8 lastNonZero = TextJosaNoDigit;
    // 오른쪽에서 처음 만난 묶음 기호(0이면 아직 없음)와 지금 묶음의 숫자 수다.
    char32_t separator = 0;
    usize group = 0;
    uint8 digit = last;
    while (true) {
        ++group;
        if (lastNonZero == TextJosaNoDigit) {
            if (digit == 0) {
                ++zeros;
            } else {
                lastNonZero = digit;
            }
        }

        if (end == 0) {
            break;
        }

        usize before = end;
        const char32_t point = TextJosaPreviousCodePoint(shown, before);
        const uint8 previous = TextJosaDigitValue(point);
        if (previous != TextJosaNoDigit) {
            end = before;
            digit = previous;
            continue;
        }

        if (!TextJosaGroupSeparator(point) || before == 0) {
            break;
        }

        usize groupEnd = before;
        const uint8 groupLast = TextJosaDigitValue(TextJosaPreviousCodePoint(shown, groupEnd));
        if (groupLast == TextJosaNoDigit) {
            break;
        }

        const bool rightmost = separator == 0;
        const bool decimal = rightmost ? group != TextJosaGroupDigits
                                       : (group > TextJosaGroupDigits || point != separator);
        if (decimal) {
            return TextJosaSoundOfDigit(0);
        }

        // 0 아닌 숫자가 든 묶음까지 맞았다.
        if (lastNonZero != TextJosaNoDigit) {
            break;
        }

        separator = point;
        group = 0;
        digit = groupLast;
        end = groupEnd;
    }

    // 묶음 기호 왼쪽 첫 묶음이 세 자리를 넘으면 그 기호는 소수점이다.
    if (separator != 0 && group > TextJosaGroupDigits) {
        return TextJosaSoundOfDigit(0);
    }

    return TextJosaSoundOfInteger(lastNonZero, zeros);
}

} // namespace

TextJosaSound TextJosaSoundOfDigit(uint8 digit) noexcept {
    if (digit >= TextJosaDigitCount) {
        return TextJosaSound::Other;
    }

    return TextJosaDigitSounds[digit];
}

TextJosaSound TextJosaSoundOfInteger(uint8 lastNonZero, usize trailingZeros) noexcept {
    if (lastNonZero == TextJosaNoDigit) {
        return TextJosaSoundOfDigit(0);
    }

    if (trailingZeros == 0) {
        return TextJosaSoundOfDigit(lastNonZero);
    }

    const usize unit = trailingZeros / TextJosaUnitDigits;
    if (unit >= TextJosaUnitCount) {
        return TextJosaSound::Other;
    }

    return TextJosaUnitSounds[unit];
}

TextJosaSound TextJosaSoundOfText(StringView shown) noexcept {
    usize end = shown.ByteCount();
    while (end != 0) {
        const char32_t point = TextJosaPreviousCodePoint(shown, end);
        if (TextJosaSkipped(point)) {
            continue;
        }

        if (point >= TextJosaSyllableFirst && point <= TextJosaSyllableLast) {
            const char32_t jongseong = (point - TextJosaSyllableFirst) % TextJosaFinalCount;
            if (jongseong == 0) {
                return TextJosaSound::Vowel;
            }

            return jongseong == TextJosaFinalRieul ? TextJosaSound::Rieul
                                                   : TextJosaSound::Consonant;
        }

        if (point >= TextJosaMedialFirst && point <= TextJosaMedialLast) {
            return TextJosaSound::Vowel;
        }

        if (point >= TextJosaTrailingFirst && point <= TextJosaTrailingLast) {
            return point == TextJosaTrailingRieul ? TextJosaSound::Rieul : TextJosaSound::Consonant;
        }

        const uint8 digit = TextJosaDigitValue(point);
        if (digit != TextJosaNoDigit) {
            return TextJosaSoundOfDigitRun(shown, end, digit);
        }

        return TextJosaSound::Other;
    }

    return TextJosaSound::Other;
}

} // namespace rocks::detail
