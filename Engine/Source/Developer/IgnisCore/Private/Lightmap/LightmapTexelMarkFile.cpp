#include <IgnisCore/Lightmap/LightmapTexelMarkFile.h>

#include <Platform/Memory.h>

#include "../Backend/BakeFileArchive.h"
#include "../Backend/BakePackedFile.h"
#include "AreLightmapTexelMarks.h"

namespace rocks::ignis {

namespace LightmapTexelMarkFile_cpp {

constexpr usize HeaderBytes = 64;

void WriteHeader(BakeFileWriter& writer, const LightmapTexelMarkKey& key, uint64 bodyBytes,
                 uint64 packedBytes) noexcept {
    writer.Raw(Span<const uint8>(LightmapTexelMarkFileMagic));
    writer.U32(LightmapTexelMarkFileFormatVersion);
    writer.Hash(key.allocation);
    writer.U32(key.width);
    writer.U32(key.height);
    writer.U64(bodyBytes);
    writer.U64(packedBytes);
}

} // namespace LightmapTexelMarkFile_cpp

Result<void> WriteLightmapTexelMarkFile(const LightmapTexelMarkKey& key, Span<const uint8> marks,
                                        Array<uint8>& out) noexcept {
    using namespace LightmapTexelMarkFile_cpp;
    if (marks.IsEmpty() || marks.Size() != static_cast<usize>(key.width) * key.height ||
        !AreLightmapTexelMarks(marks)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = out.GetAllocator();
    auto packed = PackBakeBody(marks, allocator);
    if (!packed) {
        return Result<void>::Failure(packed.Error());
    }

    BakeFileWriter file(allocator);
    if (auto reserved = file.Reserve(HeaderBytes + packed.Value().Size() + ContentHash::Bytes);
        !reserved) {
        return reserved;
    }

    WriteHeader(file, key, marks.Size(), packed.Value().Size());
    const ContentHash hash = HashBakePackedFile(file.View(), marks);
    file.Raw(packed.Value().View());
    file.Hash(hash);
    if (file.Error() != ErrorCode::None) {
        return Result<void>::Failure(file.Error());
    }

    out = file.TakeBytes();
    return Result<void>::Success();
}

uint64 MaxLightmapTexelMarkFileBytes(uint32 width, uint32 height) noexcept {
    return MaxBakePackedFileBytes(LightmapTexelMarkFile_cpp::HeaderBytes, uint64{width} * height);
}

Result<void> ReadLightmapTexelMarkFile(Span<const uint8> bytes, const LightmapTexelMarkKey& key,
                                       Array<uint8>& out) noexcept {
    using namespace LightmapTexelMarkFile_cpp;
    BakeFileReader reader(bytes);
    const Span<const uint8> magic = reader.Raw(sizeof(LightmapTexelMarkFileMagic));
    const uint32 version = reader.U32();
    if (reader.Failed() || platform::MemoryCompare(magic.Data(), LightmapTexelMarkFileMagic,
                                                   sizeof(LightmapTexelMarkFileMagic)) != 0) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (version != LightmapTexelMarkFileFormatVersion) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const ContentHash allocation = reader.Hash();
    const uint32 width = reader.U32();
    const uint32 height = reader.U32();
    const uint64 bodyBytes = reader.U64();
    const uint64 packedBytes = reader.U64();
    const uint64 texels = uint64{key.width} * key.height;
    if (reader.Failed() || allocation != key.allocation || width != key.width ||
        height != key.height || bodyBytes != texels) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    Array<uint8> marks(out.GetAllocator());
    if (auto hash = UnpackBakeFile(bytes, HeaderBytes, packedBytes, bodyBytes, texels, marks);
        !hash) {
        return Result<void>::Failure(hash.Error());
    }

    if (!AreLightmapTexelMarks(marks.View())) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    out = static_cast<Array<uint8>&&>(marks);
    return Result<void>::Success();
}

} // namespace rocks::ignis
