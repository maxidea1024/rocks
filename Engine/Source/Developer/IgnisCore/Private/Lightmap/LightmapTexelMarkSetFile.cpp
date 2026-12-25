#include <IgnisCore/Lightmap/LightmapTexelMarkSetFile.h>

#include <Platform/Memory.h>

#include "../Backend/BakeFileArchive.h"
#include "../Backend/BakePackedFile.h"
#include "AreLightmapTexelMarks.h"

namespace rocks::ignis {

namespace LightmapTexelMarkSetFile_cpp {

constexpr usize HeaderBytes = 64;
constexpr usize AtlasBytes = sizeof(Guid) + 2 * sizeof(uint32);
constexpr usize ObjectBytes = 2 * sizeof(uint64) + 4 * sizeof(uint32);
// 상한 크기 atlas가 수백 장인 레벨보다 크다. 손상된 크기로 큰 메모리를 잡지 않게 한다.
constexpr uint64 MaxBodyBytes = uint64{1} << 36;
constexpr uint32 MaxAtlasSide = 16384;

struct Header {
    ContentHash checksum;
    uint32 atlasCount = 0;
    uint32 objectCount = 0;
    uint64 bodyBytes = 0;
    uint64 packedBytes = 0;
};

void WriteHeader(BakeFileWriter& writer, const Header& header) noexcept {
    writer.Raw(Span<const uint8>(LightmapTexelMarkSetFileMagic));
    writer.U32(LightmapTexelMarkSetFileFormatVersion);
    writer.Hash(header.checksum);
    writer.U32(header.atlasCount);
    writer.U32(header.objectCount);
    writer.U64(header.bodyBytes);
    writer.U64(header.packedBytes);
}

Result<Header> ReadHeader(Span<const uint8> bytes) noexcept {
    BakeFileReader reader(bytes);
    const Span<const uint8> magic = reader.Raw(sizeof(LightmapTexelMarkSetFileMagic));
    const uint32 version = reader.U32();
    if (reader.Failed() || platform::MemoryCompare(magic.Data(), LightmapTexelMarkSetFileMagic,
                                                   sizeof(LightmapTexelMarkSetFileMagic)) != 0) {
        return Result<Header>::Failure(ErrorCode::CorruptData);
    }

    if (version != LightmapTexelMarkSetFileFormatVersion) {
        return Result<Header>::Failure(ErrorCode::Unsupported);
    }

    Header out;
    out.checksum = reader.Hash();
    out.atlasCount = reader.U32();
    out.objectCount = reader.U32();
    out.bodyBytes = reader.U64();
    out.packedBytes = reader.U64();
    const uint64 tableBytes =
        uint64{out.atlasCount} * AtlasBytes + uint64{out.objectCount} * ObjectBytes;
    return reader.Failed() || out.bodyBytes < tableBytes || out.bodyBytes > MaxBodyBytes
               ? Result<Header>::Failure(ErrorCode::CorruptData)
               : Result<Header>::Success(out);
}

bool IsValidSize(uint32 width, uint32 height) noexcept {
    return width > 0 && height > 0 && width <= MaxAtlasSide && height <= MaxAtlasSide;
}

bool AreObjectsSorted(Span<const LightmapTexelMarkObject> objects) noexcept {
    for (usize index = 1; index < objects.Size(); ++index) {
        const LightmapTexelMarkObject& left = objects[index - 1];
        const LightmapTexelMarkObject& right = objects[index];
        const bool isBefore =
            left.key == right.key ? left.lod < right.lod : LightBakeKeyLess(left.key, right.key);
        if (!isBefore) {
            return false;
        }
    }

    return true;
}

bool IsValidAtlas(const LightmapTexelMarkAtlas& atlas) noexcept {
    return IsValidSize(atlas.width, atlas.height) &&
           atlas.marks.Size() == static_cast<usize>(atlas.width) * atlas.height &&
           AreLightmapTexelMarks(atlas.marks.View());
}

ErrorCode ReadBody(BakeFileReader& reader, const Header& header,
                   LightmapTexelMarkSet& out) noexcept {
    if (!out.atlases.TryReserve(header.atlasCount) || !out.objects.TryReserve(header.objectCount)) {
        return ErrorCode::OutOfMemory;
    }

    for (uint32 index = 0; index < header.atlasCount; ++index) {
        LightmapTexelMarkAtlas atlas(out.atlases.GetAllocator());
        atlas.texture = AssetId{reader.Id()};
        atlas.width = reader.U32();
        atlas.height = reader.U32();
        if (!IsValidSize(atlas.width, atlas.height)) {
            return ErrorCode::CorruptData;
        }

        (void)out.atlases.TryPushBack(static_cast<LightmapTexelMarkAtlas&&>(atlas));
    }

    for (uint32 index = 0; index < header.objectCount; ++index) {
        LightmapTexelMarkObject object;
        object.key.high = reader.U64();
        object.key.low = reader.U64();
        object.lod = reader.U32();
        object.emptyTexels = reader.U32();
        object.validTexels = reader.U32();
        object.invalidTexels = reader.U32();
        (void)out.objects.TryPushBack(object);
    }

    for (LightmapTexelMarkAtlas& atlas : out.atlases) {
        const Span<const uint8> marks = reader.Raw(static_cast<usize>(atlas.width) * atlas.height);
        if (reader.Failed()) {
            return ErrorCode::CorruptData;
        }

        if (!atlas.marks.TryAppend(marks)) {
            return ErrorCode::OutOfMemory;
        }

        if (!AreLightmapTexelMarks(marks)) {
            return ErrorCode::CorruptData;
        }
    }

    return reader.AtEnd() && AreObjectsSorted(out.objects.View()) ? ErrorCode::None
                                                                  : ErrorCode::CorruptData;
}

} // namespace LightmapTexelMarkSetFile_cpp

Result<void> WriteLightmapTexelMarkSetFile(const LightmapTexelMarkSet& set,
                                           Array<uint8>& out) noexcept {
    using namespace LightmapTexelMarkSetFile_cpp;
    usize bodyBytes = set.atlases.Size() * AtlasBytes + set.objects.Size() * ObjectBytes;
    for (const LightmapTexelMarkAtlas& atlas : set.atlases) {
        if (!IsValidAtlas(atlas)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        bodyBytes += atlas.marks.Size();
    }

    if (!AreObjectsSorted(set.objects.View()) || bodyBytes > MaxBodyBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = out.GetAllocator();
    BakeFileWriter body(allocator);
    if (auto reserved = body.Reserve(bodyBytes); !reserved) {
        return reserved;
    }

    for (const LightmapTexelMarkAtlas& atlas : set.atlases) {
        body.Id(atlas.texture.value);
        body.U32(atlas.width);
        body.U32(atlas.height);
    }

    for (const LightmapTexelMarkObject& object : set.objects) {
        body.U64(object.key.high);
        body.U64(object.key.low);
        body.U32(object.lod);
        body.U32(object.emptyTexels);
        body.U32(object.validTexels);
        body.U32(object.invalidTexels);
    }

    for (const LightmapTexelMarkAtlas& atlas : set.atlases) {
        body.Raw(atlas.marks.View());
    }

    if (body.Error() != ErrorCode::None) {
        return Result<void>::Failure(body.Error());
    }

    auto packed = PackBakeBody(body.View(), allocator);
    if (!packed) {
        return Result<void>::Failure(packed.Error());
    }

    const Header header{set.checksum, static_cast<uint32>(set.atlases.Size()),
                        static_cast<uint32>(set.objects.Size()), body.View().Size(),
                        packed.Value().Size()};
    BakeFileWriter file(allocator);
    if (auto reserved = file.Reserve(HeaderBytes + packed.Value().Size() + ContentHash::Bytes);
        !reserved) {
        return reserved;
    }

    WriteHeader(file, header);
    const ContentHash hash = HashBakePackedFile(file.View(), body.View());
    file.Raw(packed.Value().View());
    file.Hash(hash);
    if (file.Error() != ErrorCode::None) {
        return Result<void>::Failure(file.Error());
    }

    out = file.TakeBytes();
    return Result<void>::Success();
}

Result<LightmapTexelMarkSet> ReadLightmapTexelMarkSetFile(Span<const uint8> bytes,
                                                          Allocator& allocator) noexcept {
    using namespace LightmapTexelMarkSetFile_cpp;
    auto read = ReadHeader(bytes);
    if (!read) {
        return Result<LightmapTexelMarkSet>::Failure(read.Error());
    }

    const Header& header = read.Value();
    Array<uint8> body(allocator);
    if (auto hash = UnpackBakeFile(bytes, HeaderBytes, header.packedBytes, header.bodyBytes,
                                   MaxBodyBytes, body);
        !hash) {
        return Result<LightmapTexelMarkSet>::Failure(hash.Error());
    }

    LightmapTexelMarkSet out(allocator);
    out.checksum = header.checksum;
    BakeFileReader reader(body.View());
    const ErrorCode error = ReadBody(reader, header, out);
    return error == ErrorCode::None
               ? Result<LightmapTexelMarkSet>::Success(static_cast<LightmapTexelMarkSet&&>(out))
               : Result<LightmapTexelMarkSet>::Failure(error);
}

} // namespace rocks::ignis
