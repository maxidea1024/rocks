#include "BakeUnitFrame.h"

#include <Compression/Compression.h>
#include <ContentHashing/ContentHasher.h>
#include <IgnisCore/Backend/BakeDepthMapSize.h>
#include <IgnisCore/Backend/BakeUnitData.h>
#include <IgnisCore/Backend/BakeUnitFile.h>

#include "BakeFileArchive.h"

namespace rocks::ignis {

namespace BakeUnitFrame_cpp {

constexpr usize HeaderBytes = BakeUnitFrameHeaderBytes;
constexpr int32 CompressionLevel = 3;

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
    writer.U32(header.hemispheres);
    writer.U32(header.targetSamples);
    writer.U64(preamble.overflowRays);
    writer.U64(preamble.bodyBytes);
    writer.U64(preamble.packedBytes);
}

ContentHash HashOf(Span<const uint8> header, Span<const uint8> body) noexcept {
    ContentHasher hasher;
    hasher.Update(header);
    hasher.Update(body);
    return hasher.Finish();
}

// 헤더의 압축 크기는 zstd 판에 따라 달라지므로 해시에서 뺀다.
Span<const uint8> HashedHeader(Span<const uint8> file) noexcept {
    return file.Slice(0, HeaderBytes - sizeof(uint64));
}

Result<ContentHash> FailedWrite(ErrorCode error) noexcept {
    return Result<ContentHash>::Failure(error);
}

Result<BakeUnitBody> FailedRead(ErrorCode error) noexcept {
    return Result<BakeUnitBody>::Failure(error);
}

bool IsDepthMapSide(uint32 side) noexcept {
    return side >= BakeMinDepthMapSide && side <= BakeMaxDepthMapSide;
}

} // namespace BakeUnitFrame_cpp

bool IsValidBakeUnitHeader(const BakeUnitFileHeader& header) noexcept {
    using namespace BakeUnitFrame_cpp;
    const BakeTexelRect& rect = header.unit.rect;
    if (static_cast<uint32>(header.backend) > static_cast<uint32>(BakeBackendKind::Gpu) ||
        rect.width == 0 || rect.height == 0 || header.targetSamples == 0) {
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
    header.hemispheres = reader.U32();
    header.targetSamples = reader.U32();
    out.overflowRays = reader.U64();
    out.bodyBytes = reader.U64();
    out.packedBytes = reader.U64();
    // enum으로 바꾸면 잘리므로 먼저 본다.
    if (reader.Failed() || backend > static_cast<uint32>(BakeBackendKind::Gpu) ||
        kind > static_cast<uint32>(BakeWorkUnitKind::ShadowDepthMap)) {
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
    auto settings = CompressionSettings::TryMake(CompressionFormat::Zstd, CompressionLevel);
    if (!settings) {
        return FailedWrite(settings.Error());
    }

    Allocator& allocator = out.GetAllocator();
    Array<uint8> packed(allocator);
    auto packedBytes = TryCompressAppend(settings.Value(), body, packed);
    if (!packedBytes) {
        return FailedWrite(packedBytes.Error());
    }

    preamble.bodyBytes = body.Size();
    preamble.packedBytes = packedBytes.Value();
    BakeFileWriter file(allocator);
    if (auto reserved = file.Reserve(HeaderBytes + packed.Size() + ContentHash::Bytes); !reserved) {
        return FailedWrite(reserved.Error());
    }

    WritePreamble(file, preamble);
    const ContentHash hash = HashOf(HashedHeader(file.View()), body);
    file.Raw(packed.View());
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
    if (file.Size() < HeaderBytes + ContentHash::Bytes ||
        out.preamble.packedBytes != file.Size() - HeaderBytes - ContentHash::Bytes ||
        out.preamble.header.unit.kind != kind || out.preamble.bodyBytes > maxBodyBytes) {
        return FailedRead(ErrorCode::CorruptData);
    }

    if (!out.bytes.TryResize(static_cast<usize>(out.preamble.bodyBytes))) {
        return FailedRead(ErrorCode::OutOfMemory);
    }

    const Span<const uint8> packed =
        file.Slice(HeaderBytes, static_cast<usize>(out.preamble.packedBytes));
    auto restored = TryDecompress(CompressionFormat::Zstd, packed,
                                  Span<uint8>(out.bytes.Data(), out.bytes.Size()), allocator);
    if (!restored) {
        return FailedRead(restored.Error() == ErrorCode::OutOfMemory ? ErrorCode::OutOfMemory
                                                                     : ErrorCode::CorruptData);
    }

    BakeFileReader tail(file.Slice(file.Size() - ContentHash::Bytes, ContentHash::Bytes));
    out.hash = tail.Hash();
    if (restored.Value() != out.bytes.Size() ||
        HashOf(HashedHeader(file), out.bytes.View()) != out.hash) {
        return FailedRead(ErrorCode::CorruptData);
    }

    return Result<BakeUnitBody>::Success(static_cast<BakeUnitBody&&>(out));
}

uint64 MaxBakeUnitFrameBytes(uint64 maxBodyBytes) noexcept {
    auto packed = TryGetCompressBound(CompressionFormat::Zstd, static_cast<usize>(maxBodyBytes));
    const uint64 packedBytes = packed ? packed.Value() : maxBodyBytes * 2;
    return BakeUnitFrameHeaderBytes + packedBytes + ContentHash::Bytes;
}

} // namespace rocks::ignis
