#include <Base/InitializerList.h>
#include <Localization/CultureTag.h>
#include <Core/Algorithms.h>
#include <Core/Text/Unicode.h>
#include "CldrTables.generated.h"

// 언어 태그(Docs/Design/Localization 8.2절 — LZ3b). 표는 CldrTables.generated.h(5.5절)다.
namespace rocks::detail {

namespace {

// BCP 47 subtag 길이다(8.2절 문법).
constexpr usize CultureScriptBytes = 4;
constexpr usize CultureMinLanguageBytes = 2;
constexpr usize CultureMaxLanguageBytes = 8;
constexpr usize CultureReservedLanguageBytes = 4;
constexpr usize CultureMaxPackedLanguageBytes = 3;
constexpr usize CultureRegionLetterBytes = 2;
constexpr usize CultureRegionDigitBytes = 3;
constexpr usize CultureMinVariantBytes = 4;
constexpr usize CultureMinLongVariantBytes = 5;
constexpr usize CultureMaxVariantBytes = 8;
// 64 byte 안에 들어가는 변이형 수의 상한이다(언어 2 byte + 변이형마다 `-`와 4 byte 이상).
constexpr usize CultureMaxVariants =
    (MaxCultureTagBytes - CultureMinLanguageBytes) / (CultureMinVariantBytes + 1);
constexpr usize CultureMaxSubtags = MaxCultureTagBytes / 2 + 1;
// 확장형(언어 2 + -Xxxx + -XX 이상) 뒤에 들어가는 변이형 수의 상한이다.
constexpr usize CultureMaxExpandedVariants =
    (MaxCultureTagBytes -
     (CultureMinLanguageBytes + 1 + CultureScriptBytes + 1 + CultureRegionLetterBytes)) /
    (CultureMinVariantBytes + 1);
// 사슬 단계의 상한: 처음 1 + 변이형 떼기 + parent 이동마다 그 단계와 지역 떼기 한 단계 + 마지막
// 지역 떼기 1. parentLocales 깊이(MaxParentDepth)는 생성 표가 준다(키 그대로 따라간 깊이).
static_assert(1 + CultureMaxExpandedVariants + 2 * cldr::MaxParentDepth + 1 <= MaxCultureChainSteps,
              "MaxCultureChainSteps no longer covers the deepest CLDR chain");
// UTS #35 Add Likely Subtags의 찾는 후보 수다(언어-문자-지역, 언어-문자, 언어-지역, 언어).
constexpr usize CultureLikelyCandidateCount = 4;
constexpr StringView CultureRootLanguage = "und";
// 모르는 문자 체계·지역의 코드다. likely subtags는 없는 것으로 본다(UTS #35, ICU 79와 같다).
constexpr StringView CultureUnknownScript = "Zzzz";
constexpr StringView CultureUnknownRegion = "ZZ";

struct CulturePairLess {
    bool operator()(const cldr::TagPair& pair, uint32 key) const noexcept {
        return pair.key < key;
    }

    bool operator()(uint32 key, const cldr::TagPair& pair) const noexcept {
        return key < pair.key;
    }
};

struct CultureCodeLess {
    bool operator()(uint32 left, uint32 right) const noexcept {
        return left < right;
    }
};

bool CultureIsAlpha(char value) noexcept {
    return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z');
}

bool CultureIsDigit(char value) noexcept {
    return value >= '0' && value <= '9';
}

char CultureLower(char value) noexcept {
    return value >= 'A' && value <= 'Z' ? static_cast<char>(value - 'A' + 'a') : value;
}

char CultureUpper(char value) noexcept {
    return value >= 'a' && value <= 'z' ? static_cast<char>(value - 'a' + 'A') : value;
}

bool CultureAllAlpha(StringView text) noexcept {
    for (usize index = 0; index < text.ByteCount(); ++index) {
        if (!CultureIsAlpha(text.Data()[index])) {
            return false;
        }
    }

    return true;
}

bool CultureAllDigits(StringView text) noexcept {
    for (usize index = 0; index < text.ByteCount(); ++index) {
        if (!CultureIsDigit(text.Data()[index])) {
            return false;
        }
    }

    return true;
}

// a = 1 .. z = 26, 첫 글자가 높은 자리다. 2–3 글자가 아니면 0이다(표에 없는 언어).
uint32 CulturePackLanguage(StringView language) noexcept {
    if (language.ByteCount() < CultureMinLanguageBytes ||
        language.ByteCount() > CultureMaxPackedLanguageBytes || !CultureAllAlpha(language)) {
        return 0;
    }

    uint32 value = 0;
    for (usize index = 0; index < CultureMaxPackedLanguageBytes; ++index) {
        const uint32 letter =
            index < language.ByteCount()
                ? static_cast<uint32>(CultureLower(language.Data()[index]) - 'a' + 1)
                : 0u;
        value = (value << cldr::LanguageLetterBits) | letter;
    }

    return value;
}

// 생성 표의 코드 꼴이다: 첫 글자가 높은 byte, 문자 체계는 4 byte(첫 글자 대문자), 지역은 3 byte.
uint32 CulturePackCode(StringView code, usize width, bool titleCase) noexcept {
    uint32 value = 0;
    for (usize index = 0; index < width; ++index) {
        char letter = index < code.ByteCount() ? code.Data()[index] : '\0';
        letter = titleCase && index != 0 ? CultureLower(letter) : CultureUpper(letter);
        value = (value << 8) | static_cast<uint8>(letter);
    }

    return value;
}

// 코드 번호(표 위치 + 1)다. 표에 없으면 0이다.
uint32 CultureCodeNumber(Span<const uint32> codes, uint32 packed) noexcept {
    const usize index = algo::BinarySearch(codes, packed, CultureCodeLess{});
    return index == algo::NotFound ? 0 : static_cast<uint32>(index + 1);
}

uint32 CultureScriptNumber(StringView script) noexcept {
    return CultureCodeNumber(Span<const uint32>(cldr::ScriptCodes),
                             CulturePackCode(script, CultureScriptBytes, true));
}

uint32 CultureRegionPacked(StringView region) noexcept {
    return CulturePackCode(region, CultureRegionDigitBytes, false);
}

uint32 CultureRegionNumber(StringView region) noexcept {
    return CultureCodeNumber(Span<const uint32>(cldr::RegionCodes), CultureRegionPacked(region));
}

uint32 CultureKey(uint32 language, uint32 script, uint32 region) noexcept {
    return (language << cldr::TagLanguageShift) | (script << cldr::TagScriptShift) | region;
}

const cldr::TagPair* CultureFind(Span<const cldr::TagPair> table, uint32 key) noexcept {
    const usize index = algo::BinarySearch(table, key, CulturePairLess{});
    return index == algo::NotFound ? nullptr : &table[index];
}

// 묶은 태그를 글자로 푼 것이다. 뷰는 이 값 안을 가리킨다.
struct CultureFields {
    char language[CultureMaxPackedLanguageBytes] = {};
    usize languageLength = 0;
    char script[CultureScriptBytes] = {};
    usize scriptLength = 0;
    char region[CultureRegionDigitBytes] = {};
    usize regionLength = 0;

    StringView Language() const noexcept {
        return StringView(language, languageLength);
    }

    StringView Script() const noexcept {
        return StringView(script, scriptLength);
    }

    StringView Region() const noexcept {
        return StringView(region, regionLength);
    }
};

void CultureDecodeCode(uint32 packed, usize width, char* out, usize& length) noexcept {
    length = 0;
    for (usize index = 0; index < width; ++index) {
        const char letter = static_cast<char>((packed >> (8 * (width - 1 - index))) & 0xFFu);
        if (letter == '\0') {
            break;
        }

        out[length++] = letter;
    }
}

CultureFields CultureDecode(uint32 tag) noexcept {
    CultureFields fields;
    const uint32 language = tag >> cldr::TagLanguageShift;
    constexpr uint32 letterMask = (1u << cldr::LanguageLetterBits) - 1;
    for (usize index = 0; index < CultureMaxPackedLanguageBytes; ++index) {
        const uint32 shift = static_cast<uint32>((CultureMaxPackedLanguageBytes - 1 - index) *
                                                 cldr::LanguageLetterBits);
        const uint32 letter = (language >> shift) & letterMask;
        if (letter != 0) {
            fields.language[fields.languageLength++] = static_cast<char>('a' + letter - 1);
        }
    }

    const uint32 script = (tag >> cldr::TagScriptShift) & cldr::TagScriptMask;
    if (script != 0) {
        CultureDecodeCode(cldr::ScriptCodes[script - 1], CultureScriptBytes, fields.script,
                          fields.scriptLength);
    }

    const uint32 region = tag & cldr::TagRegionMask;
    if (region != 0) {
        CultureDecodeCode(cldr::RegionCodes[region - 1], CultureRegionDigitBytes, fields.region,
                          fields.regionLength);
    }

    return fields;
}

bool CultureViewBefore(StringView left, StringView right) noexcept {
    const usize common =
        left.ByteCount() < right.ByteCount() ? left.ByteCount() : right.ByteCount();
    for (usize index = 0; index < common; ++index) {
        const uint8 a = static_cast<uint8>(left.Data()[index]);
        const uint8 b = static_cast<uint8>(right.Data()[index]);
        if (a != b) {
            return a < b;
        }
    }

    return left.ByteCount() < right.ByteCount();
}

// 변이형 목록을 나눈다(Variants()는 정규화했으므로 늘 CultureMaxVariants 이하다).
usize CultureSplitVariants(StringView variants, StringView (&out)[CultureMaxVariants]) noexcept {
    usize count = 0;
    usize start = 0;
    for (usize index = 0; index <= variants.ByteCount(); ++index) {
        if (index == variants.ByteCount() || variants.Data()[index] == '-') {
            if (index > start) {
                out[count++] = variants.SliceBytes(start, index - start);
            }

            start = index + 1;
        }
    }

    return count;
}

} // namespace

struct CultureTagBuilder {
    // 필드를 정규화한 대소문자로 이어 태그를 만든다. 뷰는 결과 밖을 가리켜야 한다. 변이형은 이미
    // 정렬했다고 본다.
    static Result<CultureTag> Make(StringView language, StringView script, StringView region,
                                   Span<const StringView> variants) noexcept {
        usize total = language.ByteCount();
        if (!script.IsEmpty()) {
            total += 1 + script.ByteCount();
        }

        if (!region.IsEmpty()) {
            total += 1 + region.ByteCount();
        }

        for (usize index = 0; index < variants.Size(); ++index) {
            total += 1 + variants[index].ByteCount();
        }

        if (total > MaxCultureTagBytes) {
            return Result<CultureTag>::Failure(ErrorCode::CapacityExceeded);
        }

        CultureTag tag;
        usize at = 0;
        for (usize index = 0; index < language.ByteCount(); ++index) {
            tag.bytes_[at++] = CultureLower(language.Data()[index]);
        }

        if (!script.IsEmpty()) {
            tag.bytes_[at++] = '-';
            for (usize index = 0; index < script.ByteCount(); ++index) {
                const char letter = script.Data()[index];
                tag.bytes_[at++] = index == 0 ? CultureUpper(letter) : CultureLower(letter);
            }
        }

        if (!region.IsEmpty()) {
            tag.bytes_[at++] = '-';
            for (usize index = 0; index < region.ByteCount(); ++index) {
                tag.bytes_[at++] = CultureUpper(region.Data()[index]);
            }
        }

        for (usize variant = 0; variant < variants.Size(); ++variant) {
            tag.bytes_[at++] = '-';
            for (usize index = 0; index < variants[variant].ByteCount(); ++index) {
                tag.bytes_[at++] = CultureLower(variants[variant].Data()[index]);
            }
        }

        tag.length_ = static_cast<uint8>(at);
        tag.languageLength_ = static_cast<uint8>(language.ByteCount());
        tag.scriptLength_ = static_cast<uint8>(script.ByteCount());
        tag.regionLength_ = static_cast<uint8>(region.ByteCount());
        tag.variantCount_ = static_cast<uint8>(variants.Size());
        return Result<CultureTag>::Success(tag);
    }

    static Result<CultureTag> Parse(StringView text) noexcept;
};

namespace {

// 표기 그대로의 부모 키를 찾는다. 문자 체계가 그 언어(+지역)의 비교형 문자 체계와 같으면 문자
// 체계를 뺀 꼴로도 찾는다(표 키가 pt-AO·nb처럼 짧은 꼴이라 — 8.2절). 없으면 nullptr이다.
Result<const cldr::TagPair*> CultureFindParent(const CultureTag& step) noexcept {
    const Span<const cldr::TagPair> parents(cldr::ParentLocales);
    const uint32 language = CulturePackLanguage(step.Language());
    if (language == 0 || !step.Variants().IsEmpty()) {
        return Result<const cldr::TagPair*>::Success(nullptr);
    }

    const uint32 script = step.Script().IsEmpty() ? 0 : CultureScriptNumber(step.Script());
    const uint32 region = step.Region().IsEmpty() ? 0 : CultureRegionNumber(step.Region());
    const bool scriptKnown = step.Script().IsEmpty() || script != 0;
    const bool regionKnown = step.Region().IsEmpty() || region != 0;
    if (!scriptKnown || !regionKnown) {
        return Result<const cldr::TagPair*>::Success(nullptr);
    }

    if (const cldr::TagPair* exact = CultureFind(parents, CultureKey(language, script, region))) {
        return Result<const cldr::TagPair*>::Success(exact);
    }

    if (step.Script().IsEmpty()) {
        return Result<const cldr::TagPair*>::Success(nullptr);
    }

    auto stripped = CultureTagBuilder::Make(step.Language(), {}, step.Region(), {});
    if (!stripped) {
        return Result<const cldr::TagPair*>::Failure(stripped.Error());
    }

    auto form = CultureMatchForm(stripped.Value());
    if (!form) {
        // 문자 체계 없이는 표에서 찾지 못하는 언어(und-문자로만 확장되는 언어)는 짧은 키가 없다.
        if (form.Error() == ErrorCode::Unsupported) {
            return Result<const cldr::TagPair*>::Success(nullptr);
        }

        return Result<const cldr::TagPair*>::Failure(form.Error());
    }

    if (form.Value().Script() != step.Script()) {
        return Result<const cldr::TagPair*>::Success(nullptr);
    }

    return Result<const cldr::TagPair*>::Success(
        CultureFind(parents, CultureKey(language, 0, region)));
}

// 읽은 태그의 칸이다. 글자는 모두 소문자이고 뷰는 입력 사본이나 생성 표를 가리킨다.
struct CultureSubtags {
    StringView language;
    StringView script;
    StringView region;
    StringView variants[CultureMaxVariants];
    usize variantCount = 0;

    usize FindVariant(StringView variant) const noexcept {
        for (usize index = 0; index < variantCount; ++index) {
            if (variants[index] == variant) {
                return index;
            }
        }

        return IndexNone;
    }

    void RemoveVariant(usize index) noexcept {
        for (--variantCount; index < variantCount; ++index) {
            variants[index] = variants[index + 1];
        }
    }

    // 변이형을 글자 순으로 정렬한다(UTS #35).
    void SortVariants() noexcept {
        for (usize index = 1; index < variantCount; ++index) {
            for (usize at = index; at > 0 && CultureViewBefore(variants[at], variants[at - 1]);
                 --at) {
                const StringView swap = variants[at];
                variants[at] = variants[at - 1];
                variants[at - 1] = swap;
            }
        }
    }
};

StringView CultureTableText(const char* text) noexcept {
    usize length = 0;
    while (text[length] != '\0') {
        ++length;
    }

    return StringView(text, length);
}

// 표의 from과 같은 글자의 to다. 없으면 빈 뷰다.
StringView CultureFindText(Span<const cldr::TextPair> table, StringView text) noexcept {
    for (const cldr::TextPair& pair : table) {
        if (CultureTableText(pair.from) == text) {
            return CultureTableText(pair.to);
        }
    }

    return StringView();
}

// 문법 밖 앞부분(extlang zh-yue, irregular grandfathered i-klingon)을 대체로 바꾸고 out에 쓴다.
// i-…는 태그 전체일 때만 별칭이고, 나머지는 뒤에 subtag가 더 있어도 된다(zh-cmn-Hans-CN). 바꿀
// 것이 없으면 text 그대로다. 대체가 더 길어 out을 넘으면 빈 뷰다.
StringView CultureReplacePrefix(StringView text, char (&out)[MaxCultureTagBytes]) noexcept {
    for (const cldr::TextPair& pair : cldr::PrefixAliases) {
        const StringView from = CultureTableText(pair.from);
        if (text.ByteCount() < from.ByteCount() || text.SliceBytes(0, from.ByteCount()) != from) {
            continue;
        }

        const StringView rest =
            text.SliceBytes(from.ByteCount(), text.ByteCount() - from.ByteCount());
        const bool whole = from.Data()[1] == '-';
        if (!rest.IsEmpty() && (whole || rest.Data()[0] != '-')) {
            continue;
        }

        const StringView to = CultureTableText(pair.to);
        if (to.ByteCount() + rest.ByteCount() > MaxCultureTagBytes) {
            return StringView();
        }

        usize length = 0;
        for (const StringView part : {to, rest}) {
            for (usize index = 0; index < part.ByteCount(); ++index) {
                out[length++] = part.Data()[index];
            }
        }

        return StringView(out, length);
    }

    return text;
}

// 규칙이 보는 칸이 태그에 모두 있으면 바꾸고 참이다. 규칙이 본 지역·변이형은 빠지고, 대체의 문자
// 체계·지역은 빈 칸만 채운다(UTS #35 부록 C).
bool CultureApplyRule(const cldr::LanguageRule& rule, CultureSubtags& tag) noexcept {
    const StringView language = CultureTableText(rule.language);
    const StringView region = CultureTableText(rule.region);
    if ((!language.IsEmpty() && language != tag.language) ||
        (!region.IsEmpty() && CultureRegionPacked(region) != CultureRegionPacked(tag.region))) {
        return false;
    }

    for (const char* variant : rule.variants) {
        const StringView wanted = CultureTableText(variant);
        if (!wanted.IsEmpty() && tag.FindVariant(wanted) == IndexNone) {
            return false;
        }
    }

    for (const char* variant : rule.variants) {
        if (const usize found = tag.FindVariant(CultureTableText(variant)); found != IndexNone) {
            tag.RemoveVariant(found);
        }
    }

    if (const StringView to = CultureTableText(rule.toLanguage); !to.IsEmpty()) {
        tag.language = to;
    }

    if (!region.IsEmpty()) {
        tag.region = StringView();
    }

    if (tag.region.IsEmpty()) {
        tag.region = CultureTableText(rule.toRegion);
    }

    if (tag.script.IsEmpty()) {
        tag.script = CultureTableText(rule.toScript);
    }

    // 규칙은 넣는 수보다 많은 변이형을 뺀다(hepburn-heploc → alalc97) — 자리가 있다.
    if (const StringView to = CultureTableText(rule.toVariant);
        !to.IsEmpty() && tag.FindVariant(to) == IndexNone) {
        tag.variants[tag.variantCount++] = to;
    }

    return true;
}

enum class CultureRuleScope : uint8 {
    // 언어를 적은 규칙(zh-hakka)이다.
    OneLanguage,
    // 모든 언어의 규칙(und-aaland)이다.
    AnyLanguage
};

// 여러 subtag 언어 별칭을 더 맞는 것이 없을 때까지 바꾼다. 바꿀 때마다 변이형이나 지역이 하나 이상
// 줄어 끝난다.
void CultureApplyRules(CultureSubtags& tag, CultureRuleScope scope) noexcept {
    // 규칙은 모두 지역이나 변이형을 본다.
    bool changed = true;
    while (changed && (!tag.region.IsEmpty() || tag.variantCount != 0)) {
        changed = false;
        for (const cldr::LanguageRule& rule : cldr::LanguageRules) {
            const bool anyLanguage = CultureTableText(rule.language).IsEmpty();
            if (anyLanguage == (scope == CultureRuleScope::AnyLanguage) &&
                CultureApplyRule(rule, tag)) {
                changed = true;
                break;
            }
        }
    }
}

// 대체가 여럿인 지역(YU → RS·ME)에서 고른다: 언어(+문자 체계)의 대표 지역이 목록에 있으면 그것,
// 없으면 첫 값이다(UTS #35).
Result<uint32> CultureChooseRegion(const cldr::TerritoryChoice& choice,
                                   const CultureSubtags& tag) noexcept {
    const Span<const uint32> regions =
        Span<const uint32>(cldr::TerritoryChoiceRegions).Slice(choice.first, choice.count);
    auto base = CultureTagBuilder::Make(tag.language, tag.script, {}, {});
    if (!base) {
        return Result<uint32>::Failure(base.Error());
    }

    const auto likely = ExpandCultureTag(base.Value());
    if (likely) {
        const uint32 packed = CultureRegionPacked(likely.Value().Region());
        for (const uint32 region : regions) {
            if (region == packed) {
                return Result<uint32>::Success(region);
            }
        }
    }

    // 표에 없는 언어다(Unsupported). 태그는 짧아서 길이 오류는 나지 않는다.
    return Result<uint32>::Success(regions[0]);
}

const cldr::TerritoryChoice* CultureFindChoice(uint32 packed) noexcept {
    for (const cldr::TerritoryChoice& choice : cldr::TerritoryChoices) {
        if (choice.key == packed) {
            return &choice;
        }
    }

    return nullptr;
}

} // namespace

Result<CultureTag> CultureTagBuilder::Parse(StringView text) noexcept {
    if (text.IsEmpty()) {
        return Result<CultureTag>::Failure(ErrorCode::InvalidArgument);
    }

    if (text.ByteCount() > MaxCultureTagBytes) {
        return Result<CultureTag>::Failure(ErrorCode::CapacityExceeded);
    }

    // 소문자로 옮기고 `_`를 `-`로 바꾼다. 문자 체계·지역의 대소문자는 Make가 맞춘다.
    char lower[MaxCultureTagBytes];
    for (usize index = 0; index < text.ByteCount(); ++index) {
        const char letter = text.Data()[index];
        if (letter == '_' || letter == '-') {
            lower[index] = '-';
        } else if (CultureIsAlpha(letter) || CultureIsDigit(letter)) {
            lower[index] = CultureLower(letter);
        } else {
            return Result<CultureTag>::Failure(ErrorCode::InvalidArgument);
        }
    }

    char replaced[MaxCultureTagBytes];
    const StringView normalized =
        CultureReplacePrefix(StringView(lower, text.ByteCount()), replaced);
    if (normalized.IsEmpty()) {
        return Result<CultureTag>::Failure(ErrorCode::CapacityExceeded);
    }

    StringView subtags[CultureMaxSubtags];
    usize subtagCount = 0;
    usize start = 0;
    for (usize index = 0; index <= normalized.ByteCount(); ++index) {
        if (index == normalized.ByteCount() || normalized.Data()[index] == '-') {
            if (index == start) {
                return Result<CultureTag>::Failure(ErrorCode::InvalidArgument);
            }

            subtags[subtagCount++] = normalized.SliceBytes(start, index - start);
            start = index + 1;
        }
    }

    CultureSubtags tag;
    tag.language = subtags[0];
    const usize languageBytes = tag.language.ByteCount();
    if (!CultureAllAlpha(tag.language) || languageBytes < CultureMinLanguageBytes ||
        languageBytes == CultureReservedLanguageBytes || languageBytes > CultureMaxLanguageBytes) {
        return Result<CultureTag>::Failure(ErrorCode::InvalidArgument);
    }

    // 순서: script → region → variant. 앞 칸으로 돌아가거나 문법 밖 subtag(extlang·singleton)는
    // 거부한다.
    enum class Stage {
        Script,
        Region,
        Variant
    };

    Stage stage = Stage::Script;
    for (usize index = 1; index < subtagCount; ++index) {
        const StringView subtag = subtags[index];
        const usize bytes = subtag.ByteCount();
        if (stage == Stage::Script && bytes == CultureScriptBytes && CultureAllAlpha(subtag)) {
            tag.script = subtag;
            stage = Stage::Region;
            continue;
        }

        if (stage != Stage::Variant &&
            ((bytes == CultureRegionLetterBytes && CultureAllAlpha(subtag)) ||
             (bytes == CultureRegionDigitBytes && CultureAllDigits(subtag)))) {
            tag.region = subtag;
            stage = Stage::Variant;
            continue;
        }

        const bool longVariant =
            bytes >= CultureMinLongVariantBytes && bytes <= CultureMaxVariantBytes;
        const bool digitVariant =
            bytes == CultureMinVariantBytes && CultureIsDigit(subtag.Data()[0]);
        if (!longVariant && !digitVariant) {
            return Result<CultureTag>::Failure(ErrorCode::InvalidArgument);
        }

        tag.variants[tag.variantCount++] = subtag;
        stage = Stage::Variant;
    }

    // 같은 변이형이 둘이면 거부한다.
    tag.SortVariants();
    for (usize index = 1; index < tag.variantCount; ++index) {
        if (tag.variants[index] == tag.variants[index - 1]) {
            return Result<CultureTag>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // CLDR 별칭(UTS #35 부록 C): 언어를 적은 여러 subtag 별칭, 한 subtag 언어 별칭, 모든 언어의
    // 별칭, 문자 체계, 지역, 변이형 순이다. 생성기가 대체가 다시 별칭이 아님을 확인했으므로 한
    // 번씩이면 된다. 언어나 지역이 바뀐 뒤에는 새 값으로 언어를 적은 별칭을 다시 본다(cmn-hakka →
    // hak, sgn-DD → gsg).
    CultureApplyRules(tag, CultureRuleScope::OneLanguage);
    CultureFields languageAlias;
    if (const uint32 packed = CulturePackLanguage(tag.language); packed != 0) {
        if (const cldr::TagPair* alias =
                CultureFind(Span<const cldr::TagPair>(cldr::LanguageAliases), packed)) {
            languageAlias = CultureDecode(alias->value);
            tag.language = languageAlias.Language();
            if (tag.script.IsEmpty()) {
                tag.script = languageAlias.Script();
            }

            if (tag.region.IsEmpty()) {
                tag.region = languageAlias.Region();
            }

            CultureApplyRules(tag, CultureRuleScope::OneLanguage);
        }
    }

    CultureApplyRules(tag, CultureRuleScope::AnyLanguage);
    if (const StringView script =
            CultureFindText(Span<const cldr::TextPair>(cldr::ScriptAliases), tag.script);
        !script.IsEmpty()) {
        tag.script = script;
    }

    CultureFields regionAlias;
    if (!tag.region.IsEmpty()) {
        const uint32 packed = CultureRegionPacked(tag.region);
        uint32 region = 0;
        if (const cldr::TagPair* alias =
                CultureFind(Span<const cldr::TagPair>(cldr::TerritoryAliases), packed)) {
            region = cldr::RegionCodes[alias->value - 1];
        } else if (const cldr::TerritoryChoice* choice = CultureFindChoice(packed)) {
            auto chosen = CultureChooseRegion(*choice, tag);
            if (!chosen) {
                return Result<CultureTag>::Failure(chosen.Error());
            }

            region = chosen.Value();
        }

        if (region != 0) {
            CultureDecodeCode(region, CultureRegionDigitBytes, regionAlias.region,
                              regionAlias.regionLength);
            tag.region = regionAlias.Region();
            CultureApplyRules(tag, CultureRuleScope::OneLanguage);
        }
    }

    for (usize index = 0; index < tag.variantCount;) {
        const StringView variant =
            CultureFindText(Span<const cldr::TextPair>(cldr::VariantAliases), tag.variants[index]);
        if (variant.IsEmpty()) {
            ++index;
        } else if (tag.FindVariant(variant) != IndexNone) {
            tag.RemoveVariant(index);
        } else {
            tag.variants[index++] = variant;
        }
    }

    tag.SortVariants();
    return Make(tag.language, tag.script, tag.region,
                Span<const StringView>(tag.variants, tag.variantCount));
}

} // namespace rocks::detail

namespace rocks {

Result<CultureTag> CultureTag::Parse(StringView text) noexcept {
    return detail::CultureTagBuilder::Parse(text);
}

StringView CultureTag::View() const noexcept {
    return StringView(bytes_, length_);
}

StringView CultureTag::Language() const noexcept {
    return StringView(bytes_, languageLength_);
}

StringView CultureTag::Script() const noexcept {
    return scriptLength_ == 0 ? StringView()
                              : StringView(bytes_ + languageLength_ + 1, scriptLength_);
}

StringView CultureTag::Region() const noexcept {
    if (regionLength_ == 0) {
        return StringView();
    }

    const usize offset = languageLength_ + (scriptLength_ == 0 ? 0 : scriptLength_ + 1) + 1;
    return StringView(bytes_ + offset, regionLength_);
}

StringView CultureTag::Variants() const noexcept {
    if (variantCount_ == 0) {
        return StringView();
    }

    const usize offset = languageLength_ + (scriptLength_ == 0 ? 0 : scriptLength_ + 1) +
                         (regionLength_ == 0 ? 0 : regionLength_ + 1) + 1;
    return StringView(bytes_ + offset, length_ - offset);
}

usize CultureTag::SubtagCount() const noexcept {
    if (length_ == 0) {
        return 0;
    }

    return 1 + (scriptLength_ == 0 ? 0 : 1) + (regionLength_ == 0 ? 0 : 1) + variantCount_;
}

bool IsPseudoCulture(const CultureTag& tag) noexcept {
    const StringView view = tag.View();
    return view == StringView("pseudo") || view == StringView("en-XA");
}

bool IsRightToLeftCulture(const CultureTag& tag) noexcept {
    if (tag.IsEmpty() || IsPseudoCulture(tag)) {
        return false;
    }

    // 방향은 변이형과 무관하다. 빼고 찾아야 긴 태그의 확장형이 넘치지 않는다.
    auto base = detail::CultureTagBuilder::Make(tag.Language(), tag.Script(), tag.Region(), {});
    if (!base) {
        return false;
    }

    const auto likely = ExpandCultureTag(base.Value());
    // 표에 없는 언어도 문자 체계를 적었으면 그것으로 안다(xx-Arab).
    const StringView script = likely ? likely.Value().Script() : tag.Script();
    // ISO 15924의 변형 code는 Script 값이 아니다: Aran은 아랍 문자, Syre·Syrj·Syrn은 시리아 문자다.
    return script == "Aran" || script == "Syre" || script == "Syrj" || script == "Syrn" ||
           IsRightToLeftScript(script);
}

Result<CultureTag> ExpandCultureTag(const CultureTag& tag) noexcept {
    if (tag.IsEmpty()) {
        return Result<CultureTag>::Failure(ErrorCode::InvalidArgument);
    }

    // CLDR 49판 UTS #35 Add Likely Subtags(ICU 79 LikelySubtags::maximize와 같다): Zzzz·ZZ는 없는
    // 것으로 보고, und가 아닌 언어에 문자 체계·지역이 다 있으면 찾지 않는다. 아니면 언어-문자-지역,
    // 언어-문자, 언어-지역, 언어 순으로 찾는다(und도 표의 und 키를 같은 순서로). 표에 없는 코드가
    // 든 후보는 건너뛴다.
    const StringView givenScript =
        tag.Script() == detail::CultureUnknownScript ? StringView() : tag.Script();
    const StringView givenRegion =
        tag.Region() == detail::CultureUnknownRegion ? StringView() : tag.Region();
    const bool rootLanguage = tag.Language() == detail::CultureRootLanguage;
    StringView variants[detail::CultureMaxVariants];
    const usize variantCount = detail::CultureSplitVariants(tag.Variants(), variants);
    if (!rootLanguage && !givenScript.IsEmpty() && !givenRegion.IsEmpty()) {
        return detail::CultureTagBuilder::Make(tag.Language(), givenScript, givenRegion,
                                               Span<const StringView>(variants, variantCount));
    }

    const uint32 language = detail::CulturePackLanguage(tag.Language());
    const uint32 script = givenScript.IsEmpty() ? 0 : detail::CultureScriptNumber(givenScript);
    const uint32 region = givenRegion.IsEmpty() ? 0 : detail::CultureRegionNumber(givenRegion);
    uint32 candidates[detail::CultureLikelyCandidateCount];
    usize candidateCount = 0;
    if (language != 0) {
        if (script != 0 && region != 0) {
            candidates[candidateCount++] = detail::CultureKey(language, script, region);
        }

        if (script != 0) {
            candidates[candidateCount++] = detail::CultureKey(language, script, 0);
        }

        if (region != 0) {
            candidates[candidateCount++] = detail::CultureKey(language, 0, region);
        }

        candidates[candidateCount++] = detail::CultureKey(language, 0, 0);
    }

    const Span<const detail::cldr::TagPair> likely(detail::cldr::LikelySubtags);
    const detail::cldr::TagPair* match = nullptr;
    for (usize index = 0; index < candidateCount && match == nullptr; ++index) {
        match = detail::CultureFind(likely, candidates[index]);
    }

    if (match == nullptr) {
        return Result<CultureTag>::Failure(ErrorCode::Unsupported);
    }

    const detail::CultureFields filled = detail::CultureDecode(match->value);
    return detail::CultureTagBuilder::Make(rootLanguage ? filled.Language() : tag.Language(),
                                           givenScript.IsEmpty() ? filled.Script() : givenScript,
                                           givenRegion.IsEmpty() ? filled.Region() : givenRegion,
                                           Span<const StringView>(variants, variantCount));
}

Result<CultureTag> CultureMatchForm(const CultureTag& tag) noexcept {
    auto expanded = ExpandCultureTag(tag);
    if (!expanded) {
        return expanded;
    }

    StringView variants[detail::CultureMaxVariants];
    const usize variantCount = detail::CultureSplitVariants(tag.Variants(), variants);
    // ZZ는 지역이 없는 것으로 본다(확장형과 같다).
    const StringView region =
        tag.Region() == detail::CultureUnknownRegion ? StringView() : tag.Region();
    return detail::CultureTagBuilder::Make(expanded.Value().Language(), expanded.Value().Script(),
                                           region, Span<const StringView>(variants, variantCount));
}

Result<CultureChain> BuildCultureChain(const CultureTag& requested) noexcept {
    auto first = ExpandCultureTag(requested);
    if (!first) {
        return Result<CultureChain>::Failure(first.Error());
    }

    CultureChain chain;
    CultureTag step = first.Value();
    while (true) {
        if (chain.count == MaxCultureChainSteps) {
            return Result<CultureChain>::Failure(ErrorCode::CapacityExceeded);
        }

        chain.steps[chain.count++] = step;
        auto parent = detail::CultureFindParent(step);
        if (!parent) {
            return Result<CultureChain>::Failure(parent.Error());
        }

        if (parent.Value() != nullptr) {
            const detail::CultureFields fields = detail::CultureDecode(parent.Value()->value);
            if (fields.Language() == detail::CultureRootLanguage) {
                break;
            }

            auto parentTag = detail::CultureTagBuilder::Make(fields.Language(), fields.Script(),
                                                             fields.Region(), {});
            if (!parentTag) {
                return Result<CultureChain>::Failure(parentTag.Error());
            }

            auto form = CultureMatchForm(parentTag.Value());
            if (!form) {
                return Result<CultureChain>::Failure(form.Error());
            }

            step = form.Value();
            continue;
        }

        // 마지막 subtag를 뗀다: 변이형, 그다음 지역. 언어-문자에서 더 뗄 것이 없으면 끝이다.
        StringView variants[detail::CultureMaxVariants];
        usize variantCount = detail::CultureSplitVariants(step.Variants(), variants);
        StringView region = step.Region();
        if (variantCount != 0) {
            --variantCount;
        } else if (!region.IsEmpty()) {
            region = StringView();
        } else {
            break;
        }

        auto shorter = detail::CultureTagBuilder::Make(
            step.Language(), step.Script(), region, Span<const StringView>(variants, variantCount));
        if (!shorter) {
            return Result<CultureChain>::Failure(shorter.Error());
        }

        step = shorter.Value();
    }

    return Result<CultureChain>::Success(chain);
}

Result<CultureFolderOrder> SelectCultureFolders(const CultureTag& requested,
                                                Span<const CultureTag> folders) noexcept {
    if (requested.IsEmpty()) {
        return Result<CultureFolderOrder>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < folders.Size(); ++index) {
        if (folders[index].IsEmpty()) {
            return Result<CultureFolderOrder>::Failure(ErrorCode::InvalidArgument);
        }

        for (usize prior = 0; prior < index; ++prior) {
            if (folders[prior] == folders[index]) {
                return Result<CultureFolderOrder>::Failure(ErrorCode::AlreadyExists);
            }
        }

        auto form = CultureMatchForm(folders[index]);
        if (!form) {
            return Result<CultureFolderOrder>::Failure(form.Error());
        }
    }

    auto chain = BuildCultureChain(requested);
    if (!chain) {
        return Result<CultureFolderOrder>::Failure(chain.Error());
    }

    CultureFolderOrder order;
    for (usize step = 0; step < chain.Value().count; ++step) {
        const usize first = order.count;
        for (usize index = 0; index < folders.Size(); ++index) {
            auto form = CultureMatchForm(folders[index]);
            if (!form) {
                return Result<CultureFolderOrder>::Failure(form.Error());
            }

            if (form.Value() != chain.Value().steps[step]) {
                continue;
            }

            if (order.count == MaxTextCultureChain) {
                return Result<CultureFolderOrder>::Failure(ErrorCode::CapacityExceeded);
            }

            order.folders[order.count++] = index;
        }

        // 같은 단계 안에서는 subtag가 많은 폴더 먼저, 같으면 정규화 표기의 byte 순이다.
        for (usize index = first + 1; index < order.count; ++index) {
            for (usize at = index; at > first; --at) {
                const CultureTag& later = folders[order.folders[at]];
                const CultureTag& earlier = folders[order.folders[at - 1]];
                const bool before = later.SubtagCount() != earlier.SubtagCount()
                                        ? later.SubtagCount() > earlier.SubtagCount()
                                        : detail::CultureViewBefore(later.View(), earlier.View());
                if (!before) {
                    break;
                }

                const usize swap = order.folders[at];
                order.folders[at] = order.folders[at - 1];
                order.folders[at - 1] = swap;
            }
        }
    }

    return Result<CultureFolderOrder>::Success(order);
}

} // namespace rocks
