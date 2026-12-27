#include "MaterialSceneRadiaHitLighting.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Rotator.h>
#include <stdio.h>

#include "MaterialSceneRadiaCommon.h"
#include "MaterialSceneRadiaGather.h"

using namespace rocks;

namespace sandbox {

namespace {

using radia_test::PixelAlpha;
using radia_test::PixelColor;
using radia_test::RadiaFaceSum;

constexpr double HitLightingMirrorX = 150.0;
constexpr double HitLightingWallX = -100.0;
// 거울 건너편에 대칭으로 놓은 카메라다. 원래 카메라는 원점이다.
const Vec3d HitLightingMirroredCamera(2.0 * HitLightingMirrorX, 0.0, 0.0);
// 둘째 거울은 첫 거울과 나란하고, 그것을 비스듬히 내려다보면 첫 거울의 위쪽과 벽의 아래쪽이
// 차례로 비친다. 두 거울에 차례로 대칭으로 옮긴 카메라는 X만 400 cm 멀고 방향은 같다.
const Vec3d HitLightingSecondMirrorCenter(-50.0, 0.0, 410.0);
const Vec3d HitLightingBounceCamera(140.0, 0.0, 600.0);
const Vec3d HitLightingUnfoldedCamera(
    HitLightingBounceCamera.x + 2.0 * (HitLightingMirrorX - HitLightingSecondMirrorCenter.x), 0.0,
    600.0);
constexpr double HitLightingBounceFov = 40.0 * math::Pi<double> / 180.0;
constexpr double HitLightingMirrorHalf = 250.0;
// M_SsrMirror의 base color(metallic 1)다. 첫 거울을 거치며 이만큼 곱해진다.
constexpr double HitLightingMirrorReflectance = 0.9;
// 벽의 사각형이 놓이는 칸의 간격과 반 크기(cm)다.
constexpr double HitLightingColumn = 260.0;
constexpr double HitLightingRow = 140.0;
constexpr double HitLightingPlaneHalf = 110.0;
constexpr double HitLightingMeshHalf = 50.0;
const Vec3d HitLightingCasterCenter(-50.0, 0.0, 0.0);
const Vec3d HitLightingCasterHalf(30.0, 60.0, 60.0);
// 물체의 가장자리에서 이만큼(cm) 안은 견주지 않는다.
constexpr double HitLightingEdge = 16.0;

// 카드와 거리장이 담기는 데 걸리는 수와, 방식을 바꾼 뒤 반사의 이력이 바뀌는 수보다 넉넉하다.
constexpr uint32 HitLightingWarmupFrames = 64;
constexpr uint32 HitLightingSettleFrames = 40;
constexpr uint32 HitLightingWaits[RadiaHitLightingImages] = {1,
                                                             1,
                                                             HitLightingWarmupFrames,
                                                             HitLightingSettleFrames,
                                                             HitLightingSettleFrames,
                                                             HitLightingSettleFrames,
                                                             1,
                                                             HitLightingSettleFrames,
                                                             HitLightingSettleFrames,
                                                             HitLightingSettleFrames,
                                                             HitLightingSettleFrames};

// 그림자의 경계와 빛이 급히 바뀌는 자리는 반사의 흐림과 그림자 맵의 거름이 달라 견주지 않는다.
// 둘레의 픽셀이 첫째 비율 안에 들고, 마주 보는 두 픽셀의 평균이 가운데와 둘째 비율 안에서 같아야
// 견준다. 고르게 밝아지는 자리는 흐려져도 값이 같다.
constexpr int32 HitLightingFlatRadius = 3;
constexpr double HitLightingFlatShare = 0.4;
constexpr double HitLightingBendShare = 0.04;
constexpr double HitLightingFlatFloor = 0.01;
// 그림의 오차는 GBuffer와 표면 기록의 부호화, 이력의 잡음이다.
constexpr double HitLightingPixelTolerance = 0.15;
constexpr double HitLightingAverageTolerance = 0.06;
constexpr double HitLightingFloor = 0.1;
constexpr uint32 HitLightingWrongShare = 50;
// 물체마다 견줘야 하는 픽셀의 수다.
constexpr uint32 HitLightingObjectPixels = 200;
// 두 번 비친 물체는 작게 보인다.
constexpr uint32 HitLightingBouncePixels = 60;
// 한 번만 튕기면 거울에 비친 거울은 검다. 이 비율보다 어두운 픽셀을 검다고 본다.
constexpr double HitLightingBlackShare = 0.05;
// 그림자 없는 그림에 견준 밝기가 이보다 낮으면 광원 하나가, 둘째 값보다 낮으면 둘이 가렸다.
constexpr double HitLightingOneShadow = 0.8;
constexpr double HitLightingBothShadows = 0.2;
constexpr uint32 HitLightingOneShadowPixels = 800;
constexpr uint32 HitLightingBothShadowPixels = 200;
// 카드가 없는 표면은 surface cache에서 검정이고, 카드가 있는 cube는 거친 반사를 어림한 밝기다.
constexpr double HitLightingUncachedShare = 0.01;
constexpr double HitLightingCachedShare = 0.4;
// 벽을 비껴간 광선이 하늘을 보는 픽셀의 수와 허용하는 차이다. 하늘은 한 색이라 잡음이 없다.
constexpr uint32 HitLightingSkyPixels = 1000;
constexpr double HitLightingSkyTolerance = 0.01;

constexpr const char* HitLightingImageNames[RadiaHitLightingImages] = {"raster without shadows",
                                                                       "raster",
                                                                       "surface cache",
                                                                       "area shadows",
                                                                       "center shadows",
                                                                       "no shadows",
                                                                       "raster of two mirrors",
                                                                       "one bounce",
                                                                       "two bounces",
                                                                       "standalone",
                                                                       "standalone sky"};
constexpr const char* HitLightingObjectNames[RadiaHitLightingObjects] = {
    "mirror", "cube",           "spot lit wall", "shadowed wall", "subsurface",
    "unlit",  "two sided back", "foliage",       "second mirror"};

// 벽의 사각형이 놓인 칸의 가운데(y, z)다.
Vec3d WallCenter(RadiaHitLightingObject object) noexcept {
    const uint32 place =
        static_cast<uint32>(object) - static_cast<uint32>(RadiaHitLightingObject::Spotted);
    const double column = static_cast<double>(place % 3) - 1.0;
    const double row = place < 3 ? -1.0 : 1.0;
    return Vec3d(HitLightingWallX, column * HitLightingColumn, row * HitLightingRow);
}

Mat4d PlacePlane(double scale, double yaw, const Vec3d& position) noexcept {
    return Mat4d::Scale(Vec3d(scale, scale, 1.0)) *
           MakeRotation(Rotator<double>(90.0, yaw, 0.0).ToQuaternion()) *
           Mat4d::Translation(position);
}

usize PixelCount() noexcept {
    return static_cast<usize>(RadiaHitLightingSceneSize.x) *
           static_cast<usize>(RadiaHitLightingSceneSize.y);
}

// start에서 direction 쪽으로 간 광선이 X = plane에서 center의 margin 안쪽에 닿는가다.
bool CrossesSquare(const Vec3d& start, const Vec3d& direction, const Vec3d& center,
                   double half) noexcept {
    const Vec3d place = start + direction * ((center.x - start.x) / direction.x);
    return math::Abs(place.y - center.y) <= half && math::Abs(place.z - center.z) <= half;
}

// 광선이 닿는 벽의 사각형이다. 없거나 가장자리에 가까우면 Mirror다.
RadiaHitLightingObject WallObject(const Vec3d& start, const Vec3d& direction) noexcept {
    for (uint32 index = static_cast<uint32>(RadiaHitLightingObject::Spotted);
         index <= static_cast<uint32>(RadiaHitLightingObject::Foliage); ++index) {
        const RadiaHitLightingObject object = static_cast<RadiaHitLightingObject>(index);
        if (CrossesSquare(start, direction, WallCenter(object),
                          HitLightingPlaneHalf - HitLightingEdge)) {
            return object;
        }
    }

    return RadiaHitLightingObject::Mirror;
}

// 거울에 비친 픽셀이 보는 물체다. 가장자리에 가깝거나 비어 있으면 Mirror다.
RadiaHitLightingObject ReflectedObject(const radia_test::RadiaCameraRays& rays, int32 column,
                                       int32 row) noexcept {
    const Vec3d direction = rays.DirectionOf(column, row);
    // 카메라의 광선을 거울에 대칭으로 옮기면 건너편 카메라에서 떠나는 광선이다.
    const Vec3d mirrored(-direction.x, direction.y, direction.z);
    const Vec3d front = HitLightingCasterCenter + Vec3d(HitLightingCasterHalf.x, 0.0, 0.0);
    if (CrossesSquare(HitLightingMirroredCamera, mirrored, front,
                      HitLightingCasterHalf.y + HitLightingEdge)) {
        const bool inside = CrossesSquare(HitLightingMirroredCamera, mirrored, front,
                                          HitLightingCasterHalf.y - HitLightingEdge);
        return inside ? RadiaHitLightingObject::Caster : RadiaHitLightingObject::Mirror;
    }

    return WallObject(HitLightingMirroredCamera, mirrored);
}

// 광선이 cube를 half 크기로 본 상자를 지나는가다.
bool CrossesCube(const Vec3d& start, const Vec3d& direction, const Vec3d& half) noexcept {
    double enter = 0.0;
    double leave = 1e6;
    for (uint32 axis = 0; axis < 3; ++axis) {
        const double offset = HitLightingCasterCenter[axis] - start[axis];
        if (math::Abs(direction[axis]) < 1e-9) {
            if (math::Abs(offset) > half[axis]) {
                return false;
            }

            continue;
        }

        const double first = (offset - half[axis]) / direction[axis];
        const double second = (offset + half[axis]) / direction[axis];
        enter = math::Max(enter, math::Min(first, second));
        leave = math::Min(leave, math::Max(first, second));
    }

    return enter <= leave;
}

// 둘째 거울에 비친 첫 거울에 비친 물체다. 가장자리에 가깝거나 비어 있으면 Mirror다.
RadiaHitLightingObject TwiceReflectedObject(const radia_test::RadiaCameraRays& rays, int32 column,
                                            int32 row) noexcept {
    // 두 번 뒤집으므로 대칭인 카메라에서도 방향이 같다.
    const Vec3d direction = rays.DirectionOf(column, row);
    if (!CrossesSquare(HitLightingBounceCamera, direction, HitLightingSecondMirrorCenter,
                       HitLightingPlaneHalf - HitLightingEdge) ||
        !CrossesSquare(HitLightingUnfoldedCamera, direction, Vec3d(HitLightingMirrorX, 0.0, 0.0),
                       HitLightingMirrorHalf - HitLightingEdge)) {
        return RadiaHitLightingObject::Mirror;
    }

    const Vec3d edge = Vec3d::Splat(HitLightingEdge);
    if (CrossesCube(HitLightingUnfoldedCamera, direction, HitLightingCasterHalf + edge)) {
        return CrossesCube(HitLightingUnfoldedCamera, direction, HitLightingCasterHalf - edge)
                   ? RadiaHitLightingObject::Caster
                   : RadiaHitLightingObject::Mirror;
    }

    return WallObject(HitLightingUnfoldedCamera, direction);
}

usize PixelIndex(int32 column, int32 row) noexcept {
    return static_cast<usize>(row) * static_cast<usize>(RadiaHitLightingSceneSize.x) +
           static_cast<usize>(column);
}

// 대칭인 카메라의 그림에서 반사의 픽셀에 해당하는 자리다. 한 번 비친 그림은 좌우가 뒤집힌다.
usize RasterIndex(bool flips, int32 column, int32 row) noexcept {
    return PixelIndex(flips ? RadiaHitLightingSceneSize.x - 1 - column : column, row);
}

bool IsFlat(const Array<uint8>& raster, bool flips, int32 column, int32 row) noexcept {
    if (column < HitLightingFlatRadius || row < HitLightingFlatRadius ||
        column + HitLightingFlatRadius >= RadiaHitLightingSceneSize.x ||
        row + HitLightingFlatRadius >= RadiaHitLightingSceneSize.y) {
        return false;
    }

    const Vec3d center = PixelColor(raster, RasterIndex(flips, column, row));
    Vec3d low = center;
    Vec3d high = center;
    double bend = 0.0;
    for (int32 y = -HitLightingFlatRadius; y <= HitLightingFlatRadius; ++y) {
        for (int32 x = -HitLightingFlatRadius; x <= HitLightingFlatRadius; ++x) {
            const Vec3d color = PixelColor(raster, RasterIndex(flips, column + x, row + y));
            const Vec3d across = PixelColor(raster, RasterIndex(flips, column - x, row - y));
            const Vec3d curve = (color + across) * 0.5 - center;
            low = ComponentMin(low, color);
            high = ComponentMax(high, color);
            bend = math::Max(bend, ComponentMax(curve, curve * -1.0).MaxComponent());
        }
    }

    const double brightest = high.MaxComponent();
    return (high - low).MaxComponent() <= brightest * HitLightingFlatShare + HitLightingFlatFloor &&
           bend <= brightest * HitLightingBendShare + HitLightingFlatFloor;
}

// 한 그림을 래스터와 견준 결과다.
struct HitLightingComparison {
    RadiaFaceSum objects[RadiaHitLightingObjects];
    uint32 count = 0;
    uint32 wrong = 0;
    // 반사를 끝까지 추적하지 않은 픽셀이다.
    uint32 uncovered = 0;
    // 래스터에 견줘 검은 픽셀이다.
    uint32 black = 0;
};

HitLightingComparison CompareWithRaster(RadiaHitLightingImage image, const Array<uint8>& layer,
                                        const Array<uint8>& raster) noexcept {
    RadiaHitLightingStep reflected;
    reflected.image = image;
    const bool twice = reflected.LooksAtSecondMirror();
    const double reflectance = twice ? HitLightingMirrorReflectance : 1.0;
    const radia_test::RadiaCameraRays rays(MakeRadiaHitLightingView(reflected),
                                           RadiaHitLightingSceneSize);
    HitLightingComparison out;
    for (int32 row = 0; row < RadiaHitLightingSceneSize.y; ++row) {
        for (int32 column = 0; column < RadiaHitLightingSceneSize.x; ++column) {
            const RadiaHitLightingObject object = twice ? TwiceReflectedObject(rays, column, row)
                                                        : ReflectedObject(rays, column, row);
            if (object == RadiaHitLightingObject::Mirror || !IsFlat(raster, !twice, column, row)) {
                continue;
            }

            const usize index = PixelIndex(column, row);
            const Vec3d value = PixelColor(layer, index);
            const Vec3d expected =
                PixelColor(raster, RasterIndex(!twice, column, row)) * reflectance;
            out.objects[static_cast<uint32>(object)].Add(value, expected);
            // NaN도 틀린 값으로 센다.
            const bool close = radia_test::LargestRelativeError(
                                   value, expected, HitLightingFloor) <= HitLightingPixelTolerance;
            out.wrong += close ? 0u : 1u;
            out.black +=
                value.MaxComponent() <= expected.MaxComponent() * HitLightingBlackShare ? 1u : 0u;
            out.uncovered += PixelAlpha(layer, index) >= 1.0 ? 0u : 1u;
            ++out.count;
        }
    }

    return out;
}

void PrintComparison(RadiaHitLightingImage image, const HitLightingComparison& compared) noexcept {
    printf("    scene RI %s: %u pixels, %u wrong, %u not traced\n",
           HitLightingImageNames[static_cast<uint32>(image)], compared.count, compared.wrong,
           compared.uncovered);
    for (uint32 index = static_cast<uint32>(RadiaHitLightingObject::Caster);
         index <= static_cast<uint32>(RadiaHitLightingObject::Foliage); ++index) {
        const RadiaFaceSum& sum = compared.objects[index];
        const Vec3d value = sum.AverageValue();
        const Vec3d expected = sum.AverageExpected();
        printf("        %s: %u pixels, (%.3f, %.3f, %.3f), raster (%.3f, %.3f, %.3f)\n",
               HitLightingObjectNames[index], sum.count, value.x, value.y, value.z, expected.x,
               expected.y, expected.z);
    }
}

// 히트에서 구한 빛이 래스터의 빛과 같다.
void CheckHitLighting(RadiaHitLightingImage image, const Array<uint8>& layer,
                      const Array<uint8>& raster, RadiaHitLightingCheckFn check) noexcept {
    const HitLightingComparison compared = CompareWithRaster(image, layer, raster);
    PrintComparison(image, compared);
    check(compared.uncovered == 0, "scene RI traces the reflection of the whole mirror");
    check(compared.count > 0 && compared.wrong * HitLightingWrongShare <= compared.count,
          "scene RI rays light their hits like the raster at nearly every pixel");
    for (uint32 index = static_cast<uint32>(RadiaHitLightingObject::Caster);
         index <= static_cast<uint32>(RadiaHitLightingObject::Foliage); ++index) {
        const RadiaFaceSum& sum = compared.objects[index];
        check(sum.count >= HitLightingObjectPixels &&
                  radia_test::LargestRelativeError(sum.AverageValue(), sum.AverageExpected(),
                                                   HitLightingFloor) <= HitLightingAverageTolerance,
              "scene RI rays find the average light of every material");
    }
}

// surface cache는 카드가 있는 cube만 비춘다.
void CheckSurfaceCache(const Array<uint8>& layer, const Array<uint8>& raster,
                       RadiaHitLightingCheckFn check) noexcept {
    const HitLightingComparison compared =
        CompareWithRaster(RadiaHitLightingImage::SurfaceCache, layer, raster);
    PrintComparison(RadiaHitLightingImage::SurfaceCache, compared);
    const RadiaFaceSum& cube =
        compared.objects[static_cast<uint32>(RadiaHitLightingObject::Caster)];
    check(cube.count >= HitLightingObjectPixels &&
              cube.AverageValue().x >= cube.AverageExpected().x * HitLightingCachedShare,
          "scene RI the surface cache lights the cube that has cards");
    bool dark = true;
    for (uint32 index = static_cast<uint32>(RadiaHitLightingObject::Spotted);
         index <= static_cast<uint32>(RadiaHitLightingObject::Foliage); ++index) {
        const RadiaFaceSum& sum = compared.objects[index];
        dark = dark && sum.AverageValue().MaxComponent() <=
                           sum.AverageExpected().MaxComponent() * HitLightingUncachedShare;
    }

    check(dark, "scene RI the surface cache leaves surfaces without cards black");
}

// 거울에 비친 거울은 두 번 튕겨야 보인다. 벽의 아래 줄과 cube가 비친다.
void CheckBounces(const Array<uint8>& one, const Array<uint8>& two, const Array<uint8>& raster,
                  RadiaHitLightingCheckFn check) noexcept {
    const HitLightingComparison single =
        CompareWithRaster(RadiaHitLightingImage::OneBounce, one, raster);
    PrintComparison(RadiaHitLightingImage::OneBounce, single);
    check(single.count > 0 && single.black * 10 >= single.count * 9,
          "scene RI a mirror inside a mirror is black with one bounce");
    const HitLightingComparison twice =
        CompareWithRaster(RadiaHitLightingImage::TwoBounces, two, raster);
    PrintComparison(RadiaHitLightingImage::TwoBounces, twice);
    check(twice.count > 0 && twice.wrong * HitLightingWrongShare <= twice.count,
          "scene RI two bounces see what the mirror inside the mirror reflects");
    for (const RadiaHitLightingObject object :
         {RadiaHitLightingObject::Caster, RadiaHitLightingObject::Spotted,
          RadiaHitLightingObject::Shadowed, RadiaHitLightingObject::Subsurface}) {
        const RadiaFaceSum& sum = twice.objects[static_cast<uint32>(object)];
        check(sum.count >= HitLightingBouncePixels &&
                  radia_test::LargestRelativeError(sum.AverageValue(), sum.AverageExpected(),
                                                   HitLightingFloor) <= HitLightingAverageTolerance,
              "scene RI two bounces find the average light of every material");
    }
}

// 거울에 비친 픽셀이 벽을 비껴 하늘을 보는가다.
bool ReflectsSky(const radia_test::RadiaCameraRays& rays, int32 column, int32 row) noexcept {
    const Vec3d direction = rays.DirectionOf(column, row);
    const Vec3d mirrored(-direction.x, direction.y, direction.z);
    const Vec3d place = HitLightingMirroredCamera +
                        mirrored * ((HitLightingWallX - HitLightingMirroredCamera.x) / mirrored.x);
    const double reach = HitLightingPlaneHalf + HitLightingEdge;
    return math::Abs(place.y) >= HitLightingColumn + reach ||
           math::Abs(place.z) >= HitLightingRow + reach;
}

// 균일한 하늘빛을 받은 표면이 되돌리는 비율이다(RayScene 9.2.3절의 식). 색은 머티리얼 소스의
// 값이다.
Vec3d SkyAlbedo(RadiaHitLightingObject object) noexcept {
    // specular 0.5인 유전체의 반사(F0 0.04)를 어림한 몫이다.
    const Vec3d dielectric = Vec3d::Splat(0.45 * 0.04);
    switch (object) {
    case RadiaHitLightingObject::Subsurface:
        return Vec3d(0.7, 0.6, 0.5) + Vec3d(0.9, 0.3, 0.2) + dielectric;
    case RadiaHitLightingObject::Foliage:
        return Vec3d(0.2, 0.6, 0.1) + Vec3d(0.5, 0.8, 0.2) + dielectric;
    case RadiaHitLightingObject::Unlit:
        return Vec3d::Zero();
    default:
        return radia_test::LitConstantColor();
    }
}

// 하늘이 있는 그림에서 없는 그림을 빼면 하늘빛만 남는다. 광선이 빠져나간 자리는 하늘의 색이다.
void CheckStandaloneSky(const Array<uint8>& lit, const Array<uint8>& sky,
                        RadiaHitLightingCheckFn check) noexcept {
    RadiaHitLightingStep step;
    step.image = RadiaHitLightingImage::StandaloneSky;
    const radia_test::RadiaCameraRays rays(MakeRadiaHitLightingView(step),
                                           RadiaHitLightingSceneSize);
    const Vec3d color(RadiaHitLightingSky());
    RadiaFaceSum objects[RadiaHitLightingObjects];
    RadiaFaceSum missed;
    uint32 missedWrong = 0;
    uint32 darkWrong = 0;
    for (int32 row = 0; row < RadiaHitLightingSceneSize.y; ++row) {
        for (int32 column = 0; column < RadiaHitLightingSceneSize.x; ++column) {
            const usize index = PixelIndex(column, row);
            const Vec3d value = PixelColor(sky, index);
            const RadiaHitLightingObject object = ReflectedObject(rays, column, row);
            if (object != RadiaHitLightingObject::Mirror) {
                objects[static_cast<uint32>(object)].Add(value - PixelColor(lit, index),
                                                         color * SkyAlbedo(object));
            } else if (ReflectsSky(rays, column, row)) {
                missed.Add(value, color);
                const bool close = radia_test::LargestRelativeError(
                                       value, color, HitLightingFloor) <= HitLightingSkyTolerance;
                missedWrong += close ? 0u : 1u;
                darkWrong += PixelColor(lit, index).MaxComponent() == 0.0 ? 0u : 1u;
            }
        }
    }

    printf("    scene RI sky: %u pixels see the sky, %u wrong, %u lit without it\n", missed.count,
           missedWrong, darkWrong);
    check(missed.count >= HitLightingSkyPixels &&
              (missedWrong + darkWrong) * HitLightingWrongShare <= missed.count,
          "scene RI rays that leave the scene see the sky");
    for (uint32 index = static_cast<uint32>(RadiaHitLightingObject::Caster);
         index <= static_cast<uint32>(RadiaHitLightingObject::Foliage); ++index) {
        const RadiaFaceSum& sum = objects[index];
        const Vec3d value = sum.AverageValue();
        const Vec3d expected = sum.AverageExpected();
        printf("        %s: sky light (%.3f, %.3f, %.3f), expected (%.3f, %.3f, %.3f)\n",
               HitLightingObjectNames[index], value.x, value.y, value.z, expected.x, expected.y,
               expected.z);
        check(sum.count >= HitLightingObjectPixels &&
                  radia_test::LargestRelativeError(value, expected, HitLightingFloor) <=
                      HitLightingAverageTolerance,
              "scene RI the sky lights the surfaces that rays hit");
    }
}

// 견주는 그림에 그림자가 있어야 그림자 방식의 시험에 뜻이 있다.
void CheckRasterShadows(const Array<uint8>& open, const Array<uint8>& shadowed,
                        RadiaHitLightingCheckFn check) noexcept {
    uint32 one = 0;
    uint32 both = 0;
    for (usize index = 0; index < PixelCount(); ++index) {
        const double lit = PixelColor(open, index).x;
        const double left = PixelColor(shadowed, index).x;
        one += lit > 0.05 && left <= lit * HitLightingOneShadow ? 1u : 0u;
        both += lit > 0.05 && left <= lit * HitLightingBothShadows ? 1u : 0u;
    }

    printf("    scene RI the raster shadows %u pixels, %u of them from both lights\n", one, both);
    check(one >= HitLightingOneShadowPixels && both >= HitLightingBothShadowPixels,
          "scene RI the raster draws the shadows of its lights");
}

} // namespace

uint32 RadiaHitLightingSceneFrames() noexcept {
    uint32 frames = 0;
    for (const uint32 wait : HitLightingWaits) {
        frames += wait + 1;
    }

    return frames;
}

RadiaHitLightingStep RadiaHitLightingSceneStepOf(uint32 frame) noexcept {
    RadiaHitLightingStep step;
    for (uint32 image = 0; image < RadiaHitLightingImages; ++image) {
        if (frame <= HitLightingWaits[image]) {
            step.image = static_cast<RadiaHitLightingImage>(image);
            step.reads = frame == HitLightingWaits[image];
            return step;
        }

        frame -= HitLightingWaits[image] + 1;
    }

    return step;
}

Mat4d RadiaHitLightingTransform(RadiaHitLightingObject object) noexcept {
    // 피치 90도인 사각형의 앞면은 −X를 본다. yaw 180도면 +X다.
    constexpr double WallScale = HitLightingPlaneHalf / HitLightingMeshHalf;
    switch (object) {
    case RadiaHitLightingObject::Mirror:
        return PlacePlane(5.0, 0.0, Vec3d(HitLightingMirrorX, 0.0, 0.0));
    case RadiaHitLightingObject::Caster:
        return Mat4d::Scale(HitLightingCasterHalf * (1.0 / HitLightingMeshHalf)) *
               Mat4d::Translation(HitLightingCasterCenter);
    case RadiaHitLightingObject::SecondMirror:
        return PlacePlane(WallScale, 180.0, HitLightingSecondMirrorCenter);
    case RadiaHitLightingObject::TwoSided:
        return PlacePlane(WallScale, 0.0, WallCenter(object));
    default:
        return PlacePlane(WallScale, 180.0, WallCenter(object));
    }
}

render::RenderLightDesc RadiaHitLightingLight(uint32 light, bool castsShadows) noexcept {
    render::RenderLightDesc desc;
    desc.castShadows = castsShadows;
    switch (light) {
    case 0:
        // cube의 그림자가 −Y, −Z 쪽 벽으로 진다.
        desc.kind = render::RenderLightKind::Directional;
        desc.direction = Vec3d(0.48, 0.6, 0.64);
        desc.tangent = Vec3d(0.6, -0.48, 0.0).TryNormalize().Value();
        desc.color = Vec3d(2.0, 1.67, 1.33);
        desc.dynamicShadowDistance = 2000.0;
        break;
    case 1:
        // cube의 그림자가 아래쪽 벽의 가운데를 덮는다.
        desc.position = Vec3d(60.0, 0.0, 250.0);
        desc.color = Vec3d(180000.0, 240000.0, 300000.0);
        desc.attenuationRadius = 900.0;
        break;
    case 2:
        // 벽을 정면으로 비춘다. direction은 비추는 방향의 반대다.
        desc.kind = render::RenderLightKind::Spot;
        desc.position = Vec3d(80.0, -HitLightingColumn, -HitLightingRow);
        desc.direction = Vec3d(1.0, 0.0, 0.0);
        desc.tangent = Vec3d(0.0, 0.0, 1.0);
        desc.color = Vec3d(120000.0, 60000.0, 60000.0);
        desc.attenuationRadius = 600.0;
        // 벽 하나를 고르게 덮고 옆 벽에는 닿지 않는다.
        desc.cosOuterCone = 0.6f;
        desc.invCosConeDifference = 4.0f;
        break;
    default:
        // 잎의 뒤에서 비쳐 나온다.
        desc.castShadows = false;
        desc.position = Vec3d(HitLightingWallX - 120.0, HitLightingColumn, HitLightingRow);
        desc.color = Vec3d(60000.0, 60000.0, 60000.0);
        desc.attenuationRadius = 400.0;
        break;
    }

    return desc;
}

Vec3 RadiaHitLightingSky() noexcept {
    return Vec3(0.4f, 0.6f, 1.0f);
}

render::ViewDesc MakeRadiaHitLightingView(const RadiaHitLightingStep& step) noexcept {
    render::ViewDesc view = radia_test::MakeRadiaSceneView(RadiaHitLightingSceneSize);
    view.renderPath = render::RenderPath::Deferred;
    if (step.LooksAtSecondMirror()) {
        view.horizontalFov = HitLightingBounceFov;
    }

    if (step.IsRaster()) {
        view.cameraLocation =
            step.LooksAtSecondMirror() ? HitLightingUnfoldedCamera : HitLightingMirroredCamera;
        view.cameraRotation = Rotator<double>(step.LooksAtSecondMirror() ? -45.0 : 0.0, 180.0, 0.0);
        view.post.dynamicGlobalIlluminationMethod = render::DynamicGiMethod::None;
        view.post.reflectionMethod = render::ReflectionMethod::None;
        return view;
    }

    // 두 그림의 이력이 섞이지 않게 다른 view로 그린다.
    view.id = render::ViewId{SlotHandle{1, 1}};
    view.cameraLocation = Vec3d();
    view.cameraRotation = Rotator<double>(0.0, 0.0, 0.0);
    view.post.dynamicGlobalIlluminationMethod = render::DynamicGiMethod::Radia;
    view.post.reflectionMethod = render::ReflectionMethod::Radia;
    // 거울이 비추는 표면은 화면 밖에 있다. 화면 추적은 거울 자신만 만난다.
    view.post.radia.finalGatherScreenTraces = false;
    view.post.radia.reflectionScreenTraces = false;
    if (step.LooksAtSecondMirror()) {
        view.id = render::ViewId{SlotHandle{2, 1}};
        view.cameraLocation = HitLightingBounceCamera;
        view.cameraRotation = Rotator<double>(-45.0, 180.0, 0.0);
    }

    if (step.image == RadiaHitLightingImage::TwoBounces) {
        view.post.radia.rayLighting = render::RadiaRayLightingMode::HitLightingForReflections;
        view.post.radia.reflectionMaxBounces = 2;
    }

    if (step.IsStandalone()) {
        // 앞의 그림의 이력을 받지 않는다.
        view.id = render::ViewId{SlotHandle{3, 1}};
        view.post.dynamicGlobalIlluminationMethod = render::DynamicGiMethod::None;
        view.post.reflectionMethod = render::ReflectionMethod::RayTraced;
    }

    return view;
}

render::RendererSystemSettings RadiaHitLightingSettings(const RadiaHitLightingStep& step) noexcept {
    RadiaGatherSceneStep gather;
    gather.worldProbes = false;
    gather.reflection = 1;
    render::RendererSystemSettings settings = RadiaGatherSceneSettings(gather);
    // 래스터에는 간접광이 없다. 하늘도 없으므로 히트의 간접광은 0이다.
    settings.radia.radiosity.enabled = false;
    render::RadiaRayTracingSettings& rays = settings.radia.rayTracing;
    // 광선 추적 반사는 이 스위치를 보지 않는다.
    rays.enabled = !step.IsStandalone();
    // 두 번 튕기는 그림은 view의 설정이, 간접광이 없는 그림은 반사의 방식이 이것을 대신한다.
    rays.lighting = step.image > RadiaHitLightingImage::SurfaceCache &&
                            step.image < RadiaHitLightingImage::TwoBounces
                        ? render::RadiaRayLighting::HitLightingForReflections
                        : render::RadiaRayLighting::SurfaceCache;
    rays.hitShadows = step.image == RadiaHitLightingImage::NoShadows ? render::RadiaHitShadows::None
                      : step.image >= RadiaHitLightingImage::CenterShadows
                          ? render::RadiaHitShadows::Center
                          : render::RadiaHitShadows::Area;
    return settings;
}

void CheckRadiaHitLightingScene(const RadiaHitLightingReadback& run,
                                RadiaHitLightingCheckFn check) noexcept {
    bool sized = run.images.Size() == RadiaHitLightingImages;
    for (const Array<uint8>& image : run.images) {
        sized = sized && image.Size() == PixelCount() * 8;
    }

    check(sized, "scene RI reads back every image");
    if (!sized) {
        return;
    }

    const auto imageOf = [&run](RadiaHitLightingImage image) noexcept -> const Array<uint8>& {
        return run.images[static_cast<uint32>(image)];
    };
    const Array<uint8>& open = imageOf(RadiaHitLightingImage::OpenRaster);
    const Array<uint8>& shadowed = imageOf(RadiaHitLightingImage::ShadowRaster);
    CheckRasterShadows(open, shadowed, check);
    CheckSurfaceCache(imageOf(RadiaHitLightingImage::SurfaceCache), shadowed, check);
    CheckHitLighting(RadiaHitLightingImage::AreaShadows,
                     imageOf(RadiaHitLightingImage::AreaShadows), shadowed, check);
    CheckHitLighting(RadiaHitLightingImage::CenterShadows,
                     imageOf(RadiaHitLightingImage::CenterShadows), shadowed, check);
    CheckHitLighting(RadiaHitLightingImage::NoShadows, imageOf(RadiaHitLightingImage::NoShadows),
                     open, check);
    CheckBounces(imageOf(RadiaHitLightingImage::OneBounce),
                 imageOf(RadiaHitLightingImage::TwoBounces),
                 imageOf(RadiaHitLightingImage::BouncedRaster), check);
    const Array<uint8>& standalone = imageOf(RadiaHitLightingImage::Standalone);
    CheckHitLighting(RadiaHitLightingImage::Standalone, standalone, shadowed, check);
    CheckStandaloneSky(standalone, imageOf(RadiaHitLightingImage::StandaloneSky), check);
}

} // namespace sandbox
