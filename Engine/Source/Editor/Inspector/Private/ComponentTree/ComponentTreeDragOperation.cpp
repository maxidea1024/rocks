#include "ComponentTreeDragOperation.h"

#include <Core/Move.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

ComponentTreeDragOperation::ComponentTreeDragOperation(Allocator& allocator,
                                                       SharedPtr<ui::TextShaper> shaper) noexcept
    : EditorDragOperation(Move(shaper)), components_(allocator) {
}

ComponentTreeDragOperation::~ComponentTreeDragOperation() noexcept = default;

Result<void> ComponentTreeDragOperation::Initialize(Span<const ObjectHandle> components,
                                                    Text label) noexcept {
    if (!components_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (components.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto copied = components_.TryAppend(components); !copied) {
        components_.Clear();
        return copied;
    }

    SetLabel(Move(label));
    return Result<void>::Success();
}

} // namespace rocks::editor
