#include "SkeletonSocketDragOperation.h"

#include <Core/Move.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

SkeletonSocketDragOperation::SkeletonSocketDragOperation(SharedPtr<ui::TextShaper> shaper,
                                                         SharedPtr<SkeletonState> state,
                                                         const SkeletonItemRef& socket,
                                                         Text label) noexcept
    : EditorDragOperation(Move(shaper)), state_(Move(state)), socket_(socket) {
    SetLabel(Move(label));
}

SkeletonSocketDragOperation::~SkeletonSocketDragOperation() noexcept = default;

} // namespace rocks::editor
