#include <Renderer/GlobalDistanceFieldTrace.h>

#include <Core/Math/MathUtility.h>

#include "DistanceFieldRayInterval.h"
#include "ScreenRayNoise.h"

namespace rocks::render {

namespace {

// 셰이더(DistanceField/GlobalDistanceFieldTrace.rsh)와 같은 값이다.
constexpr uint32 GlobalFieldTraceSteps = 256;

} // namespace

GlobalDistanceFieldHit TraceGlobalDistanceField(const GlobalDistanceFieldData& field,
                                                const GlobalDistanceFieldSettings& settings,
                                                const GlobalDistanceFieldRay& ray) noexcept {
    GlobalDistanceFieldHit hit;
    hit.distance = ray.maxDistance;
    const GlobalDistanceFieldLayout& layout = field.layout;
    const uint32 count = layout.clipmapCount;
    const double traceNoise =
        detail::ScreenRayInterleavedGradientNoise(ray.noiseX, ray.noiseY, ray.noiseFrame);
    const uint32 first =
        GlobalDistanceFieldClipmapOf(field, ray.start + ray.direction * ray.minDistance);
    double farthest = ray.initialSurfaceDistance;
    double reached = ray.minDistance;
    // 어느 clipmap에도 없으면 밖에서 들어올 수 있으므로 처음부터 본다.
    for (uint32 clipmap = first < count ? first : 0; clipmap < count && !hit.found; ++clipmap) {
        const double voxel = layout.VoxelSize(clipmap);
        const double halfVoxel = 0.5 * voxel;
        const double influence = layout.InfluenceRadius(clipmap);
        const double bias = halfVoxel * ray.startBias;
        detail::DistanceFieldRayInterval interval = detail::DistanceFieldBoxInterval(
            ray.start - field.clipmaps[clipmap].center, ray.direction,
            Vec3d::Splat(layout.Extent(clipmap) - halfVoxel),
            ray.maxDistance - halfVoxel * ray.endBias);
        interval.enter = math::Max(interval.enter, math::Max(reached, bias));
        if (!(interval.enter < interval.leave)) {
            continue;
        }

        reached = interval.leave;
        double time = interval.enter;
        uint32 step = 0;
        for (; step < GlobalFieldTraceSteps && time <= interval.leave && !hit.found; ++step) {
            const Vec3d position = ray.start + ray.direction * time;
            double surface = SampleGlobalDistanceFieldMip(field, position, clipmap);
            double coverage = 1.0;
            const double band = (layout.MipTransition() * 2.0 - 1.0) * influence * layout.mipFactor;
            if (surface < band && HasGlobalDistanceFieldPage(field, position, clipmap)) {
                coverage = SampleGlobalDistanceFieldCoverage(field, position, clipmap);
                surface = SampleGlobalDistanceField(field, position, clipmap);
            }

            farthest = math::Max(farthest, surface);
            const double reach = ray.expandsByRayDistance ? time - bias : farthest;
            const double thin = settings.notCoveredExpandScale;
            const double expanded = halfVoxel * math::Clamp(reach / voxel, 0.0, 1.0) *
                                    (thin + (settings.coveredExpandScale - thin) * coverage);
            bool stops = surface < expanded;
            if (stops && ray.ditheredTransparency) {
                const double stepNoise = detail::ScreenRayInterleavedGradientNoise(
                    ray.noiseX, ray.noiseY, ray.noiseFrame * GlobalFieldTraceSteps + step);
                const double open = 1.0 - coverage;
                stops = stepNoise * open <= settings.ditheredStepThreshold &&
                        traceNoise * open <= settings.ditheredTraceThreshold;
            }

            if (stops) {
                hit.found = true;
                hit.distance = math::Max(time + surface - expanded, 0.0);
                hit.clipmap = clipmap;
                hit.expanded = expanded;
            }

            const double thinStep = settings.notCoveredMinStepScale;
            time +=
                math::Max(surface * ray.stepScale,
                          halfVoxel * ray.minStepScale * (thinStep + (1.0 - thinStep) * coverage));
        }

        hit.steps += step;
    }

    return hit;
}

} // namespace rocks::render
