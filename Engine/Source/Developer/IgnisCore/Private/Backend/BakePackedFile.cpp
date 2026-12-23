#include "BakePackedFile.h"

#include <Compression/Compression.h>
#include <ContentHashing/ContentHasher.h>
#include <Platform/Memory.h>

namespace rocks::ignis {

namespace BakePackedFile_cpp {

constexpr int32 CompressionLevel = 3;

} // namespace BakePackedFile_cpp

Result<Array<uint8>> PackBakeBody(Span<const uint8> body, Allocator& allocator) noexcept {
    auto settings =
        CompressionSettings::TryMake(CompressionFormat::Zstd, BakePackedFile_cpp::CompressionLevel);
    if (!settings) {
        return Result<Array<uint8>>::Failure(settings.Error());
    }

    Array<uint8> packed(allocator);
    auto packedBytes = TryCompressAppend(settings.Value(), body, packed);
    return packedBytes ? Result<Array<uint8>>::Success(static_cast<Array<uint8>&&>(packed))
                       : Result<Array<uint8>>::Failure(packedBytes.Error());
}

ContentHash HashBakePackedFile(Span<const uint8> header, Span<const uint8> body) noexcept {
    ContentHasher hasher;
    hasher.Update(header.Slice(0, header.Size() - sizeof(uint64)));
    hasher.Update(body);
    return hasher.Finish();
}

Result<ContentHash> UnpackBakeFile(Span<const uint8> file, usize headerBytes, uint64 packedBytes,
                                   uint64 bodyBytes, uint64 maxBodyBytes,
                                   Array<uint8>& out) noexcept {
    if (file.Size() < headerBytes + ContentHash::Bytes ||
        packedBytes != file.Size() - headerBytes - ContentHash::Bytes || bodyBytes > maxBodyBytes) {
        return Result<ContentHash>::Failure(ErrorCode::CorruptData);
    }

    if (!out.TryResize(static_cast<usize>(bodyBytes))) {
        return Result<ContentHash>::Failure(ErrorCode::OutOfMemory);
    }

    const Span<const uint8> packed = file.Slice(headerBytes, static_cast<usize>(packedBytes));
    auto restored = TryDecompress(CompressionFormat::Zstd, packed,
                                  Span<uint8>(out.Data(), out.Size()), out.GetAllocator());
    if (!restored) {
        return Result<ContentHash>::Failure(restored.Error() == ErrorCode::OutOfMemory
                                                ? ErrorCode::OutOfMemory
                                                : ErrorCode::CorruptData);
    }

    ContentHash expected;
    platform::MemoryCopy(expected.bytes, file.Data() + file.Size() - ContentHash::Bytes,
                         ContentHash::Bytes);
    if (restored.Value() != out.Size() ||
        HashBakePackedFile(file.Slice(0, headerBytes), out.View()) != expected) {
        return Result<ContentHash>::Failure(ErrorCode::CorruptData);
    }

    return Result<ContentHash>::Success(expected);
}

uint64 MaxBakePackedFileBytes(usize headerBytes, uint64 maxBodyBytes) noexcept {
    auto packed = TryGetCompressBound(CompressionFormat::Zstd, static_cast<usize>(maxBodyBytes));
    const uint64 packedBytes = packed ? packed.Value() : maxBodyBytes * 2;
    return headerBytes + packedBytes + ContentHash::Bytes;
}

} // namespace rocks::ignis
