#include <IgnisCore/Volume/BakedVolumeFile.h>

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>

#include "../Backend/BakeFileArchive.h"
#include "../Backend/BakePackedFile.h"
#include "BakeVolumeBrickLess.h"

namespace rocks::ignis {

namespace BakedVolumeFile_cpp {

constexpr usize HeaderBytes = 160;
constexpr usize ColorBytes = 4;
constexpr usize BrickInfoBytes = 5 * sizeof(uint32);
// 격자 번호는 double로 옮겨도 값이 같은 범위 안에 있다.
constexpr int64 MaximumGridPoint = int64{1} << 53;

struct Header {
    BakedVolumeKey key;
    BakeVolumeGridPoint first;
    double cellSize = 0.0;
    IntVec3 indexCells;
    uint32 skyLayer = 0;
    uint32 brickCount = 0;
    uint32 invalidSamples = 0;
    uint32 buriedBricks = 0;
    uint32 trimmedBricks = 0;
    uint64 bodyBytes = 0;
    uint64 packedBytes = 0;
};

uint64 BodyBytes(uint32 brickCount, bool hasSkyLayer) noexcept {
    const usize colorLayers = 1 + usize{VolumeLightmapShLayerCount} + (hasSkyLayer ? 1 : 0);
    return uint64{brickCount} *
           (BrickInfoBytes + BakedVolumeBrickTexels * (colorLayers * ColorBytes + 1));
}

bool IsValidGrid(const Header& header) noexcept {
    constexpr int32 TopCells = BakeVolumeBrickCells(BakeVolumeCoarsestStep);
    const int32 axes[] = {header.indexCells.x, header.indexCells.y, header.indexCells.z};
    int64 count = 1;
    for (const int32 cells : axes) {
        if (cells <= 0 || cells % TopCells != 0 || cells > BakeVolumeMaxIndexCells / count) {
            return false;
        }

        count *= cells;
    }

    for (const int64 point : {header.first.x, header.first.y, header.first.z}) {
        if (point < -MaximumGridPoint || point > MaximumGridPoint) {
            return false;
        }
    }

    return math::IsFinite(header.cellSize) && header.cellSize > 0.0 && header.skyLayer <= 1;
}

bool IsInside(const BakeVolumeBrick& brick, const IntVec3& cells) noexcept {
    if (brick.step >= BakeVolumeStepCount || (brick.step != 0 && brick.level != 0)) {
        return false;
    }

    const int32 size = BakeVolumeBrickCells(brick.step);
    const auto isOnAxis = [size](int32 cell, int32 count) noexcept {
        return cell >= 0 && cell < count && cell % size == 0;
    };
    return isOnAxis(brick.cell.x, cells.x) && isOnAxis(brick.cell.y, cells.y) &&
           isOnAxis(brick.cell.z, cells.z);
}

// 읽는 쪽이 기대는 규칙이다: 자리, 순서, 빈틈없는 가장 거친 벽돌.
bool AreValidBricks(Span<const BakeVolumeBrick> bricks, const IntVec3& cells) noexcept {
    constexpr int32 TopCells = BakeVolumeBrickCells(BakeVolumeCoarsestStep);
    int64 coarsest = 0;
    for (usize index = 0; index < bricks.Size(); ++index) {
        if (!IsInside(bricks[index], cells) ||
            (index > 0 && !BakeVolumeBrickLess(bricks[index - 1], bricks[index]))) {
            return false;
        }

        coarsest += bricks[index].step == BakeVolumeCoarsestStep ? 1 : 0;
    }

    return coarsest == int64{cells.x / TopCells} * (cells.y / TopCells) * (cells.z / TopCells);
}

bool IsFinite(const Float3Packed& value) noexcept {
    const Vec3 color = value.ToVector();
    return math::IsFinite(color.x) && math::IsFinite(color.y) && math::IsFinite(color.z);
}

void WriteHeader(BakeFileWriter& writer, const Header& header) noexcept {
    writer.Raw(Span<const uint8>(BakedVolumeFileMagic));
    writer.U32(BakedVolumeFileFormatVersion);
    writer.Hash(header.key.sceneRevision);
    writer.U32(header.key.postProcessVersion);
    writer.Hash(header.key.units);
    writer.U64(static_cast<uint64>(header.first.x));
    writer.U64(static_cast<uint64>(header.first.y));
    writer.U64(static_cast<uint64>(header.first.z));
    writer.F64(header.cellSize);
    writer.I32(header.indexCells.x);
    writer.I32(header.indexCells.y);
    writer.I32(header.indexCells.z);
    writer.U32(header.skyLayer);
    writer.U32(header.brickCount);
    writer.U32(header.invalidSamples);
    writer.U32(header.buriedBricks);
    writer.U32(header.trimmedBricks);
    writer.U32(0);
    writer.U64(header.bodyBytes);
    writer.U64(header.packedBytes);
}

Result<Header> ReadHeader(Span<const uint8> bytes) noexcept {
    BakeFileReader reader(bytes);
    const Span<const uint8> magic = reader.Raw(sizeof(BakedVolumeFileMagic));
    const uint32 version = reader.U32();
    if (reader.Failed() || platform::MemoryCompare(magic.Data(), BakedVolumeFileMagic,
                                                   sizeof(BakedVolumeFileMagic)) != 0) {
        return Result<Header>::Failure(ErrorCode::CorruptData);
    }

    if (version != BakedVolumeFileFormatVersion) {
        return Result<Header>::Failure(ErrorCode::Unsupported);
    }

    Header out;
    out.key.sceneRevision = reader.Hash();
    out.key.postProcessVersion = reader.U32();
    out.key.units = reader.Hash();
    out.first.x = static_cast<int64>(reader.U64());
    out.first.y = static_cast<int64>(reader.U64());
    out.first.z = static_cast<int64>(reader.U64());
    out.cellSize = reader.F64();
    out.indexCells.x = reader.I32();
    out.indexCells.y = reader.I32();
    out.indexCells.z = reader.I32();
    out.skyLayer = reader.U32();
    out.brickCount = reader.U32();
    out.invalidSamples = reader.U32();
    out.buriedBricks = reader.U32();
    out.trimmedBricks = reader.U32();
    const uint32 reserved = reader.U32();
    out.bodyBytes = reader.U64();
    out.packedBytes = reader.U64();
    return reader.Failed() || reserved != 0 || !IsValidGrid(out)
               ? Result<Header>::Failure(ErrorCode::CorruptData)
               : Result<Header>::Success(out);
}

void WriteColor(BakeFileWriter& writer, const Color& color) noexcept {
    writer.U8(color.r);
    writer.U8(color.g);
    writer.U8(color.b);
    writer.U8(color.a);
}

Color ReadColor(BakeFileReader& reader) noexcept {
    const uint8 r = reader.U8();
    const uint8 g = reader.U8();
    const uint8 b = reader.U8();
    const uint8 a = reader.U8();
    return Color(r, g, b, a);
}

void WriteBrick(BakeFileWriter& writer, const BakeVolumeBrick& brick,
                Span<const VolumeLightmapTexel> texels, bool hasSkyLayer) noexcept {
    writer.U32(brick.step);
    writer.I32(brick.cell.x);
    writer.I32(brick.cell.y);
    writer.I32(brick.cell.z);
    writer.U32(brick.level);
    for (const VolumeLightmapTexel& texel : texels) {
        writer.U32(texel.ambient.bits);
    }

    for (uint32 layer = 0; layer < VolumeLightmapShLayerCount; ++layer) {
        for (const VolumeLightmapTexel& texel : texels) {
            WriteColor(writer, texel.shCoefficients[layer]);
        }
    }

    if (hasSkyLayer) {
        for (const VolumeLightmapTexel& texel : texels) {
            WriteColor(writer, texel.skyBentNormal);
        }
    }

    for (const VolumeLightmapTexel& texel : texels) {
        writer.U8(texel.directionalLightShadowing);
    }
}

// ambient가 유한하지 않으면 false다.
bool ReadBrick(BakeFileReader& reader, bool hasSkyLayer, BakeVolumeBrick& brick,
               Span<VolumeLightmapTexel> texels) noexcept {
    brick.step = reader.U32();
    brick.cell.x = reader.I32();
    brick.cell.y = reader.I32();
    brick.cell.z = reader.I32();
    brick.level = reader.U32();
    bool isFinite = true;
    for (VolumeLightmapTexel& texel : texels) {
        texel.ambient = Float3Packed::FromBits(reader.U32());
        isFinite = isFinite && IsFinite(texel.ambient);
    }

    for (uint32 layer = 0; layer < VolumeLightmapShLayerCount; ++layer) {
        for (VolumeLightmapTexel& texel : texels) {
            texel.shCoefficients[layer] = ReadColor(reader);
        }
    }

    for (VolumeLightmapTexel& texel : texels) {
        texel.skyBentNormal = hasSkyLayer ? ReadColor(reader) : Color(0, 0, 0, 0);
    }

    for (VolumeLightmapTexel& texel : texels) {
        texel.directionalLightShadowing = reader.U8();
    }

    return isFinite;
}

Header HeaderOf(const BakedVolume& baked) noexcept {
    Header out;
    out.key = baked.key;
    out.first = baked.first;
    out.cellSize = baked.cellSize;
    out.indexCells = baked.indexCells;
    out.skyLayer = baked.hasSkyLayer ? 1 : 0;
    out.brickCount = static_cast<uint32>(baked.bricks.Size());
    out.invalidSamples = baked.invalidSamples;
    out.buriedBricks = baked.buriedBricks;
    out.trimmedBricks = baked.trimmedBricks;
    return out;
}

} // namespace BakedVolumeFile_cpp

Result<ContentHash> WriteBakedVolumeFile(const BakedVolume& baked, Array<uint8>& out) noexcept {
    using namespace BakedVolumeFile_cpp;
    static_assert(BakedVolumeFileMinBytes == HeaderBytes + ContentHash::Bytes);
    Header header = HeaderOf(baked);
    if (!IsValidGrid(header) || !AreValidBricks(baked.bricks.View(), baked.indexCells) ||
        baked.texels.Size() != baked.bricks.Size() * BakedVolumeBrickTexels) {
        return Result<ContentHash>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = out.GetAllocator();
    BakeFileWriter body(allocator);
    const auto bodyBytes = static_cast<usize>(BodyBytes(header.brickCount, baked.hasSkyLayer));
    if (auto reserved = body.Reserve(bodyBytes); !reserved) {
        return Result<ContentHash>::Failure(reserved.Error());
    }

    for (usize brick = 0; brick < baked.bricks.Size(); ++brick) {
        WriteBrick(
            body, baked.bricks[brick],
            baked.texels.View().Slice(brick * BakedVolumeBrickTexels, BakedVolumeBrickTexels),
            baked.hasSkyLayer);
    }

    if (body.Error() != ErrorCode::None) {
        return Result<ContentHash>::Failure(body.Error());
    }

    auto packed = PackBakeBody(body.View(), allocator);
    if (!packed) {
        return Result<ContentHash>::Failure(packed.Error());
    }

    header.bodyBytes = body.View().Size();
    header.packedBytes = packed.Value().Size();
    BakeFileWriter file(allocator);
    if (auto reserved = file.Reserve(HeaderBytes + packed.Value().Size() + ContentHash::Bytes);
        !reserved) {
        return Result<ContentHash>::Failure(reserved.Error());
    }

    WriteHeader(file, header);
    const ContentHash hash = HashBakePackedFile(file.View(), body.View());
    file.Raw(packed.Value().View());
    file.Hash(hash);
    if (file.Error() != ErrorCode::None) {
        return Result<ContentHash>::Failure(file.Error());
    }

    out = file.TakeBytes();
    return Result<ContentHash>::Success(hash);
}

uint64 MaxBakedVolumeFileBytes(uint32 brickCount) noexcept {
    using namespace BakedVolumeFile_cpp;
    return MaxBakePackedFileBytes(HeaderBytes, BodyBytes(brickCount, true));
}

Result<BakedVolumeKey> ReadBakedVolumeKey(Span<const uint8> bytes) noexcept {
    auto header = BakedVolumeFile_cpp::ReadHeader(bytes);
    return header ? Result<BakedVolumeKey>::Success(header.Value().key)
                  : Result<BakedVolumeKey>::Failure(header.Error());
}

Result<BakedVolumeFile> ReadBakedVolumeFile(Span<const uint8> bytes, uint32 maxBricks,
                                            Allocator& allocator) noexcept {
    using namespace BakedVolumeFile_cpp;
    auto read = ReadHeader(bytes);
    if (!read) {
        return Result<BakedVolumeFile>::Failure(read.Error());
    }

    const Header& header = read.Value();
    const bool hasSkyLayer = header.skyLayer != 0;
    if (header.brickCount > maxBricks ||
        header.bodyBytes != BodyBytes(header.brickCount, hasSkyLayer)) {
        return Result<BakedVolumeFile>::Failure(ErrorCode::CorruptData);
    }

    Array<uint8> body(allocator);
    auto hash = UnpackBakeFile(bytes, HeaderBytes, header.packedBytes, header.bodyBytes,
                               header.bodyBytes, body);
    if (!hash) {
        return Result<BakedVolumeFile>::Failure(hash.Error());
    }

    BakedVolumeFile out(allocator);
    BakedVolume& baked = out.baked;
    out.hash = hash.Value();
    baked.key = header.key;
    baked.first = header.first;
    baked.cellSize = header.cellSize;
    baked.indexCells = header.indexCells;
    baked.hasSkyLayer = hasSkyLayer;
    baked.invalidSamples = header.invalidSamples;
    baked.buriedBricks = header.buriedBricks;
    baked.trimmedBricks = header.trimmedBricks;
    if (!baked.bricks.TryResize(header.brickCount) ||
        !baked.texels.TryResize(usize{header.brickCount} * BakedVolumeBrickTexels)) {
        return Result<BakedVolumeFile>::Failure(ErrorCode::OutOfMemory);
    }

    BakeFileReader reader(body.View());
    bool isFinite = true;
    for (usize brick = 0; brick < baked.bricks.Size(); ++brick) {
        const Span<VolumeLightmapTexel> texels(baked.texels.Data() + brick * BakedVolumeBrickTexels,
                                               BakedVolumeBrickTexels);
        isFinite = ReadBrick(reader, hasSkyLayer, baked.bricks[brick], texels) && isFinite;
    }

    return reader.AtEnd() && isFinite && AreValidBricks(baked.bricks.View(), baked.indexCells)
               ? Result<BakedVolumeFile>::Success(static_cast<BakedVolumeFile&&>(out))
               : Result<BakedVolumeFile>::Failure(ErrorCode::CorruptData);
}

} // namespace rocks::ignis
