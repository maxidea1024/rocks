// 쿠킹한 grass map의 압축(Docs/Design/Terrain 6.8.2절 "쿠킹").
#include "../Components/TerrainPackedHeights.h"

#include <Base/NumericLimits.h>
#include <Compression/Compression.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Error.h>
#include <Terrain/Grass/TerrainGrassMapFormat.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainSizing.h>

namespace rocks {

namespace {

// 누른 byte는 판 u16과 예비 u16, 형식 헤더(TerrainGrassMapFormat) 그대로, 누른 높이, 나머지(구멍과
// 평면)의 원래 크기 u32와 누른 크기 u32와 내용이다. 풀면 TryWrite의 byte가 되고 TryRead가 모든
// 값을 확인한다.
constexpr usize PackedGrassHeaderBytes = 16;
constexpr usize PackedGrassQuadsOffset = 8;
// 평면 하나의 이름 앞에 쓰는 길이의 크기다.
constexpr uint64 PackedGrassNameLengthBytes = sizeof(uint16);
constexpr int32 PackedGrassZstdLevel = 3;

using PackedGrassMap = Result<SharedPtr<const TerrainGrassMap>>;

// 풀기의 오류다. 할당 실패가 아니면 손상된 byte다.
ErrorCode PackedGrassError(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory ? error : ErrorCode::CorruptData;
}

} // namespace

Result<void> TerrainGrassMapFormat::TryPack(const TerrainGrassMap& map,
                                            Array<uint8>& output) noexcept {
    if (map.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<uint8> bytes(TerrainAllocator());
    if (auto written = TryWrite(map, bytes); !written) {
        return written;
    }

    const usize side = static_cast<usize>(map.ComponentSizeQuads()) + 1;
    const usize planesStart = PackedGrassHeaderBytes + side * side * sizeof(uint16);
    const Span<const uint8> planes = bytes.View().Mid(planesStart);
    auto settings = CompressionSettings::TryMake(CompressionFormat::Zstd, PackedGrassZstdLevel);
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    Array<uint8> packed(TerrainAllocator());
    if (auto done = TryCompressAppend(settings.Value(), planes, packed); !done) {
        return Result<void>::Failure(done.Error());
    }

    if (planes.Size() > NumericLimits<uint32>::Max() ||
        packed.Size() > NumericLimits<uint32>::Max()) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    ByteWriter writer(output);
    writer.WriteU16LE(PackedVersion);
    writer.WriteU16LE(0);
    writer.WriteBytes(Span<const uint8>(bytes.Data(), PackedGrassHeaderBytes));
    if (auto written = terrain::WritePackedHeights(writer, map.Heights(), side); !written) {
        return written;
    }

    writer.WriteU32LE(static_cast<uint32>(planes.Size()));
    writer.WriteU32LE(static_cast<uint32>(packed.Size()));
    writer.WriteBytes(packed.View());
    return writer.Status();
}

PackedGrassMap TerrainGrassMapFormat::TryUnpack(Span<const uint8> bytes) noexcept {
    ByteReader reader(bytes);
    const uint16 version = reader.ReadU16LE();
    const uint16 reserved = reader.ReadU16LE();
    const Span<const uint8> header = reader.Take(PackedGrassHeaderBytes);
    if (reader.Failed() || version == 0 || reserved != 0) {
        return PackedGrassMap::Failure(ErrorCode::CorruptData);
    }

    if (version > PackedVersion) {
        return PackedGrassMap::Failure(ErrorCode::Unsupported);
    }

    ByteReader headerReader(header.Mid(PackedGrassQuadsOffset));
    const int32 quads = static_cast<int32>(headerReader.ReadU32LE());
    const uint32 planeCount = headerReader.ReadU32LE();
    if (!TerrainSizing::IsValidComponentSizeQuads(quads)) {
        return PackedGrassMap::Failure(ErrorCode::CorruptData);
    }

    Array<uint16> heights(TerrainAllocator());
    const usize side = static_cast<usize>(quads) + 1;
    if (auto read = terrain::ReadPackedHeights(reader, side, heights); !read) {
        return PackedGrassMap::Failure(read.Error());
    }

    const uint32 planeBytes = reader.ReadU32LE();
    const uint32 packedBytes = reader.ReadU32LE();
    const Span<const uint8> packed = reader.Take(packedBytes);
    // 풀기는 적힌 크기만큼 먼저 할당한다. 헤더의 평면 수로 나올 수 없는 크기는 손상이다.
    const uint64 planeLimit = PackedGrassNameLengthBytes + TerrainGrassMap::MaxNameBytes +
                              static_cast<uint64>(side) * side;
    if (reader.Failed() || !reader.AtEnd() ||
        planeBytes > TerrainGrassMap::HoleByteCount(quads) + planeCount * planeLimit) {
        return PackedGrassMap::Failure(ErrorCode::CorruptData);
    }

    Array<uint8> map(TerrainAllocator());
    ByteWriter writer(map);
    writer.WriteBytes(header);
    for (const uint16 height : heights) {
        writer.WriteU16LE(height);
    }

    if (auto status = writer.Status(); !status) {
        return PackedGrassMap::Failure(status.Error());
    }

    auto unpacked = TryDecompressAppend(CompressionFormat::Zstd, packed, planeBytes, map);
    if (!unpacked || unpacked.Value() != planeBytes) {
        return PackedGrassMap::Failure(
            PackedGrassError(unpacked ? ErrorCode::CorruptData : unpacked.Error()));
    }

    return TryRead(map.View());
}

} // namespace rocks
