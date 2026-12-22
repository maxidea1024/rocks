#include <IgnisCore/Backend/BakeUnitFile.h>

#include <Compression/Compression.h>
#include <ContentHashing/ContentHasher.h>

#include "BakeFileArchive.h"

namespace rocks::ignis {

namespace BakeUnitFile_cpp {

constexpr usize HeaderBytes = 96;
constexpr int32 CompressionLevel = 3;
// 누적 값 하나의 파일 크기다: float 51개와 uint32 4개.
constexpr usize TexelBytes = 55 * sizeof(uint32);
// 손상된 크기로 큰 메모리를 잡지 않게 하는 상한이다.
constexpr usize MaxTexels =
    static_cast<usize>(BakeTileSize) * BakeTileSize * BakeTwoSidedHemispheres;

struct Preamble {
    BakeUnitFileHeader header;
    uint64 overflowRays = 0;
    uint64 packedBytes = 0;

    usize TexelCount() const noexcept {
        return header.unit.rect.TexelCount() * header.hemispheres;
    }
};

void WritePreamble(BakeFileWriter& writer, const Preamble& preamble) noexcept {
    const BakeUnitFileHeader& header = preamble.header;
    writer.Raw(Span<const uint8>(BakeUnitFileMagic));
    writer.U32(BakeUnitFileFormatVersion);
    writer.Hash(header.sceneRevision);
    writer.U32(static_cast<uint32>(header.backend));
    writer.U32(header.backendVersion);
    writer.U32(header.unit.index);
    writer.U32(header.unit.allocation);
    writer.U32(header.unit.rect.x);
    writer.U32(header.unit.rect.y);
    writer.U32(header.unit.rect.width);
    writer.U32(header.unit.rect.height);
    writer.U32(header.hemispheres);
    writer.U32(header.targetSamples);
    writer.U64(preamble.overflowRays);
    writer.U64(preamble.packedBytes);
}

bool IsValid(const BakeUnitFileHeader& header, uint32 backend) noexcept {
    const BakeTexelRect& rect = header.unit.rect;
    return backend <= static_cast<uint32>(BakeBackendKind::Gpu) && rect.width >= 1 &&
           rect.width <= BakeTileSize && rect.height >= 1 && rect.height <= BakeTileSize &&
           header.hemispheres >= 1 && header.hemispheres <= BakeTwoSidedHemispheres &&
           header.targetSamples >= 1;
}

Result<Preamble> ReadPreamble(Span<const uint8> bytes) noexcept {
    BakeFileReader reader(bytes);
    const Span<const uint8> magic = reader.Raw(sizeof(BakeUnitFileMagic));
    const uint32 version = reader.U32();
    if (reader.Failed() ||
        platform::MemoryCompare(magic.Data(), BakeUnitFileMagic, sizeof(BakeUnitFileMagic)) != 0) {
        return Result<Preamble>::Failure(ErrorCode::CorruptData);
    }

    if (version != BakeUnitFileFormatVersion) {
        return Result<Preamble>::Failure(ErrorCode::Unsupported);
    }

    Preamble out;
    BakeUnitFileHeader& header = out.header;
    header.sceneRevision = reader.Hash();
    const uint32 backend = reader.U32();
    header.backend = static_cast<BakeBackendKind>(backend);
    header.backendVersion = reader.U32();
    header.unit.index = reader.U32();
    header.unit.allocation = reader.U32();
    header.unit.rect.x = reader.U32();
    header.unit.rect.y = reader.U32();
    header.unit.rect.width = reader.U32();
    header.unit.rect.height = reader.U32();
    header.hemispheres = reader.U32();
    header.targetSamples = reader.U32();
    out.overflowRays = reader.U64();
    out.packedBytes = reader.U64();
    if (reader.Failed() || !IsValid(header, backend)) {
        return Result<Preamble>::Failure(ErrorCode::CorruptData);
    }

    return Result<Preamble>::Success(out);
}

void WriteSample(BakeFileWriter& writer, const GatheredLightmapSample& sample) noexcept {
    for (const Vec3& coefficient : sample.sh) {
        writer.Vector(coefficient);
    }

    writer.F32(sample.shCorrection);
    writer.Vector(sample.incidentLighting);
}

GatheredLightmapSample ReadSample(BakeFileReader& reader) noexcept {
    GatheredLightmapSample out;
    for (Vec3& coefficient : out.sh) {
        coefficient = reader.Vector();
    }

    out.shCorrection = reader.F32();
    out.incidentLighting = reader.Vector();
    return out;
}

void WriteTexel(BakeFileWriter& writer, const BakeTexelAccumulator& texel) noexcept {
    WriteSample(writer, texel.direct);
    WriteSample(writer, texel.gathered);
    WriteSample(writer, texel.stationarySky);
    writer.Vector(texel.skyVisibility);
    writer.U32(texel.sampleCount);
    writer.U32(texel.backfaceCount);
    writer.U32(texel.laterBackfaceCount);
    writer.U32(texel.rejectedCount);
}

BakeTexelAccumulator ReadTexel(BakeFileReader& reader) noexcept {
    BakeTexelAccumulator out;
    out.direct = ReadSample(reader);
    out.gathered = ReadSample(reader);
    out.stationarySky = ReadSample(reader);
    out.skyVisibility = reader.Vector();
    out.sampleCount = reader.U32();
    out.backfaceCount = reader.U32();
    out.laterBackfaceCount = reader.U32();
    out.rejectedCount = reader.U32();
    return out;
}

// 표본점이 없어 굽지 않은 texel이거나 목표만큼 다 쌓은 texel이다.
bool IsFinished(const BakeTexelAccumulator& texel, uint32 targetSamples) noexcept {
    const uint64 finished = static_cast<uint64>(texel.sampleCount) + texel.rejectedCount;
    return (finished == 0 || finished == targetSamples) && texel.backfaceCount <= texel.sampleCount;
}

void AddTexel(BakeSampleTotals& totals, const BakeTexelAccumulator& texel) noexcept {
    totals.finishedSamples += static_cast<uint64>(texel.sampleCount) + texel.rejectedCount;
    totals.rejectedSamples += texel.rejectedCount;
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

Result<BakeUnitFile> FailedRead(ErrorCode error) noexcept {
    return Result<BakeUnitFile>::Failure(error);
}

} // namespace BakeUnitFile_cpp

BakeSampleTotals SumBakeSamples(const BakeUnitData& data) noexcept {
    BakeSampleTotals out;
    for (const BakeTexelAccumulator& texel : data.texels) {
        BakeUnitFile_cpp::AddTexel(out, texel);
    }

    for (const uint64 rays : data.overflowRays) {
        out.overflowRays += rays;
    }

    return out;
}

Result<ContentHash> WriteBakeUnitFile(const BakeUnitFileHeader& header, const BakeUnitData& data,
                                      Array<uint8>& out) noexcept {
    using namespace BakeUnitFile_cpp;
    Preamble preamble{.header = header, .overflowRays = SumBakeSamples(data).overflowRays};
    if (header.unit != data.unit || header.hemispheres != data.hemispheres ||
        !IsValid(header, static_cast<uint32>(header.backend)) ||
        data.texels.Size() != preamble.TexelCount()) {
        return FailedWrite(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = out.GetAllocator();
    BakeFileWriter body(allocator);
    if (auto reserved = body.Reserve(data.texels.Size() * TexelBytes); !reserved) {
        return FailedWrite(reserved.Error());
    }

    for (const BakeTexelAccumulator& texel : data.texels) {
        if (!IsFinished(texel, header.targetSamples)) {
            return FailedWrite(ErrorCode::InvalidArgument);
        }

        WriteTexel(body, texel);
    }

    if (body.Error() != ErrorCode::None) {
        return FailedWrite(body.Error());
    }

    auto settings = CompressionSettings::TryMake(CompressionFormat::Zstd, CompressionLevel);
    if (!settings) {
        return FailedWrite(settings.Error());
    }

    Array<uint8> packed(allocator);
    auto packedBytes = TryCompressAppend(settings.Value(), body.View(), packed);
    if (!packedBytes) {
        return FailedWrite(packedBytes.Error());
    }

    preamble.packedBytes = packedBytes.Value();
    BakeFileWriter file(allocator);
    if (auto reserved = file.Reserve(HeaderBytes + packed.Size() + ContentHash::Bytes); !reserved) {
        return FailedWrite(reserved.Error());
    }

    WritePreamble(file, preamble);
    const ContentHash hash = HashOf(HashedHeader(file.View()), body.View());
    file.Raw(packed.View());
    file.Hash(hash);
    if (file.Error() != ErrorCode::None) {
        return FailedWrite(file.Error());
    }

    out = file.TakeBytes();
    return Result<ContentHash>::Success(hash);
}

Result<BakeUnitFileHeader> ReadBakeUnitFileHeader(Span<const uint8> bytes) noexcept {
    auto preamble = BakeUnitFile_cpp::ReadPreamble(bytes);
    return preamble ? Result<BakeUnitFileHeader>::Success(preamble.Value().header)
                    : Result<BakeUnitFileHeader>::Failure(preamble.Error());
}

Result<ContentHash> ReadBakeUnitFileHash(Span<const uint8> bytes) noexcept {
    if (bytes.Size() < BakeUnitFile_cpp::HeaderBytes + ContentHash::Bytes) {
        return Result<ContentHash>::Failure(ErrorCode::CorruptData);
    }

    BakeFileReader reader(bytes.Slice(bytes.Size() - ContentHash::Bytes, ContentHash::Bytes));
    return Result<ContentHash>::Success(reader.Hash());
}

Result<BakeUnitFile> ReadBakeUnitFile(Span<const uint8> bytes, Allocator& allocator) noexcept {
    using namespace BakeUnitFile_cpp;
    auto preamble = ReadPreamble(bytes);
    if (!preamble) {
        return FailedRead(preamble.Error());
    }

    const usize texelCount = preamble.Value().TexelCount();
    const uint64 packedBytes = preamble.Value().packedBytes;
    if (bytes.Size() < HeaderBytes + ContentHash::Bytes ||
        packedBytes != bytes.Size() - HeaderBytes - ContentHash::Bytes || texelCount > MaxTexels) {
        return FailedRead(ErrorCode::CorruptData);
    }

    Array<uint8> body(allocator);
    BakeUnitFile out(allocator);
    if (!body.TryResize(texelCount * TexelBytes) || !out.texels.TryResize(texelCount)) {
        return FailedRead(ErrorCode::OutOfMemory);
    }

    const Span<const uint8> packed = bytes.Slice(HeaderBytes, static_cast<usize>(packedBytes));
    auto restored = TryDecompress(CompressionFormat::Zstd, packed,
                                  Span<uint8>(body.Data(), body.Size()), allocator);
    if (!restored) {
        return FailedRead(restored.Error() == ErrorCode::OutOfMemory ? ErrorCode::OutOfMemory
                                                                     : ErrorCode::CorruptData);
    }

    BakeFileReader tail(bytes.Slice(bytes.Size() - ContentHash::Bytes, ContentHash::Bytes));
    out.hash = tail.Hash();
    if (restored.Value() != body.Size() || HashOf(HashedHeader(bytes), body.View()) != out.hash) {
        return FailedRead(ErrorCode::CorruptData);
    }

    out.header = preamble.Value().header;
    out.totals.overflowRays = preamble.Value().overflowRays;
    BakeFileReader reader(body.View());
    for (BakeTexelAccumulator& texel : out.texels) {
        texel = ReadTexel(reader);
        if (!IsFinished(texel, out.header.targetSamples)) {
            return FailedRead(ErrorCode::CorruptData);
        }

        AddTexel(out.totals, texel);
    }

    if (!reader.AtEnd()) {
        return FailedRead(ErrorCode::CorruptData);
    }

    return Result<BakeUnitFile>::Success(static_cast<BakeUnitFile&&>(out));
}

} // namespace rocks::ignis
