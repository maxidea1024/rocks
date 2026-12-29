// 범위를 옮기는 버튼들의 알림 글(Docs/Design/VirtualTexture 9.1.1절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "BoundsTexts.h"

#include <Core/Move.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace {

// VirtualTextureVolumeProblem의 차례다.
constexpr TextLiteral VolumeProblemTexts[] = {
    Loc("VirtualTextureEditor.Bounds.VolumeNone", "Nothing to do."),
    Loc("VirtualTextureEditor.Bounds.VolumeNoTexture", "The volume has no virtual texture."),
    Loc("VirtualTextureEditor.Bounds.VolumeAlignMissing",
        "The Bounds Align Actor is not in the open level."),
    Loc("VirtualTextureEditor.Bounds.VolumeNothing",
        "No primitive draws to this virtual texture and the Bounds Align Actor has none."),
    Loc("VirtualTextureEditor.Bounds.VolumeZeroSize", "The bounds have no size in X or Y."),
    Loc("VirtualTextureEditor.Bounds.VolumeTextureUnread",
        "The virtual texture asset could not be read."),
    Loc("VirtualTextureEditor.Bounds.VolumeParent",
        "The scale of the parent does not allow the volume to be placed there.")};
static_assert(sizeof(VolumeProblemTexts) / sizeof(VolumeProblemTexts[0]) ==
              static_cast<usize>(VirtualTextureVolumeProblem::ParentPlacement) + 1);

constexpr TextLiteral BoundsUnreadText =
    Loc("VirtualTextureEditor.Bounds.Unread",
        "{Count, plural, one {# mesh} other {# meshes}} could not be read and "
        "{Count, plural, one {was} other {were}} left out of the bounds.");
constexpr TextLiteral BoundsNextLineText =
    Loc("VirtualTextureEditor.Bounds.NextLine", "{First}\n{Second}");

} // namespace

Text VolumeProblemText(VirtualTextureVolumeProblem problem) noexcept {
    return Text(VolumeProblemTexts[static_cast<usize>(problem)]);
}

Text UnreadMeshesText(usize count) noexcept {
    return BoundsUnreadText.Format({{"Count", uint64{count}}});
}

Text AddTextLine(Text&& first, Text&& second) noexcept {
    return first.IsValid() ? BoundsNextLineText.Format({{"First", first}, {"Second", second}})
                           : Move(second);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
