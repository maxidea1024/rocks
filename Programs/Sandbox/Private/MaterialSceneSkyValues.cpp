#include "MaterialSceneSkyValues.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Platform/PlatformMath.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/AtmosphereTransmittance.h>
#include <Renderer/RenderView.h>
#include <Renderer/SkyAtmosphere.h>
#include <stdio.h>

using namespace rocks;

namespace sandbox {

namespace {

constexpr usize SkyValueChannels = 4;
constexpr double SkyValueKmPerCm = 1.0e-5;
// GPU 값(fp16 LUT·float 적분)과 CPU 참조의 허용 차이다.
constexpr double SkyValueRelative = 0.03;
constexpr double SkyValueAbsolute = 2.0e-3;

// 노드 값 칸이다: 4 × 4칸, 한 칸 16화소다. 순서는 M_SkyValues의 식과 같다.
constexpr int32 SkyValueCells = 4;
constexpr int32 SkyValueCellPixels = 16;
enum class SkyValueCell : uint8 {
    AerialLuminance,
    AerialTransmittance,
    LightFar,
    Disk,
    ViewLuminance,
    DistantLight,
    Environment,
    LightNear,
    MainIlluminance,
    MainDirection,
    SunDirection,
    SunGround,
    MoonDirection,
    MoonGround,
    Constant,
    Count
};
constexpr const char* SkyValueCellNames[] = {
    "scene SV aerial perspective luminance matches the reference",
    "scene SV aerial perspective transmittance matches the reference",
    "scene SV light illuminance at a far position matches the reference",
    "scene SV light disk luminance matches the reference",
    "scene SV view luminance matches the reference",
    "scene SV distant light luminance matches the reference",
    "scene SV sky light sample matches the lower hemisphere color",
    "scene SV second light illuminance at the surface matches the reference",
    "scene SV main directional light illuminance matches the reference",
    "scene SV main directional light direction matches the light",
    "scene SV atmosphere light vector matches the sun",
    "scene SV atmosphere light color matches the ground illuminance",
    "scene SV second atmosphere light direction matches the moon",
    "scene SV second ground illuminance matches the reference",
    "scene SV unused cells stay constant"};
static_assert(sizeof(SkyValueCellNames) / sizeof(SkyValueCellNames[0]) ==
              static_cast<usize>(SkyValueCell::Count));

// M_SkyValues의 상수다: 먼 위치 배율, 원반 지름(도), 하늘 휘도 방향이다.
constexpr double SkyValueFarScale = 4000.0;
constexpr double SkyValueDiskDegrees = 10.0;
constexpr Vec3d SkyValueLookup(0.6, 0.0, 0.8);
constexpr double SkyValueUnusedCell = 0.25;
// 원반 칸에서 가운데 말고 하나 더 보는 화소의 x 차이다. 해의 실제 반지름 밖이고 재질이 준 지름
// 안이다.
constexpr int32 SkyValueDiskOffset = 4;

constexpr Vec3d SkyValueSunColor(4.0, 3.0, 2.0);
constexpr Vec3d SkyValueMoonColor(0.5, 0.75, 1.0);
// 해의 반지름(라디안의 sin — sourceRadius)이다. 원반 휘도가 half 범위 안에 든다.
constexpr float SkyValueSunRadius = 0.05f;
constexpr Vec3d SkyValueLowerHemisphere(0.2, 0.3, 0.4);
constexpr Vec3d SkyValueSkyLightColor(0.5, 1.0, 0.25);

constexpr double SkyValuePlateCenter = 500.0;
constexpr double SkyValuePlateHalfDepth = 5.0;
constexpr double SkyValueCubeSide = 100.0;

// 직교 view의 폭(20 km)과 위로 든 각도다. 해가 그 방향에 있다.
constexpr double SkyValueOrthoWidth = 2.0e6;
constexpr double SkyValueOrthoPitch = 8.5;

// 지붕: 가로세로 40 km, 두께 100 m, 높이 3 km다. 그림자 거리는 20 km다.
constexpr double SkyValueRoofSide = 4.0e6;
constexpr double SkyValueRoofThickness = 1.0e4;
constexpr double SkyValueRoofHeight = 3.0e5;
constexpr double SkyValueShadowDistance = 2.0e6;
// 지붕 끝보다 낮은 지평선 바로 위 세 줄이다.
constexpr int32 SkyValueHorizonFirstRow = 29;
constexpr int32 SkyValueHorizonLastRow = 31;
constexpr double SkyValueMinimumShadow = 0.05;
constexpr double SkyValueBrighterTolerance = 0.01;

constexpr double SkyValueHighAltitude = 8.0e5;
constexpr double SkyValueMinimumColorChange = 0.05;
constexpr double SkyValueColorRatioTolerance = 0.02;

// 대기 꼭대기(100 km) 위 50 km의 카메라가 지평선을 본다. 테는 −12.3도(지면)에서 −7.1도(꼭대기)다.
constexpr double SkyValueOutsideAltitude = 1.5e7;
constexpr double SkyValueOutsideFov = 30.0;
constexpr double SkyValueOutsidePitch = -10.0;
// 테를 스치는 광선은 구와 만나는 길이의 float 반올림이 크다. 그 화소의 몫이다.
constexpr double SkyValueOutsideEdgeFraction = 0.01;
constexpr double SkyValueSpaceLuminance = 1.0e-4;

Vec3d SkyValueUnit(const Vec3d& value) noexcept {
    return value.TryNormalize().Value();
}

Vec3d SkyValuePixel(const Array<uint8>& image, int32 x, int32 y) noexcept {
    const uint16* halves = reinterpret_cast<const uint16*>(image.Data());
    const usize at =
        (static_cast<usize>(y) * static_cast<usize>(SkyValueSceneSize.x) + static_cast<usize>(x)) *
        SkyValueChannels;
    return Vec3d(static_cast<double>(platform::PlatformMath::HalfToFloat(halves[at])),
                 static_cast<double>(platform::PlatformMath::HalfToFloat(halves[at + 1])),
                 static_cast<double>(platform::PlatformMath::HalfToFloat(halves[at + 2])));
}

double SkyValueNdcX(int32 x) noexcept {
    return (x + 0.5) / SkyValueSceneSize.x * 2.0 - 1.0;
}

double SkyValueNdcY(int32 y) noexcept {
    return 1.0 - (y + 0.5) / SkyValueSceneSize.y * 2.0;
}

// 시야각 90도, +X를 보는 원근 view의 화소 방향이다(x 성분이 1).
Vec3d SkyValueRay(int32 x, int32 y) noexcept {
    return Vec3d(1.0, SkyValueNdcX(x), SkyValueNdcY(y));
}

int32 SkyValueCellCenter(int32 cell) noexcept {
    return cell * SkyValueCellPixels + SkyValueCellPixels / 2;
}

Vec3d SkyValueProduct(const Vec3d& left, const Vec3d& right) noexcept {
    return Vec3d(left.x * right.x, left.y * right.y, left.z * right.z);
}

double SkyValueMaximum(const Vec3d& value) noexcept {
    return math::Max(value.x, math::Max(value.y, value.z));
}

double SkyValueDifference(const Vec3d& left, const Vec3d& right) noexcept {
    return math::Max(math::Abs(left.x - right.x),
                     math::Max(math::Abs(left.y - right.y), math::Abs(left.z - right.z)));
}

bool SkyValueMatches(const Vec3d& actual, const Vec3d& expected) noexcept {
    return SkyValueDifference(actual, expected) <=
           SkyValueAbsolute + SkyValueRelative * SkyValueMaximum(expected);
}

Vec3d SkyValueEncoded(const Vec3d& direction) noexcept {
    return direction * 0.5 + Vec3d(0.5, 0.5, 0.5);
}

// 광원에 수직인 단위 벡터다.
Vec3d SkyValueTangent(const Vec3d& direction) noexcept {
    const Vec3d up = math::Abs(direction.z) < 0.9 ? Vec3d(0.0, 0.0, 1.0) : Vec3d(1.0, 0.0, 0.0);
    return SkyValueUnit(up - direction * Dot(up, direction));
}

// 한 view의 CPU 참조다.
struct SkyValueReference {
    explicit SkyValueReference(Allocator& allocator) noexcept : luts(allocator) {
    }

    render::SkyAtmosphereViewData view;
    render::SkyAtmosphereLight lights[render::RenderAtmosphereLightCount];
    render::SkyAtmosphereLuts luts;
};

bool BuildSkyValueReference(const render::RenderSkyAtmosphereDesc& atmosphere, SkyValueFrame frame,
                            render::RenderPath path, bool aerialPerspective,
                            SkyValueReference& out) noexcept {
    auto made = render::MakeRenderView(MakeSkyValueView(frame, path));
    if (!made) {
        return false;
    }

    const render::RenderView& view = made.Value();
    const bool orthographic = view.projection == render::ViewProjection::Orthographic;
    out.view = render::ComputeSkyAtmosphereViewData(
        atmosphere, view.cameraLocation,
        render::SkyAtmosphereViewForward(view.viewToTranslatedWorld),
        orthographic ? 0.0 : view.nearPlane);
    if (orthographic) {
        render::SetSkyAtmosphereOrthographicView(view.clipToTranslatedWorld, out.view);
    }

    const render::RenderLightDesc sun = SkyValueSun(frame);
    const render::RenderLightDesc moon = SkyValueMoon(frame);
    out.lights[0] = render::MakeSkyAtmosphereLight(&sun);
    out.lights[1] = render::MakeSkyAtmosphereLight(&moon);
    return render::BuildSkyTransmittanceLut(atmosphere, out.luts.transmittance) &&
           render::BuildSkyMultiScatteringLut(atmosphere, out.luts.transmittance.View(),
                                              out.luts.multiScattering) &&
           render::BuildSkyViewLut(atmosphere, out.view, out.lights, out.luts, out.luts.skyView) &&
           (!aerialPerspective || render::BuildSkyAerialPerspectiveVolume(
                                      atmosphere, out.view, out.lights, view.clipToTranslatedWorld,
                                      out.luts, out.luts.aerialPerspective)
                                      .IsOk());
}

// 원반을 뺀 하늘 휘도와 원반만의 휘도다.
Vec3d SkyValueLuminance(const render::RenderSkyAtmosphereDesc& atmosphere,
                        const SkyValueReference& reference, const Vec3d& direction, double ndcX,
                        double ndcY, double cosHalfApex, bool disk) noexcept {
    render::SkyAtmosphereLight lights[render::RenderAtmosphereLightCount] = {reference.lights[0],
                                                                             reference.lights[1]};
    lights[1].diskLuminance = Vec3d();
    lights[0].cosHalfApex = cosHalfApex;
    lights[0].diskLuminance = Vec3d();
    const Vec3d sky =
        render::EvaluateSkyAtmospherePixel(atmosphere, reference.view, lights, reference.luts,
                                           direction, 0.0, Vec3d(), ndcX, ndcY)
            .luminance;
    if (!disk) {
        return sky;
    }

    lights[0].diskLuminance = reference.lights[0].diskLuminance;
    return render::EvaluateSkyAtmospherePixel(atmosphere, reference.view, lights, reference.luts,
                                              direction, 0.0, Vec3d(), ndcX, ndcY)
               .luminance -
           sky;
}

// 대기 광원 0·1의 지면 조도다.
Vec3d SkyValueGround(const render::RenderSkyAtmosphereDesc& atmosphere,
                     const render::RenderLightDesc& light) noexcept {
    return SkyValueProduct(light.color,
                           render::ComputeSkyTransmittanceAtGround(atmosphere, light.direction));
}

void CheckSkyValueCells(const Array<uint8>& image,
                        const render::RenderSkyAtmosphereDesc& atmosphere,
                        const SkyValueReference& reference, SkyValueSceneCheck check) noexcept {
    const render::RenderLightDesc sun = SkyValueSun(SkyValueFrame::Values);
    const render::RenderLightDesc moon = SkyValueMoon(SkyValueFrame::Values);
    const double plateFront = SkyValuePlateCenter - SkyValuePlateHalfDepth;
    const double diskCosine = math::Cos(SkyValueDiskDegrees * 0.5 * math::Pi<double> / 180.0);
    const auto illuminanceAt = [&](const render::RenderLightDesc& light,
                                   const Vec3d& world) noexcept {
        return SkyValueProduct(light.color, render::ComputeSkyAtmosphereTransmittance(
                                                atmosphere, reference.luts.transmittance.View(),
                                                world * SkyValueKmPerCm - atmosphere.planetCenterKm,
                                                light.direction));
    };

    for (int32 index = 0; index < static_cast<int32>(SkyValueCell::Count); ++index) {
        const int32 x = SkyValueCellCenter(index % SkyValueCells);
        const int32 y = SkyValueCellCenter(index / SkyValueCells);
        const double ndcX = SkyValueNdcX(x);
        const double ndcY = SkyValueNdcY(y);
        const Vec3d surface = SkyValueRay(x, y) * plateFront;
        const Vec3d far = surface * SkyValueFarScale;
        const SkyValueCell cell = static_cast<SkyValueCell>(index);
        Vec3d expected;
        switch (cell) {
        case SkyValueCell::AerialLuminance:
        case SkyValueCell::AerialTransmittance: {
            const Vec4d aerial = render::SampleSkyAerialPerspective(
                reference.view, reference.luts.aerialPerspective.View(), far, ndcX, ndcY,
                reference.view.aerialPerspectiveStartDepthKm,
                render::SkyAerialPerspectiveNearFadeInvKm);
            expected = cell == SkyValueCell::AerialLuminance ? Vec3d(aerial.x, aerial.y, aerial.z)
                                                             : Vec3d(aerial.w, aerial.w, aerial.w);
            break;
        }
        case SkyValueCell::LightFar:
            expected = illuminanceAt(sun, far);
            break;
        case SkyValueCell::Disk:
            expected = SkyValueLuminance(atmosphere, reference, SkyValueUnit(SkyValueRay(x, y)),
                                         ndcX, ndcY, diskCosine, true);
            break;
        case SkyValueCell::ViewLuminance:
            expected = SkyValueLuminance(atmosphere, reference, SkyValueLookup, ndcX, ndcY,
                                         reference.lights[0].cosHalfApex, false);
            break;
        case SkyValueCell::DistantLight:
            expected = render::ComputeSkyDistantLight(atmosphere, reference.lights, reference.luts);
            break;
        case SkyValueCell::Environment:
            expected = SkyValueProduct(SkyValueLowerHemisphere, SkyValueSkyLightColor);
            break;
        case SkyValueCell::LightNear:
            expected = illuminanceAt(moon, surface);
            break;
        case SkyValueCell::MainIlluminance:
        case SkyValueCell::MoonGround:
            expected = SkyValueGround(atmosphere, moon);
            break;
        case SkyValueCell::MainDirection:
        case SkyValueCell::MoonDirection:
            expected = SkyValueEncoded(moon.direction);
            break;
        case SkyValueCell::SunDirection:
            expected = SkyValueEncoded(sun.direction);
            break;
        case SkyValueCell::SunGround:
            expected = SkyValueGround(atmosphere, sun);
            break;
        case SkyValueCell::Constant:
        case SkyValueCell::Count:
            expected = Vec3d(SkyValueUnusedCell, SkyValueUnusedCell, SkyValueUnusedCell);
            break;
        }

        const Vec3d actual = SkyValuePixel(image, x, y);
        printf("    scene SV cell %d: (%.4f, %.4f, %.4f), reference (%.4f, %.4f, %.4f)\n", index,
               actual.x, actual.y, actual.z, expected.x, expected.y, expected.z);
        check(SkyValueMaximum(expected) > 0.0 && SkyValueMatches(actual, expected),
              SkyValueCellNames[index]);
    }

    // 재질이 준 지름이 해의 실제 지름보다 크다.
    const int32 cell = static_cast<int32>(SkyValueCell::Disk);
    const int32 x = SkyValueCellCenter(cell % SkyValueCells) + SkyValueDiskOffset;
    const int32 y = SkyValueCellCenter(cell / SkyValueCells);
    const Vec3d direction = SkyValueUnit(SkyValueRay(x, y));
    const Vec3d wide = SkyValueLuminance(atmosphere, reference, direction, SkyValueNdcX(x),
                                         SkyValueNdcY(y), diskCosine, true);
    const Vec3d own = SkyValueLuminance(atmosphere, reference, direction, SkyValueNdcX(x),
                                        SkyValueNdcY(y), reference.lights[0].cosHalfApex, true);
    check(SkyValueMaximum(own) <= 0.0 && SkyValueMaximum(wide) > SkyValueAbsolute &&
              SkyValueMatches(SkyValuePixel(image, x, y), wide),
          "scene SV light disk uses the diameter from the material");
}

void CheckSkyValueOrthographic(const Array<uint8>& image,
                               const render::RenderSkyAtmosphereDesc& atmosphere,
                               const SkyValueReference& reference,
                               SkyValueSceneCheck check) noexcept {
    const Vec3d direction = reference.view.orthographicDirection;
    uint32 mismatched = 0;
    Vec3d lowest;
    Vec3d highest;
    for (int32 y = 0; y < SkyValueSceneSize.y; ++y) {
        const double ndcY = SkyValueNdcY(y);
        for (int32 x = 0; x < SkyValueSceneSize.x; x += SkyValueSceneSize.x - 1) {
            const double ndcX = SkyValueNdcX(x);
            const double cosine = reference.lights[0].cosHalfApex;
            const Vec3d expected =
                SkyValueLuminance(atmosphere, reference, direction, ndcX, ndcY, cosine, false) +
                SkyValueLuminance(atmosphere, reference, direction, ndcX, ndcY, cosine, true);
            const Vec3d actual = SkyValuePixel(image, x, y);
            if (!SkyValueMatches(actual, expected)) {
                ++mismatched;
                if (mismatched == 1) {
                    printf("    scene SV orthographic pixel (%d, %d): (%.4f, %.4f, %.4f), "
                           "reference (%.4f, %.4f, %.4f)\n",
                           x, y, actual.x, actual.y, actual.z, expected.x, expected.y, expected.z);
                }
            }

            highest = y == 0 ? actual : highest;
            lowest = actual;
        }
    }

    printf("    scene SV orthographic sky: top (%.2f, %.2f, %.2f), bottom (%.2f, %.2f, %.2f)\n",
           highest.x, highest.y, highest.z, lowest.x, lowest.y, lowest.z);
    check(mismatched == 0, "scene SV orthographic sky matches the reference in every row");
    // 위쪽 화소는 높은 곳에서 보므로 원반이 더 밝다.
    check(highest.z > lowest.z * (1.0 + SkyValueMinimumColorChange),
          "scene SV orthographic rays start at their own height");
}

// 대기 밖 카메라는 sky view LUT 대신 화소마다 ray march한다.
void CheckSkyValueOutside(const Array<uint8>& image,
                          const render::RenderSkyAtmosphereDesc& atmosphere,
                          const SkyValueReference& reference, const Mat4d& clipToTranslatedWorld,
                          SkyValueSceneCheck check) noexcept {
    uint32 mismatched = 0;
    double brightest = 0.0;
    for (int32 y = 0; y < SkyValueSceneSize.y; ++y) {
        const double ndcY = SkyValueNdcY(y);
        for (int32 x = 0; x < SkyValueSceneSize.x; ++x) {
            const double ndcX = SkyValueNdcX(x);
            const Vec4d far = clipToTranslatedWorld.TransformVector4(Vec4d(ndcX, ndcY, 1.0, 1.0));
            const Vec3d direction = SkyValueUnit(Vec3d(far.x, far.y, far.z) / far.w);
            const Vec3d expected = SkyValueLuminance(atmosphere, reference, direction, ndcX, ndcY,
                                                     reference.lights[0].cosHalfApex, false);
            const Vec3d actual = SkyValuePixel(image, x, y);
            brightest = math::Max(brightest, SkyValueMaximum(expected));
            if (!SkyValueMatches(actual, expected)) {
                ++mismatched;
                if (mismatched == 1) {
                    printf("    scene SV outside pixel (%d, %d): (%.4f, %.4f, %.4f), reference "
                           "(%.4f, %.4f, %.4f)\n",
                           x, y, actual.x, actual.y, actual.z, expected.x, expected.y, expected.z);
                }
            }
        }
    }

    const int32 center = SkyValueSceneSize.x / 2;
    const double space = SkyValueMaximum(SkyValuePixel(image, center, 0));
    const double ground = SkyValueMaximum(SkyValuePixel(image, center, SkyValueSceneSize.y - 1));
    const double pixels = static_cast<double>(SkyValueSceneSize.x) * SkyValueSceneSize.y;
    printf("    scene SV outside the atmosphere: %u pixels differ, space %.5f, ground %.4f, "
           "brightest %.4f\n",
           mismatched, space, ground, brightest);
    check(mismatched <= SkyValueOutsideEdgeFraction * pixels,
          "scene SV sky seen from outside the atmosphere matches the reference");
    check(space <= SkyValueSpaceLuminance && ground > SkyValueAbsolute,
          "scene SV sees space, the limb and the ground from outside the atmosphere");
}

void CheckSkyValueRoof(const SkyValueSceneImages& images, SkyValueSceneCheck check) noexcept {
    const Array<uint8>& plain = images.frames[static_cast<usize>(SkyValueFrame::RoofWithoutShadow)];
    const Array<uint8>& shadowed = images.frames[static_cast<usize>(SkyValueFrame::RoofShadow)];
    double darkest = 0.0;
    double brightest = 0.0;
    double sky = 1.0;
    for (int32 y = SkyValueHorizonFirstRow; y <= SkyValueHorizonLastRow; ++y) {
        for (int32 x = 0; x < SkyValueSceneSize.x; ++x) {
            const Vec3d before = SkyValuePixel(plain, x, y);
            const Vec3d after = SkyValuePixel(shadowed, x, y);
            const double change = (after.z - before.z) / math::Max(before.z, SkyValueAbsolute);
            darkest = math::Max(darkest, -change);
            brightest = math::Max(brightest, change);
            sky = math::Min(sky, before.z);
        }
    }

    printf("    scene SV roof shadow: darkest %.4f, brightest %.4f, sky %.4f\n", darkest, brightest,
           sky);
    check(sky > SkyValueAbsolute, "scene SV sky is visible under the roof");
    check(darkest > SkyValueMinimumShadow && darkest < 1.0,
          "scene SV roof shadow darkens the atmosphere");
    check(brightest < SkyValueBrighterTolerance,
          "scene SV roof shadow does not brighten the atmosphere");
}

void CheckSkyValueColor(const SkyValueSceneImages& images,
                        const render::RenderSkyAtmosphereDesc& atmosphere,
                        SkyValueSceneCheck check) noexcept {
    const int32 center = SkyValueSceneSize.x / 2;
    const Vec3d emissive(SkyValueLitEmissive, SkyValueLitEmissive, SkyValueLitEmissive);
    const Vec3d ground =
        SkyValuePixel(images.frames[static_cast<usize>(SkyValueFrame::GroundColor)], center,
                      center) -
        emissive;
    const Vec3d pixel = SkyValuePixel(images.frames[static_cast<usize>(SkyValueFrame::PixelColor)],
                                      center, center) -
                        emissive;
    const render::RenderLightDesc sun = SkyValueSun(SkyValueFrame::PixelColor);
    const Vec3d camera(0.0, 0.0, SkyValueHighAltitude);
    shader::ShaderFloat4 record[render::AtmosphereTransmittanceRecordFloat4Count];
    render::PackAtmosphereTransmittanceRecord(atmosphere, sun.color, camera, record);
    const Vec3d expected = render::EvaluateAtmosphereTransmittanceRecord(
        record, SkyValueRay(center, center) * (SkyValuePlateCenter - SkyValuePlateHalfDepth),
        sun.direction);
    // 표면 반사율은 두 프레임이 같아 (화소별 ÷ 지면) 비율만 남는다.
    const Vec3d groundLight = SkyValueGround(atmosphere, sun);
    const Vec3d expectedPixel(ground.x * expected.x / groundLight.x,
                              ground.y * expected.y / groundLight.y,
                              ground.z * expected.z / groundLight.z);
    printf("    scene SV high plate: ground color (%.4f, %.4f, %.4f), pixel color (%.4f, %.4f, "
           "%.4f), reference (%.4f, %.4f, %.4f)\n",
           ground.x, ground.y, ground.z, pixel.x, pixel.y, pixel.z, expectedPixel.x,
           expectedPixel.y, expectedPixel.z);
    check(ground.z > SkyValueAbsolute && pixel.z > ground.z * (1.0 + SkyValueMinimumColorChange) &&
              SkyValueDifference(pixel, expectedPixel) <=
                  SkyValueColorRatioTolerance * SkyValueMaximum(expectedPixel),
          "scene SV per-pixel transmittance follows the altitude of the surface");
}

} // namespace

render::ViewDesc MakeSkyValueView(SkyValueFrame frame, render::RenderPath path) noexcept {
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.renderSize = SkyValueSceneSize;
    view.bufferSize = SkyValueSceneSize;
    view.renderPath = path;
    view.realtimeUpdate = true;
    view.motionBlur = false;
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = 0.0f;
    view.post.screenSpaceReflectionIntensity = 0.0f;
    view.post.exposureMethod = render::AutoExposureMethod::Manual;
    view.post.applyPhysicalCameraExposure = false;
    if (frame == SkyValueFrame::Orthographic) {
        view.projection = render::ViewProjection::Orthographic;
        view.orthoWidth = SkyValueOrthoWidth;
        view.cameraRotation = Rotator<double>(SkyValueOrthoPitch, 0.0, 0.0);
    }

    if (frame == SkyValueFrame::GroundColor || frame == SkyValueFrame::PixelColor) {
        view.cameraLocation = Vec3d(0.0, 0.0, SkyValueHighAltitude);
    }

    if (frame == SkyValueFrame::OutsideAtmosphere) {
        view.cameraLocation = Vec3d(0.0, 0.0, SkyValueOutsideAltitude);
        view.cameraRotation = Rotator<double>(SkyValueOutsidePitch, 0.0, 0.0);
        view.horizontalFov = SkyValueOutsideFov * math::Pi<double> / 180.0;
    }

    return view;
}

Mat4d SkyValueTransform(SkyValueObject object) noexcept {
    Vec3d scale(2.0 * SkyValuePlateHalfDepth / SkyValueCubeSide, 30.0, 30.0);
    Vec3d center(SkyValuePlateCenter, 0.0, 0.0);
    if (object == SkyValueObject::Roof) {
        scale = Vec3d(SkyValueRoofSide / SkyValueCubeSide, SkyValueRoofSide / SkyValueCubeSide,
                      SkyValueRoofThickness / SkyValueCubeSide);
        center = Vec3d(SkyValueRoofSide * 0.25, 0.0, SkyValueRoofHeight);
    }

    if (object == SkyValueObject::LitPlate) {
        center.z = SkyValueHighAltitude;
    }

    return Mat4d::Scale(scale) * Mat4d::Translation(center);
}

uint32 SkyValueInstanceFlags(SkyValueObject object, SkyValueFrame frame) noexcept {
    const bool roofFrame =
        frame == SkyValueFrame::RoofWithoutShadow || frame == SkyValueFrame::RoofShadow;
    const bool colorFrame =
        frame == SkyValueFrame::GroundColor || frame == SkyValueFrame::PixelColor;
    switch (object) {
    case SkyValueObject::ValuePlate:
        return frame == SkyValueFrame::Values ? render::RenderInstanceVisible : 0u;
    case SkyValueObject::Roof:
        return roofFrame ? render::RenderInstanceVisible | render::RenderInstanceCastShadow : 0u;
    case SkyValueObject::LitPlate:
    case SkyValueObject::Count:
        break;
    }

    return colorFrame ? render::RenderInstanceVisible : 0u;
}

render::RenderLightDesc SkyValueSun(SkyValueFrame frame) noexcept {
    render::RenderLightDesc sun;
    sun.kind = render::RenderLightKind::Directional;
    sun.color = SkyValueSunColor;
    sun.sourceRadius = SkyValueSunRadius;
    sun.atmosphereSunLightIndex = 0;
    switch (frame) {
    case SkyValueFrame::Values: {
        // 원반 칸 가운데로 해가 보인다.
        const int32 cell = static_cast<int32>(SkyValueCell::Disk);
        sun.direction = SkyValueUnit(SkyValueRay(SkyValueCellCenter(cell % SkyValueCells),
                                                 SkyValueCellCenter(cell / SkyValueCells)));
        break;
    }
    case SkyValueFrame::Orthographic: {
        const double pitch = SkyValueOrthoPitch * math::Pi<double> / 180.0;
        sun.direction = Vec3d(math::Cos(pitch), 0.0, math::Sin(pitch));
        break;
    }
    case SkyValueFrame::RoofWithoutShadow:
    case SkyValueFrame::RoofShadow:
        sun.direction = SkyValueUnit(Vec3d(0.1, 0.0, 1.0));
        sun.castShadows = true;
        sun.dynamicShadowCascades = 1;
        sun.dynamicShadowDistance = SkyValueShadowDistance;
        sun.castShadowsOnAtmosphere = frame == SkyValueFrame::RoofShadow;
        break;
    case SkyValueFrame::GroundColor:
    case SkyValueFrame::PixelColor:
    case SkyValueFrame::Count:
        // 해가 카메라 뒤 낮은 곳에 있다.
        sun.direction = SkyValueUnit(Vec3d(-1.0, 0.1, 0.1));
        sun.perPixelAtmosphereTransmittance = frame == SkyValueFrame::PixelColor;
        break;
    case SkyValueFrame::OutsideAtmosphere:
        // 화면 밖 위쪽이라 원반은 안 보이고 지면과 테가 밝다.
        sun.direction = SkyValueUnit(Vec3d(0.3, 0.5, 0.6));
        break;
    }

    sun.tangent = SkyValueTangent(sun.direction);
    return sun;
}

render::RenderLightDesc SkyValueMoon(SkyValueFrame frame) noexcept {
    render::RenderLightDesc moon;
    moon.kind = render::RenderLightKind::Directional;
    // 값 프레임 밖에서는 빛을 내지 않는다.
    moon.color = frame == SkyValueFrame::Values ? SkyValueMoonColor : Vec3d();
    moon.direction = SkyValueUnit(Vec3d(-0.3, -0.5, 0.8));
    moon.tangent = SkyValueTangent(moon.direction);
    moon.atmosphereSunLightIndex = 1;
    // 우선순위가 높아 주 방향 광원이다.
    moon.forwardShadingPriority = 1;
    return moon;
}

render::RenderSkyLightDesc SkyValueSkyLight(SkyValueFrame frame) noexcept {
    render::RenderSkyLightDesc sky;
    sky.present = frame == SkyValueFrame::Values;
    sky.realTimeCapture = true;
    sky.color = SkyValueSkyLightColor;
    sky.lowerHemisphereIsBlack = true;
    sky.lowerHemisphereColor = SkyValueLowerHemisphere;
    sky.cubemapResolution = 32;
    return sky;
}

void CheckSkyValueScene(const SkyValueSceneImages& images,
                        const render::RenderSkyAtmosphereDesc& atmosphere, render::RenderPath path,
                        Allocator& allocator, SkyValueSceneCheck check) noexcept {
    SkyValueReference values(allocator);
    SkyValueReference orthographic(allocator);
    SkyValueReference outside(allocator);
    const auto outsideView =
        render::MakeRenderView(MakeSkyValueView(SkyValueFrame::OutsideAtmosphere, path));
    const bool built =
        BuildSkyValueReference(atmosphere, SkyValueFrame::Values, path, true, values) &&
        BuildSkyValueReference(atmosphere, SkyValueFrame::Orthographic, path, false,
                               orthographic) &&
        BuildSkyValueReference(atmosphere, SkyValueFrame::OutsideAtmosphere, path, false,
                               outside) &&
        outsideView.IsOk();
    check(built, "scene SV builds its reference tables");
    if (!built) {
        return;
    }

    CheckSkyValueCells(images.frames[static_cast<usize>(SkyValueFrame::Values)], atmosphere, values,
                       check);
    CheckSkyValueOrthographic(images.frames[static_cast<usize>(SkyValueFrame::Orthographic)],
                              atmosphere, orthographic, check);
    CheckSkyValueRoof(images, check);
    CheckSkyValueColor(images, atmosphere, check);
    CheckSkyValueOutside(images.frames[static_cast<usize>(SkyValueFrame::OutsideAtmosphere)],
                         atmosphere, outside, outsideView.Value().clipToTranslatedWorld, check);
}

} // namespace sandbox
