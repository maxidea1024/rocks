#include "BakeUnitFrame.h"

#include <Base/NumericLimits.h>
#include <IgnisCore/Backend/BakeDepthMapSize.h>
#include <IgnisCore/Backend/BakeUnitData.h>
#include <IgnisCore/Backend/BakeUnitFile.h>
#include <IgnisCore/Volume/BakeVolumeAccumulator.h>

#include "BakeFileArchive.h"
#include "BakePackedFile.h"

namespace rocks::ignis {

namespace BakeUnitFrame_cpp {

constexpr usize HeaderBytes = BakeUnitFrameHeaderBytes;

void WritePreamble(BakeFileWriter& writer, const BakeUnitPreamble& preamble) noexcept {
    const BakeUnitFileHeader& header = preamble.header;
    writer.Raw(Span<const uint8>(BakeUnitFileMagic));
    writer.U32(BakeUnitFileFormatVersion);
    writer.Hash(header.sceneRevision);
    writer.U32(static_cast<uint32>(header.backend));
    writer.U32(header.backendVersion);
    writer.U32(static_cast<uint32>(header.unit.kind));
    writer.U32(header.unit.index);
    writer.U32(header.unit.allocation);
    writer.U32(header.unit.light);
    writer.U32(header.unit.rect.x);
    writer.U32(header.unit.rect.y);
    writer.U32(header.unit.rect.width);
    writer.U32(header.unit.rect.height);
    writer.U32(header.unit.firstBrick);
    writer.U32(header.unit.brickCount);
    writer.U32(header.hemispheres);
    writer.U32(header.targetSamples);
    writer.Hash(header.volumeTree);
    writer.U64(preamble.overflowRays);
    writer.U64(preamble.bodyBytes);
    writer.U64(preamble.packedBytes);
}

Result<ContentHash> FailedWrite(ErrorCode error) noexcept {
    return Result<ContentHash>::Failure(error);
}

Result<BakeUnitBody> FailedRead(ErrorCode error) noexcept {
    return Result<BakeUnitBody>::Failure(error);
}

// 표본이 두 반구에 있고 벽돌을 하나 이상 가진 볼륨 단위인지다.
bool IsValidVolumeHeader(const BakeUnitFileHeader& header) noexcept {
    const BakeWorkUnit& unit = header.unit;
    return unit.allocation == BakeNoIndex && unit.light == BakeNoIndex &&
           unit.rect == BakeTexelRect{} && unit.brickCount >= 1 &&
           unit.brickCount <= BakeBricksPerUnit &&
           unit.firstBrick <= NumericLimits<uint32>::Max() - unit.brickCount &&
           header.hemispheres == BakeVolumeHemisphereCount;
}

bool IsDepthMapSide(uint32 side) noexcept {
    return side >= BakeMinDepthMapSide && side <= BakeMaxDepthMapSide;
}

} // namespace BakeUnitFrame_cpp

bool IsValidBakeUnitHeader(const BakeUnitFileHeader& header) noexcept {
    using namespace BakeUnitFrame_cpp;
    const BakeTexelRect& rect = header.unit.rect;
    if (static_cast<uint32>(header.backend) > static_cast<uint32>(BakeBackendKind::Gpu) ||
        header.targetSamples == 0) {
        return false;
    }

    if (header.unit.kind == BakeWorkUnitKind::VolumeBricks) {
        return IsValidVolumeHeader(header);
    }

    if (rect.width == 0 || rect.height == 0 || header.unit.firstBrick != 0 ||
        header.unit.brickCount != 0 || header.volumeTree != ContentHash{}) {
        return false;
    }

    const bool isAllocationOnly =
        header.unit.allocation != BakeNoIndex && header.unit.light == BakeNoIndex;
    switch (header.unit.kind) {
    case BakeWorkUnitKind::Lightmap:
        return isAllocationOnly && rect.width <= BakeTileSize && rect.height <= BakeTileSize &&
               header.hemispheres >= 1 && header.hemispheres <= BakeTwoSidedHemispheres;
    case BakeWorkUnitKind::StaticShadow:
        return isAllocationOnly && rect.x == 0 && rect.y == 0 && rect.width == rect.height &&
               rect.width <= BakeMaxShadowResolution && header.hemispheres == 1;
    case BakeWorkUnitKind::ShadowDepthMap:
        return header.unit.allocation == BakeNoIndex && header.unit.light != BakeNoIndex &&
               rect.x == 0 && rect.y == 0 && IsDepthMapSide(rect.width) &&
               IsDepthMapSide(rect.height) && rect.TexelCount() <= BakeMaxDepthMapTexels &&
               header.hemispheres == 1 && header.targetSamples == 1;
    case BakeWorkUnitKind::VolumeBricks:
        break;
    }

    return false;
}

Result<BakeUnitPreamble> ReadBakeUnitPreamble(Span<const uint8> file) noexcept {
    BakeFileReader reader(file);
    const Span<const uint8> magic = reader.Raw(sizeof(BakeUnitFileMagic));
    const uint32 version = reader.U32();
    if (reader.Failed() ||
        platform::MemoryCompare(magic.Data(), BakeUnitFileMagic, sizeof(BakeUnitFileMagic)) != 0) {
        return Result<BakeUnitPreamble>::Failure(ErrorCode::CorruptData);
    }

    if (version != BakeUnitFileFormatVersion) {
        return Result<BakeUnitPreamble>::Failure(ErrorCode::Unsupported);
    }

    BakeUnitPreamble out;
    BakeUnitFileHeader& header = out.header;
    header.sceneRevision = reader.Hash();
    const uint32 backend = reader.U32();
    header.backendVersion = reader.U32();
    const uint32 kind = reader.U32();
    header.unit.index = reader.U32();
    header.unit.allocation = reader.U32();
    header.unit.light = reader.U32();
    header.unit.rect.x = reader.U32();
    header.unit.rect.y = reader.U32();
    header.unit.rect.width = reader.U32();
    header.unit.rect.height = reader.U32();
    header.unit.firstBrick = reader.U32();
    header.unit.brickCount = reader.U32();
    header.hemispheres = reader.U32();
    header.targetSamples = reader.U32();
    header.volumeTree = reader.Hash();
    out.overflowRays = reader.U64();
    out.bodyBytes = reader.U64();
    out.packedBytes = reader.U64();
    // enum으로 바꾸면 잘리므로 먼저 본다.
    if (reader.Failed() || backend > static_cast<uint32>(BakeBackendKind::Gpu) ||
        kind > static_cast<uint32>(BakeWorkUnitKind::VolumeBricks)) {
        return Result<BakeUnitPreamble>::Failure(ErrorCode::CorruptData);
    }

    header.backend = static_cast<BakeBackendKind>(backend);
    header.unit.kind = static_cast<BakeWorkUnitKind>(kind);
    return IsValidBakeUnitHeader(header)
               ? Result<BakeUnitPreamble>::Success(out)
               : Result<BakeUnitPreamble>::Failure(ErrorCode::CorruptData);
}

Result<ContentHash> WriteBakeUnitFrame(BakeUnitPreamble preamble, Span<const uint8> body,
                                       Array<uint8>& out) noexcept {
    using namespace BakeUnitFrame_cpp;
    auto packed = PackBakeBody(body, out.GetAllocator());
    if (!packed) {
        return FailedWrite(packed.Error());
    }

    const Span<const uint8> packedBody = packed.Value().View();
    preamble.bodyBytes = body.Size();
    preamble.packedBytes = packedBody.Size();
    BakeFileWriter file(out.GetAllocator());
    if (auto reserved = file.Reserve(HeaderBytes + packedBody.Size() + ContentHash::Bytes);
        !reserved) {
        return FailedWrite(reserved.Error());
    }

    WritePreamble(file, preamble);
    const ContentHash hash = HashBakePackedFile(file.View(), body);
    file.Raw(packedBody);
    file.Hash(hash);
    if (file.Error() != ErrorCode::None) {
        return FailedWrite(file.Error());
    }

    out = file.TakeBytes();
    return Result<ContentHash>::Success(hash);
}

Result<BakeUnitBody> ReadBakeUnitFrame(Span<const uint8> file, BakeWorkUnitKind kind,
                                       uint64 maxBodyBytes, Allocator& allocator) noexcept {
    using namespace BakeUnitFrame_cpp;
    auto preamble = ReadBakeUnitPreamble(file);
    if (!preamble) {
        return FailedRead(preamble.Error());
    }

    BakeUnitBody out(allocator);
    out.preamble = preamble.Value();
    if (out.preamble.header.unit.kind != kind) {
        return FailedRead(ErrorCode::CorruptData);
    }

    auto hash = UnpackBakeFile(file, HeaderBytes, out.preamble.packedBytes, out.preamble.bodyBytes,
                               maxBodyBytes, out.bytes);
    if (!hash) {
        return FailedRead(hash.Error());
    }

    out.hash = hash.Value();
    return Result<BakeUnitBody>::Success(static_cast<BakeUnitBody&&>(out));
}

uint64 MaxBakeUnitFrameBytes(uint64 maxBodyBytes) noexcept {
    return MaxBakePackedFileBytes(BakeUnitFrameHeaderBytes, maxBodyBytes);
}

} // namespace rocks::ignis
