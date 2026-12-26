#include "MaterialScenePathMedium.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <stdio.h>

#include "MaterialScenePathTranslucency.h"
#include "MaterialSceneRadiaCommon.h"

using namespace rocks;

namespace sandbox {

namespace {

using platform::PlatformMath;
using radia_test::LargestRelativeError;
using radia_test::PixelColor;
using radia_test::RadiaCameraRays;
using radia_test::RadiaFaceSum;

// M_UnlitConstant의 자체발광이다.
const Vec3d FloorEmissive(0.25, 0.5, 0.75);
// M_PathGlass의 100 cm 투과색이다. 빨강은 흡수하지 않는다.
const Vec3d GlassTint(1.0, 0.7, 0.4);

constexpr double MediumFilterHalf = 1.5;
constexpr double MediumFloor = 0.02;
// 흡수하지 않는 채널은 표본마다 하늘과 같다. 튕김이 모자라 끝난 경로만 다르다.
constexpr double ConservedTolerance = 0.01;
constexpr uint32 ConservedWrongShare = 100;
constexpr double MediumPixelTolerance = 0.25;
constexpr uint32 MediumWrongShare = 20;
constexpr double MediumAverageTolerance = 0.02;
constexpr uint32 MediumMinimumPixels = 60;
constexpr uint32 MediumBounces = 48;
constexpr double InsideTolerance = 0.015;

Vec3d TransmittedAlong(const Vec3d& absorption, double distance) noexcept {
    return Vec3d(PlatformMath::Exp(-absorption.x * distance),
                 PlatformMath::Exp(-absorption.y * distance),
                 PlatformMath::Exp(-absorption.z * distance));
}

// 상자를 만난 광선이 가져오는 하늘의 비율이다. 하늘이 고르므로 상자를 떠난 빛은 방향을 따지지 않고
// 더한다. 매끈한 면으로 본다.
Vec3d BoxShare(const PathTranslucencyBox& box, const PathMediumLook& look, const Vec3d& start,
               const Vec3d& direction, const PathBoxFace& face) noexcept {
    const double outside = math::Abs(direction[face.axis]);
    const double entering = PathMediumFresnel(look, outside);
    Vec3d share = Vec3d::Splat(entering);
    Vec3d weight = Vec3d::Splat(1.0 - entering);
    // 면에 나란한 성분은 굴절률로 나눈다. 상자 안에서는 부호만 바뀐다.
    double inside[3];
    double place[3];
    double along = 1.0;
    for (uint32 axis = 0; axis < 3; ++axis) {
        inside[axis] = direction[axis] / look.ior;
        place[axis] = start[axis] + direction[axis] * face.distance - box.center[axis];
        along -= axis == face.axis ? 0.0 : inside[axis] * inside[axis];
    }

    inside[face.axis] = direction[face.axis] < 0.0 ? -math::Sqrt(along) : math::Sqrt(along);
    for (uint32 bounce = 0; bounce < MediumBounces; ++bounce) {
        double nearest = 1.0e9;
        uint32 exit = 0;
        for (uint32 axis = 0; axis < 3; ++axis) {
            const double side = inside[axis] < 0.0 ? -box.half[axis] : box.half[axis];
            const double distance =
                math::Abs(inside[axis]) < 1.0e-9 ? 1.0e9 : (side - place[axis]) / inside[axis];
            if (distance < nearest) {
                nearest = distance;
                exit = axis;
            }
        }

        for (uint32 axis = 0; axis < 3; ++axis) {
            place[axis] += inside[axis] * nearest;
        }

        weight = weight * TransmittedAlong(look.absorption, nearest);
        const double cosine = inside[exit];
        const double squared = 1.0 - look.ior * look.ior * (1.0 - cosine * cosine);
        const double reflected = squared > 0.0 ? PathMediumFresnel(look, math::Sqrt(squared)) : 1.0;
        share = share + weight * (1.0 - reflected);
        weight = weight * reflected;
        inside[exit] = -inside[exit];
    }

    return share;
}

// 필터의 네 귀가 모두 같은 면을 보는가다.
bool SeesOneFace(const PathTranslucencyBox& box, const RadiaCameraRays& rays, const Vec3d& start,
                 uint32 column, uint32 row, uint32 axis) noexcept {
    bool same = true;
    for (uint32 corner = 0; corner < 4; ++corner) {
        const double x = (corner & 1u) != 0u ? MediumFilterHalf : -MediumFilterHalf;
        const double y = (corner & 2u) != 0u ? MediumFilterHalf : -MediumFilterHalf;
        const PathBoxFace face =
            EnterPathBox(box, start, rays.DirectionOf(column + x, row + y), 0.0);
        same = same && face.distance > 0.0 && face.axis == axis;
    }

    return same;
}

} // namespace

PathMediumLook PathGlassLook() noexcept {
    PathMediumLook look;
    look.f0 = 0.04;
    look.ior = 1.5;
    look.roughness = 0.02;
    look.absorption = Vec3d(-PlatformMath::Log(GlassTint.x), -PlatformMath::Log(GlassTint.y),
                            -PlatformMath::Log(GlassTint.z)) *
                      0.01;
    return look;
}

PathMediumLook PathWaterLook() noexcept {
    PathMediumLook look;
    // specular 0.125다. 굴절률이 1.2247보다 작아 상자에 갇히는 방향이 없다.
    look.f0 = 0.01;
    look.ior = 2.0 / (1.0 - 0.1) - 1.0;
    look.roughness = 0.02;
    look.absorption = Vec3d(0.0, 0.0, 0.004);
    return look;
}

double PathMediumFresnel(const PathMediumLook& look, double cosine) noexcept {
    const double grazing = PlatformMath::Pow(1.0 - math::Clamp(cosine, 0.0, 1.0), 5.0);
    return math::Lerp(look.f0, math::Min(50.0 * look.f0, 1.0), grazing);
}

void CheckPathMediumBox(PathTracingSceneContent content, const PathTracingSceneReadback& run,
                        PathTracingSceneCheckFn check) noexcept {
    const PathTranslucencyBox& box = PathTranslucencyBoxes(content)[0];
    const PathMediumLook look =
        content == PathTracingSceneContent::Glass ? PathGlassLook() : PathWaterLook();
    const render::ViewDesc view = MakePathTracingSceneView(content, {});
    const RadiaCameraRays rays(view, PathTracingSceneSize);
    const Vec3d start = view.cameraLocation;
    const Vec3d sky(PathTracingSceneSky());
    const uint32 width = static_cast<uint32>(PathTracingSceneSize.x);
    const uint32 height = static_cast<uint32>(PathTracingSceneSize.y);
    RadiaFaceSum faces[3];
    uint32 count = 0;
    uint32 wrong = 0;
    uint32 lost = 0;
    for (uint32 row = 0; row < height; ++row) {
        for (uint32 column = 0; column < width; ++column) {
            const Vec3d direction = rays.DirectionOf(column, row);
            const PathBoxFace face = EnterPathBox(box, start, direction, 0.0);
            if (face.distance <= 0.0 || !SeesOneFace(box, rays, start, column, row, face.axis)) {
                continue;
            }

            const usize index = static_cast<usize>(row) * width + column;
            const Vec3d expected = sky * BoxShare(box, look, start, direction, face);
            const Vec3d value = PixelColor(run.Of(PathTracingSceneImage::Full), index);
            const Vec3d first = PixelColor(run.Of(PathTracingSceneImage::First), index);
            // 빨강은 흡수하지 않는다. 첫 표본도 하늘과 같다.
            const double worst =
                math::Max(math::Abs(first.x - sky.x), math::Abs(value.x - sky.x)) / sky.x;
            lost += worst > ConservedTolerance ? 1u : 0u;
            wrong +=
                LargestRelativeError(value, expected, MediumFloor) > MediumPixelTolerance ? 1u : 0u;
            faces[face.axis].Add(value, expected);
            ++count;
        }
    }

    printf("        %u pixels, %u far from the reference, %u lose light\n", count, wrong, lost);
    check(count > 0 && lost * ConservedWrongShare <= count,
          "scene PA a medium that does not absorb looks like the even sky around it");
    check(count > 0 && wrong * MediumWrongShare <= count,
          "scene PA the absorbing medium is close to the reference at most pixels");
    for (uint32 axis = 0; axis < 3; ++axis) {
        const Vec3d value = faces[axis].AverageValue();
        const Vec3d expected = faces[axis].AverageExpected();
        const double error = LargestRelativeError(value, expected, MediumFloor);
        printf("        axis %u: %u pixels, (%.4f, %.4f, %.4f), expected (%.4f, %.4f, %.4f), "
               "error %.4f\n",
               axis, faces[axis].count, value.x, value.y, value.z, expected.x, expected.y,
               expected.z, error);
        check(faces[axis].count >= MediumMinimumPixels && error <= MediumAverageTolerance,
              "scene PA light bends into the medium and is absorbed along its way");
    }
}

void CheckPathInsideGlass(const PathTracingSceneReadback& run,
                          PathTracingSceneCheckFn check) noexcept {
    constexpr PathTracingSceneContent Content = PathTracingSceneContent::InsideGlass;
    // 둘째 상자가 바닥이다.
    const PathTranslucencyBox& floor = PathTranslucencyBoxes(Content)[1];
    const Vec3d absorption = PathGlassLook().absorption;
    const render::ViewDesc view = MakePathTracingSceneView(Content, {});
    const RadiaCameraRays rays(view, PathTracingSceneSize);
    const Vec3d start = view.cameraLocation;
    const uint32 width = static_cast<uint32>(PathTracingSceneSize.x);
    const uint32 height = static_cast<uint32>(PathTracingSceneSize.y);
    uint32 count = 0;
    uint32 wrong = 0;
    double worst = 0.0;
    for (uint32 row = 0; row < height; ++row) {
        for (uint32 column = 0; column < width; ++column) {
            const Vec3d direction = rays.DirectionOf(column, row);
            const PathBoxFace face = EnterPathBox(floor, start, direction, 0.0);
            if (face.distance <= 0.0 || !SeesOneFace(floor, rays, start, column, row, face.axis)) {
                continue;
            }

            const usize index = static_cast<usize>(row) * width + column;
            const Vec3d expected = FloorEmissive * TransmittedAlong(absorption, face.distance);
            const double error = LargestRelativeError(
                PixelColor(run.Of(PathTracingSceneImage::Full), index), expected, MediumFloor);
            worst = math::Max(worst, error);
            wrong += error > InsideTolerance ? 1u : 0u;
            ++count;
        }
    }

    printf("        %u pixels, %u wrong, largest error %.5f\n", count, wrong, worst);
    check(count >= MediumMinimumPixels && wrong == 0,
          "scene PA a camera inside glass sees the light absorbed along the way");
}

} // namespace sandbox
