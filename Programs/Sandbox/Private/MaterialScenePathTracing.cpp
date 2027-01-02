#include "MaterialScenePathTracing.h"

#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <stdio.h>

#include "MaterialScenePathAdaptive.h"
#include "MaterialScenePathDecals.h"
#include "MaterialScenePathDenoiser.h"
#include "MaterialScenePathEnergy.h"
#include "MaterialScenePathHoldout.h"
#include "MaterialScenePathLens.h"
#include "MaterialScenePathMedium.h"
#include "MaterialScenePathModels.h"
#include "MaterialScenePathParts.h"
#include "MaterialScenePathScatter.h"
#include "MaterialScenePathSky.h"
#include "MaterialScenePathSmoke.h"
#include "MaterialScenePathTracingReference.h"
#include "MaterialScenePathTranslucency.h"
#include "MaterialScenePathVolume.h"
#include "MaterialScenePathVolumeLit.h"
#include "MaterialSceneRadiaCommon.h"
#include "VolumetricFogTestSettings.h"

using namespace rocks;

namespace sandbox {

namespace {

using radia_test::IsClearHit;
using radia_test::IsClearSurface;
using radia_test::LargestRelativeError;
using radia_test::PixelColor;
using radia_test::RadiaCameraRays;
using radia_test::RadiaFaceSum;
using radia_test::RadiaSceneObjects;
using radia_test::RadiaSurfaceHit;

// 하늘 cube와 BLAS, 셰이더가 준비되는 데 걸리는 수보다 넉넉하다.
constexpr uint32 PathSceneWarmupFrames = 16;
constexpr uint32 PathSceneSamples = 64;
// 튕긴 빛만 있는 방의 표본 수다. 빛을 내는 작은 면에 우연히 닿은 경로만 밝아서 잡음이 크다.
// 1024개면 픽셀의 4.3%, 2048개면 1.8%가 PathScenePixelTolerance를 넘는다.
constexpr uint32 PathSceneBouncedSamples = 2048;
// 적응 표본의 픽셀이 쉴 수 있는 가장 적은 표본 수다.
constexpr uint32 PathSceneAdaptiveSamples = 8;
// 목표 수에 이른 뒤에 더 그리는 수다.
constexpr uint32 PathSceneIdleFrames = 3;
constexpr uint32 PathSceneRoomBounces = 4;
// 유리와 물 상자의 안에서 되풀이해 튕기는 빛이 거의 다 나온다.
constexpr uint32 PathSceneMediumBounces = 16;
// 카메라에서 가까운 큰 상자다(radia_test의 물체 번호).
constexpr uint32 PathSceneBox = 2;
constexpr uint32 PathSceneDirectional = 0;
constexpr double PathSceneSunSine = 0.1;

// CPU 답을 구하는 픽셀의 간격이다.
constexpr uint32 PathScenePixelStep = 4;
// 표본의 잡음이다. 평균은 픽셀이 많아 훨씬 가깝다.
constexpr double PathScenePixelTolerance = 0.25;
constexpr double PathSceneAverageTolerance = 0.03;
constexpr uint32 PathSceneWrongShare = 20;
constexpr double PathSceneFloor = 0.05;
constexpr uint32 PathSceneMinimumPixels = 8;
// 해의 그림자의 경계에서 이만큼(cm) 안은 견주지 않는다.
constexpr double PathSceneShadowMargin = 15.0;
// 쌓은 그림의 오차는 첫 표본의 오차의 이만큼 안이다. 표본 64개면 1/8쯤이다.
constexpr double PathSceneConvergence = 0.5;
// 덮인 비율은 픽셀 하나를 가로와 세로로 이만큼 나눠 잰다.
constexpr uint32 PathSceneCoverageCells = 16;
// 픽셀 필터(폭 3픽셀)의 반과 표준편차다.
constexpr double PathSceneFilterHalf = 1.5;
constexpr double PathSceneFilterDeviation = 0.5;
constexpr double PathSceneCoverageTolerance = 0.06;
constexpr double PathSceneCoveragePixelTolerance = 0.25;
constexpr uint32 PathSceneEdgePixels = 40;

usize PixelCount() noexcept {
    return static_cast<usize>(PathTracingSceneSize.x) * static_cast<usize>(PathTracingSceneSize.y);
}

uint32 SamplesOf(PathTracingSceneContent content) noexcept {
    return content == PathTracingSceneContent::BouncedOnly ? PathSceneBouncedSamples
                                                           : PathSceneSamples;
}

bool IsRoom(PathTracingSceneContent content) noexcept {
    return content == PathTracingSceneContent::Room ||
           content == PathTracingSceneContent::DirectOnly ||
           content == PathTracingSceneContent::BouncedOnly ||
           content == PathTracingSceneContent::DiffuseBounces || PathSceneIsDenoised(content);
}

// 바닥 하나를 모든 광원이 비추는 내용이다.
bool HasEveryLight(PathTracingSceneContent content) noexcept {
    return content == PathTracingSceneContent::Lights ||
           content == PathTracingSceneContent::DirectDiffuse ||
           content == PathTracingSceneContent::DirectSpecular || PathSceneIsAdaptive(content);
}

// 이 내용의 물체만 본 첫 히트다.
RadiaSurfaceHit TraceContent(PathTracingSceneContent content, const Vec3d& start,
                             const Vec3d& direction) noexcept {
    if (IsRoom(content)) {
        return radia_test::TraceObjects(start, direction);
    }

    return radia_test::TraceObject(
        content == PathTracingSceneContent::Furnace ? PathSceneBox : radia_test::RadiaSceneFloor,
        start, direction);
}

// 픽셀 필터 안이 모두 같은 면이고, 해의 그림자의 경계에서도 먼 자리인가다.
bool IsComparable(PathTracingSceneContent content, const RadiaSurfaceHit& hit, const Vec3d& start,
                  const Vec3d& direction) noexcept {
    if (!hit.found) {
        return false;
    }

    return IsRoom(content) ? IsClearHit(hit, start, direction) &&
                                 radia_test::ShadeOf(hit, PathSceneShadowMargin) !=
                                     radia_test::RadiaShade::Unknown
                           : IsClearSurface(hit);
}

Vec3d ExpectedColor(PathTracingSceneContent content, PathReferenceSurface surface,
                    uint32 seed) noexcept {
    const Vec3d sky(PathTracingSceneSky());
    const render::PostPathTracingParts shown = PathPartsOf(content);
    if (IsRoom(content)) {
        PathReferenceParts parts;
        parts.direct = shown.diffuse;
        parts.indirect = shown.indirectDiffuse;
        parts.bouncedEmission = PathPartsKeepBouncedEmission(content);
        return PathReferenceRoom(surface, PathSceneRoomBounces, sky, seed, parts);
    }

    surface.diffuse = shown.diffuse ? surface.diffuse : Vec3d::Zero();
    surface.specularShare = shown.specular ? 1.0 : 0.0;
    Vec3d color = Vec3d::Splat(shown.emissive ? radia_test::RadiaSceneEmissive : 0.0);
    if (PathTracingSceneHasSky(content)) {
        color = color + PathReferenceSky(surface, sky);
    }

    for (uint32 light = 0; light < PathTracingSceneLights(content); ++light) {
        color = color + PathReferenceLight(surface, PathTracingSceneLight(content, light));
    }

    return color;
}

// 픽셀을 묶는 번호다. 광원의 내용은 가장 가까운 local 광원, 나머지는 물체와 면의 축이다.
uint32 GroupOf(PathTracingSceneContent content, const RadiaSurfaceHit& hit) noexcept {
    uint32 group = 0;
    if (HasEveryLight(content)) {
        double nearest = 1.0e30;
        for (uint32 light = PathSceneDirectional + 1; light < PathTracingSceneLights(content);
             ++light) {
            const Vec3d offset = PathTracingSceneLight(content, light).position - hit.position;
            if (offset.LengthSquared() < nearest) {
                nearest = offset.LengthSquared();
                group = light;
            }
        }
    } else {
        const uint32 axis = hit.normal.x != 0.0 ? 0u : (hit.normal.y != 0.0 ? 1u : 2u);
        group = content == PathTracingSceneContent::Furnace ? axis : hit.object;
    }

    return group;
}

constexpr uint32 PathSceneGroups = PathTracingSceneMaxLights;

// 첫 표본과 다 쌓은 그림을 CPU 답과 견준다.
void CheckAgainstReference(PathTracingSceneContent content, const PathTracingSceneReadback& run,
                           PathTracingSceneCheckFn check) noexcept {
    const render::ViewDesc view = MakePathTracingSceneView(content, {});
    const RadiaCameraRays rays(view, PathTracingSceneSize);
    const Vec3d start = view.cameraLocation;
    const uint32 width = static_cast<uint32>(PathTracingSceneSize.x);
    const uint32 height = static_cast<uint32>(PathTracingSceneSize.y);
    RadiaFaceSum groups[PathSceneGroups];
    uint32 count = 0;
    uint32 wrong = 0;
    double firstError = 0.0;
    double fullError = 0.0;
    for (uint32 row = PathScenePixelStep / 2; row < height; row += PathScenePixelStep) {
        for (uint32 column = PathScenePixelStep / 2; column < width; column += PathScenePixelStep) {
            const Vec3d direction = rays.DirectionOf(column, row);
            const RadiaSurfaceHit hit = TraceContent(content, start, direction);
            if (!IsComparable(content, hit, start, direction)) {
                continue;
            }

            const uint32 index = row * width + column;
            const PathReferenceSurface surface{hit.position, hit.normal, direction * -1.0};
            const Vec3d expected = ExpectedColor(content, surface, index + 1);
            const Vec3d value = PixelColor(run.Of(PathTracingSceneImage::Full), index);
            const double error = LargestRelativeError(value, expected, PathSceneFloor);
            groups[GroupOf(content, hit)].Add(value, expected);
            firstError += LargestRelativeError(
                PixelColor(run.Of(PathTracingSceneImage::First), index), expected, PathSceneFloor);
            fullError += error;
            wrong += error > PathScenePixelTolerance ? 1u : 0u;
            ++count;
        }
    }

    const double scale = 1.0 / math::Max(count, 1u);
    printf("        %u pixels, %u far from the reference, average error %.4f (one sample %.4f)\n",
           count, wrong, fullError * scale, firstError * scale);
    check(count > PathSceneMinimumPixels && wrong * PathSceneWrongShare <= count,
          "scene PA the path traced light is close to the reference at most pixels");
    check(fullError <= firstError * PathSceneConvergence,
          "scene PA more samples bring the image closer to the reference");
    for (uint32 group = 0; group < PathSceneGroups; ++group) {
        const RadiaFaceSum& face = groups[group];
        if (face.count < PathSceneMinimumPixels) {
            continue;
        }

        const Vec3d value = face.AverageValue();
        const Vec3d expected = face.AverageExpected();
        const double error = LargestRelativeError(value, expected, PathSceneFloor);
        printf("        group %u: %u pixels, (%.4f, %.4f, %.4f), reference (%.4f, %.4f, %.4f), "
               "error %.4f\n",
               group, face.count, value.x, value.y, value.z, expected.x, expected.y, expected.z,
               error);
        check(error <= PathSceneAverageTolerance,
              "scene PA the average path traced light follows the reference");
    }
}

// 픽셀 필터로 잰 상자의 덮인 비율이다.
double CoverageOf(const RadiaCameraRays& rays, const Vec3d& start, uint32 column,
                  uint32 row) noexcept {
    double covered = 0.0;
    double total = 0.0;
    for (uint32 cellY = 0; cellY < PathSceneCoverageCells; ++cellY) {
        const double y = ((cellY + 0.5) / PathSceneCoverageCells * 2.0 - 1.0) * PathSceneFilterHalf;
        for (uint32 cellX = 0; cellX < PathSceneCoverageCells; ++cellX) {
            const double x =
                ((cellX + 0.5) / PathSceneCoverageCells * 2.0 - 1.0) * PathSceneFilterHalf;
            const double weight = platform::PlatformMath::Exp(
                -0.5 * (x * x + y * y) / (PathSceneFilterDeviation * PathSceneFilterDeviation));
            total += weight;
            if (TraceContent(PathTracingSceneContent::Furnace, start,
                             rays.DirectionOf(column + x, row + y))
                    .found) {
                covered += weight;
            }
        }
    }

    return covered / total;
}

// 상자의 윤곽은 덮인 비율만큼 하늘(여기서는 검정)과 섞이고, 하늘만 있는 픽셀은 그대로다.
void CheckCoverage(const PathTracingSceneReadback& run, PathTracingSceneCheckFn check) noexcept {
    const render::ViewDesc view = MakePathTracingSceneView(PathTracingSceneContent::Furnace, {});
    const RadiaCameraRays rays(view, PathTracingSceneSize);
    const Array<uint8>& image = run.Of(PathTracingSceneImage::Full);
    const uint32 width = static_cast<uint32>(PathTracingSceneSize.x);
    uint32 open = 0;
    uint32 painted = 0;
    uint32 edges = 0;
    double difference = 0.0;
    double worst = 0.0;
    for (usize index = 0; index < PixelCount(); ++index) {
        const uint32 column = static_cast<uint32>(index) % width;
        const uint32 row = static_cast<uint32>(index) / width;
        const double coverage = CoverageOf(rays, view.cameraLocation, column, row);
        const Vec3d color = PixelColor(image, index);
        if (coverage <= 0.0) {
            ++open;
            painted += color.LengthSquared() > 0.0 ? 1u : 0u;
            continue;
        }

        // 다른 면과 섞이면 색도 바뀌므로 윤곽에서 처음 맞은 면의 답만 쓴다.
        const RadiaSurfaceHit hit = TraceContent(
            PathTracingSceneContent::Furnace, view.cameraLocation, rays.DirectionOf(column, row));
        if (coverage >= 1.0 || !hit.found) {
            continue;
        }

        const PathReferenceSurface surface{hit.position, hit.normal,
                                           rays.DirectionOf(column, row) * -1.0};
        const Vec3d expected = ExpectedColor(PathTracingSceneContent::Furnace, surface, 0);
        const double error = math::Abs(color.y / expected.y - coverage);
        difference += error;
        worst = math::Max(worst, error);
        ++edges;
    }

    difference /= math::Max(edges, 1u);
    printf("        coverage: %u open pixels (%u painted), %u edge pixels, average error %.4f, "
           "worst %.4f\n",
           open, painted, edges, difference, worst);
    check(open > 1000 && painted == 0, "scene PA pixels without a surface keep the background");
    check(edges > PathSceneEdgePixels && difference <= PathSceneCoverageTolerance &&
              worst <= PathSceneCoveragePixelTolerance,
          "scene PA the outline blends with the background by its coverage");
}

uint32 BouncesOf(PathTracingSceneContent content) noexcept {
    uint32 bounces = 1;
    if (IsRoom(content)) {
        bounces = PathSceneRoomBounces;
    } else if (content == PathTracingSceneContent::Lens) {
        // 자체발광만 본다.
        bounces = 0;
    } else if (content == PathTracingSceneContent::Glass ||
               content == PathTracingSceneContent::Water || PathSceneShowsEnergy(content)) {
        bounces = PathSceneMediumBounces;
    }

    return bounces;
}

bool SameBytes(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    return !left.IsEmpty() && left.Size() == right.Size() &&
           platform::MemoryEquals(left.Data(), right.Data(), left.Size());
}

} // namespace

bool PathTracingSceneIsLayered(PathTracingSceneContent content) noexcept {
    return content == PathTracingSceneContent::LayeredModels ||
           content == PathTracingSceneContent::LayeredScattering;
}

uint32 PathTracingSceneFrames(PathTracingSceneContent content) noexcept {
    return PathSceneWarmupFrames + SamplesOf(content) + PathSceneIdleFrames + 1 +
           (PathSceneShowsModels(content) ? 1u : 0u);
}

PathTracingSceneStep PathTracingSceneStepOf(PathTracingSceneContent content,
                                            uint32 frame) noexcept {
    const uint32 lastSample = PathSceneWarmupFrames + SamplesOf(content) - 1;
    PathTracingSceneStep step;
    if (frame == PathSceneWarmupFrames) {
        step.image = PathTracingSceneImage::First;
        step.cut = true;
    } else if (frame == PathSceneWarmupFrames + PathSceneAdaptiveSamples - 1) {
        step.image = PathTracingSceneImage::Eighth;
    } else if (frame == lastSample) {
        step.image = PathTracingSceneImage::Full;
    } else if (frame == lastSample + PathSceneIdleFrames) {
        step.image = PathTracingSceneImage::Finished;
    } else if (frame == lastSample + PathSceneIdleFrames + 1) {
        step.image = PathTracingSceneImage::Restarted;
        step.cut = true;
    } else if (frame == lastSample + PathSceneIdleFrames + 2) {
        step.image = PathTracingSceneImage::Raster;
        step.cut = true;
    }

    return step;
}

const char* PathTracingSceneName(PathTracingSceneContent content) noexcept {
    switch (content) {
    case PathTracingSceneContent::Furnace:
        return "a box in an even sky";
    case PathTracingSceneContent::Lights:
        return "every kind of light";
    case PathTracingSceneContent::Room:
        return "a room";
    case PathTracingSceneContent::Layers:
        return "stacked translucent plates";
    case PathTracingSceneContent::FewLayers:
        return "stacked plates with no room for more layers";
    case PathTracingSceneContent::ColoredShadows:
        return "colored shadows";
    case PathTracingSceneContent::Glass:
        return "a glass box in an even sky";
    case PathTracingSceneContent::Water:
        return "a water box in an even sky";
    case PathTracingSceneContent::InsideGlass:
        return "a camera inside glass";
    case PathTracingSceneContent::Decals:
        return "decals";
    case PathTracingSceneContent::SunnySky:
        return "a sky with a bright spot";
    case PathTracingSceneContent::SunnySkyUnsampled:
        return "a sky with a bright spot that is not sampled";
    case PathTracingSceneContent::DirectDiffuse:
        return "only direct diffuse light";
    case PathTracingSceneContent::DirectSpecular:
        return "only direct specular light";
    case PathTracingSceneContent::DirectOnly:
        return "a room without bounced light";
    case PathTracingSceneContent::BouncedOnly:
        return "a room with only bounced light";
    case PathTracingSceneContent::DiffuseBounces:
        return "a mirror floor without specular bounces";
    case PathTracingSceneContent::Lens:
        return "a thin lens";
    case PathTracingSceneContent::Adaptive:
        return "every kind of light with adaptive sampling";
    case PathTracingSceneContent::AdaptiveStopped:
        return "adaptive sampling that stops early";
    case PathTracingSceneContent::DenoisedAlbedo:
        return "a denoiser that shows the albedo guide";
    case PathTracingSceneContent::DenoisedNormal:
        return "a denoiser that shows the normal guide";
    case PathTracingSceneContent::Models:
        return "shading models";
    case PathTracingSceneContent::LayeredModels:
        return "layered surfaces";
    case PathTracingSceneContent::Scattering:
        return "scattering plates in an even sky";
    case PathTracingSceneContent::ScatteringFromBehind:
        return "scattering plates lit from behind";
    case PathTracingSceneContent::LayeredScattering:
        return "layered scattering plates in an even sky";
    case PathTracingSceneContent::KeptEnergy:
        return "lossless rough plates in an even sky";
    case PathTracingSceneContent::LostEnergy:
        return "lossless rough plates without energy conservation";
    case PathTracingSceneContent::Fog:
        return "fog around a floor";
    case PathTracingSceneContent::MarchedFog:
        return "fog around a floor with marched transmittance";
    case PathTracingSceneContent::Atmosphere:
        return "the sky atmosphere with two suns";
    case PathTracingSceneContent::Clouds:
        return "a cloud layer with two suns";
    case PathTracingSceneContent::FogLights:
        return "local lights in fog";
    case PathTracingSceneContent::FogLightsUnsampled:
        return "local lights in fog that are not picked along the ray";
    case PathTracingSceneContent::VolumeLitPlates:
        return "translucent plates with volume lighting";
    case PathTracingSceneContent::Smoke:
        return "smoke above a floor";
    case PathTracingSceneContent::Holdout:
        return "held out objects and plates";
    case PathTracingSceneContent::HeldFog:
        return "held out fog around a floor";
    case PathTracingSceneContent::Count:
        break;
    }

    return "unknown";
}

bool PathTracingSceneShows(PathTracingSceneContent content, uint32 object) noexcept {
    switch (content) {
    case PathTracingSceneContent::Furnace:
        return object == PathSceneBox;
    case PathTracingSceneContent::Lights:
    case PathTracingSceneContent::SunnySky:
    case PathTracingSceneContent::SunnySkyUnsampled:
    case PathTracingSceneContent::DirectDiffuse:
    case PathTracingSceneContent::DirectSpecular:
    case PathTracingSceneContent::Adaptive:
    case PathTracingSceneContent::AdaptiveStopped:
        return object == radia_test::RadiaSceneFloor;
    case PathTracingSceneContent::Room:
    case PathTracingSceneContent::DirectOnly:
    case PathTracingSceneContent::BouncedOnly:
    case PathTracingSceneContent::DiffuseBounces:
    case PathTracingSceneContent::DenoisedAlbedo:
    case PathTracingSceneContent::DenoisedNormal:
        return object < RadiaSceneObjects;
    case PathTracingSceneContent::Layers:
    case PathTracingSceneContent::FewLayers:
    case PathTracingSceneContent::ColoredShadows:
    case PathTracingSceneContent::Glass:
    case PathTracingSceneContent::Water:
    case PathTracingSceneContent::InsideGlass:
    case PathTracingSceneContent::Decals:
    case PathTracingSceneContent::Lens:
    case PathTracingSceneContent::Models:
    case PathTracingSceneContent::LayeredModels:
    case PathTracingSceneContent::Scattering:
    case PathTracingSceneContent::ScatteringFromBehind:
    case PathTracingSceneContent::LayeredScattering:
    case PathTracingSceneContent::KeptEnergy:
    case PathTracingSceneContent::LostEnergy:
    case PathTracingSceneContent::Fog:
    case PathTracingSceneContent::MarchedFog:
    case PathTracingSceneContent::Atmosphere:
    case PathTracingSceneContent::Clouds:
    case PathTracingSceneContent::FogLights:
    case PathTracingSceneContent::FogLightsUnsampled:
    case PathTracingSceneContent::VolumeLitPlates:
    case PathTracingSceneContent::Smoke:
    case PathTracingSceneContent::Holdout:
    case PathTracingSceneContent::HeldFog:
    case PathTracingSceneContent::Count:
        break;
    }

    return false;
}

bool PathTracingSceneMirrorsFloor(PathTracingSceneContent content) noexcept {
    return content == PathTracingSceneContent::DiffuseBounces || PathSceneIsDenoised(content);
}

bool PathTracingSceneHasSky(PathTracingSceneContent content) noexcept {
    return content == PathTracingSceneContent::Furnace || IsRoom(content) ||
           content == PathTracingSceneContent::DirectDiffuse ||
           content == PathTracingSceneContent::DirectSpecular ||
           content == PathTracingSceneContent::Glass || content == PathTracingSceneContent::Water ||
           content == PathTracingSceneContent::Scattering ||
           content == PathTracingSceneContent::LayeredScattering || PathSceneShowsEnergy(content) ||
           PathTracingSceneHasSun(content);
}

Vec3 PathTracingSceneSky() noexcept {
    return Vec3(0.5f, 0.75f, 1.0f);
}

bool PathTracingSceneHasSun(PathTracingSceneContent content) noexcept {
    return content == PathTracingSceneContent::SunnySky ||
           content == PathTracingSceneContent::SunnySkyUnsampled;
}

Vec3 PathTracingSceneSun() noexcept {
    return Vec3(120.0f, 100.0f, 80.0f);
}

uint32 PathTracingSceneLights(PathTracingSceneContent content) noexcept {
    switch (content) {
    case PathTracingSceneContent::Lights:
    case PathTracingSceneContent::DirectDiffuse:
    case PathTracingSceneContent::DirectSpecular:
    case PathTracingSceneContent::Adaptive:
    case PathTracingSceneContent::AdaptiveStopped:
        return PathTracingSceneMaxLights;
    case PathTracingSceneContent::Atmosphere:
    case PathTracingSceneContent::Clouds:
    case PathTracingSceneContent::FogLights:
    case PathTracingSceneContent::FogLightsUnsampled:
    case PathTracingSceneContent::VolumeLitPlates:
        return 2;
    case PathTracingSceneContent::Room:
    case PathTracingSceneContent::DirectOnly:
    case PathTracingSceneContent::BouncedOnly:
    case PathTracingSceneContent::DiffuseBounces:
    case PathTracingSceneContent::DenoisedAlbedo:
    case PathTracingSceneContent::DenoisedNormal:
    case PathTracingSceneContent::ColoredShadows:
    case PathTracingSceneContent::Decals:
    case PathTracingSceneContent::Models:
    case PathTracingSceneContent::LayeredModels:
    case PathTracingSceneContent::ScatteringFromBehind:
    case PathTracingSceneContent::Fog:
    case PathTracingSceneContent::MarchedFog:
    case PathTracingSceneContent::Smoke:
    case PathTracingSceneContent::HeldFog:
        return 1;
    case PathTracingSceneContent::Furnace:
    case PathTracingSceneContent::Layers:
    case PathTracingSceneContent::FewLayers:
    case PathTracingSceneContent::Glass:
    case PathTracingSceneContent::Water:
    case PathTracingSceneContent::InsideGlass:
    case PathTracingSceneContent::SunnySky:
    case PathTracingSceneContent::SunnySkyUnsampled:
    case PathTracingSceneContent::Lens:
    case PathTracingSceneContent::Scattering:
    case PathTracingSceneContent::LayeredScattering:
    case PathTracingSceneContent::KeptEnergy:
    case PathTracingSceneContent::LostEnergy:
    case PathTracingSceneContent::Holdout:
    case PathTracingSceneContent::Count:
        break;
    }

    return 0;
}

render::RenderLightDesc PathTracingSceneLight(PathTracingSceneContent content,
                                              uint32 light) noexcept {
    render::RenderLightDesc desc = radia_test::RadiaSceneSun();
    if (IsRoom(content)) {
        return desc;
    }

    if (PathSceneShowsModels(content)) {
        return PathModelLight();
    }

    if (PathSceneScatters(content)) {
        return PathScatterLight();
    }

    if (PathSceneHasFogLights(content) || PathSceneHasVolumeLitPlates(content)) {
        return PathVolumeLitLight(content, light);
    }

    if (PathSceneHasFog(content) || PathSceneHasAtmosphere(content)) {
        return PathVolumeLight(content, light);
    }

    if (PathSceneHasSmoke(content)) {
        return PathSmokeLight();
    }

    desc.kind = static_cast<render::RenderLightKind>(math::Min(light, 3u));
    desc.attenuationRadius = 500.0;
    desc.direction = Vec3d(0.0, 0.0, 1.0);
    desc.tangent = Vec3d(0.6, 0.8, 0.0);
    if (light == PathSceneDirectional) {
        desc.color = Vec3d(0.3, 0.25, 0.2);
        desc.direction = radia_test::RadiaSceneToSun();
        desc.tangent = Vec3d(0.8, -0.6, 0.0);
        desc.sourceRadius = static_cast<float>(PathSceneSunSine);
    } else if (desc.kind == render::RenderLightKind::Point) {
        desc.position = Vec3d(-120.0, 100.0, 110.0);
        desc.color = Vec3d(30000.0, 24000.0, 18000.0);
        desc.sourceRadius = 25.0f;
    } else if (desc.kind == render::RenderLightKind::Spot) {
        // 안쪽 30°, 바깥쪽 45°다.
        desc.position = Vec3d(170.0, 170.0, 180.0);
        desc.color = Vec3d(40000.0, 60000.0, 80000.0);
        desc.sourceRadius = 12.0f;
        desc.cosOuterCone = 0.70710678f;
        desc.invCosConeDifference = 1.0f / (0.86602540f - 0.70710678f);
    } else if (light == PathTracingSceneMaxLights - 1) {
        // 캡슐은 길이가 있는 점광원이다. 축이 비스듬하다.
        desc.kind = render::RenderLightKind::Point;
        desc.position = Vec3d(20.0, -90.0, 100.0);
        desc.color = Vec3d(20000.0, 26000.0, 32000.0);
        desc.tangent = Vec3d(0.6, 0.0, 0.8);
        desc.direction = Vec3d(-0.8, 0.0, 0.6);
        desc.sourceRadius = 10.0f;
        desc.sourceLength = 90.0f;
    } else {
        desc.position = Vec3d(270.0, -60.0, 120.0);
        desc.color = Vec3d(9.0, 8.0, 7.0);
        desc.sourceRadius = 60.0f;
        desc.sourceLength = 25.0f;
    }

    return desc;
}

render::ViewDesc MakePathTracingSceneView(PathTracingSceneContent content,
                                          const PathTracingSceneStep& step) noexcept {
    render::ViewDesc view = radia_test::MakeRadiaSceneView(PathTracingSceneSize);
    if (step.image != PathTracingSceneImage::Raster) {
        view.renderMode = render::RenderMode::PathTracing;
    }

    view.post.reflectionMethod = render::ReflectionMethod::None;
    // 경로 추적은 렌더 경로를 가리지 않는다.
    view.renderPath =
        IsRoom(content) ? render::RenderPath::Deferred : render::RenderPath::ForwardPlus;
    view.post.pathTracing.samplesPerPixel = SamplesOf(content);
    view.post.pathTracing.maxBounces = BouncesOf(content);
    view.post.pathTracing.parts = PathPartsOf(content);
    view.post.pathTracing.emissiveMaterials = PathPartsKeepBouncedEmission(content);
    if (content == PathTracingSceneContent::Lens) {
        SetPathLens(view);
    }

    SetPathVolumeView(content, view);
    view.post.propagateAlpha = PathSceneHoldsOut(content);
    view.cut = step.cut;
    return view;
}

render::RendererSystemSettings PathTracingSceneSettings(PathTracingSceneContent content) noexcept {
    render::RendererSystemSettings settings;
    settings.volumetricFog = TestVolumetricFogSettings();
    // CPU 답에는 상한도, 튕긴 뒤에 표면을 거칠게 보는 어림도 없다.
    settings.pathTracing.maxPathIntensity = 0.0f;
    settings.pathTracing.approximateCaustics = false;
    // 다른 답은 Raster의 식으로 구한다.
    settings.pathTracing.energyConservation = content == PathTracingSceneContent::KeptEnergy;
    if (content == PathTracingSceneContent::ColoredShadows) {
        // 유리의 그림자는 이 어림으로만 빛이 지난다. 여기서는 튕긴 뒤의 표면이 빛을 내지 않는다.
        settings.pathTracing.approximateCaustics = true;
    }

    if (content == PathTracingSceneContent::FewLayers) {
        settings.pathTracing.maxTransparentLayers = 0;
    }

    settings.pathTracing.skyLightSampling = content != PathTracingSceneContent::SunnySkyUnsampled;
    settings.pathTracing.adaptiveSampling = PathSceneIsAdaptive(content);
    settings.pathTracing.adaptiveErrorThreshold = PathAdaptiveThreshold(content);
    SetPathVolumeSettings(content, settings.pathTracing);
    if (PathSceneHasSmoke(content)) {
        SetPathSmokeSettings(settings.pathTracing);
    }

    return settings;
}

void CheckPathTracingScene(PathTracingSceneContent content, const PathTracingSceneReadback& run,
                           PathTracingSceneCheckFn check) noexcept {
    const usize bytes = PixelCount() * 8;
    bool complete = true;
    const usize images = PathTracingSceneImages - (PathSceneShowsModels(content) ? 0 : 1);
    for (usize image = 0; image < images; ++image) {
        complete = complete && run.images[image].Size() == bytes;
    }

    printf("    scene PA, %s\n", PathTracingSceneName(content));
    check(complete, "scene PA has every image");
    if (!complete) {
        return;
    }

    switch (content) {
    case PathTracingSceneContent::Layers:
    case PathTracingSceneContent::FewLayers:
        CheckPathLayers(content, run, check);
        break;
    case PathTracingSceneContent::ColoredShadows:
        CheckPathColoredShadows(run, check);
        break;
    case PathTracingSceneContent::Glass:
    case PathTracingSceneContent::Water:
        CheckPathMediumBox(content, run, check);
        break;
    case PathTracingSceneContent::InsideGlass:
        CheckPathInsideGlass(run, check);
        break;
    case PathTracingSceneContent::Decals:
        CheckPathDecals(run, check);
        break;
    case PathTracingSceneContent::SunnySky:
    case PathTracingSceneContent::SunnySkyUnsampled:
        CheckPathSunnySky(content, run, check);
        break;
    case PathTracingSceneContent::DiffuseBounces:
        CheckPathMirrorWithoutBounces(run, check);
        break;
    case PathTracingSceneContent::Lens:
        CheckPathLens(run, check);
        break;
    case PathTracingSceneContent::DenoisedAlbedo:
    case PathTracingSceneContent::DenoisedNormal:
        CheckPathDenoised(content, run, check);
        break;
    case PathTracingSceneContent::Models:
    case PathTracingSceneContent::LayeredModels:
        CheckPathModels(content, run, check);
        break;
    case PathTracingSceneContent::Scattering:
    case PathTracingSceneContent::ScatteringFromBehind:
    case PathTracingSceneContent::LayeredScattering:
        CheckPathScattering(content, run, check);
        break;
    case PathTracingSceneContent::KeptEnergy:
    case PathTracingSceneContent::LostEnergy:
        CheckPathEnergy(content, run, check);
        break;
    case PathTracingSceneContent::Fog:
    case PathTracingSceneContent::MarchedFog:
    case PathTracingSceneContent::Atmosphere:
    case PathTracingSceneContent::Clouds:
        CheckPathVolume(content, run, check);
        break;
    case PathTracingSceneContent::FogLights:
    case PathTracingSceneContent::FogLightsUnsampled:
        CheckPathFogLights(content, run, check);
        break;
    case PathTracingSceneContent::VolumeLitPlates:
        CheckPathVolumeLitPlates(run, check);
        break;
    case PathTracingSceneContent::Smoke:
        CheckPathSmoke(run, check);
        break;
    case PathTracingSceneContent::Holdout:
        CheckPathHoldout(run, check);
        break;
    case PathTracingSceneContent::HeldFog:
        CheckPathHeldFog(run, check);
        break;
    case PathTracingSceneContent::AdaptiveStopped:
        break;
    default:
        CheckAgainstReference(content, run, check);
        break;
    }

    if (content == PathTracingSceneContent::Furnace) {
        CheckCoverage(run, check);
    }

    if (PathSceneIsAdaptive(content)) {
        CheckPathAdaptive(content, run, check);
    }

    check(SameBytes(run.Of(PathTracingSceneImage::Full), run.Of(PathTracingSceneImage::Finished)),
          "scene PA a finished image stays the same");
    check(SameBytes(run.Of(PathTracingSceneImage::First), run.Of(PathTracingSceneImage::Restarted)),
          "scene PA a restarted image begins with the same sample");
}

} // namespace sandbox
