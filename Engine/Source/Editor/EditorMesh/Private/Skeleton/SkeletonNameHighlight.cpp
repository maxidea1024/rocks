#include "SkeletonNameHighlight.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/Style.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

Result<void> HighlightSkeletonName(Allocator& allocator, ui::TextLabel& label, StringView name,
                                   StringView part, StringView search) noexcept {
    Array<ui::TextByteRange> found(allocator);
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
            if (auto added = found.TryPushBack({begin - partBegin, end - partBegin}); !added) {
                return added;
            }
        }
    }

    const Array<ui::TextByteRange>& ranges = found;
    return label.SetHighlightRanges(ranges.View(),
                                    ui::ColorRef::FromTheme(ui::ThemeSlot::Highlight));
}

} // namespace rocks::editor
