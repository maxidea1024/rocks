#include <EditorFramework/DragDrop/AssetDragOperation.h>

namespace rocks::editor {

AssetDragOperation::AssetDragOperation(Allocator& allocator,
                                       SharedPtr<ui::TextShaper> shaper) noexcept
    : EditorDragOperation(Move(shaper)), allocator_(allocator), paths_(allocator),
      views_(allocator), assets_(allocator) {
}

AssetDragOperation::~AssetDragOperation() noexcept = default;

Result<void> AssetDragOperation::Initialize(Span<const AssetDragItem> items, Text label) noexcept {
    if (!paths_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (items.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 보기는 문자열을 가리키므로 배열을 먼저 다 잡는다(다시 잡으면 보기가 어긋난다).
    if (!paths_.TryReserve(items.Size()) || !views_.TryReserve(items.Size()) ||
        !assets_.TryReserve(items.Size())) {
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

    for (usize index = 0; index < items.Size(); ++index) {
        const StringView path = paths_[index].View();
        (void)views_.TryPushBack(path);
        if (!items[index].folder) {
            (void)assets_.TryPushBack(path);
        }
    }

    SetLabel(Move(label));
    return Result<void>::Success();
}

Span<const StringView> AssetDragOperation::Paths() const noexcept {
    return views_.View();
}

Span<const StringView> AssetDragOperation::Assets() const noexcept {
    return assets_.View();
}

} // namespace rocks::editor
