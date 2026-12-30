#include "MaterialScenePathSky.h"

#include <Core/Math/MathUtility.h>
#include <stdio.h>

#include "MaterialScenePathTracingReference.h"
#include "MaterialSceneRadiaCommon.h"

using namespace rocks;

namespace sandbox {

namespace {

constexpr uint32 PathSkyPixelStep = 4;
constexpr uint32 PathSkyMinimumPixels = 100;
constexpr double PathSkyErrorFloor = 0.05;
// 테이블을 쓴 그림의 픽셀 오차의 평균은 이 아래이고, 끈 그림은 이 위다. 끄면 튕긴 광선의 1/12쯤만
// 밝은 네모에 닿아 표본 64개의 표준 오차가 0.4쯤이다.
constexpr double PathSkyNoiseLimit = 0.1;
constexpr double PathSkyAverageTolerance = 0.03;
constexpr double PathSkyNoisyAverageTolerance = 0.08;

} // namespace

void CheckPathSunnySky(PathTracingSceneContent content, const PathTracingSceneReadback& run,
                       PathTracingSceneCheckFn check) noexcept {
    const bool sampled = content == PathTracingSceneContent::SunnySky;
    const render::ViewDesc view = MakePathTracingSceneView(content, {});
    const radia_test::RadiaCameraRays rays(view, PathTracingSceneSize);
    const uint32 width = static_cast<uint32>(PathTracingSceneSize.x);
    const uint32 height = static_cast<uint32>(PathTracingSceneSize.y);
    const Vec3d sky(PathTracingSceneSky());
    const Vec3d sun(PathTracingSceneSun());
    radia_test::RadiaFaceSum sum;
    double errors = 0.0;
    for (uint32 row = PathSkyPixelStep / 2; row < height; row += PathSkyPixelStep) {
        for (uint32 column = PathSkyPixelStep / 2; column < width; column += PathSkyPixelStep) {
            const Vec3d direction = rays.DirectionOf(column, row);
            const radia_test::RadiaSurfaceHit hit = radia_test::TraceObject(
                radia_test::RadiaSceneFloor, view.cameraLocation, direction);
            if (!hit.found || !radia_test::IsClearSurface(hit)) {
                continue;
            }

            const PathReferenceSurface surface{hit.position, hit.normal, direction * -1.0};
            const Vec3d expected = Vec3d::Splat(radia_test::RadiaSceneEmissive) +
                                   PathReferenceSky(surface, sky) +
                                   PathReferenceZenithSun(surface, sun - sky);
            const Vec3d value = radia_test::PixelColor(run.Of(PathTracingSceneImage::Full),
                                                       usize{row} * width + column);
            errors += radia_test::LargestRelativeError(value, expected, PathSkyErrorFloor);
            sum.Add(value, expected);
        }
    }

    const double noise = errors / math::Max(sum.count, 1u);
    const Vec3d value = sum.AverageValue();
    const Vec3d expected = sum.AverageExpected();
    const double bias = radia_test::LargestRelativeError(value, expected, PathSkyErrorFloor);
    printf("        %u pixels, (%.4f, %.4f, %.4f), reference (%.4f, %.4f, %.4f), average off by "
           "%.4f, pixels off by %.4f\n",
           sum.count, value.x, value.y, value.z, expected.x, expected.y, expected.z, bias, noise);
    check(sum.count >= PathSkyMinimumPixels &&
              bias <= (sampled ? PathSkyAverageTolerance : PathSkyNoisyAverageTolerance),
          "scene PA the light of a sky with a bright spot follows the reference");
    check(sampled ? noise <= PathSkyNoiseLimit : noise > PathSkyNoiseLimit,
          sampled ? "scene PA sampling the bright spot of the sky removes the noise"
                  : "scene PA the noise returns when the sky is not sampled");
}

} // namespace sandbox
