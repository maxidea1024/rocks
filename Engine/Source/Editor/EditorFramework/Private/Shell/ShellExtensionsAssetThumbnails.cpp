#include <EditorFramework/Shell/ShellExtensions.h>

#include <Core/Move.h>

// 셸 확장 등록부의 에셋 썸네일 몫이다(Docs/Design/RocksStrata 52장 STD344).
namespace rocks::editor {

Result<ShellExtensionToken>
ShellExtensions::RegisterAssetThumbnail(Span<const TypeId> types,
                                        AssetThumbnailExtension&& extension) noexcept {
    if (types.IsEmpty() || !extension.make.IsBound()) {
        return Result<ShellExtensionToken>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize at = 0; at < types.Size(); ++at) {
        if (types[at] == TypeId{}) {
            return Result<ShellExtensionToken>::Failure(ErrorCode::InvalidArgument);
        }

        for (usize other = at + 1; other < types.Size(); ++other) {
            if (types[at] == types[other]) {
                return Result<ShellExtensionToken>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    for (const TypeId type : types) {
        if (FindAssetThumbnail(type) != nullptr) {
            return Result<ShellExtensionToken>::Failure(ErrorCode::AlreadyExists);
        }
    }

    auto made = UniquePtr<ThumbnailEntry>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<ShellExtensionToken>::Failure(made.Error());
    }

    Result<void> stored = made.Value()->types.TryAppend(types);
    if (stored) {
        stored = thumbnails_.TryEnsureCapacity(thumbnails_.Size() + 1);
    }

    if (!stored) {
        return Result<ShellExtensionToken>::Failure(stored.Error());
    }

    const uint64 handle = nextHandle_++;
    made.Value()->handle = handle;
    made.Value()->extension = Move(extension);
    // 위에서 확보했으므로 실패하지 않는다.
    (void)thumbnails_.TryPushBack(Move(made.Value()));
    ++thumbnailRevision_;
    return Result<ShellExtensionToken>::Success(ShellExtensionToken(*this, handle));
}

const AssetThumbnailExtension* ShellExtensions::FindAssetThumbnail(TypeId type) const noexcept {
    for (const UniquePtr<ThumbnailEntry>& entry : thumbnails_) {
        for (const TypeId registered : entry->types) {
            if (registered == type) {
                return &entry->extension;
            }
        }
    }

    return nullptr;
}

Result<ShellExtensionToken>
ShellExtensions::RegisterAssetThumbnailStage(AssetThumbnailStageExtension&& extension) noexcept {
    if (!extension.make.IsBound()) {
        return Result<ShellExtensionToken>::Failure(ErrorCode::InvalidArgument);
    }

    if (stageHandle_ != 0) {
        return Result<ShellExtensionToken>::Failure(ErrorCode::AlreadyExists);
    }

    stageHandle_ = nextHandle_++;
    thumbnailStage_ = Move(extension);
    ++thumbnailRevision_;
    return Result<ShellExtensionToken>::Success(ShellExtensionToken(*this, stageHandle_));
}

bool ShellExtensions::ReleaseThumbnail(uint64 handle) noexcept {
    if (handle != 0 && handle == stageHandle_) {
        stageHandle_ = 0;
        thumbnailStage_ = {};
        ++thumbnailRevision_;
        return true;
    }

    for (usize at = 0; at < thumbnails_.Size(); ++at) {
        if (thumbnails_[at]->handle == handle) {
            (void)thumbnails_.TryRemoveAt(at);
            ++thumbnailRevision_;
            return true;
        }
    }

    return false;
}

} // namespace rocks::editor
