#include <IgnisCore/Backend/BakeUnitData.h>

#include <IgnisCore/Estimate/BakeGeometry.h>
#include <IgnisCore/Estimate/DeterministicBody.h>

namespace rocks::ignis {

Result<BakeUnitData> MakeBakeUnitData(const BakeScene& scene, const BakeWorkUnit& unit,
                                      Allocator& allocator) noexcept {
    BakeUnitData out(allocator);
    out.unit = unit;
    ErrorCode error = ErrorCode::None;
    RunDeterministicBody([&]() noexcept {
        auto points = BuildTexelSamplePoints(scene, unit.allocation, unit.rect, allocator);
        if (points) {
            out.points = static_cast<BakeTexelPoints&&>(points.Value());
        } else {
            error = points.Error();
        }
    });
    if (error != ErrorCode::None) {
        return Result<BakeUnitData>::Failure(error);
    }

    const BakeInstance& instance = scene.instances[scene.allocations[unit.allocation].instance];
    out.hemispheres = HasBakeInstanceFlag(instance, BakeInstanceFlags::UseTwoSidedLighting)
                          ? BakeTwoSidedHemispheres
                          : 1;
    if (!out.texels.TryResize(unit.rect.TexelCount() * out.hemispheres) ||
        !out.overflowRays.TryResize(unit.rect.height)) {
        return Result<BakeUnitData>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<BakeUnitData>::Success(static_cast<BakeUnitData&&>(out));
}

} // namespace rocks::ignis
