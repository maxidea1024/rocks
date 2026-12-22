#include <IgnisCore/Backend/BakeUnitFile.h>

#include "BakeFileArchive.h"
#include "BakeUnitBodySize.h"
#include "BakeUnitFrame.h"

namespace rocks::ignis {

namespace BakeUnitFile_cpp {

usize TexelCountOf(const BakeUnitFileHeader& header) noexcept {
    return header.unit.rect.TexelCount() * header.hemispheres;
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
    if (header.unit != data.unit || header.unit.kind != BakeWorkUnitKind::Lightmap ||
        header.hemispheres != data.hemispheres || !IsValidBakeUnitHeader(header) ||
        data.texels.Size() != TexelCountOf(header)) {
        return FailedWrite(ErrorCode::InvalidArgument);
    }

    BakeFileWriter body(out.GetAllocator());
    if (auto reserved = body.Reserve(data.texels.Size() * BakeTexelRecordBytes); !reserved) {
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

    return WriteBakeUnitFrame(
        BakeUnitPreamble{.header = header, .overflowRays = SumBakeSamples(data).overflowRays},
        body.View(), out);
}

Result<BakeUnitFileHeader> ReadBakeUnitFileHeader(Span<const uint8> bytes) noexcept {
    auto preamble = ReadBakeUnitPreamble(bytes);
    return preamble ? Result<BakeUnitFileHeader>::Success(preamble.Value().header)
                    : Result<BakeUnitFileHeader>::Failure(preamble.Error());
}

Result<ContentHash> ReadBakeUnitFileHash(Span<const uint8> bytes) noexcept {
    static_assert(BakeUnitFileMinBytes == BakeUnitFrameHeaderBytes + ContentHash::Bytes);
    if (bytes.Size() < BakeUnitFileMinBytes) {
        return Result<ContentHash>::Failure(ErrorCode::CorruptData);
    }

    BakeFileReader reader(bytes.Slice(bytes.Size() - ContentHash::Bytes, ContentHash::Bytes));
    return Result<ContentHash>::Success(reader.Hash());
}

uint64 MaxBakeUnitFileBytes(const BakeUnitFileHeader& header, uint32 lightCount) noexcept {
    return MaxBakeUnitFrameBytes(MaxBakeUnitBodyBytes(header, lightCount));
}

Result<BakeUnitFile> ReadBakeUnitFile(Span<const uint8> bytes, Allocator& allocator) noexcept {
    using namespace BakeUnitFile_cpp;
    // 라이트맵 단위의 본문 크기는 광원 수와 관계없다.
    constexpr uint32 NoLights = 0;
    auto preamble = ReadBakeUnitPreamble(bytes);
    if (!preamble) {
        return FailedRead(preamble.Error());
    }

    auto body =
        ReadBakeUnitFrame(bytes, BakeWorkUnitKind::Lightmap,
                          MaxBakeUnitBodyBytes(preamble.Value().header, NoLights), allocator);
    if (!body) {
        return FailedRead(body.Error());
    }

    BakeUnitFile out(allocator);
    out.header = body.Value().preamble.header;
    out.hash = body.Value().hash;
    out.totals.overflowRays = body.Value().preamble.overflowRays;
    if (!out.texels.TryResize(TexelCountOf(out.header))) {
        return FailedRead(ErrorCode::OutOfMemory);
    }

    BakeFileReader reader(body.Value().bytes.View());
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
