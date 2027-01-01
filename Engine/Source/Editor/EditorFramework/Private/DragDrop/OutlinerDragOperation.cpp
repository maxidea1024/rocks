#include <EditorFramework/DragDrop/OutlinerDragOperation.h>

#include <Core/Move.h>

namespace rocks::editor {

OutlinerDragOperation::OutlinerDragOperation(Allocator& allocator,
                                             SharedPtr<ui::TextShaper> shaper) noexcept
    : EditorDragOperation(Move(shaper)), actors_(allocator), folders_(allocator) {
}

OutlinerDragOperation::~OutlinerDragOperation() noexcept = default;

Result<void> OutlinerDragOperation::Initialize(Span<const ObjectHandle> actors,
                                               Span<const Guid> folders, Text label) noexcept {
    if (!actors_.IsEmpty() || !folders_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (actors.IsEmpty() && folders.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto copied = actors_.TryAppend(actors);
    if (copied) {
        copied = folders_.TryAppend(folders);
    }

    if (!copied) {
        actors_.Clear();
        folders_.Clear();
        return copied;
    }

    SetLabel(Move(label));
    return Result<void>::Success();
}

Span<const ObjectHandle> OutlinerDragOperation::Actors() const noexcept {
    return Span<const ObjectHandle>(actors_.Data(), actors_.Size());
}

Span<const Guid> OutlinerDragOperation::Folders() const noexcept {
    return folders_.View();
}

} // namespace rocks::editor
