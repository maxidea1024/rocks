#include "BakeSessionFolder.h"

#include "../IgnisAllocator.h"
#include "../LevelBakeDirectory.h"

#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <Core/AtomicFileWrite.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/FileRead.h>
#include <Core/Guid.h>
#include <Core/Text/StringBuilder.h>
#include <IgnisCore/Worker/BakeWorkerFiles.h>

namespace rocks::bake_session {

namespace BakeSessionFolder_cpp {

namespace {

constexpr LogCategory LogIgnisSession{"Ignis"};
constexpr StringView SceneFileName = "scene.risc";

// revision 폴더의 이름인지다. 우리가 만들지 않은 폴더는 지우지 않는다.
bool IsRevisionName(StringView name) noexcept {
    if (name.ByteCount() != ContentHash::HexBytes) {
        return false;
    }

    for (usize index = 0; index < name.ByteCount(); ++index) {
        const char letter = name.Data()[index];
        if ((letter < '0' || letter > '9') && (letter < 'a' || letter > 'f')) {
            return false;
        }
    }

    return true;
}

Result<void> MakeDirectory(StringView path) noexcept {
    const platform::FileStatus made =
        platform::MakeDirectoryTree(platform::PhysicalFileSystem(), path.Data(), path.ByteCount());
    return made ? Result<void>::Success() : Result<void>::Failure(FileErrorCode(made));
}

// level의 잠금 파일을 잡아 두 배열의 끝에 더한다. 다른 곳에서 쥐고 있으면 거짓이다.
Result<bool> LockLevel(StringView intermediateDirectory, const AssetId& level,
                       Array<UniquePtr<platform::FileLock>>& locks,
                       Array<AssetId>& levels) noexcept {
    auto directory = detail::LevelBakeDirectory(intermediateDirectory, level);
    if (!directory) {
        return Result<bool>::Failure(directory.Error());
    }

    if (auto made = MakeDirectory(directory.Value().View()); !made) {
        return Result<bool>::Failure(made.Error());
    }

    auto path = TryFormat(detail::IgnisAllocator(), "{}/bake.lock", directory.Value().View());
    auto lock = UniquePtr<platform::FileLock>::TryMake(detail::IgnisAllocator());
    if (!path || !lock) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    const StringView file = path.Value().View();
    const platform::FileStatus acquired = lock.Value()->Acquire(file.Data(), file.ByteCount(), 0);
    if (acquired.code == platform::FileCode::Busy) {
        return Result<bool>::Success(false);
    }

    if (!acquired) {
        return Result<bool>::Failure(FileErrorCode(acquired));
    }

    if (!locks.TryPushBack(Move(lock.Value())) || !levels.TryPushBack(level)) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<bool>::Success(true);
}

// name이 revisions 가운데 하나의 폴더 이름인지다.
bool IsNameOf(StringView name, Span<const ContentHash> revisions) noexcept {
    for (const ContentHash& revision : revisions) {
        char text[ContentHash::HexBytes + 1];
        revision.ToHex(text);
        if (name == StringView(text)) {
            return true;
        }
    }

    return false;
}

bool IsFile(StringView path) noexcept {
    bool exists = false;
    const platform::FileStatus found =
        platform::PhysicalFileSystem().FileExists(path.Data(), path.ByteCount(), exists);
    return found && exists;
}

template <typename T>
bool IsListed(Span<const T> values, const T& value) noexcept {
    for (const T& candidate : values) {
        if (candidate == value) {
            return true;
        }
    }

    return false;
}

} // namespace

} // namespace BakeSessionFolder_cpp

BakeRevisionFolder::BakeRevisionFolder() noexcept
    : directory(detail::IgnisAllocator()), scenePath(detail::IgnisAllocator()),
      outDirectory(detail::IgnisAllocator()) {
}

BakeSessionFolder::BakeSessionFolder() noexcept
    : locks_(detail::IgnisAllocator()), locked_(detail::IgnisAllocator()),
      intermediateDirectory_(detail::IgnisAllocator()), ownerDirectory_(detail::IgnisAllocator()) {
}

Result<void> BakeSessionFolder::Lock(StringView intermediateDirectory, Span<const AssetId> levels,
                                     AssetId owner, AssetId& busyLevel) noexcept {
    using namespace BakeSessionFolder_cpp;
    ROCKS_ASSERT(locks_.IsEmpty());
    if (!IsListed(levels, owner)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto directory = detail::LevelBakeDirectory(intermediateDirectory, owner);
    if (!directory) {
        return Result<void>::Failure(directory.Error());
    }

    if (auto copied = intermediateDirectory_.TryAssign(intermediateDirectory); !copied) {
        return copied;
    }

    ownerDirectory_ = Move(directory.Value());
    return LockMore(levels, busyLevel);
}

Result<void> BakeSessionFolder::LockMore(Span<const AssetId> levels, AssetId& busyLevel) noexcept {
    using namespace BakeSessionFolder_cpp;
    // 여러 Level을 굽는 두 프로세스가 서로를 기다리지 않도록 늘 같은 순서로, 기다리지 않고 잡는다.
    Array<AssetId> sorted(detail::IgnisAllocator());
    for (const AssetId& level : levels) {
        if (locked_.Contains(level)) {
            continue;
        }

        if (auto pushed = sorted.TryPushBack(level); !pushed) {
            return pushed;
        }
    }

    algo::Sort(sorted.View(), [](const AssetId& left, const AssetId& right) noexcept {
        return GuidLess(left.value, right.value);
    });
    const usize held = locks_.Size();
    for (const AssetId& level : sorted) {
        auto locked = LockLevel(intermediateDirectory_.View(), level, locks_, locked_);
        if (locked && locked.Value()) {
            continue;
        }

        // 메모리가 모자라 잠금만 더한 때도 있다.
        (void)locks_.TryRemoveAt(held, locks_.Size() - held);
        (void)locked_.TryRemoveAt(held, locked_.Size() - held);
        if (!locked) {
            return Result<void>::Failure(locked.Error());
        }

        busyLevel = level;
        break;
    }

    return Result<void>::Success();
}

Result<void> BakeSessionFolder::Open(const ContentHash& revision, Span<const uint8> scene,
                                     Span<const ContentHash> keep,
                                     BakeRevisionFolder& out) const noexcept {
    using namespace BakeSessionFolder_cpp;
    char name[ContentHash::HexBytes + 1];
    revision.ToHex(name);
    Allocator& allocator = detail::IgnisAllocator();
    Array<ContentHash> kept(allocator);
    if (!kept.TryAppend(keep) || !kept.TryPushBack(revision)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto deleted = DeleteOtherRevisions(kept.View()); !deleted) {
        return deleted;
    }

    auto directory = TryFormat(allocator, "{}/{}", ownerDirectory_.View(), StringView(name));
    if (!directory) {
        return Result<void>::Failure(directory.Error());
    }

    auto scenePath = TryFormat(allocator, "{}/{}", directory.Value().View(), SceneFileName);
    auto outDirectory = TryFormat(allocator, "{}/out", directory.Value().View());
    if (!scenePath || !outDirectory) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    out.directory = Move(directory.Value());
    out.scenePath = Move(scenePath.Value());
    out.outDirectory = Move(outDirectory.Value());
    if (auto made = MakeDirectory(out.outDirectory.View()); !made) {
        return made;
    }

    if (IsListed(keep, revision) && IsFile(out.scenePath.View())) {
        return Result<void>::Success();
    }

    auto written = WriteFileAtomically(platform::PhysicalFileSystem(), allocator,
                                       out.directory.View(), SceneFileName, scene);
    return written ? Result<void>::Success() : Result<void>::Failure(written.Error());
}

Result<void> BakeSessionFolder::DeleteOtherRevisions(Span<const ContentHash> keep) const noexcept {
    using namespace BakeSessionFolder_cpp;
    Allocator& allocator = detail::IgnisAllocator();
    Array<String> names(allocator);
    bool exists = false;
    if (auto listed = ListDirectoryFolders(platform::PhysicalFileSystem(), ownerDirectory_.View(),
                                           names, exists);
        !listed) {
        return listed;
    }

    for (const String& name : names) {
        if (!IsRevisionName(name.View()) || IsNameOf(name.View(), keep)) {
            continue;
        }

        auto path = TryFormat(allocator, "{}/{}", ownerDirectory_.View(), name.View());
        if (!path) {
            return Result<void>::Failure(path.Error());
        }

        DeleteFolder(path.Value().View());
    }

    return Result<void>::Success();
}

void BakeSessionFolder::DeleteRevisions() const noexcept {
    using namespace BakeSessionFolder_cpp;
    if (auto deleted = DeleteOtherRevisions({}); !deleted) {
        Log::Warning(LogIgnisSession,
                     "Intermediate files of a light bake in {Path} could not be listed: {Error}; "
                     "the next bake of the level deletes them",
                     ownerDirectory_.View(), ErrorCodeName(deleted.Error()));
    }
}

void BakeSessionFolder::DeletePreview(const BakeRevisionFolder& folder) noexcept {
    if (folder.outDirectory.IsEmpty()) {
        return;
    }

    // 경로를 만들지 못하면 다음 굽기가 지운다.
    if (auto path = TryFormat(detail::IgnisAllocator(), "{}/{}", folder.outDirectory.View(),
                              ignis::BakePreviewFolderName)) {
        DeleteFolder(path.Value().View());
    }
}

void BakeSessionFolder::DeleteFolder(StringView path) noexcept {
    using namespace BakeSessionFolder_cpp;
    const platform::FileStatus deleted = platform::DeleteDirectoryTree(
        platform::PhysicalFileSystem(), path.Data(), path.ByteCount());
    if (!deleted && deleted.code != platform::FileCode::NotFound) {
        Log::Warning(LogIgnisSession,
                     "Intermediate files of a light bake in {Path} could not be deleted: {Error}; "
                     "the next bake of the level tries again",
                     path, ErrorCodeName(FileErrorCode(deleted)));
    }
}

} // namespace rocks::bake_session
