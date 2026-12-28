#include <Renderer/VolumeLightmapSamples.h>

#include <Core/Math/MathUtility.h>

namespace rocks::render {

namespace volume_lightmap_samples_cpp {

// 셰이더와 같은 값이다(VolumeLightmapSamples.rsf).
constexpr double DirectionalScale = 100.0;
constexpr double DirectionalBias = 0.01;
constexpr double MinimumDistance = 1e-3;

IntVec3 FirstCellOf(const VolumeLightmapLayout& layout,
                    const VolumeLightmapSampleBrick& brick) noexcept {
    const uint32 countX = static_cast<uint32>(layout.indirectionDimensions.x);
    const uint32 countY = static_cast<uint32>(layout.indirectionDimensions.y);
    return IntVec3(static_cast<int32>(brick.cell % countX),
                   static_cast<int32>(brick.cell / countX % countY),
                   static_cast<int32>(brick.cell / countX / countY));
}

} // namespace volume_lightmap_samples_cpp

bool ShowsVolumeLightmapSample(Span<const uint32> indirection, const VolumeLightmapLayout& layout,
                               const VolumeLightmapSampleBrick& brick,
                               const IntVec3& sample) noexcept {
    using namespace volume_lightmap_samples_cpp;
    const int32 cells = static_cast<int32>(brick.Cells());
    const int32 brickSize = static_cast<int32>(layout.brickSize);
    const IntVec3 first = FirstCellOf(layout, brick);
    const IntVec3 cell(first.x + sample.x * cells / brickSize,
                       first.y + sample.y * cells / brickSize,
                       first.z + sample.z * cells / brickSize);
    const IntVec3& dimensions = layout.indirectionDimensions;
    if (cell.x >= dimensions.x || cell.y >= dimensions.y || cell.z >= dimensions.z) {
        return false;
    }

    const usize index = (static_cast<usize>(cell.z) * static_cast<usize>(dimensions.y) +
                         static_cast<usize>(cell.y)) *
                            static_cast<usize>(dimensions.x) +
                        static_cast<usize>(cell.x);
    return indirection[index] == brick.entry;
}

VolumeLightmapSampleSphere
ReferenceVolumeLightmapSampleSphere(const Box<double>& bounds, const VolumeLightmapLayout& layout,
                                    const VolumeLightmapSampleBrick& brick, const IntVec3& sample,
                                    const VolumeLightmapSampleView& view,
                                    const VolumeLightmapSampleSettings& settings) noexcept {
    using namespace volume_lightmap_samples_cpp;
    const IntVec3& dimensions = layout.indirectionDimensions;
    const Vec3d size = bounds.max - bounds.min;
    const Vec3d cellSize(size.x / dimensions.x, size.y / dimensions.y, size.z / dimensions.z);
    const IntVec3 first = FirstCellOf(layout, brick);
    const double cells = brick.Cells();
    const double step = cells / layout.brickSize;
    VolumeLightmapSampleSphere sphere;
    sphere.center = bounds.min + Vec3d((first.x + sample.x * step) * cellSize.x,
                                       (first.y + sample.y * step) * cellSize.y,
                                       (first.z + sample.z * step) * cellSize.z);
    const double distance =
        view.isOrthographic
            ? 1.0
            : math::Max((sphere.center - view.cameraLocation).Length(), MinimumDistance);
    const double radius = cells * cellSize.x * static_cast<double>(settings.radiusScale);
    const double onScreen = radius * view.clipScale / distance;
    const double minimum = static_cast<double>(settings.minScreenFraction) * math::Sqrt(cells);
    sphere.directional = math::Clamp(onScreen * DirectionalScale - DirectionalBias, 0.0, 1.0);
    sphere.radius = math::Max(onScreen, minimum) * distance / view.clipScale;
    return sphere;
}

} // namespace rocks::render
