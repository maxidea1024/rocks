#include "PropertyGridText.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Localization/TextContext.h>
#include <ToolElements/ToolElementsLog.h>
#include <ToolElements/PropertyGrid/PropertyGridConstants.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

// 검색 강조 바탕이다(UE 텍스트 검색 강조 계열 — 테마 Highlight).
constexpr ThemeSlot SearchHighlightSlot = ThemeSlot::Highlight;

char FoldAscii(char c) noexcept {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

// text 안 word의 첫 위치(대소문자 무시)다. 없으면 text 길이다.
usize FindFolded(StringView text, StringView word, usize from) noexcept {
    const usize length = text.ByteCount();
    const usize wordLength = word.ByteCount();
    if (wordLength == 0 || wordLength > length) {
        return length;
    }

    for (usize i = from; i + wordLength <= length; ++i) {
        usize j = 0;
        while (j < wordLength && FoldAscii(text.Data()[i + j]) == FoldAscii(word.Data()[j])) {
            ++j;
        }

        if (j == wordLength) {
            return i;
        }
    }

    return length;
}

} // namespace

Result<SharedPtr<TextLabel>> MakeGridLabel(Allocator& allocator,
                                           const SharedPtr<TextShaper>& shaper, const Text& text,
                                           Typeface typeface, ColorRef color) noexcept {
    // 원본이 비워 둔 이름(무효 Text)은 빈 글자로 묶는다 — label은 무효 Text를 받지 않는다.
    Text empty;
    if (!text.IsValid()) {
        empty = Text::FromValue(StringView());
        if (!empty.IsValid()) {
            return Result<SharedPtr<TextLabel>>::Failure(ErrorCode::OutOfMemory);
        }
    }

    auto label = MakeStyledLabel(allocator, shaper, text.IsValid() ? text : empty,
                                 FontStyle{.typeface = typeface, .size = PropertyGridFontSize});
    if (!label) {
        return label;
    }

    label.Value()->SetColor(color);
    label.Value()->SetOverflow(TextOverflow::End);
    label.Value()->SetVisibility(Visibility::HitTestInvisible);
    return label;
}

void ClearStack(StackPanel& stack) noexcept {
    while (stack.ChildCount() > 0) {
        if (!stack.RemoveSlot(*stack.ChildAt(stack.ChildCount() - 1))) {
            // 칸을 떼지 못하면 행에 옛 부품이 남는다 — 계약 위반이라 크게 남긴다.
            Log::Error(LogToolElements, "A property grid row could not remove its old parts");
            break;
        }
    }
}

Brush TransparentBrush() noexcept {
    Brush none;
    none.mode = BrushMode::None;
    return none;
}

bool ContainsWord(StringView text, StringView word) noexcept {
    return word.IsEmpty() || FindFolded(text, word, 0) < text.ByteCount();
}

Result<ResolvedText> ResolveGridText(const Element& owner, const Text& text) noexcept {
    if (!text.IsValid() || text.IsEmpty()) {
        return Result<ResolvedText>::Success(ResolvedText());
    }

    const UiHostServices* host = owner.FindUiHostServices();
    const bool hostContext = host != nullptr && host->TextContext().IsValid();
    return ResolveText(text, hostContext ? host->TextContext() : TextContextSnapshot::Source());
}

Result<void> HighlightNameLabel(TextLabel& label, const UiHostServices* host, Allocator& allocator,
                                Span<const String> words) noexcept {
    if (host && host->TextContext().IsValid() && label.IsTextBound()) {
        if (auto refreshed = label.RefreshText(host->TextContext()); !refreshed) {
            return refreshed;
        }
    }

    return HighlightWords(label, allocator, words);
}

Result<void> HighlightWords(TextLabel& label, Allocator& allocator,
                            Span<const String> words) noexcept {
    const StringView text = label.GetText();
    Array<TextByteRange> ranges(allocator);
    for (const String& word : words) {
        const usize wordLength = word.View().ByteCount();
        for (usize at = FindFolded(text, word.View(), 0); at < text.ByteCount();
             at = FindFolded(text, word.View(), at + wordLength)) {
            if (auto added = ranges.TryPushBack({at, at + wordLength}); !added) {
                return added;
            }
        }
    }

    return label.SetHighlightRanges(ranges.View(), ColorRef::FromTheme(SearchHighlightSlot));
}

} // namespace rocks::ui
