#include "DraggedClips.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Move.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace dragged_clips {

constexpr TextLiteral NamedReasonText =
    Loc("EditorAnimation.Drop.NamedReason", "{Name}: {Reason}",
        {.note = "Which of several animations cannot be placed, and why."});

} // namespace dragged_clips

Optional<usize> FindDraggedNonClip(const AssetDragOperation& drag, TypeRegistry& types) noexcept {
    const Span<const AssetDragItem> items = drag.Items();
    for (usize index = 0; index < items.Size(); ++index) {
        const auto isClip = types.IsA(items[index].type, ObjectTypeIdOf<AnimationClip>());
        if (items[index].asset.IsNull() || !isClip || !isClip.Value()) {
            return Optional<usize>(index);
        }
    }

    return {};
}

Text NameOfLogicalPath(Allocator& allocator, StringView path) noexcept {
    const auto parsed = ParseLogicalPath(allocator, path);
    return Text::FromValue(parsed ? parsed.Value().Name() : path);
}

Text NamedClipReason(usize count, Text&& name, Text&& reason) noexcept {
    return count > 1 ? dragged_clips::NamedReasonText.Format(
                           {{"Name", Move(name)}, {"Reason", Move(reason)}})
                     : Move(reason);
}

} // namespace rocks::editor
