#include <IgnisCore/Backend/BakeVolumeUnitData.h>

namespace rocks::ignis {

Result<BakeVolumeUnitData> BakeVolumeUnitData::TryMake(const BakeWorkUnit& unit,
                                                       Allocator& allocator) noexcept {
    BakeVolumeUnitData out(allocator);
    out.unit = unit;
    return out.points.TryResize(static_cast<usize>(unit.brickCount) * BakeVolumeBrickPoints)
               ? Result<BakeVolumeUnitData>::Success(Move(out))
               : Result<BakeVolumeUnitData>::Failure(ErrorCode::OutOfMemory);
}

BakeSampleTotals BakeVolumeUnitData::SumSamples() const noexcept {
    BakeSampleTotals out;
    for (const BakeVolumeAccumulator& point : points) {
        out.overflowRays += point.overflowRays;
        for (const BakeVolumeHemisphere& hemisphere : point.hemispheres) {
            out.finishedSamples += uint64{hemisphere.sampleCount} + hemisphere.rejectedCount;
            out.rejectedSamples += hemisphere.rejectedCount;
        }
    }

    return out;
}

} // namespace rocks::ignis
