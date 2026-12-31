#include "BakeSessionFolder.h"

#include "../IgnisAllocator.h"
#include "../LevelBakeDirectory.h"

#include <Core/Algorithms.h>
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

} // namespace

} // namespace BakeSessionFolder_cpp

BakeSessionFolder::BakeSessionFolder() noexcept
    : locks_(detail::IgnisAllocator()), ownerDirectory_(detail::IgnisAllocator()),
      directory_(detail::IgnisAllocator()), scenePath_(detail::IgnisAllocator()),
      outDirectory_(detail::IgnisAllocator()) {
}

Result<void> BakeSessionFolder::Lock(StringView intermediateDirectory, Span<const AssetId> levels,
                                     AssetId owner, AssetId& busyLevel) noexcept {
    using namespace BakeSessionFolder_cpp;
    // 여러 Level을 굽는 두 프로세스가 서로를 기다리지 않도록 늘 같은 순서로, 기다리지 않고 잡는다.
    Array<AssetId> sorted(detail::IgnisAllocator());
    if (auto copied = sorted.TryAppend(levels); !copied) {
        return copied;
    }

    algo::Sort(sorted.View(), [](const AssetId& left, const AssetId& right) noexcept {
        return GuidLess(left.value, right.value);
    });
    for (const AssetId& level : sorted) {
        auto directory = detail::LevelBakeDirectory(intermediateDirectory, level);
        if (!directory) {
            return Result<void>::Failure(directory.Error());
        }

        if (auto made = MakeDirectory(directory.Value().View()); !made) {
            return made;
        }

        auto path = TryFormat(detail::IgnisAllocator(), "{}/bake.lock", directory.Value().View());
        auto lock = UniquePtr<platform::FileLock>::TryMake(detail::IgnisAllocator());
        if (!path || !lock) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        const StringView file = path.Value().View();
        const platform::FileStatus acquired =
            lock.Value()->Acquire(file.Data(), file.ByteCount(), 0);
        if (acquired.code == platform::FileCode::Busy) {
            busyLevel = level;
            locks_.Clear();
            return Result<void>::Success();
        }

        if (!acquired) {
            locks_.Clear();
            return Result<void>::Failure(FileErrorCode(acquired));
        }

        if (auto pushed = locks_.TryPushBack(Move(lock.Value())); !pushed) {
            locks_.Clear();
            return pushed;
        }

        if (level == owner) {
            ownerDirectory_ = Move(directory.Value());
        }
    }

    return ownerDirectory_.IsEmpty() ? Result<void>::Failure(ErrorCode::InvalidArgument)
                                     : Result<void>::Success();
}

Result<void> BakeSessionFolder::Open(const ContentHash& revision,
                                     Span<const uint8> scene) noexcept {
    using namespace BakeSessionFolder_cpp;
    char name[ContentHash::HexBytes + 1];
    revision.ToHex(name);
    if (auto deleted = DeleteOtherRevisions(name); !deleted) {
        return deleted;
    }

    Allocator& allocator = detail::IgnisAllocator();
    auto directory = TryFormat(allocator, "{}/{}", ownerDirectory_.View(), StringView(name));
    if (!directory) {
        return Result<void>::Failure(directory.Error());
    }

    auto scenePath = TryFormat(allocator, "{}/{}", directory.Value().View(), SceneFileName);
    auto outDirectory = TryFormat(allocator, "{}/out", directory.Value().View());
    if (!scenePath || !outDirectory) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    directory_ = Move(directory.Value());
    scenePath_ = Move(scenePath.Value());
    outDirectory_ = Move(outDirectory.Value());
    if (auto made = MakeDirectory(outDirectory_.View()); !made) {
        return made;
    }

    auto written = WriteFileAtomically(platform::PhysicalFileSystem(), allocator, directory_.View(),
                                       SceneFileName, scene);
    return written ? Result<void>::Success() : Result<void>::Failure(written.Error());
}

Result<void> BakeSessionFolder::DeleteOtherRevisions(StringView keep) noexcept {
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
        if (!IsRevisionName(name.View()) || name.View() == keep) {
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

void BakeSessionFolder::Delete() noexcept {
    if (!directory_.IsEmpty()) {
        DeleteFolder(directory_.View());
    }
}

void BakeSessionFolder::DeletePreview() noexcept {
    if (outDirectory_.IsEmpty()) {
        return;
    }

    // 경로를 만들지 못하면 다음 굽기가 지운다.
    if (auto path = TryFormat(detail::IgnisAllocator(), "{}/{}", outDirectory_.View(),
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
