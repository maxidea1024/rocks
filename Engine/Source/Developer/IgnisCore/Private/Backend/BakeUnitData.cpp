#include <IgnisCore/Backend/BakeUnitData.h>

#include <IgnisCore/Estimate/BakeGeometry.h>
#include <IgnisCore/Estimate/DeterministicBody.h>

namespace rocks::ignis {

namespace BakeUnitData_cpp {

// tiles가 nullptr이면 메시의 삼각형을 모두 본다.
Result<BakeUnitData> Make(const BakeScene& scene, const BakeWorkUnit& unit,
                          const BakeTileTriangles* tiles, Allocator& allocator) noexcept {
    BakeUnitData out(allocator);
    out.unit = unit;
    ErrorCode error = ErrorCode::None;
    RunDeterministicBody([&]() noexcept {
        auto points = tiles != nullptr
                          ? BuildTexelSamplePoints(scene, unit.allocation, unit.rect,
                                                   tiles->In(unit.rect), allocator)
                          : BuildTexelSamplePoints(scene, unit.allocation, unit.rect, allocator);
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
    out.hemispheres = BakeHemispheresOf(instance);
    if (!out.texels.TryResize(unit.rect.TexelCount() * out.hemispheres) ||
        !out.overflowRays.TryResize(unit.rect.height)) {
        return Result<BakeUnitData>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<BakeUnitData>::Success(static_cast<BakeUnitData&&>(out));
}

} // namespace BakeUnitData_cpp

Result<BakeUnitData> MakeBakeUnitData(const BakeScene& scene, const BakeWorkUnit& unit,
                                      Allocator& allocator) noexcept {
    return BakeUnitData_cpp::Make(scene, unit, nullptr, allocator);
}

Result<BakeUnitData> MakeBakeUnitData(const BakeScene& scene, const BakeWorkUnit& unit,
                                      const BakeTileTriangles& tiles,
                                      Allocator& allocator) noexcept {
    if (tiles.Allocation() != unit.allocation) {
        return Result<BakeUnitData>::Failure(ErrorCode::InvalidArgument);
    }

    return BakeUnitData_cpp::Make(scene, unit, &tiles, allocator);
}

} // namespace rocks::ignis
