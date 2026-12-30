#include <TextCatalog/CultureNames.h>
#include "CldrNames.generated.h"
#include <Core/Containers/Span.h>
#include <Localization/TextContext.h>
#include <Localization/TextMemory.h>

namespace rocks {
namespace {

namespace names = textcatalog::detail::cldrnames;

static_assert(names::LanguageSlot == 0);
static_assert(names::ScriptSlot == names::LanguageCodesCount);
static_assert(names::RegionSlot == names::ScriptSlot + names::ScriptCodesCount);
static_assert(names::VariantSlot == names::RegionSlot + names::RegionCodesCount);
static_assert(names::PatternSlot == names::VariantSlot + names::VariantCodesCount);
static_assert(names::SeparatorSlot == names::PatternSlot + 1);
static_assert(names::SlotsPerLocale == names::SeparatorSlot + 1);
static_assert(sizeof(names::Slots) / sizeof(names::Slots[0]) ==
              (names::LocaleCount + 1) * names::SlotsPerLocale);
static_assert(sizeof(names::Locales) / sizeof(names::Locales[0]) == names::LocaleCount + 1);
static_assert(names::RootLocale == names::LocaleCount);

constexpr StringView CultureNamesFirstPlaceholder = "{0}";
constexpr StringView CultureNamesSecondPlaceholder = "{1}";
constexpr StringView CultureNamesSubtagSeparator = "-";
// 목록 글자에서 자기 이름을 감싸는 글자다(UE SCulturePicker "{0} [{1}]").
constexpr StringView CultureNamesNativeOpen = " [";
constexpr StringView CultureNamesNativeClose = "]";
// ICU uloc_getDisplayName은 패턴에 전각 여는 괄호가 있으면 이름 속 전각 괄호를, 없으면 ASCII 괄호를
// 대괄호로 바꾼다(문자 체계·지역·변형 이름만 — 언어 이름은 그대로).
constexpr StringView CultureNamesFullwidthOpen = "\xEF\xBC\x88";             // U+FF08
constexpr StringView CultureNamesFullwidthClose = "\xEF\xBC\x89";            // U+FF09
constexpr StringView CultureNamesFullwidthOpenReplacement = "\xEF\xBC\xBB";  // U+FF3B
constexpr StringView CultureNamesFullwidthCloseReplacement = "\xEF\xBC\xBD"; // U+FF3D
constexpr StringView CultureNamesAsciiOpen = "(";
constexpr StringView CultureNamesAsciiClose = ")";
constexpr StringView CultureNamesAsciiOpenReplacement = "[";
constexpr StringView CultureNamesAsciiCloseReplacement = "]";

// 이름 속 괄호를 바꿀 짝이다.
struct CultureNamesParens {
    StringView open;
    StringView close;
    StringView openReplacement;
    StringView closeReplacement;
};

// 정렬된 코드 테이블에서 code의 자리다(없으면 Size).
usize CultureNamesFindCode(Span<const char* const> codes, StringView code) noexcept {
    usize low = 0;
    usize high = codes.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const int order = StringView::CompareBytes(StringView(codes[middle]), code);
        if (order == 0) {
            return middle;
        }

        if (order < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return codes.Size();
}

// 표시 로캘 테이블(root 제외)에서 키의 로캘이다(없으면 null).
const names::NameLocale* CultureNamesFindLocale(StringView key) noexcept {
    const Span<const names::NameLocale> locales(names::Locales, names::LocaleCount);
    usize low = 0;
    usize high = locales.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const int order = StringView::CompareBytes(StringView(locales[middle].key), key);
        if (order == 0) {
            return &locales[middle];
        }

        if (order < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return nullptr;
}

// displayCulture의 표시 로캘이다. 변형이 있으면 먼저 비교형(el-polyton → el-Grek-polyton)을 찾는다
// (사슬은 변형을 지역보다 먼저 떼어 변형 로캘 키에 닿지 않는다). 그다음 부모 사슬에서 테이블에 있는
// 첫 로캘이다. 사슬을 만들 수 없는 언어(likely subtags에 없음 — Unsupported)는 root다.
Result<const names::NameLocale*>
CultureNamesChooseLocale(const CultureTag& displayCulture) noexcept {
    const names::NameLocale* root = &names::Locales[names::RootLocale];
    if (!displayCulture.Variants().IsEmpty()) {
        auto match = CultureMatchForm(displayCulture);
        if (match) {
            if (const names::NameLocale* found = CultureNamesFindLocale(match.Value().View())) {
                return Result<const names::NameLocale*>::Success(found);
            }
        } else if (match.Error() != ErrorCode::Unsupported) {
            return Result<const names::NameLocale*>::Failure(match.Error());
        }
    }

    auto chain = BuildCultureChain(displayCulture);
    if (!chain) {
        if (chain.Error() == ErrorCode::Unsupported) {
            return Result<const names::NameLocale*>::Success(root);
        }

        return Result<const names::NameLocale*>::Failure(chain.Error());
    }

    for (usize step = 0; step < chain.Value().count; ++step) {
        if (const names::NameLocale* found =
                CultureNamesFindLocale(chain.Value().steps[step].View())) {
            return Result<const names::NameLocale*>::Success(found);
        }
    }

    return Result<const names::NameLocale*>::Success(root);
}

// 로캘의 칸 이름이다(이름이 없으면 빈 뷰).
StringView CultureNamesSlotText(const names::NameLocale& locale, usize slot) noexcept {
    const names::NameSlot& entry = names::Slots[locale.firstSlot + slot];
    return StringView(locale.text + entry.offset, entry.size);
}

// 코드의 이름이다: 테이블에 있고 이름이 있으면 그 이름, 아니면 코드 그대로(UTS #35).
StringView CultureNamesCodeName(const names::NameLocale& locale, Span<const char* const> codes,
                                usize firstSlot, StringView code) noexcept {
    const usize index = CultureNamesFindCode(codes, code);
    if (index == codes.Size()) {
        return code;
    }

    const StringView name = CultureNamesSlotText(locale, firstSlot + index);
    if (name.IsEmpty()) {
        return code;
    }

    return name;
}

// name을 rest 뒤에 붙인다: rest가 비어 있지 않으면 먼저 separator, 이름 속 괄호는 대괄호로 바꾼다.
// 조각은 괄호(완전한 UTF-8 문자) 경계로 잘라 붙여 UTF-8이 깨지지 않는다.
Result<void> CultureNamesAppendComponent(String& rest, StringView separator, StringView name,
                                         const CultureNamesParens& parens) noexcept {
    if (!rest.IsEmpty()) {
        if (auto appended = rest.TryAppend(separator); !appended) {
            return appended;
        }
    }

    StringView remaining = name;
    while (!remaining.IsEmpty()) {
        const usize open = remaining.Find(parens.open, StringComparison::CaseSensitive);
        const usize close = remaining.Find(parens.close, StringComparison::CaseSensitive);
        const usize next = open < close ? open : close;
        if (next == StringView::NotFound) {
            return rest.TryAppend(remaining);
        }

        if (auto appended = rest.TryAppend(remaining.SliceBytes(0, next)); !appended) {
            return appended;
        }

        const bool isOpen = next == open;
        const StringView replacement = isOpen ? parens.openReplacement : parens.closeReplacement;
        if (auto appended = rest.TryAppend(replacement); !appended) {
            return appended;
        }

        const usize consumed = next + (isOpen ? parens.open.ByteCount() : parens.close.ByteCount());
        remaining = remaining.SliceBytes(consumed, remaining.ByteCount() - consumed);
    }

    return Result<void>::Success();
}

// pattern의 {0} 자리에 language, {1} 자리에 rest를 넣어 out에 둔다. 생성기가 {0} 하나가 {1}
// 하나보다 앞인 패턴만 싣는다.
Result<void> CultureNamesAppendPattern(String& out, StringView pattern, StringView language,
                                       StringView rest) noexcept {
    const usize first = pattern.Find(CultureNamesFirstPlaceholder, StringComparison::CaseSensitive);
    const usize second =
        pattern.Find(CultureNamesSecondPlaceholder, StringComparison::CaseSensitive);
    if (first == StringView::NotFound || second == StringView::NotFound || second < first) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const usize afterFirst = first + CultureNamesFirstPlaceholder.ByteCount();
    const usize afterSecond = second + CultureNamesSecondPlaceholder.ByteCount();
    const StringView pieces[] = {
        pattern.SliceBytes(0, first),
        language,
        pattern.SliceBytes(afterFirst, second - afterFirst),
        rest,
        pattern.SliceBytes(afterSecond, pattern.ByteCount() - afterSecond),
    };
    for (const StringView piece : pieces) {
        if (auto appended = out.TryAppend(piece); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<String> CultureDisplayName(const CultureTag& culture,
                                  const CultureTag& displayCulture) noexcept {
    if (culture.IsEmpty() || displayCulture.IsEmpty() || IsPseudoCulture(culture) ||
        IsPseudoCulture(displayCulture)) {
        return Result<String>::Failure(ErrorCode::InvalidArgument);
    }

    auto chosen = CultureNamesChooseLocale(displayCulture);
    if (!chosen) {
        return Result<String>::Failure(chosen.Error());
    }

    const names::NameLocale& locale = *chosen.Value();
    const StringView pattern = CultureNamesSlotText(locale, names::PatternSlot);
    const StringView separator = CultureNamesSlotText(locale, names::SeparatorSlot);
    const bool fullwidth = pattern.Find(CultureNamesFullwidthOpen,
                                        StringComparison::CaseSensitive) != StringView::NotFound;
    const CultureNamesParens parens =
        fullwidth ? CultureNamesParens{CultureNamesFullwidthOpen, CultureNamesFullwidthClose,
                                       CultureNamesFullwidthOpenReplacement,
                                       CultureNamesFullwidthCloseReplacement}
                  : CultureNamesParens{CultureNamesAsciiOpen, CultureNamesAsciiClose,
                                       CultureNamesAsciiOpenReplacement,
                                       CultureNamesAsciiCloseReplacement};

    const StringView language = CultureNamesCodeName(
        locale, Span<const char* const>(names::LanguageCodes, names::LanguageCodesCount),
        names::LanguageSlot, culture.Language());

    String rest(TextAllocator());
    if (!culture.Script().IsEmpty()) {
        const StringView script = CultureNamesCodeName(
            locale, Span<const char* const>(names::ScriptCodes, names::ScriptCodesCount),
            names::ScriptSlot, culture.Script());
        if (auto added = CultureNamesAppendComponent(rest, separator, script, parens); !added) {
            return Result<String>::Failure(added.Error());
        }
    }

    if (!culture.Region().IsEmpty()) {
        const StringView region = CultureNamesCodeName(
            locale, Span<const char* const>(names::RegionCodes, names::RegionCodesCount),
            names::RegionSlot, culture.Region());
        if (auto added = CultureNamesAppendComponent(rest, separator, region, parens); !added) {
            return Result<String>::Failure(added.Error());
        }
    }

    StringView variants = culture.Variants();
    while (!variants.IsEmpty()) {
        const usize dash =
            variants.Find(CultureNamesSubtagSeparator, StringComparison::CaseSensitive);
        const StringView variant =
            dash == StringView::NotFound ? variants : variants.SliceBytes(0, dash);
        const StringView name = CultureNamesCodeName(
            locale, Span<const char* const>(names::VariantCodes, names::VariantCodesCount),
            names::VariantSlot, variant);
        if (auto added = CultureNamesAppendComponent(rest, separator, name, parens); !added) {
            return Result<String>::Failure(added.Error());
        }

        if (dash == StringView::NotFound) {
            break;
        }

        variants = variants.SliceBytes(dash + 1, variants.ByteCount() - dash - 1);
    }

    String result(TextAllocator());
    if (rest.IsEmpty()) {
        if (auto assigned = result.TryAssign(language); !assigned) {
            return Result<String>::Failure(assigned.Error());
        }

        return Result<String>::Success(Move(result));
    }

    if (auto made = CultureNamesAppendPattern(result, pattern, language, rest.View()); !made) {
        return Result<String>::Failure(made.Error());
    }

    return Result<String>::Success(Move(result));
}

Result<String> CultureNativeName(const CultureTag& culture) noexcept {
    return CultureDisplayName(culture, culture);
}

Result<String> CultureOptionName(const CultureTag& culture,
                                 const CultureTag& displayCulture) noexcept {
    CultureTag display = displayCulture;
    if (IsPseudoCulture(display)) {
        // pseudo 언어는 CLDR 언어가 아니라 이름이 없다(8.5절).
        auto source = CultureTag::Parse(SourceTextCulture);
        if (!source) {
            return Result<String>::Failure(source.Error());
        }

        display = source.Value();
    }

    auto name = CultureDisplayName(culture, display);
    if (!name) {
        return name;
    }

    auto native = CultureNativeName(culture);
    if (!native || native.Value().View() == name.Value().View()) {
        return native ? Move(name) : Move(native);
    }

    const StringView pieces[] = {CultureNamesNativeOpen, native.Value().View(),
                                 CultureNamesNativeClose};
    for (const StringView piece : pieces) {
        if (auto appended = name.Value().TryAppend(piece); !appended) {
            return Result<String>::Failure(appended.Error());
        }
    }

    return name;
}

} // namespace rocks
