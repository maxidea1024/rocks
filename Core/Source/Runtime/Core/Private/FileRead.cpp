#include <Core/FileError.h>
#include <Core/FileRead.h>

#include <Core/Algorithms.h>
#include <Core/Move.h>

namespace rocks {

namespace {

struct DirectoryListing {
    StringView extension;
    Array<String>* names = nullptr;
    ErrorCode error = ErrorCode::None;
};

bool CollectDirectoryFile(const platform::DirectoryEntry& entry, void* raw) noexcept {
    auto& listing = *static_cast<DirectoryListing*>(raw);
    const StringView name(entry.name, entry.nameBytes);
    if (entry.info.type != platform::FileType::File ||
        !name.EndsWith(listing.extension, StringComparison::CaseSensitive)) {
        return true;
    }

    String copy(listing.names->GetAllocator());
    if (auto assigned = copy.TryAssign(name); !assigned) {
        listing.error = assigned.Error();
        return false;
    }

    if (auto pushed = listing.names->TryPushBack(Move(copy)); !pushed) {
        listing.error = pushed.Error();
        return false;
    }

    return true;
}

} // namespace

Result<void> ReadWholeFile(platform::FileSystem& files, StringView path, uint64 maxBytes,
                           Array<uint8>& out, bool& existed) noexcept {
    existed = false;
    out.Clear();
    platform::File file;
    if (auto opened =
            file.Open(files, path.Data(), path.ByteCount(), platform::FileOpenMode::ReadExisting);
        !opened) {
        if (opened.code == platform::FileCode::NotFound) {
            return Result<void>::Success();
        }

        return Result<void>::Failure(FileErrorCode(opened));
    }

    existed = true;
    uint64 size = 0;
    if (auto sized = file.Size(size); !sized) {
        return Result<void>::Failure(FileErrorCode(sized));
    }

    if (size > maxBytes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (auto resized = out.TryResize(static_cast<usize>(size)); !resized) {
        return resized;
    }

    const platform::FileTransfer read = file.ReadExact(out.Data(), out.Size());
    return read.status ? Result<void>::Success()
                       : Result<void>::Failure(FileErrorCode(read.status));
}

Result<void> ListDirectoryFiles(platform::FileSystem& files, StringView directory,
                                StringView extension, Array<String>& paths, bool& exists) noexcept {
    paths.Clear();
    exists = false;
    if (const platform::FileStatus checked =
            files.DirectoryExists(directory.Data(), directory.ByteCount(), exists);
        !checked) {
        exists = false;
        return Result<void>::Failure(FileErrorCode(checked));
    }

    if (!exists) {
        return Result<void>::Success();
    }

    Array<String> names(paths.GetAllocator());
    DirectoryListing listing;
    listing.extension = extension;
    listing.names = &names;
    const platform::FileStatus listed = files.EnumerateDirectory(
        directory.Data(), directory.ByteCount(), &CollectDirectoryFile, &listing);
    if (listing.error != ErrorCode::None) {
        return Result<void>::Failure(listing.error);
    }

    if (!listed) {
        return Result<void>::Failure(FileErrorCode(listed));
    }

    algo::Sort(names.View(), [](const String& left, const String& right) noexcept {
        return StringView::CompareBytes(left.View(), right.View()) < 0;
    });

    const bool separated =
        !directory.IsEmpty() && (directory.Data()[directory.ByteCount() - 1] == '/' ||
                                 directory.Data()[directory.ByteCount() - 1] == '\\');
    if (auto reserved = paths.TryReserve(names.Size()); !reserved) {
        return reserved;
    }

    for (const String& name : names) {
        String path(paths.GetAllocator());
        if (auto appended = path.TryAppend(directory); !appended) {
            paths.Clear();
            return appended;
        }

        if (!separated) {
            if (auto appended = path.TryAppend("/"); !appended) {
                paths.Clear();
                return appended;
            }
        }

        if (auto appended = path.TryAppend(name.View()); !appended) {
            paths.Clear();
            return appended;
        }

        static_cast<void>(paths.TryPushBack(Move(path))); // 예약했다
    }

    return Result<void>::Success();
}

} // namespace rocks
