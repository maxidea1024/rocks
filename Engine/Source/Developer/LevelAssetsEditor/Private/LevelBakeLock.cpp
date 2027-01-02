#include <LevelAssetsEditor/LevelBakeLock.h>

#include "LevelAssetsEditorAllocator.h"

#include <Core/FileError.h>
#include <Core/Text/StringBuilder.h>
#include <LevelAssetsEditor/LevelBakeDirectory.h>

namespace rocks {

Result<bool> LevelBakeLock::TryAcquire(StringView intermediateDirectory, AssetId level) noexcept {
    if (IsHeld() || level.IsNull()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    auto directory = LevelBakeDirectory(intermediateDirectory, level);
    if (!directory) {
        return Result<bool>::Failure(directory.Error());
    }

    const StringView folder = directory.Value().View();
    auto path = TryFormat(detail::LevelAssetsEditorAllocator(), "{}/bake.lock", folder);
    if (!path) {
        return Result<bool>::Failure(path.Error());
    }

    const platform::FileStatus made = platform::MakeDirectoryTree(
        platform::PhysicalFileSystem(), folder.Data(), folder.ByteCount());
    if (!made) {
        return Result<bool>::Failure(FileErrorCode(made));
    }

    const platform::FileStatus acquired =
        file_.Acquire(path.Value().Data(), path.Value().ByteCount(), 0);
    if (acquired.code == platform::FileCode::Busy) {
        return Result<bool>::Success(false);
    }

    if (!acquired) {
        return Result<bool>::Failure(FileErrorCode(acquired));
    }

    level_ = level;
    return Result<bool>::Success(true);
}

void LevelBakeLock::Release() noexcept {
    file_.Release();
    level_ = AssetId{};
}

} // namespace rocks
