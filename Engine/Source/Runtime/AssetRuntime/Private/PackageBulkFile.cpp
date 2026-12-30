#include <AssetRuntime/PackageBulkFile.h>
#include <AssetRuntime/PackageRangeReader.h>
#include <Core/Hash/Crc32.h>

// 저장소 없이 bulk 하나를 읽는다(Docs/Design/AssetSystem 7.1절 15).
namespace rocks {

Result<void> ReadPackageBulkFile(Allocator& allocator, platform::FileSystem& files,
                                 const PackageBulkFile& where, Array<uint8>& out) noexcept {
    FilePackageRangeReader reader;
    if (auto opened = reader.Open(files, where.path.View()); !opened) {
        return opened;
    }

    auto fingerprint = ReadPackageFingerprint(allocator, reader);
    if (!fingerprint) {
        return Result<void>::Failure(fingerprint.Error());
    }

    if (!(fingerprint.Value() == where.fingerprint)) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    Array<uint8> stored(allocator);
    if (auto sized = stored.TryResize(static_cast<usize>(where.entry.storedBytes)); !sized) {
        return sized;
    }

    if (auto read = reader.ReadAt(where.offset, stored.View()); !read) {
        return read;
    }

    if (Crc32(stored.View()) != where.entry.crc32) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    return DecodePackageBulkEntry(where.entry, stored.View(), out, allocator);
}

} // namespace rocks
