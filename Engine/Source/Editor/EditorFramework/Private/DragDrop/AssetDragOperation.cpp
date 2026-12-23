#include <EditorFramework/DragDrop/AssetDragOperation.h>

#include <Core/Move.h>

namespace rocks::editor {

AssetDragOperation::AssetDragOperation(Allocator& allocator,
                                       SharedPtr<ui::TextShaper> shaper) noexcept
    : EditorDragOperation(Move(shaper)), allocator_(allocator), paths_(allocator),
      views_(allocator), items_(allocator) {
}

AssetDragOperation::~AssetDragOperation() noexcept = default;

Result<void> AssetDragOperation::Initialize(Span<const AssetDragItem> items, Text label) noexcept {
    if (!items_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (items.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 보기가 문자열을 가리키므로 자리를 먼저 다 잡는다.
    if (!paths_.TryReserve(items.Size()) || !views_.TryReserve(items.Size()) ||
        !items_.TryReserve(items.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const AssetDragItem& item : items) {
        String copy(allocator_);
        if (auto copied = copy.TryAssign(item.path); !copied) {
            paths_.Clear();
            return copied;
        }

        (void)paths_.TryPushBack(Move(copy));
    }

    for (usize at = 0; at < items.Size(); ++at) {
        const StringView path = paths_[at].View();
        (void)views_.TryPushBack(path);
        (void)items_.TryPushBack(
            AssetDragItem{.path = path, .asset = items[at].asset, .type = items[at].type});
    }

    SetLabel(Move(label));
    return Result<void>::Success();
}

} // namespace rocks::editor
