#include "UnicodeInternal.h"

#include <Core/Text/CaseMapping.h>

// 언어별 대소문자 바꾸기다(Docs/Design/CoreDataFoundations.ko.md 1.6절, 언어 규칙은
// Docs/Design/Localization 5.10절). 조건이 있는 대응은 SpecialCasing.txt의 줄을 코드로 쓴 것이고,
// 그 목록이 바뀌면 표 생성기(Rocks.ToolTests unicode-tables)가 멈춘다.
namespace rocks {
namespace {

namespace casing = detail::unicode;
using CasePosition = CodePointRange::Iterator;

// 위에 놓이는 부호의 정규 결합 등급이다.
constexpr uint32 CombiningAbove = 230;

constexpr char32_t CombiningDotAbove = 0x0307;
constexpr char32_t CombiningAcute = 0x0301;
constexpr char32_t CombiningDiaeresis = 0x0308;
constexpr char32_t CapitalDottedI = 0x0130;
constexpr char32_t SmallDotlessI = 0x0131;
constexpr char32_t CapitalSigma = 0x03A3;
constexpr char32_t SmallFinalSigma = 0x03C2;
constexpr char32_t ArmenianLigatureEchYiwn = 0x0587;

constexpr char32_t GreekAlpha = 0x0391;
constexpr char32_t GreekEpsilon = 0x0395;
constexpr char32_t GreekEta = 0x0397;
constexpr char32_t GreekIota = 0x0399;
constexpr char32_t GreekOmicron = 0x039F;
constexpr char32_t GreekUpsilon = 0x03A5;
constexpr char32_t GreekOmega = 0x03A9;
constexpr char32_t GreekEtaWithTonos = 0x0389;
constexpr char32_t GreekIotaWithDialytika = 0x03AA;
constexpr char32_t GreekUpsilonWithDialytika = 0x03AB;

bool CaseProperty(char32_t point, uint32 shift) noexcept {
    return ((casing::PropertyRecord(point) >> shift) & 1u) != 0;
}

// 결합 등급 0이나 230인 글자는 앞뒤 부호를 보는 조건(SpecialCasing.txt의 More_Above 등)을 끊는다.
bool StopsAccentContext(uint32 combiningClass) noexcept {
    return combiningClass == 0 || combiningClass == CombiningAbove;
}

// at부터 Case_Ignorable을 건너뛰고 처음 만난 글자가 Cased인지다(Final_Sigma의 뒤쪽 조건).
bool IsFollowedByCased(CasePosition at, CasePosition end) noexcept {
    for (; at != end; ++at) {
        if (!CaseProperty(*at, casing::CaseIgnorableShift)) {
            return CaseProperty(*at, casing::CasedShift);
        }
    }

    return false;
}

// at부터 조건을 끊는 첫 글자가 위에 놓이는 부호인지다(More_Above).
bool IsFollowedByMoreAbove(CasePosition at, CasePosition end) noexcept {
    for (; at != end; ++at) {
        const uint32 combining = casing::CombiningClassOf(*at);
        if (StopsAccentContext(combining)) {
            return combining == CombiningAbove;
        }
    }

    return false;
}

// at부터 조건을 끊는 첫 글자가 윗점인지다(Before_Dot).
bool IsFollowedByDotAbove(CasePosition at, CasePosition end) noexcept {
    for (; at != end; ++at) {
        if (StopsAccentContext(casing::CombiningClassOf(*at))) {
            return *at == CombiningDotAbove;
        }
    }

    return false;
}

// 앞에서 읽은 원본 글자들이 만드는 조건이다. 글자를 처리한 뒤 Advance한다.
class CaseContext {
public:
    void Advance(char32_t point) noexcept {
        if (!CaseProperty(point, casing::CaseIgnorableShift)) {
            afterCased_ = CaseProperty(point, casing::CasedShift);
        }

        if (StopsAccentContext(casing::CombiningClassOf(point))) {
            afterSoftDotted_ = CaseProperty(point, casing::SoftDottedShift);
            afterCapitalI_ = point == U'I';
        }
    }

    // 앞이 Cased이고 그 사이에 Case_Ignorable만 있는지다(Final_Sigma의 앞쪽 조건).
    bool AfterCased() const noexcept {
        return afterCased_;
    }

    // After_Soft_Dotted다.
    bool AfterSoftDotted() const noexcept {
        return afterSoftDotted_;
    }

    // After_I다.
    bool AfterCapitalI() const noexcept {
        return afterCapitalI_;
    }

private:
    bool afterCased_ = false;
    bool afterSoftDotted_ = false;
    bool afterCapitalI_ = false;
};

template <usize Count>
Result<void> AppendCasePoints(const char32_t (&points)[Count], StringBuilderBase& out) noexcept {
    for (const char32_t point : points) {
        if (auto appended = out.TryAppendCodePoint(point); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

// 조건 없는 대응이다: 전체 대응이 있으면 그것, 없으면 단순 대응이다.
template <usize FullCount, usize RangeCount>
Result<void> AppendMappedCase(const casing::FullCaseEntry (&full)[FullCount],
                              const casing::CaseRange (&ranges)[RangeCount], char32_t point,
                              StringBuilderBase& out) noexcept {
    usize low = 0;
    usize high = FullCount;
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const casing::FullCaseEntry& entry = full[middle];
        if (entry.codePoint == point) {
            for (uint32 index = 0; index < entry.length; ++index) {
                if (auto appended =
                        out.TryAppendCodePoint(casing::CaseSequences[entry.offset + index]);
                    !appended) {
                    return appended;
                }
            }

            return Result<void>::Success();
        }

        if (entry.codePoint < point) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return out.TryAppendCodePoint(casing::MapCaseRange(ranges, point));
}

// 그리스어 대문자 규칙이 보는 글자 하나다. upper가 0이면 그리스어 글자가 아니다.
struct GreekCaseLetter {
    char32_t upper = 0;
    bool vowel = false;
    bool accent = false;
    // 글자 자체에 든 갈림표와 뒤따르는 결합 갈림표다. 앞의 것만 합친 글자(Ϊ·Ϋ)가 된다.
    bool dialytika = false;
    bool combiningDialytika = false;
    uint32 iotaSubscripts = 0;
};

// 그리스어 글자 뒤의 결합 부호면 letter에 더하고 참이다. 강세처럼 쓰는 부호와 숨표·장단 표시는
// 대문자에서 사라진다.
bool AddGreekDiacritic(char32_t point, GreekCaseLetter& letter) noexcept {
    switch (point) {
    case 0x0300: // varia
    case 0x0301: // tonos, oxia
    case 0x0302: // perispomeni처럼 보이는 부호들
    case 0x0303:
    case 0x0311:
    case 0x0342: // perispomeni
        letter.accent = true;
        return true;
    case 0x0308: // dialytika
        letter.combiningDialytika = true;
        return true;
    case 0x0344: // dialytika tonos
        letter.combiningDialytika = true;
        letter.accent = true;
        return true;
    case 0x0345: // ypogegrammeni
        ++letter.iotaSubscripts;
        return true;
    case 0x0304: // macron
    case 0x0306: // breve
    case 0x0313: // psili
    case 0x0314: // dasia
    case 0x0343: // koronis
        return true;
    default:
        return false;
    }
}

bool IsGreekVowel(char32_t upper) noexcept {
    return upper == GreekAlpha || upper == GreekEpsilon || upper == GreekEta ||
           upper == GreekIota || upper == GreekOmicron || upper == GreekUpsilon ||
           upper == GreekOmega;
}

// point의 정규 분해에서 바탕 글자의 대문자와 부호를 얻는다. 대상은 그리스어 두 블록과 옴 기호의
// 그리스 문자 체계 글자다(콥트 문자는 아니다).
GreekCaseLetter ReadGreekLetter(char32_t point) noexcept {
    constexpr char32_t OhmSign = 0x2126;
    GreekCaseLetter letter;
    const bool inBlocks = (point >= 0x0370 && point <= 0x03FF) ||
                          (point >= 0x1F00 && point <= 0x1FFF) || point == OhmSign;
    if (!inBlocks || GetGeneralCategory(point) > GeneralCategory::Lo) {
        return letter;
    }

    const casing::DecompositionEntry* entry = casing::FindDecomposition(point);
    const char32_t base = entry != nullptr ? casing::DecompositionData[entry->offset] : point;
    if (GetScript(base) != StringView("Grek")) {
        return letter;
    }

    letter.upper = casing::MapCaseRange(casing::UpperRanges, base);
    letter.vowel = IsGreekVowel(letter.upper);
    if (entry != nullptr) {
        for (uint32 index = 1; index < entry->length; ++index) {
            (void)AddGreekDiacritic(casing::DecompositionData[entry->offset + index], letter);
        }
    }

    letter.dialytika = letter.combiningDialytika;
    letter.combiningDialytika = false;
    return letter;
}

// 앞 모음에서 강세를 뺐는지다. 뒤의 ι·υ에 갈림표를 더해 이중모음으로 읽히지 않게 한다.
enum class GreekAccentRemoval : uint8 {
    None,
    Precomposed,
    Combining
};

// 그리스어 글자 하나와 뒤따르는 부호를 대문자로 쓴다. next는 글자 다음 자리이고, 쓴 부호 뒤로
// 옮긴다.
Result<void> AppendGreekUpper(GreekCaseLetter letter, bool afterCased, CasePosition& next,
                              CasePosition end, GreekAccentRemoval& removal,
                              StringBuilderBase& out) noexcept {
    const bool iotaOrUpsilon = letter.upper == GreekIota || letter.upper == GreekUpsilon;
    if (letter.vowel && iotaOrUpsilon) {
        letter.dialytika = letter.dialytika || removal == GreekAccentRemoval::Precomposed;
        letter.combiningDialytika =
            letter.combiningDialytika || removal == GreekAccentRemoval::Combining;
    }

    const bool precomposedAccent = letter.accent;
    while (next != end && AddGreekDiacritic(*next, letter)) {
        ++next;
    }

    removal = GreekAccentRemoval::None;
    if (letter.vowel && letter.accent && !letter.dialytika) {
        removal =
            precomposedAccent ? GreekAccentRemoval::Precomposed : GreekAccentRemoval::Combining;
    }

    // 홀로 선 ή(또는)는 강세가 뜻을 가르므로 남긴다. 낱말 경계는 Final_Sigma와 같은 조건이다.
    bool addTonos = false;
    if (letter.upper == GreekEta && letter.accent && letter.iotaSubscripts == 0 && !afterCased &&
        !IsFollowedByCased(next, end)) {
        if (precomposedAccent) {
            letter.upper = GreekEtaWithTonos;
        } else {
            addTonos = true;
        }
    } else if (letter.dialytika && iotaOrUpsilon) {
        letter.upper =
            letter.upper == GreekIota ? GreekIotaWithDialytika : GreekUpsilonWithDialytika;
        letter.dialytika = false;
        letter.combiningDialytika = false;
    }

    if (auto appended = out.TryAppendCodePoint(letter.upper); !appended) {
        return appended;
    }

    if (letter.dialytika || letter.combiningDialytika) {
        if (auto appended = out.TryAppendCodePoint(CombiningDiaeresis); !appended) {
            return appended;
        }
    }

    if (addTonos) {
        if (auto appended = out.TryAppendCodePoint(CombiningAcute); !appended) {
            return appended;
        }
    }

    for (uint32 index = 0; index < letter.iotaSubscripts; ++index) {
        if (auto appended = out.TryAppendCodePoint(GreekIota); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

// 조건이 있는 대문자 대응이다. 여기서 쓴 글자면 handled가 참이다.
Result<void> AppendSpecialUpper(char32_t point, CaseMappingLanguage language,
                                const CaseContext& context, StringBuilderBase& out,
                                bool& handled) noexcept {
    handled = true;
    if (language == CaseMappingLanguage::Turkic && point == U'i') {
        return out.TryAppendCodePoint(CapitalDottedI);
    }

    if (language == CaseMappingLanguage::Lithuanian && point == CombiningDotAbove &&
        context.AfterSoftDotted()) {
        return Result<void>::Success();
    }

    if (language == CaseMappingLanguage::Armenian && point == ArmenianLigatureEchYiwn) {
        return AppendCasePoints({U'\u0535', U'\u054E'}, out);
    }

    handled = false;
    return Result<void>::Success();
}

Result<void> AppendLithuanianLower(char32_t point, CasePosition next, CasePosition end,
                                   StringBuilderBase& out, bool& handled) noexcept {
    handled = true;
    switch (point) {
    case 0x00CC:
        return AppendCasePoints({U'i', CombiningDotAbove, U'\u0300'}, out);
    case 0x00CD:
        return AppendCasePoints({U'i', CombiningDotAbove, U'\u0301'}, out);
    case 0x0128:
        return AppendCasePoints({U'i', CombiningDotAbove, U'\u0303'}, out);
    case U'I':
    case U'J':
    case 0x012E:
        if (IsFollowedByMoreAbove(next, end)) {
            return AppendCasePoints(
                {casing::MapCaseRange(casing::LowerRanges, point), CombiningDotAbove}, out);
        }

        break;
    default:
        break;
    }

    handled = false;
    return Result<void>::Success();
}

// 조건이 있는 소문자 대응이다. 여기서 쓴 글자면 handled가 참이다.
Result<void> AppendSpecialLower(char32_t point, CaseMappingLanguage language,
                                const CaseContext& context, CasePosition next, CasePosition end,
                                StringBuilderBase& out, bool& handled) noexcept {
    handled = true;
    if (point == CapitalSigma && context.AfterCased() && !IsFollowedByCased(next, end)) {
        return out.TryAppendCodePoint(SmallFinalSigma);
    }

    if (language == CaseMappingLanguage::Turkic) {
        if (point == CapitalDottedI) {
            return out.TryAppendCodePoint(U'i');
        }

        if (point == CombiningDotAbove && context.AfterCapitalI()) {
            return Result<void>::Success();
        }

        if (point == U'I' && !IsFollowedByDotAbove(next, end)) {
            return out.TryAppendCodePoint(SmallDotlessI);
        }
    }

    if (language == CaseMappingLanguage::Lithuanian) {
        return AppendLithuanianLower(point, next, end, out, handled);
    }

    handled = false;
    return Result<void>::Success();
}

bool IsAsciiText(StringView text) noexcept {
    for (const char byte : text) {
        if (static_cast<uint8>(byte) >= 0x80) {
            return false;
        }
    }

    return true;
}

// ASCII뿐인 입력을 바꾼다. 터키어의 i·I만 ASCII 밖으로 나가므로 그 언어는 이 길을 쓰지 않는다.
Result<void> AppendAsciiCase(StringView input, char first, char last,
                             StringBuilderBase& out) noexcept {
    constexpr char CaseBit = 0x20;
    for (const char byte : input) {
        const bool mapped = byte >= first && byte <= last;
        const char shown = mapped ? static_cast<char>(byte ^ CaseBit) : byte;
        if (auto appended = out.TryAppendAscii(shown); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

Result<void> AppendUpper(CodePointRange points, CaseMappingLanguage language,
                         StringBuilderBase& out) noexcept {
    CaseContext context;
    GreekAccentRemoval removal = GreekAccentRemoval::None;
    const CasePosition end = points.end();
    for (CasePosition at = points.begin(); at != end;) {
        const char32_t point = *at;
        ++at;
        if (language == CaseMappingLanguage::Greek) {
            const GreekCaseLetter letter = ReadGreekLetter(point);
            if (letter.upper != 0) {
                const bool afterCased = context.AfterCased();
                context.Advance(point);
                if (auto appended = AppendGreekUpper(letter, afterCased, at, end, removal, out);
                    !appended) {
                    return appended;
                }

                continue;
            }

            removal = GreekAccentRemoval::None;
        }

        bool handled = false;
        if (auto appended = AppendSpecialUpper(point, language, context, out, handled); !appended) {
            return appended;
        }

        context.Advance(point);
        if (handled) {
            continue;
        }

        if (auto appended =
                AppendMappedCase(casing::FullUpperEntries, casing::UpperRanges, point, out);
            !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

Result<void> AppendLower(CodePointRange points, CaseMappingLanguage language,
                         StringBuilderBase& out) noexcept {
    CaseContext context;
    const CasePosition end = points.end();
    for (CasePosition at = points.begin(); at != end;) {
        const char32_t point = *at;
        ++at;
        bool handled = false;
        if (auto appended = AppendSpecialLower(point, language, context, at, end, out, handled);
            !appended) {
            return appended;
        }

        context.Advance(point);
        if (handled) {
            continue;
        }

        if (auto appended =
                AppendMappedCase(casing::FullLowerEntries, casing::LowerRanges, point, out);
            !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

enum class CaseDirection : uint8 {
    Upper,
    Lower
};

// 결과를 임시 builder에 만든 뒤 out에 한 번에 붙인다(실패하면 out은 그대로).
Result<void> MapCase(StringView input, CaseMappingLanguage language, CaseDirection direction,
                     StringBuilderBase& out) noexcept {
    auto points = casing::CheckedCodePoints(input);
    if (!points) {
        return Result<void>::Failure(points.Error());
    }

    StringBuilder<256> result(out.GetAllocator());
    auto mapped = Result<void>::Success();
    if (language != CaseMappingLanguage::Turkic && IsAsciiText(input)) {
        mapped = direction == CaseDirection::Upper ? AppendAsciiCase(input, 'a', 'z', result)
                                                   : AppendAsciiCase(input, 'A', 'Z', result);
    } else {
        mapped = direction == CaseDirection::Upper ? AppendUpper(points.Value(), language, result)
                                                   : AppendLower(points.Value(), language, result);
    }

    if (!mapped) {
        return mapped;
    }

    return out.TryAppend(result.View());
}

} // namespace

Result<void> TryToUpper(StringView input, CaseMappingLanguage language,
                        StringBuilderBase& out) noexcept {
    return MapCase(input, language, CaseDirection::Upper, out);
}

Result<void> TryToLower(StringView input, CaseMappingLanguage language,
                        StringBuilderBase& out) noexcept {
    return MapCase(input, language, CaseDirection::Lower, out);
}

} // namespace rocks
