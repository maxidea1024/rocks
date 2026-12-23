#include "EditedCopyFileSystem.h"

#include <AssetDatabase/AssetIndex.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>

// 편집본 읽기 돌리기다(Docs/Design/AssetSystem 22.10절 EPS16).
namespace rocks {

Result<void> EditedCopyFileSystem::MakeTable(Allocator& allocator, Span<const EditedCopy> copies,
                                             const AssetIndex& index, Table& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(copies.Size()); !reserved) {
        return reserved;
    }

    for (const EditedCopy& copy : copies) {
        auto found = index.FindById(copy.asset);
        if (!found) {
            if (found.Error() == ErrorCode::NotFound || found.Error() == ErrorCode::AlreadyExists) {
                continue;
            }

            return Result<void>::Failure(found.Error());
        }

        const AssetIndexEntry& entry = *found.Value();
        Row row(allocator);
        row.asset = copy.asset;
        row.mount = entry.mount;
        Result<void> built = row.fileName.TryAssign(entry.fileName.View());
        if (built) {
            built = row.to.TryAssign(copy.path.View());
        }

        // 색인·패키지 집합이 파일 경로를 만드는 꼴과 같다(Content 디렉터리 + "/" + 이름).
        const StringView pieces[] = {index.Layout().ContentDirectory(entry.mount), "/",
                                     entry.fileName.View()};
        for (const StringView piece : pieces) {
            if (built) {
                built = row.from.TryAppend(piece);
            }
        }

        if (!built) {
            return built;
        }

        (void)out.TryPushBack(rocks::Move(row));
    }

    return Result<void>::Success();
}

void EditedCopyFileSystem::SetTable(Table&& table) noexcept {
    table_ = rocks::Move(table);
}

bool EditedCopyFileSystem::ReadsCopy(StringView path) const noexcept {
    for (const Row& row : table_) {
        if (row.to.View() == path) {
            return true;
        }
    }

    return false;
}

StringView EditedCopyFileSystem::Target(const char* path, usize pathBytes) const noexcept {
    const StringView asked(path, pathBytes);
    for (const Row& row : table_) {
        if (row.from.View() == asked) {
            return row.to.View();
        }
    }

    return asked;
}

platform::FileStatus EditedCopyFileSystem::Open(const char* path, usize pathBytes,
                                                platform::FileOpenMode mode,
                                                platform::FileHandle*& out) noexcept {
    if (mode != platform::FileOpenMode::ReadExisting) {
        return inner_.Open(path, pathBytes, mode, out);
    }

    const StringView target = Target(path, pathBytes);
    return inner_.Open(target.Data(), target.ByteCount(), mode, out);
}

platform::FileStatus EditedCopyFileSystem::FileExists(const char* path, usize pathBytes,
                                                      bool& exists) noexcept {
    const StringView target = Target(path, pathBytes);
    return inner_.FileExists(target.Data(), target.ByteCount(), exists);
}

platform::FileStatus EditedCopyFileSystem::Delete(const char* path, usize pathBytes) noexcept {
    return inner_.Delete(path, pathBytes);
}

platform::FileStatus EditedCopyFileSystem::Stat(const char* path, usize pathBytes,
                                                platform::FileInfo& info) noexcept {
    const StringView target = Target(path, pathBytes);
    return inner_.Stat(target.Data(), target.ByteCount(), info);
}

platform::FileStatus EditedCopyFileSystem::DirectoryExists(const char* path, usize pathBytes,
                                                           bool& exists) noexcept {
    return inner_.DirectoryExists(path, pathBytes, exists);
}

platform::FileStatus EditedCopyFileSystem::MakeDirectory(const char* path,
                                                         usize pathBytes) noexcept {
    return inner_.MakeDirectory(path, pathBytes);
}

platform::FileStatus EditedCopyFileSystem::DeleteDirectory(const char* path,
                                                           usize pathBytes) noexcept {
    return inner_.DeleteDirectory(path, pathBytes);
}

platform::FileStatus EditedCopyFileSystem::EnumerateDirectory(const char* path, usize pathBytes,
                                                              platform::DirectoryVisitor visitor,
                                                              void* context) noexcept {
    return inner_.EnumerateDirectory(path, pathBytes, visitor, context);
}

platform::FileStatus EditedCopyFileSystem::Move(const char* from, usize fromBytes, const char* to,
                                                usize toBytes, bool replaceExisting) noexcept {
    return inner_.Move(from, fromBytes, to, toBytes, replaceExisting);
}

platform::FileStatus EditedCopyFileSystem::Copy(const char* from, usize fromBytes, const char* to,
                                                usize toBytes, bool replaceExisting) noexcept {
    return inner_.Copy(from, fromBytes, to, toBytes, replaceExisting);
}

platform::FileStatus EditedCopyFileSystem::Replace(const char* from, usize fromBytes,
                                                   const char* to, usize toBytes) noexcept {
    return inner_.Replace(from, fromBytes, to, toBytes);
}

platform::FileStatus EditedCopyFileSystem::SetModifiedTime(const char* path, usize pathBytes,
                                                           int64 modifiedTicks) noexcept {
    return inner_.SetModifiedTime(path, pathBytes, modifiedTicks);
}

platform::FileStatus EditedCopyFileSystem::SyncDirectory(const char* path,
                                                         usize pathBytes) noexcept {
    return inner_.SyncDirectory(path, pathBytes);
}

} // namespace rocks
