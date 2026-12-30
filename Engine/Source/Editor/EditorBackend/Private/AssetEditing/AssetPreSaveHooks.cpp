#include <EditorBackend/AssetEditing/AssetPreSaveHooks.h>

#include <Platform/Fatal.h>

namespace rocks::editor {

AssetPreSaveHooks::AssetPreSaveHooks(Allocator& allocator) noexcept : entries_(allocator) {
}

AssetPreSaveHooks::~AssetPreSaveHooks() noexcept {
    // 토큰이 표를 가리킨 채 남으면 놓을 때 해제된 표를 건드린다 — 계약 위반이다.
    if (!entries_.IsEmpty()) {
        platform::Fatal("AssetPreSaveHooks destroyed while a pre-save hook is still registered");
    }
}

Result<AssetPreSaveToken> AssetPreSaveHooks::Register(TypeId type,
                                                      AssetPreSaveHook&& hook) noexcept {
    if (type == TypeId{} || !hook.IsBound()) {
        return Result<AssetPreSaveToken>::Failure(ErrorCode::InvalidArgument);
    }

    if (Find(type) != nullptr) {
        return Result<AssetPreSaveToken>::Failure(ErrorCode::AlreadyExists);
    }

    const uint64 handle = nextHandle_;
    if (auto added = entries_.TryPushBack({handle, type, Move(hook)}); !added) {
        return Result<AssetPreSaveToken>::Failure(added.Error());
    }

    ++nextHandle_;
    return Result<AssetPreSaveToken>::Success(AssetPreSaveToken(*this, handle));
}

const AssetPreSaveHook* AssetPreSaveHooks::Find(TypeId type) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.type == type) {
            return &entry.hook;
        }
    }

    return nullptr;
}

void AssetPreSaveHooks::Release(uint64 handle) noexcept {
    for (usize at = 0; at < entries_.Size(); ++at) {
        if (entries_[at].handle == handle) {
            (void)entries_.TryRemoveAt(at);
            return;
        }
    }
}

} // namespace rocks::editor
