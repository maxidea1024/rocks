#include <SkeletonView/SkeletonNameHighlight.h>

#include <Core/Math/MathUtility.h>
#include <UiCore/Style.h>

namespace rocks::editor {

Result<void> FindSkeletonNameHighlights(StringView name, StringView part, StringView search,
                                        Array<ui::TextByteRange>& ranges) noexcept {
    const StringView text = search.TrimAscii();
    const usize partBegin = part.IsEmpty() ? 0 : static_cast<usize>(part.Data() - name.Data());
    const usize partEnd = partBegin + part.ByteCount();
    for (usize at = 0; !text.IsEmpty() && at < name.ByteCount();) {
        const usize next = name.SliceBytes(at, name.ByteCount() - at).Find(text);
        if (next == StringView::NotFound) {
            break;
        }

        at += next + text.ByteCount();
        const usize begin = math::Max(at - text.ByteCount(), partBegin);
        const usize end = math::Min(at, partEnd);
        if (begin < end) {
            if (auto added = ranges.TryPushBack({begin - partBegin, end - partBegin}); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> HighlightSkeletonName(Allocator& allocator, ui::TextLabel& label, StringView name,
                                   StringView part, StringView search) noexcept {
    Array<ui::TextByteRange> found(allocator);
    if (auto searched = FindSkeletonNameHighlights(name, part, search, found); !searched) {
        return searched;
    }

    const Array<ui::TextByteRange>& ranges = found;
    return label.SetHighlightRanges(ranges.View(),
                                    ui::ColorRef::FromTheme(ui::ThemeSlot::Highlight));
}

} // namespace rocks::editor
