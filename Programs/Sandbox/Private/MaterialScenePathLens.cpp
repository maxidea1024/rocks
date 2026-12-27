#include "MaterialScenePathLens.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <stdio.h>

#include "MaterialScenePathTranslucency.h"
#include "MaterialSceneRadiaCommon.h"

using namespace rocks;

namespace sandbox {

namespace {

using platform::PlatformMath;

// 가운데 상자까지의 깊이(cm)다.
constexpr float LensFocus = 520.0f;
constexpr float LensFstop = 2.0f;
constexpr float LensSqueeze = 2.0f;
// 화각이 90도인 카메라에서 초점 길이가 128 cm, 세로 반지름이 32 cm가 되는 센서의 폭(mm)이다. 몇
// 픽셀이 흐려지게 하려는 크기다.
constexpr float LensSensorWidth = 1280.0f;
constexpr double LensRadiusY = 32.0;
constexpr double LensRadiusX = 16.0;
// 픽셀마다 고르는 렌즈의 점과 필터의 점의 수다.
constexpr uint32 LensRays = 256;
constexpr double LensFilterDeviation = 0.5;
constexpr double LensFilterInside = 1.0 - 0.011108996538;
// M_UnlitConstant의 녹색이다.
constexpr double LensEmission = 0.5;
constexpr double LensAverageTolerance = 0.05;
constexpr double LensPixelTolerance = 0.3;
// 렌즈가 없을 때와 이보다 다른 픽셀을 흐려진 것으로 센다.
constexpr double LensVisibleBlur = 0.2;
constexpr uint32 LensMinimumPixels = 40;

// 카메라의 축이다(world의 단위 벡터).
struct LensAxes {
    explicit LensAxes(const radia_test::RadiaCameraRays& rays) noexcept {
        const double column = PathTracingSceneSize.x * 0.5 - 0.5;
        const double row = PathTracingSceneSize.y * 0.5 - 0.5;
        forward = rays.DirectionOf(column, row);
        right = Across(rays.DirectionOf(column + 1.0, row));
        up = Across(rays.DirectionOf(column, row - 1.0));
    }

    Vec3d Across(const Vec3d& direction) const noexcept {
        return (direction - forward * Dot(direction, forward)).NormalizedOr(forward);
    }

    Vec3d forward;
    Vec3d right;
    Vec3d up;
};

bool HitsLensBox(const Vec3d& start, const Vec3d& direction) noexcept {
    bool hit = false;
    for (const PathTranslucencyBox& box : PathTranslucencyBoxes(PathTracingSceneContent::Lens)) {
        hit = hit || EnterPathBox(box, start, direction, 0.0).distance >= 0.0;
    }

    return hit;
}

double Fraction(double value) noexcept {
    return value - math::Floor(value);
}

// 픽셀의 덮인 비율이다. scale이 0이면 렌즈가 없다.
double LensCoverage(const radia_test::RadiaCameraRays& rays, const LensAxes& axes,
                    const Vec3d& camera, uint32 column, uint32 row, double scale) noexcept {
    uint32 covered = 0;
    for (uint32 index = 0; index < LensRays; ++index) {
        // 세 축의 황금비 수열과 고른 순번이다.
        const double first = (index + 0.5) / LensRays;
        const double second = Fraction(0.5 + index * 0.8191725133961645);
        const double third = Fraction(0.5 + index * 0.6710436067037893);
        const double fourth = Fraction(0.5 + index * 0.5497004779019703);
        const double spread = LensFilterDeviation *
                              math::Sqrt(-2.0 * PlatformMath::Log(1.0 - second * LensFilterInside));
        const double turn = 2.0 * math::Pi<double> * third;
        const Vec3d center = rays.DirectionOf(column + spread * PlatformMath::Cos(turn),
                                              row + spread * PlatformMath::Sin(turn));
        const double radius = math::Sqrt(first) * scale;
        const double angle = 2.0 * math::Pi<double> * fourth;
        const Vec3d offset = axes.right * (LensRadiusX * radius * PlatformMath::Cos(angle)) +
                             axes.up * (LensRadiusY * radius * PlatformMath::Sin(angle));
        const Vec3d focus = center * (double{LensFocus} / Dot(center, axes.forward));
        covered += HitsLensBox(camera + offset, (focus - offset).NormalizedOr(center)) ? 1u : 0u;
    }

    return static_cast<double>(covered) / LensRays;
}

} // namespace

void SetPathLens(render::ViewDesc& view) noexcept {
    view.post.pathTracing.referenceDepthOfField = true;
    view.post.cameraFstop = LensFstop;
    view.post.depthOfField.focalDistance = LensFocus;
    view.post.depthOfField.sensorWidth = LensSensorWidth;
    view.post.depthOfField.squeezeFactor = LensSqueeze;
}

void CheckPathLens(const PathTracingSceneReadback& run, PathTracingSceneCheckFn check) noexcept {
    const render::ViewDesc view = MakePathTracingSceneView(PathTracingSceneContent::Lens, {});
    const radia_test::RadiaCameraRays rays(view, PathTracingSceneSize);
    const LensAxes axes(rays);
    const uint32 width = static_cast<uint32>(PathTracingSceneSize.x);
    const uint32 height = static_cast<uint32>(PathTracingSceneSize.y);
    uint32 edges = 0;
    uint32 blurred = 0;
    double difference = 0.0;
    double sharpDifference = 0.0;
    double worst = 0.0;
    for (uint32 row = 0; row < height; ++row) {
        for (uint32 column = 0; column < width; ++column) {
            const double expected = LensCoverage(rays, axes, view.cameraLocation, column, row, 1.0);
            const double sharp = LensCoverage(rays, axes, view.cameraLocation, column, row, 0.0);
            const Vec3d color = radia_test::PixelColor(run.Of(PathTracingSceneImage::Full),
                                                       usize{row} * width + column);
            const double error = math::Abs(color.y / LensEmission - expected);
            worst = math::Max(worst, error);
            if (expected > 0.0 && expected < 1.0) {
                difference += error;
                ++edges;
            }

            if (math::Abs(expected - sharp) > LensVisibleBlur) {
                sharpDifference += math::Abs(color.y / LensEmission - sharp);
                ++blurred;
            }
        }
    }

    difference /= math::Max(edges, 1u);
    sharpDifference /= math::Max(blurred, 1u);
    printf("        %u edge pixels, average error %.4f, worst %.4f, %u blurred pixels differ from "
           "the pinhole image by %.4f\n",
           edges, difference, worst, blurred, sharpDifference);
    check(edges >= LensMinimumPixels && difference <= LensAverageTolerance &&
              worst <= LensPixelTolerance,
          "scene PA the path traced image follows the thin lens");
    check(blurred >= LensMinimumPixels && sharpDifference > LensVisibleBlur * 0.5,
          "scene PA the lens blurs what lies off the focal plane");
}

} // namespace sandbox
