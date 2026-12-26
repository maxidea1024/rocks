#include <AssetDatabase/AssetIndex.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/FileError.h>

namespace rocks {

namespace {

// 콘텐츠 해시를 흘려 읽는 조각 크기다.
constexpr usize ContentHashChunkBytes = 64 * 1024;

} // namespace

Result<ContentHash> AssetIndex::ContentDigest(platform::FileSystem& files, AssetId id) noexcept {
    using Out = ContentHash;
    // 없음 NotFound·같은 id 둘 이상 AlreadyExists는 FindById와 같다.
    auto found = FindById(id);
    if (!found) {
        return Result<Out>::Failure(found.Error());
    }

    if (found.Value()->derived) {
        // 파일이 없다. 해시는 레시피와 생성기 판에서 정해져 있다.
        return Result<Out>::Success(found.Value()->contentHash);
    }

    AssetIndexEntry& entry = entries_[static_cast<usize>(found.Value() - entries_.Data())];
    String path(*allocator_);
    Result<void> step = path.TryAppend(layout_->ContentDirectory(entry.mount));
    if (step) {
        step = path.TryAppend("/");
    }

    if (step) {
        step = path.TryAppend(entry.fileName.View());
    }

    if (!step) {
        return Result<Out>::Failure(step.Error());
    }

    platform::FileInfo before;
    if (auto stat = files.Stat(path.View().Data(), path.View().ByteCount(), before); !stat) {
        return Result<Out>::Failure(FileErrorCode(stat));
    }

    if (entry.hasContentHash && entry.contentHashBytes == before.size &&
        entry.contentHashTicks == before.modifiedTicks) {
        return Result<Out>::Success(entry.contentHash);
    }

    Array<uint8> buffer(*allocator_);
    if (auto sized = buffer.TryResize(ContentHashChunkBytes); !sized) {
        return Result<Out>::Failure(sized.Error());
    }

    platform::File file;
    if (auto opened = file.Open(files, path.View().Data(), path.View().ByteCount(),
                                platform::FileOpenMode::ReadExisting);
        !opened) {
        return Result<Out>::Failure(FileErrorCode(opened));
    }

    ContentHash digest;
    uint64 hashed = 0;
    if (auto read = HashFileContent(file, buffer.View(), digest, hashed); !read) {
        return Result<Out>::Failure(read.Error());
    }

    (void)file.Close();
    platform::FileInfo after;
    if (auto stat = files.Stat(path.View().Data(), path.View().ByteCount(), after); !stat) {
        return Result<Out>::Failure(FileErrorCode(stat));
    }

    if (after.size != before.size || after.modifiedTicks != before.modifiedTicks) {
        // 해시하는 동안 바뀌었다 — 이 해시는 어느 내용의 것인지 알 수 없다.
        return Result<Out>::Failure(ErrorCode::Busy);
    }

    entry.contentHash = digest;
    entry.contentHashBytes = before.size;
    entry.contentHashTicks = before.modifiedTicks;
    entry.hasContentHash = true;
    return Result<Out>::Success(entry.contentHash);
}

} // namespace rocks
