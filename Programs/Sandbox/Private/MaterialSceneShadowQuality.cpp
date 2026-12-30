#include "MaterialSceneShadowQuality.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Platform/PlatformMath.h>
#include <RenderData/SceneChangeList.h>
#include <stdio.h>

using namespace rocks;

namespace sandbox {

namespace {

constexpr double WallDistance = 1000.0;
constexpr double BoxDistance = 700.0;
constexpr double BoxSize = 200.0;
// 상자의 가로다. bounds 구(반지름 520 cm)가 그림자를 받는 벽까지 닿아야 자기 전용 그림자가 벽에
// 진다(53.3절 — 자기 전용은 그림자 상자 안에서만 받는다).
constexpr double BoxWidth = 1000.0;
// M_LitOccluded의 자체 발광이다.
constexpr double Emissive = 0.01;
constexpr double CubeSize = 100.0;
constexpr double SunShadowDistance = 1500.0;
// 벽 가운데(약 1.5 × 10⁶ cm²)에서 태양과 비슷한 밝기가 되는 세기다.
constexpr double SpotIntensity = 6.0e6;
// 빛이 45°로 내려가 상자 가운데(벽에서 300 cm)의 그림자는 벽의 z = −300 cm다.
constexpr double ShadowCenterZ = BoxDistance - WallDistance;
constexpr double PixelsPerCm = ShadowQualitySceneSize.x * 0.5 / WallDistance;
constexpr usize PixelChannels = 4;
constexpr double LitTolerance = 0.02;
// 그림자 폭의 오차 상한(화소)이다. CSM texel 하나가 약 두 화소다.
constexpr double WidthTolerance = 2.5;
// 가시도를 제곱하므로(26.7절) 선형인 경계가 그 폭의 1/6만큼 그림자를 넓힌다.
constexpr double SquaredEdgeGrowth = 1.0 / 6.0;
constexpr uint32 BakedFlags =
    render::RenderInstanceCastsStaticShadow | render::RenderInstanceBakedOccluder;
// 그림자 줄마다 재는 줄 수의 반이다.
constexpr int32 RowRadius = 6;

double Green(const Array<uint8>& image, int32 x, int32 y) noexcept {
    const uint16* halves = reinterpret_cast<const uint16*>(image.Data());
    const usize texel = static_cast<usize>(y) * static_cast<usize>(ShadowQualitySceneSize.x) +
                        static_cast<usize>(x);
    return static_cast<double>(
        platform::PlatformMath::HalfToFloat(halves[texel * PixelChannels + 1]));
}

// 그림자 없는 프레임에 대한, 광원이 비춘 색의 비다.
double Visibility(const Array<uint8>& image, const Array<uint8>& unshadowed, int32 x,
                  int32 y) noexcept {
    const double lit = Green(unshadowed, x, y) - Emissive;
    return lit > 0.0 ? (Green(image, x, y) - Emissive) / lit : -1.0;
}

// 한 프레임에서 굽기에 든 물체다.
struct BakedObjects {
    bool isBoxBaked = false;
    bool isWallBaked = false;
};

BakedObjects BakedObjectsOf(ShadowQualityFrame frame) noexcept {
    BakedObjects baked;
    baked.isBoxBaked = frame == ShadowQualityFrame::StationaryPreshadow ||
                       frame == ShadowQualityFrame::SpotBakedBox;
    baked.isWallBaked =
        frame == ShadowQualityFrame::StationaryObject || frame == ShadowQualityFrame::SpotMovingBox;
    return baked;
}

struct ShadowMeasure {
    // 그림자 줄의 평균 폭 Σ(1 − 가시도)(화소)와 줄마다 중간 값 화소 수의 평균이다.
    double width = 0.0;
    double partial = 0.0;
    // 그림자 한가운데의 가시도다.
    double center = 0.0;
    // 위쪽 벽(그림자 없는 곳)과 상자 앞면의 |1 − 가시도| 최댓값이다.
    double wallError = 0.0;
    double boxError = 0.0;
};

ShadowMeasure Measure(const Array<uint8>& image, const Array<uint8>& unshadowed) noexcept {
    ShadowMeasure result;
    const int32 middle = ShadowQualitySceneSize.x / 2;
    const int32 shadowRow = middle - static_cast<int32>(ShadowCenterZ * PixelsPerCm);
    result.center = Visibility(image, unshadowed, middle, shadowRow);
    for (int32 y = shadowRow - RowRadius; y <= shadowRow + RowRadius; ++y) {
        for (int32 x = 0; x < ShadowQualitySceneSize.x; ++x) {
            const double visibility = Visibility(image, unshadowed, x, y);
            result.width += 1.0 - visibility;
            result.partial +=
                visibility > LitTolerance && visibility < 1.0 - LitTolerance ? 1.0 : 0.0;
        }
    }

    constexpr double Rows = 2.0 * RowRadius + 1.0;
    result.width /= Rows;
    result.partial /= Rows;
    // 상자 앞면은 벽보다 가까워 화면에서 ±BoxSize/2 ÷ (BoxDistance − BoxSize/2)다. 가장자리 몇
    // 화소를 뺀다.
    const int32 boxPixels =
        static_cast<int32>(BoxSize * 0.5 / (BoxDistance - BoxSize * 0.5) * middle) - 3;
    for (int32 y = middle - boxPixels; y <= middle + boxPixels; ++y) {
        for (int32 x = middle - boxPixels; x <= middle + boxPixels; ++x) {
            result.boxError =
                math::Max(result.boxError, math::Abs(1.0 - Visibility(image, unshadowed, x, y)));
        }
    }

    for (int32 y = 0; y < middle - boxPixels - 6; ++y) {
        for (int32 x = 0; x < ShadowQualitySceneSize.x; ++x) {
            result.wallError =
                math::Max(result.wallError, math::Abs(1.0 - Visibility(image, unshadowed, x, y)));
        }
    }

    return result;
}

// image의 가시도가 first의 가시도 × second의 가시도와 다른 최댓값이다. 빛이 거의 닿지 않는 화소는
// 뺀다. second가 unshadowed면 first와 견주는 것이다.
double ProductDifference(const Array<uint8>& image, const Array<uint8>& first,
                         const Array<uint8>& second, const Array<uint8>& unshadowed) noexcept {
    constexpr double MinLit = 0.05;
    double difference = 0.0;
    for (int32 y = 0; y < ShadowQualitySceneSize.y; ++y) {
        for (int32 x = 0; x < ShadowQualitySceneSize.x; ++x) {
            if (Green(unshadowed, x, y) - Emissive >= MinLit) {
                const double expected =
                    Visibility(first, unshadowed, x, y) * Visibility(second, unshadowed, x, y);
                difference = math::Max(difference,
                                       math::Abs(Visibility(image, unshadowed, x, y) - expected));
            }
        }
    }

    return difference;
}

} // namespace

render::ViewDesc MakeShadowQualityView(render::RenderPath path) noexcept {
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.renderSize = ShadowQualitySceneSize;
    view.bufferSize = ShadowQualitySceneSize;
    view.renderPath = path;
    view.realtimeUpdate = true;
    view.motionBlur = false;
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = 0.0f;
    view.post.screenSpaceReflectionIntensity = 0.0f;
    view.post.exposureMethod = render::AutoExposureMethod::Manual;
    view.post.applyPhysicalCameraExposure = false;
    return view;
}

render::RenderLightDesc ShadowQualityLight(ShadowQualityFrame frame) noexcept {
    render::RenderLightDesc light;
    light.kind = render::RenderLightKind::Directional;
    light.direction = Vec3d(-1.0, 0.0, 1.0).TryNormalize().Value();
    light.tangent = Vec3d(0.0, 1.0, 0.0);
    light.color = Vec3d(3.0, 3.0, 3.0);
    light.castShadows = true;
    light.dynamicShadowDistance = SunShadowDistance;
    const BakedObjects baked = BakedObjectsOf(frame);
    if (baked.isBoxBaked || baked.isWallBaked) {
        light.mobility = render::RenderLightMobility::Stationary;
        light.castStaticShadows = true;
        light.precomputedValid = true;
        light.shadowMapChannel = 0;
        // CSM 없이 물체별 그림자만 남긴다.
        light.dynamicShadowDistance = 0.0;
    }

    if (static_cast<uint32>(frame) >= ShadowQualitySunFrameCount) {
        // 태양과 같이 45°로 내려가 상자 가운데의 그림자가 같은 자리에 진다.
        light.kind = render::RenderLightKind::Spot;
        light.position = Vec3d(0.0, 0.0, BoxDistance);
        light.color = Vec3d(SpotIntensity, SpotIntensity, SpotIntensity);
        light.attenuationRadius = 5000.0;
        light.cosOuterCone = 0.3f;
        light.invCosConeDifference = 10.0f;
    }

    return light;
}

Mat4d ShadowQualityBoxTransform() noexcept {
    const double scale = BoxSize / CubeSize;
    return Mat4d::Scale(Vec3d(scale, BoxWidth / CubeSize, scale)) *
           Mat4d::Translation(Vec3d(BoxDistance, 0.0, 0.0));
}

Mat4d ShadowQualityWallTransform() noexcept {
    constexpr double Thickness = 0.1;
    return Mat4d::Scale(Vec3d(Thickness, 25.0, 25.0)) *
           Mat4d::Translation(Vec3d(WallDistance + Thickness * CubeSize * 0.5, 0.0, 0.0));
}

uint32 ShadowQualityBoxFlags(ShadowQualityFrame frame) noexcept {
    uint32 flags = render::RenderInstanceVisible;
    if (frame != ShadowQualityFrame::SpotWallOnly) {
        flags |= render::RenderInstanceCastShadow;
    }

    if (frame == ShadowQualityFrame::Inset) {
        flags |= render::RenderInstanceCastInsetShadow;
    } else if (frame == ShadowQualityFrame::SelfOnly || frame == ShadowQualityFrame::SelfOnlyWall) {
        flags |= render::RenderInstanceSelfShadowOnly;
    }

    return BakedObjectsOf(frame).isBoxBaked ? flags | BakedFlags : flags;
}

uint32 ShadowQualityWallFlags(ShadowQualityFrame frame) noexcept {
    uint32 flags = render::RenderInstanceVisible;
    if (frame != ShadowQualityFrame::SpotBoxOnly) {
        flags |= render::RenderInstanceCastShadow;
    }

    if (frame == ShadowQualityFrame::SelfOnlyWall) {
        flags |= render::RenderInstanceSelfShadowOnly;
    }

    return BakedObjectsOf(frame).isWallBaked ? flags | BakedFlags : flags;
}

render::RendererSystemSettings ShadowQualitySettings(ShadowQualityFrame frame) noexcept {
    render::RendererSystemSettings settings;
    settings.shadows.csmMaxCascades = 1;
    settings.shadows.csmResolution = 256;
    // 화면이 작아 상자의 그림자가 해상도 fade에 걸리지 않게 낮춘다.
    settings.shadows.minResolution = 16;
    settings.shadows.fadeResolution = 32;
    // mask를 읽지 못하는 형식이 Stationary 태양에 쓰는 거리다.
    settings.shadows.unbuilt.distance = static_cast<float>(SunShadowDistance);
    switch (frame) {
    case ShadowQualityFrame::Quality0:
    case ShadowQualityFrame::SpotUnshadowed:
        settings.shadows.quality = 0;
        break;
    case ShadowQualityFrame::Quality1:
        settings.shadows.quality = 1;
        break;
    case ShadowQualityFrame::Quality2:
        settings.shadows.quality = 2;
        break;
    case ShadowQualityFrame::Quality3:
        settings.shadows.quality = 3;
        break;
    default:
        settings.shadows.quality = 5;
        break;
    }

    return settings;
}

void CheckShadowQualityScene(const Array<Array<uint8>>& images, bool readsStaticShadows,
                             ShadowQualityCheck check) noexcept {
    const Array<uint8>& unshadowed = images[static_cast<usize>(ShadowQualityFrame::Quality0)];
    ShadowMeasure measures[ShadowQualitySunFrameCount];
    double wallError = 0.0;
    double boxError = 0.0;
    for (uint32 frame = 1; frame < ShadowQualitySunFrameCount; ++frame) {
        const ShadowMeasure& measure = measures[frame] = Measure(images[frame], unshadowed);
        wallError = math::Max(wallError, measure.wallError);
        boxError = math::Max(boxError, measure.boxError);
        printf("    scene OS frame %u: width %.2f px, partial %.2f px, center %.4f, wall %.4f, box "
               "%.4f\n",
               frame, measure.width, measure.partial, measure.center, measure.wallError,
               measure.boxError);
    }

    const auto of = [&](ShadowQualityFrame frame) noexcept -> const ShadowMeasure& {
        return measures[static_cast<usize>(frame)];
    };
    check(wallError <= LitTolerance && boxError <= LitTolerance,
          "scene OS pixels outside the shadow stay fully lit in every frame");
    constexpr double ExpectedWidth = BoxWidth * PixelsPerCm;
    const auto hasShadow = [&](ShadowQualityFrame frame) noexcept {
        const ShadowMeasure& measure = of(frame);
        const double expected = ExpectedWidth + measure.partial * SquaredEdgeGrowth;
        return math::Abs(measure.width - expected) <= WidthTolerance &&
               math::Abs(measure.center) <= LitTolerance;
    };
    check(hasShadow(ShadowQualityFrame::Quality1) && hasShadow(ShadowQualityFrame::Quality2) &&
              hasShadow(ShadowQualityFrame::Quality3) && hasShadow(ShadowQualityFrame::Quality5),
          "scene OS every shadow quality draws the same shadow width");
    check(of(ShadowQualityFrame::Quality1).partial == 0.0 &&
              of(ShadowQualityFrame::Quality2).partial > 0.0 &&
              of(ShadowQualityFrame::Quality3).partial > of(ShadowQualityFrame::Quality2).partial &&
              of(ShadowQualityFrame::Quality5).partial > of(ShadowQualityFrame::Quality3).partial,
          "scene OS higher shadow quality has a wider soft edge");
    check(hasShadow(ShadowQualityFrame::Inset), "scene OS inset shadow falls on the wall");
    const double selfOnlyWidth = of(ShadowQualityFrame::SelfOnly).width;
    check(math::Abs(selfOnlyWidth) <= LitTolerance &&
              math::Abs(of(ShadowQualityFrame::SelfOnly).center - 1.0) <= LitTolerance,
          "scene OS self shadow only box leaves the wall lit");
    check(hasShadow(ShadowQualityFrame::SelfOnlyWall),
          "scene OS self shadow only wall receives the self shadow only box");
    check(hasShadow(ShadowQualityFrame::StationaryObject),
          "scene OS stationary sun casts the shadow of a movable box beyond its cascades");
    check(hasShadow(ShadowQualityFrame::StationaryPreshadow),
          "scene OS movable wall receives the shadow of a baked box beyond the cascades");

    const auto imageOf = [&](ShadowQualityFrame frame) noexcept -> const Array<uint8>& {
        return images[static_cast<usize>(frame)];
    };
    const Array<uint8>& spotUnshadowed = imageOf(ShadowQualityFrame::SpotUnshadowed);
    const Array<uint8>& spotWhole = imageOf(ShadowQualityFrame::SpotWhole);
    const Array<uint8>& boxOnly = imageOf(ShadowQualityFrame::SpotBoxOnly);
    const Array<uint8>& wallOnly = imageOf(ShadowQualityFrame::SpotWallOnly);
    const double spotCenter = Measure(spotWhole, spotUnshadowed).center;
    const double boxCenter = Measure(boxOnly, spotUnshadowed).center;
    const double wallCenter = Measure(wallOnly, spotUnshadowed).center;
    // mask를 읽지 못하면 구운 물체도 움직이는 물체와 함께 한 번에 거른다.
    const Array<uint8>& first = readsStaticShadows ? boxOnly : spotWhole;
    const Array<uint8>& second = readsStaticShadows ? wallOnly : spotUnshadowed;
    const double bakedBox =
        ProductDifference(imageOf(ShadowQualityFrame::SpotBakedBox), first, second, spotUnshadowed);
    const double movingBox = ProductDifference(imageOf(ShadowQualityFrame::SpotMovingBox), first,
                                               second, spotUnshadowed);
    printf("    scene OS spot: center %.4f (box only %.4f, wall only %.4f), baked box difference "
           "%.4f, moving box difference %.4f\n",
           spotCenter, boxCenter, wallCenter, bakedBox, movingBox);
    check(math::Abs(spotCenter) <= LitTolerance && math::Abs(boxCenter) <= LitTolerance,
          "scene OS spot shadow falls on the wall");
    // 벽이 스스로 가린 몫(약 0.1)은 남는다. 상자를 뺐는지만 본다.
    constexpr double MinimumWallLit = 0.5;
    check(wallCenter >= MinimumWallLit,
          "scene OS spot lights the wall when the box casts no shadow");
    check(bakedBox <= LitTolerance && movingBox <= LitTolerance,
          readsStaticShadows
              ? "scene OS stationary spot multiplies the box and wall shadows whichever is baked"
              : "scene OS stationary spot without baked masks shadows the box and the wall "
                "together");
}

} // namespace sandbox
