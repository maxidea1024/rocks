#include <ToolElements/Filtering/WordHighlight.h>
#include <UiCore/ColorRef.h>
#include <UiCore/ThemeColors.h>

namespace rocks::ui {

Result<void> FindWordRanges(StringView text, Span<const String> words,
                            Array<TextByteRange>& out) noexcept {
    out.Clear();
    for (const String& word : words) {
        const usize length = word.View().ByteCount();
        for (usize at = 0; length > 0 && at < text.ByteCount();) {
            const usize next = text.SliceBytes(at, text.ByteCount() - at).Find(word.View());
            if (next == StringView::NotFound) {
                break;
            }

            const usize begin = at + next;
            at = begin + length;
            if (auto added = out.TryPushBack({begin, at}); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> HighlightWords(TextLabel& label, Allocator& allocator,
                            Span<const String> words) noexcept {
    Array<TextByteRange> ranges(allocator);
    if (auto found = FindWordRanges(label.GetText(), words, ranges); !found) {
        return found;
    }

    const Array<TextByteRange>& found = ranges;
    return label.SetHighlightRanges(found.View(), ColorRef::FromTheme(ThemeSlot::Highlight));
}

} // namespace rocks::ui
