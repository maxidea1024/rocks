#include "AssetThumbnailFile.h"

#include "AssetThumbnailStore.h"

#include <Core/AtomicFileWrite.h>
#include <Core/Containers/Array.h>
#include <Core/FileError.h>
#include <Core/FileRead.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Time/DateTime.h>
#include <RasterCodec/RasterEncode.h>

namespace rocks::editor {

namespace {

constexpr StringView ThumbnailExtension = ".png";
// 열쇠 앞 글자 몇 개로 폴더를 나누는가다(폴더 하나에 파일이 너무 많지 않게).
constexpr usize ThumbnailFolderChars = 2;
// 256 × 256 RGBA8의 압축하지 않은 크기보다 넉넉한 파일 상한이다.
constexpr uint64 ThumbnailMaxFileBytes = 1024 * 1024;
// 수정 시각이 이보다 오래된 파일만 시각을 바꾼다(읽을 때마다 디스크에 쓰지 않는다).
constexpr int64 ThumbnailTouchTicks = 24 * 60 * 60 * platform::FileTicksPerSecond;

Result<void> MakeThumbnailFolder(StringView directory, StringView hex, String& out) noexcept {
    const StringView pieces[] = {directory, "/", hex.SliceBytes(0, ThumbnailFolderChars)};
    out.Clear();
    for (const StringView piece : pieces) {
        if (auto added = out.TryAppend(piece); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> MakeThumbnailName(StringView hex, String& out) noexcept {
    out.Clear();
    if (auto added = out.TryAppend(hex); !added) {
        return added;
    }

    return out.TryAppend(ThumbnailExtension);
}

bool IsThumbnailImage(const raster::RasterImage& image) noexcept {
    return image.format == raster::PixelFormat::RGBA8 && image.width > 0 && image.height > 0 &&
           image.width <= AssetThumbnailMaxSize && image.height <= AssetThumbnailMaxSize;
}

// 정리 대상 파일 하나다.
struct StoredThumbnail {
    explicit StoredThumbnail(Allocator& allocator) noexcept : path(allocator) {
    }

    String path;
    uint64 bytes = 0;
    int64 modifiedTicks = 0;
};

struct FolderScan {
    FolderScan(Allocator& source, StringView directory) noexcept
        : allocator(source), parent(directory), folders(source), files(source) {
    }

    Allocator& allocator;
    StringView parent;
    Array<String> folders;
    Array<StoredThumbnail> files;
    Result<void> result = Result<void>::Success();
};

Result<void> JoinEntry(const FolderScan& scan, const platform::DirectoryEntry& entry,
                       String& out) noexcept {
    const StringView pieces[] = {scan.parent, "/", StringView(entry.name, entry.nameBytes)};
    for (const StringView piece : pieces) {
        if (auto added = out.TryAppend(piece); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool CollectFolder(const platform::DirectoryEntry& entry, void* context) noexcept {
    auto& scan = *static_cast<FolderScan*>(context);
    if (entry.info.type != platform::FileType::Directory || entry.info.isLink) {
        return true;
    }

    String path(scan.allocator);
    scan.result = JoinEntry(scan, entry, path);
    if (scan.result) {
        scan.result = scan.folders.TryPushBack(Move(path));
    }

    return static_cast<bool>(scan.result);
}

bool CollectFile(const platform::DirectoryEntry& entry, void* context) noexcept {
    auto& scan = *static_cast<FolderScan*>(context);
    const StringView name(entry.name, entry.nameBytes);
    if (entry.info.type != platform::FileType::File || !name.EndsWith(ThumbnailExtension)) {
        return true;
    }

    StoredThumbnail stored(scan.allocator);
    stored.bytes = entry.info.size;
    stored.modifiedTicks = entry.info.modifiedTicks;
    scan.result = JoinEntry(scan, entry, stored.path);
    if (scan.result) {
        scan.result = scan.files.TryPushBack(Move(stored));
    }

    return static_cast<bool>(scan.result);
}

} // namespace

Result<bool> ReadAssetThumbnail(platform::FileSystem& files, Allocator& allocator,
                                StringView directory, const ContentHash& key,
                                raster::RasterImage& out) noexcept {
    char hex[ContentHash::HexBytes + 1];
    key.ToHex(hex);
    String path(allocator);
    String name(allocator);
    Result<void> named = MakeThumbnailFolder(directory, StringView(hex), path);
    if (named) {
        named = MakeThumbnailName(StringView(hex), name);
    }

    if (named) {
        named = path.TryAppend("/");
    }

    if (named) {
        named = path.TryAppend(name.View());
    }

    if (!named) {
        return Result<bool>::Failure(named.Error());
    }

    Array<uint8> bytes(allocator);
    bool existed = false;
    const Result<void> read =
        ReadWholeFile(files, path.View(), ThumbnailMaxFileBytes, bytes, existed);
    if (!read && read.Error() != ErrorCode::CapacityExceeded) {
        return Result<bool>::Failure(read.Error());
    }

    if (!existed) {
        return Result<bool>::Success(false);
    }

    raster::DecodeResult decoded(allocator);
    bool isUsable = false;
    if (read) {
        const raster::DecodeLimits limits{
            .maxDimension = AssetThumbnailMaxSize,
            .maxPixelBytes = uint64{AssetThumbnailMaxSize} * AssetThumbnailMaxSize *
                             raster::PixelBytes(raster::PixelFormat::RGBA8)};
        const Result<void> parsed = raster::DecodePng(allocator, bytes.View(), limits, decoded);
        if (!parsed && parsed.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(parsed.Error());
        }

        isUsable = parsed && IsThumbnailImage(decoded.image);
    }

    if (!isUsable) {
        // 다시 만들 수 있으므로 지운다(두면 띄울 때마다 다시 읽는다).
        const platform::FileStatus deleted =
            files.Delete(path.View().Data(), path.View().ByteCount());
        return deleted || deleted.code == platform::FileCode::NotFound
                   ? Result<bool>::Success(false)
                   : Result<bool>::Failure(FileErrorCode(deleted));
    }

    platform::FileInfo info;
    const int64 now = DateTime::UtcNow().Ticks();
    if (files.Stat(path.View().Data(), path.View().ByteCount(), info) &&
        now - info.modifiedTicks > ThumbnailTouchTicks) {
        // 바꾸지 못해도 그림은 쓸 수 있다(정리 때 먼저 지워질 뿐이다).
        (void)files.SetModifiedTime(path.View().Data(), path.View().ByteCount(), now);
    }

    out = Move(decoded.image);
    return Result<bool>::Success(true);
}

Result<void> WriteAssetThumbnail(platform::FileSystem& files, Allocator& allocator,
                                 StringView directory, const ContentHash& key,
                                 const raster::RasterImage& image) noexcept {
    if (!IsThumbnailImage(image)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    char hex[ContentHash::HexBytes + 1];
    key.ToHex(hex);
    String folder(allocator);
    String name(allocator);
    Array<uint8> png(allocator);
    Result<void> ready = MakeThumbnailFolder(directory, StringView(hex), folder);
    if (ready) {
        ready = MakeThumbnailName(StringView(hex), name);
    }

    if (ready) {
        ready = raster::EncodePng(image, allocator, png);
    }

    if (!ready) {
        return ready;
    }

    auto written = WriteFileAtomically(files, allocator, folder.View(), name.View(), png.View());
    return written ? Result<void>::Success() : Result<void>::Failure(written.Error());
}

Result<usize> TrimAssetThumbnails(platform::FileSystem& files, Allocator& allocator,
                                  StringView directory, uint64 maxBytes) noexcept {
    bool exists = false;
    if (const auto found = files.DirectoryExists(directory.Data(), directory.ByteCount(), exists);
        !found) {
        return Result<usize>::Failure(FileErrorCode(found));
    }

    if (!exists) {
        return Result<usize>::Success(0);
    }

    FolderScan scan(allocator, directory);
    platform::FileStatus listed =
        files.EnumerateDirectory(directory.Data(), directory.ByteCount(), &CollectFolder, &scan);
    for (usize at = 0; listed && scan.result && at < scan.folders.Size(); ++at) {
        const String& folder = scan.folders[at];
        scan.parent = folder.View();
        listed = files.EnumerateDirectory(scan.parent.Data(), scan.parent.ByteCount(), &CollectFile,
                                          &scan);
    }

    if (!listed) {
        return Result<usize>::Failure(FileErrorCode(listed));
    }

    if (!scan.result) {
        return Result<usize>::Failure(scan.result.Error());
    }

    uint64 total = 0;
    for (const StoredThumbnail& stored : scan.files) {
        total += stored.bytes;
    }

    scan.files.Sort([](const StoredThumbnail& left, const StoredThumbnail& right) noexcept {
        return left.modifiedTicks < right.modifiedTicks;
    });
    usize deleted = 0;
    for (usize at = 0; total > maxBytes && at < scan.files.Size(); ++at) {
        const StoredThumbnail& stored = scan.files[at];
        if (files.Delete(stored.path.View().Data(), stored.path.View().ByteCount())) {
            total -= stored.bytes;
            ++deleted;
        }
    }

    return Result<usize>::Success(deleted);
}

} // namespace rocks::editor
