#include "AssetBrowserDragOperation.h"

namespace rocks::editor {

AssetBrowserDragOperation::AssetBrowserDragOperation(Allocator& allocator,
                                                     SharedPtr<ui::TextShaper> shaper) noexcept
    : EditorDragOperation(Move(shaper)), allocator_(allocator), paths_(allocator),
      views_(allocator) {
}

AssetBrowserDragOperation::~AssetBrowserDragOperation() noexcept = default;

Result<void> AssetBrowserDragOperation::Initialize(Span<const StringView> paths,
                                                   Text label) noexcept {
    if (!paths_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (paths.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 보기는 문자열을 가리키므로 두 배열을 먼저 다 잡는다(다시 잡으면 보기가 어긋난다).
    if (!paths_.TryReserve(paths.Size()) || !views_.TryReserve(paths.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const StringView path : paths) {
        String copy(allocator_);
        if (auto copied = copy.TryAssign(path); !copied) {
            paths_.Clear();
            return copied;
        }

        (void)paths_.TryPushBack(Move(copy));
    }

    for (const String& path : paths_) {
        (void)views_.TryPushBack(path.View());
    }

    SetLabel(Move(label));
    return Result<void>::Success();
}

Span<const StringView> AssetBrowserDragOperation::Paths() const noexcept {
    return Span<const StringView>(views_.Data(), views_.Size());
}

} // namespace rocks::editor
