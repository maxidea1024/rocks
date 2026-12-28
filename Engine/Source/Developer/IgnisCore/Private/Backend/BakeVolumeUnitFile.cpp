#include <IgnisCore/Backend/BakeVolumeUnitFile.h>

#include <Core/Math/MathUtility.h>
#include <IgnisCore/Volume/BakeVolumeSampler.h>

#include "BakeFileArchive.h"
#include "BakeUnitBodySize.h"
#include "BakeUnitFrame.h"

namespace rocks::ignis {

namespace BakeVolumeUnitFile_cpp {

void WriteSh(BakeFileWriter& writer, const BakeVolumeSh& sh) noexcept {
    for (const Vec3& coefficient : sh.coefficients) {
        writer.Vector(coefficient);
    }
}

void ReadSh(BakeFileReader& reader, BakeVolumeSh& sh) noexcept {
    for (Vec3& coefficient : sh.coefficients) {
        coefficient = reader.Vector();
    }
}

void WritePoint(BakeFileWriter& writer, const BakeVolumeAccumulator& point) noexcept {
    for (const BakeVolumeHemisphere& hemisphere : point.hemispheres) {
        WriteSh(writer, hemisphere.direct);
        WriteSh(writer, hemisphere.gathered);
        writer.Vector(hemisphere.skyVisibility);
        writer.U32(hemisphere.sampleCount);
        writer.U32(hemisphere.backfaceCount);
        writer.U32(hemisphere.rejectedCount);
    }

    writer.U32(point.shadowSampleCount);
    writer.U32(point.shadowOpenCount);
}

void ReadPoint(BakeFileReader& reader, BakeVolumeAccumulator& point) noexcept {
    for (BakeVolumeHemisphere& hemisphere : point.hemispheres) {
        ReadSh(reader, hemisphere.direct);
        ReadSh(reader, hemisphere.gathered);
        hemisphere.skyVisibility = reader.Vector();
        hemisphere.sampleCount = reader.U32();
        hemisphere.backfaceCount = reader.U32();
        hemisphere.rejectedCount = reader.U32();
    }

    point.shadowSampleCount = reader.U32();
    point.shadowOpenCount = reader.U32();
}

// 목표만큼 다 쌓은 점인지다.
bool IsFinished(const BakeVolumeAccumulator& point, uint32 targetSamples) noexcept {
    for (const BakeVolumeHemisphere& hemisphere : point.hemispheres) {
        const uint64 finished = uint64{hemisphere.sampleCount} + hemisphere.rejectedCount;
        if (finished != targetSamples || hemisphere.backfaceCount > hemisphere.sampleCount) {
            return false;
        }
    }

    const bool isShadowDone =
        point.shadowSampleCount == 0 ||
        point.shadowSampleCount == math::Min(targetSamples, BakeVolumeShadowSamples);
    return isShadowDone && point.shadowOpenCount <= point.shadowSampleCount;
}

bool AreFinished(const BakeVolumeUnitData& data, uint32 targetSamples) noexcept {
    for (const BakeVolumeAccumulator& point : data.points) {
        if (!IsFinished(point, targetSamples)) {
            return false;
        }
    }

    return true;
}

Result<BakeVolumeUnitFile> FailedRead(ErrorCode error) noexcept {
    return Result<BakeVolumeUnitFile>::Failure(error);
}

} // namespace BakeVolumeUnitFile_cpp

Result<ContentHash> WriteBakeVolumeUnitFile(const BakeUnitFileHeader& header,
                                            const BakeVolumeUnitData& data,
                                            Array<uint8>& out) noexcept {
    using namespace BakeVolumeUnitFile_cpp;
    if (header.unit != data.unit || header.unit.kind != BakeWorkUnitKind::VolumeBricks ||
        !IsValidBakeUnitHeader(header) ||
        data.points.Size() != static_cast<usize>(header.unit.brickCount) * BakeVolumeBrickPoints ||
        !AreFinished(data, header.targetSamples)) {
        return Result<ContentHash>::Failure(ErrorCode::InvalidArgument);
    }

    BakeFileWriter body(out.GetAllocator());
    if (auto reserved = body.Reserve(data.points.Size() * BakeVolumePointRecordBytes); !reserved) {
        return Result<ContentHash>::Failure(reserved.Error());
    }

    for (const BakeVolumeAccumulator& point : data.points) {
        WritePoint(body, point);
    }

    return body.Error() == ErrorCode::None
               ? WriteBakeUnitFrame(
                     BakeUnitPreamble{.header = header,
                                      .overflowRays = data.SumSamples().overflowRays},
                     body.View(), out)
               : Result<ContentHash>::Failure(body.Error());
}

Result<BakeVolumeUnitFile> ReadBakeVolumeUnitFile(Span<const uint8> bytes,
                                                  Allocator& allocator) noexcept {
    using namespace BakeVolumeUnitFile_cpp;
    auto preamble = ReadBakeUnitPreamble(bytes);
    if (!preamble) {
        return FailedRead(preamble.Error());
    }

    auto body = ReadBakeUnitFrame(bytes, BakeWorkUnitKind::VolumeBricks,
                                  MaxBakeUnitBodyBytes(preamble.Value().header, 0), allocator);
    if (!body) {
        return FailedRead(body.Error());
    }

    BakeVolumeUnitFile out(allocator);
    out.header = body.Value().preamble.header;
    out.hash = body.Value().hash;
    auto data = BakeVolumeUnitData::TryMake(out.header.unit, allocator);
    if (!data) {
        return FailedRead(data.Error());
    }

    out.data = Move(data.Value());
    BakeFileReader reader(body.Value().bytes.View());
    for (BakeVolumeAccumulator& point : out.data.points) {
        ReadPoint(reader, point);
    }

    if (!reader.AtEnd() || !AreFinished(out.data, out.header.targetSamples)) {
        return FailedRead(ErrorCode::CorruptData);
    }

    out.totals = out.data.SumSamples();
    out.totals.overflowRays = body.Value().preamble.overflowRays;
    return Result<BakeVolumeUnitFile>::Success(Move(out));
}

} // namespace rocks::ignis
