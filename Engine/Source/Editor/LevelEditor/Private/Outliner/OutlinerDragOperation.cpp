#include "OutlinerDragOperation.h"

namespace rocks::editor {

OutlinerDragOperation::OutlinerDragOperation(Allocator& allocator,
                                             SharedPtr<ui::TextShaper> shaper) noexcept
    : EditorDragOperation(Move(shaper)), actors_(allocator) {
}

OutlinerDragOperation::~OutlinerDragOperation() noexcept = default;

Result<void> OutlinerDragOperation::Initialize(Span<const ObjectHandle> actors,
                                               Text label) noexcept {
    if (!actors_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (actors.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto copied = actors_.TryAppend(actors); !copied) {
        actors_.Clear();
        return copied;
    }

    SetLabel(Move(label));
    return Result<void>::Success();
}

Span<const ObjectHandle> OutlinerDragOperation::Actors() const noexcept {
    return Span<const ObjectHandle>(actors_.Data(), actors_.Size());
}

} // namespace rocks::editor
