#include <Renderer/RadiaTranslucencyLayout.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/PostUpscale.h>
#include <Renderer/RadiaWorldProbeLayout.h>
#include <Shared/RadiaTranslucencyLayout.h>

#include "PowerOfTwo.h"

namespace rocks::render {

namespace {

constexpr uint32 RadiaTranslucencyMinPixelSize = 8;
constexpr uint32 RadiaTranslucencyMaxPixelSize = 256;
constexpr float RadiaTranslucencyMinEnd = 1.0f;
constexpr float RadiaTranslucencyMaxEnd = 100000.0f;
// 끝 거리를 광선의 거리에 맞추는 기준(cm)과 배율의 범위다(UE GetTranslucencyVolumeEndDistance).
constexpr float RadiaTranslucencyReferenceTrace = 20000.0f;
constexpr float RadiaTranslucencyMinTraceScale = 0.1f;
constexpr float RadiaTranslucencyMaxTraceScale = 100.0f;
// 모든 backend가 만들 수 있는 2D 텍스처 한 변의 상한이다.
constexpr int32 RadiaTranslucencyMaxTextureSide = 16384;
// 흔드는 자리가 되풀이하는 프레임 수다.
constexpr uint64 RadiaTranslucencyJitterSequence = 1024;

int32 RadiaTranslucencyCellsOver(int32 pixels, uint32 pixelSize) noexcept {
    const int32 size = static_cast<int32>(pixelSize);
    return (pixels + size - 1) / size;
}

} // namespace

float RadiaTranslucencySliceOfDepth(float viewDepth) noexcept {
    const float scaled = math::Max(viewDepth, 0.0f) * RadiaTranslucencyDepthScale;
    return platform::PlatformMath::Log2(scaled + 1.0f) * RadiaTranslucencySlicesPerOctave;
}

float RadiaTranslucencyDepthOfSlice(float slice) noexcept {
    const float scaled =
        platform::PlatformMath::Pow(2.0f, slice / RadiaTranslucencySlicesPerOctave);
    return (scaled - 1.0f) / RadiaTranslucencyDepthScale;
}

float RadiaTranslucencyEndDistanceOf(const RadiaTranslucencySettings& settings,
                                     float maxTraceDistance) noexcept {
    const float scale = math::Clamp(maxTraceDistance / RadiaTranslucencyReferenceTrace,
                                    RadiaTranslucencyMinTraceScale, RadiaTranslucencyMaxTraceScale);
    return math::Clamp(settings.endDistance * scale, RadiaTranslucencyMinEnd,
                       RadiaTranslucencyMaxEnd);
}

RadiaTranslucencyLayout MakeRadiaTranslucencyLayout(const RadiaTranslucencySettings& settings,
                                                    float endDistance,
                                                    IntVec2 renderSize) noexcept {
    RadiaTranslucencyLayout layout;
    if (renderSize.x <= 0 || renderSize.y <= 0) {
        return layout;
    }

    layout.pixelSize = RoundUpToPowerOfTwo(math::Clamp(
        settings.gridPixelSize, RadiaTranslucencyMinPixelSize, RadiaTranslucencyMaxPixelSize));
    layout.cells.z = static_cast<int32>(RadiaTranslucencySliceOfDepth(endDistance)) + 1;
    layout.cells.x = RadiaTranslucencyCellsOver(renderSize.x, layout.pixelSize);
    while (layout.cells.x * layout.cells.z > RadiaTranslucencyMaxTextureSide) {
        layout.pixelSize *= 2;
        layout.cells.x = RadiaTranslucencyCellsOver(renderSize.x, layout.pixelSize);
    }

    layout.cells.y = RadiaTranslucencyCellsOver(renderSize.y, layout.pixelSize);
    return layout;
}

RadiaWorldProbeSettings RadiaTranslucencyProbesOf(const RadiaSettings& settings,
                                                  float endDistance) noexcept {
    const RadiaTranslucencySettings& translucency = settings.translucency;
    RadiaWorldProbeSettings probes = settings.worldProbe;
    probes.enabled = translucency.worldProbe;
    probes.clipmapExtent = math::Max(translucency.probeClipmapExtent, 1.0f);
    probes.clipmapScale = math::Max(translucency.probeClipmapScale, 1.0f);
    probes.gridResolution = translucency.probeGridResolution;
    probes.probeResolution = translucency.probeResolution;
    probes.atlasResolution = translucency.probeAtlasResolution;
    probes.traceBudget = translucency.probeTraceBudget;
    probes.reprojectionRadius = translucency.probeReprojectionRadius;
    probes.clipmaps = 1;
    float extent = probes.clipmapExtent;
    while (extent <= endDistance && probes.clipmaps < RadiaWorldProbeClipmapLimit) {
        extent *= probes.clipmapScale;
        ++probes.clipmaps;
    }

    return probes;
}

Vec3 RadiaTranslucencyJitterOf(const RadiaTranslucencySettings& settings,
                               uint64 frameNumber) noexcept {
    if (!settings.temporal || !settings.jitter) {
        return Vec3(0.5f, 0.5f, 0.5f);
    }

    const uint32 index = static_cast<uint32>(frameNumber % RadiaTranslucencyJitterSequence);
    return Vec3(static_cast<float>(PostHalton(index, 2)), static_cast<float>(PostHalton(index, 3)),
                static_cast<float>(PostHalton(index, 5)));
}

} // namespace rocks::render
