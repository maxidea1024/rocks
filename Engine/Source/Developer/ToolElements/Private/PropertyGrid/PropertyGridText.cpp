#include "PropertyGridText.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <ToolElements/ToolElementsLog.h>
#include <ToolElements/PropertyGrid/PropertyGridConstants.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiFramework/Text/TextShapeRun.h>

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

Result<SharedPtr<TextLabel>> MakeGridLabel(Allocator& allocator, TextShaper& shaper,
                                           StringView text, Typeface typeface,
                                           ColorRef color) noexcept {
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    if (!label) {
        return label;
    }

    const TextShapeRun runs[] = {
        {.byteEnd = text.ByteCount(), .font = {typeface, PropertyGridFontSize}}};
    auto shaped = shaper.ShapeRuns(allocator, *label.Value(), text, runs, {});
    if (!shaped) {
        return Result<SharedPtr<TextLabel>>::Failure(shaped.Error());
    }

    label.Value()->SetColor(color);
    label.Value()->SetOverflow(TextOverflow::End);
    label.Value()->SetVisibility(Visibility::HitTestInvisible);
    return label;
}

Result<void> SetGridToolTip(Element& target, Allocator& allocator,
                            const SharedPtr<TextShaper>& shaper, StringView text) noexcept {
    if (text.IsEmpty()) {
        return target.SetToolTipFactory({});
    }

    // 글자는 복사해 쥔다(원본 서술의 글자는 다음 Refresh 뒤 사라질 수 있다 — 35.10.9).
    auto owned = SharedPtr<String>::TryMake(allocator, allocator);
    if (!owned) {
        return Result<void>::Failure(owned.Error());
    }

    if (auto assigned = owned.Value()->TryAssign(text); !assigned) {
        return assigned;
    }

    SharedPtr<String> copy = owned.Value();
    return target.SetToolTipFactory(
        Element::ToolTipFactory::CreateLambda([&allocator, shaper,
                                               copy]() noexcept -> Result<SharedPtr<Element>> {
            auto label = MakePlainLabel(allocator, *shaper, copy->View(),
                                        DefaultToolTipStyle().text.font.size);
            auto tip = SharedPtr<ToolTip>::TryMake(allocator, allocator);
            if (!label || !tip) {
                return Result<SharedPtr<Element>>::Failure(!label ? label.Error() : tip.Error());
            }

            auto constructed = tip.Value()->Construct({.text = label.Value()});
            return constructed ? Result<SharedPtr<Element>>::Success(tip.Value())
                               : Result<SharedPtr<Element>>::Failure(constructed.Error());
        }),
        text);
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
