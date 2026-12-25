#include "MaterialSceneLayered.h"

#include "MaterialSceneMsaa.h"

#include <Core/Math/MathUtility.h>
#include <Renderer/GBufferEncoding.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;

// 앞면이 카메라를 보는 상자들의 앞면 거리와 반변(cm)이다.
constexpr double BoxDistance = 300.0;
constexpr double BoxHalf = 28.0;
constexpr double BoxSpacingY = 120.0;
constexpr double BoxSpacingZ = 90.0;
constexpr double BoxTopZ = 200.0;
constexpr uint32 BoxColumns = 3;
constexpr double WallDistance = 320.0;
constexpr double WallCenterZ = -140.0;
constexpr Vec3d WallHalf(10.0, 280.0, 100.0);
constexpr double DecalSpacingY = 180.0;
constexpr double DecalHalf = 50.0;
constexpr double DecalHalfDepth = 30.0;
constexpr double CubeMeshHalf = 50.0;

// M_LayerMix의 가로 비율(B)과 M_LayerCoat의 겉층 coverage(B)다.
constexpr double MixForeground = 0.25;
constexpr double CoatCoverage = 0.4;
// M_LayerTiltMix의 가로 비율(M_LayerTiltB)이다.
constexpr double TiltForeground = 0.5;

// 자리를 이 비율만큼 안으로 줄여 읽는다(가장자리 화소는 두 면이 섞이지 않지만 상자 옆면이 든다).
constexpr double RegionInset = 0.85;
// 평균 상대 오차와 화소 하나의 상대 오차 한도다. GBuffer는 색을 8 bit sRGB로 저장하고 다층 저장은
// 그 앞에 한 번 더 양자화한다.
constexpr double MeanTolerance = 0.03;
constexpr double PixelTolerance = 0.12;
// Eye의 F0는 다층 저장에서 0.028로 고정이고 GBuffer 저장은 머티리얼의 specular다(LSD16).
constexpr double EyeMeanTolerance = 0.08;
constexpr double EyePixelTolerance = 0.3;
// 어두운 자리의 상대 오차가 커지지 않게 하는 바닥 값이다.
constexpr double BrightnessFloor = 0.02;
// 자리마다 최소 밝기와, A와 B 벽이 서로 다른 정도의 하한이다.
constexpr double MinimumBrightness = 0.01;
constexpr double MinimumContrast = 0.2;
// GBuffer C 알파의 간접 조도는 8 bit log2라 한 칸이 4.4 %이고 dither가 반 칸을 더한다.
constexpr double IrradianceMeanTolerance = 0.03;
constexpr double IrradiancePixelTolerance = 0.1;

// Baked의 광원 색이다. 채널을 갈라 두어 광원마다의 몫을 따로 볼 수 있다. 채널 번호는 장면 LM의 정적
// 그림자 texel을 따른다: 2는 중간 값이고 1은 완전히 가려졌다.
constexpr Vec3d BakedSunColor(4.0, 0.0, 0.0);
constexpr Vec3d BakedPointColor(0.0, 0.0, 140000.0);
constexpr int32 BakedSunChannel = 2;
constexpr int32 BakedPointChannel = 1;
// 가려진 point가 더하는 색의 한도와, 가려지지 않은 광원이 적어도 더해야 하는 색의 비율이다.
constexpr double OccludedTolerance = 0.01;
constexpr double MinimumLightShare = 0.1;

struct Region {
    const char* name;
    double distance;
    double y;
    double z;
    double halfY;
    double halfZ;
};

struct Difference {
    double mean = 0.0;
    double worst = 0.0;
    double brightness = 0.0;
    uint32 pixels = 0;
};

const char* BoxName(LayeredSceneBox box) noexcept {
    switch (box) {
    case LayeredSceneBox::DefaultLit:
        return "DefaultLit";
    case LayeredSceneBox::Unlit:
        return "Unlit";
    case LayeredSceneBox::Subsurface:
        return "Subsurface";
    case LayeredSceneBox::ClearCoat:
        return "ClearCoat";
    case LayeredSceneBox::Cloth:
        return "Cloth";
    case LayeredSceneBox::TwoSidedFoliage:
        return "TwoSidedFoliage";
    case LayeredSceneBox::Eye:
        return "Eye";
    case LayeredSceneBox::Hair:
        return "Hair";
    case LayeredSceneBox::SubsurfaceProfile:
        return "SubsurfaceProfile";
    case LayeredSceneBox::ClothUnbaked:
        return "Cloth without a lightmap";
    default:
        return "";
    }
}

Vec3d BoxFront(LayeredSceneBox box) noexcept {
    // 격자 밖, 맨 윗줄의 오른쪽이다.
    if (box == LayeredSceneBox::ClothUnbaked) {
        return Vec3d(BoxDistance, 2.0 * BoxSpacingY, BoxTopZ);
    }

    const uint32 index = static_cast<uint32>(box);
    const double column = static_cast<double>(index % BoxColumns) - 1.0;
    const double row = static_cast<double>(index / BoxColumns);
    return Vec3d(BoxDistance, column * BoxSpacingY, BoxTopZ - row * BoxSpacingZ);
}

double DecalY(LayeredSceneDecal decal) noexcept {
    return (static_cast<double>(static_cast<uint32>(decal)) - 1.0) * DecalSpacingY;
}

Region BoxRegion(LayeredSceneBox box) noexcept {
    const Vec3d front = BoxFront(box);
    return Region{BoxName(box), front.x, front.y, front.z, BoxHalf, BoxHalf};
}

// 벽의 자리다: decal 셋과 decal이 없는 사이 하나다.
constexpr uint32 WallRegionCount = LayeredSceneDecalCount + 1;

Region WallRegion(uint32 index) noexcept {
    const char* const names[LayeredSceneDecalCount] = {"base color decal", "normal decal",
                                                       "emissive decal"};
    if (index < LayeredSceneDecalCount) {
        return Region{names[index], WallDistance, DecalY(static_cast<LayeredSceneDecal>(index)),
                      WallCenterZ,  DecalHalf,    DecalHalf};
    }

    // decal 사이의 빈 띠다.
    const double gap = (DecalSpacingY - DecalHalf * 2.0) * 0.5;
    return Region{"bare wall", WallDistance, DecalSpacingY * 0.5, WallCenterZ, gap, WallHalf.z};
}

// region 안 화소마다 expected(texel)와 actual(texel)의 상대 오차다. 채널마다 재고 큰 쪽의 밝기로
// 나눈다.
template <typename Actual, typename Expected>
Difference CompareRegion(const Region& region, const Actual& actual,
                         const Expected& expected) noexcept {
    const double half = LayeredSceneSize.x * 0.5;
    const double scale = half / region.distance;
    const int32 left =
        static_cast<int32>(math::Ceil(half + (region.y - region.halfY * RegionInset) * scale));
    const int32 right =
        static_cast<int32>(math::Floor(half + (region.y + region.halfY * RegionInset) * scale));
    const int32 top =
        static_cast<int32>(math::Ceil(half - (region.z + region.halfZ * RegionInset) * scale));
    const int32 bottom =
        static_cast<int32>(math::Floor(half - (region.z - region.halfZ * RegionInset) * scale));
    Difference result;
    for (int32 row = top; row < bottom; ++row) {
        for (int32 column = left; column < right; ++column) {
            const usize texel = static_cast<usize>(row) * static_cast<usize>(LayeredSceneSize.x) +
                                static_cast<usize>(column);
            const LinearColor got = actual(texel);
            const LinearColor want = expected(texel);
            const double gotChannels[] = {got.r, got.g, got.b};
            const double wantChannels[] = {want.r, want.g, want.b};
            double peak = BrightnessFloor;
            double error = 0.0;
            for (uint32 channel = 0; channel < 3; ++channel) {
                peak = math::Max(peak, math::Max(gotChannels[channel], wantChannels[channel]));
                error = math::Max(error, math::Abs(gotChannels[channel] - wantChannels[channel]));
            }

            const double relative = error / peak;
            result.mean += relative;
            // NaN도 실패로 남도록 뒤집어 비교한다.
            result.worst = relative <= result.worst ? result.worst : relative;
            result.brightness += math::Max(want.r, math::Max(want.g, want.b));
            ++result.pixels;
        }
    }

    if (result.pixels != 0) {
        result.mean /= result.pixels;
        result.brightness /= result.pixels;
    }

    return result;
}

void Expect(const char* what, const Region& region, const Difference& difference,
            double meanTolerance, double pixelTolerance, LayeredSceneCheck check) noexcept {
    const bool ok = difference.pixels != 0 && difference.mean <= meanTolerance &&
                    difference.worst <= pixelTolerance &&
                    difference.brightness >= MinimumBrightness;
    printf("    scene LS %s, %s: mean difference %.4f, worst %.4f, brightness %.4f, %u pixels\n",
           what, region.name, difference.mean, difference.worst, difference.brightness,
           difference.pixels);
    char text[192];
    snprintf(text, sizeof(text), "scene LS %s matches at the %s", what, region.name);
    check(ok, text);
}

} // namespace

render::ViewDesc MakeLayeredSceneView() noexcept {
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.renderSize = LayeredSceneSize;
    view.bufferSize = LayeredSceneSize;
    view.renderPath = render::RenderPath::Deferred;
    view.realtimeUpdate = true;
    view.motionBlur = false;
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = 0.0f;
    view.post.screenSpaceReflectionIntensity = 0.0f;
    view.post.exposureMethod = render::AutoExposureMethod::Manual;
    view.post.applyPhysicalCameraExposure = false;
    return view;
}

render::RenderLightDesc LayeredSceneLight(uint32 index, LayeredSceneLighting lighting) noexcept {
    const bool baked = lighting == LayeredSceneLighting::Baked;
    render::RenderLightDesc desc;
    desc.castShadows = baked;
    if (baked) {
        desc.mobility = render::RenderLightMobility::Stationary;
        desc.castStaticShadows = true;
        desc.precomputedValid = true;
        desc.shadowMapChannel = index == 0 ? BakedSunChannel : BakedPointChannel;
    }

    if (index == 0) {
        desc.kind = render::RenderLightKind::Directional;
        desc.direction = Vec3d(-1.0, -0.4, 0.6).TryNormalize().Value();
        desc.tangent =
            (Vec3d(0.0, 0.0, 1.0) - desc.direction * Dot(Vec3d(0.0, 0.0, 1.0), desc.direction))
                .TryNormalize()
                .Value();
        desc.color = baked ? BakedSunColor : Vec3d(2.0, 1.9, 1.7);
        return desc;
    }

    desc.position = Vec3d(120.0, 60.0, -60.0);
    desc.attenuationRadius = 2000.0;
    desc.sourceRadius = 3.0f;
    desc.color = baked ? BakedPointColor : Vec3d(60000.0, 65000.0, 70000.0);
    return desc;
}

render::RenderLightDesc LayeredSceneVisiblePoint(LayeredSceneLighting lighting) noexcept {
    render::RenderLightDesc desc = LayeredSceneLight(LayeredScenePointLight, lighting);
    if (lighting == LayeredSceneLighting::Baked) {
        desc.shadowMapChannel = BakedSunChannel;
    }

    return desc;
}

Mat4d LayeredSceneBoxTransform(LayeredSceneBox box) noexcept {
    return Mat4d::Scale(Vec3d(BoxHalf, BoxHalf, BoxHalf) * (1.0 / CubeMeshHalf)) *
           Mat4d::Translation(BoxFront(box) + Vec3d(BoxHalf, 0.0, 0.0));
}

Mat4d LayeredSceneWallTransform() noexcept {
    return Mat4d::Scale(WallHalf * (1.0 / CubeMeshHalf)) *
           Mat4d::Translation(Vec3d(WallDistance + WallHalf.x, 0.0, WallCenterZ));
}

Mat4d LayeredSceneDecalTransform(LayeredSceneDecal decal) noexcept {
    return Mat4d::Scale(Vec3d(DecalHalfDepth, DecalHalf, DecalHalf)) *
           Mat4d::Translation(Vec3d(WallDistance, DecalY(decal), WallCenterZ));
}

namespace {

const Array<uint8>& ImageOf(const Array<Array<uint8>>& images, LayeredSceneWall wall) noexcept {
    return images[static_cast<uint32>(wall)];
}

// GBuffer C 알파에 담긴 간접 조도다. 비교에 쓰기 쉽게 세 채널에 같은 값을 둔다.
LinearColor SceneIrradiance(const Array<uint8>& gbufferC, usize texel, float preExposure) noexcept {
    constexpr float UnormScale = 1.0f / 255.0f;
    const float value = render::DecodeGBufferIrradiance(
        static_cast<float>(gbufferC[texel * 4 + 3]) * UnormScale, preExposure);
    return LinearColor(value, value, value, 1.0f);
}

LinearColor Mix(const LinearColor& a, const LinearColor& b, double weightB) noexcept {
    const float share = static_cast<float>(weightB);
    return LinearColor(a.r + (b.r - a.r) * share, a.g + (b.g - a.g) * share,
                       a.b + (b.b - a.b) * share, 1.0f);
}

// 같은 자리의 간접 조도가 expected(texel)와 같은가다.
template <typename Expected>
void ExpectIrradiance(const char* what, const Region& region, const Array<uint8>& gbufferC,
                      float preExposure, const Expected& expected,
                      LayeredSceneCheck check) noexcept {
    const Difference difference = CompareRegion(
        region,
        [&gbufferC, preExposure](usize texel) noexcept {
            return SceneIrradiance(gbufferC, texel, preExposure);
        },
        expected);
    Expect(what, region, difference, IrradianceMeanTolerance, IrradiancePixelTolerance, check);
}

// 구운 장면에만 있는 관계다: 정적 그림자가 광원마다 자기 채널로 들어가고, 간접 조도가 두 저장에서
// 같으며 closure가 여럿이면 무게 평균이다.
void CheckBakedLayeredScene(const LayeredSceneImages& gbuffer, const LayeredSceneImages& layered,
                            LayeredSceneCheck check) noexcept {
    check(gbuffer.readsStaticShadows == layered.readsStaticShadows,
          "scene LS reads static shadows with both storages");
    const Region bare = WallRegion(LayeredSceneDecalCount);
    if (layered.readsStaticShadows) {
        double sun = 1.0;
        double point = 0.0;
        double visiblePoint = 1.0;
        const Array<uint8>& lit = ImageOf(layered.sceneColor, LayeredSceneWall::SlabA);
        const Array<uint8>& unlit = ImageOf(layered.sceneColor, LayeredSceneWall::SlabASky);
        const Array<uint8>& pointLit = ImageOf(layered.sceneColor, LayeredSceneWall::SlabAPoint);
        const Difference difference = CompareRegion(
            bare,
            [&](usize texel) noexcept {
                const LinearColor with = MsaaSceneColor(lit, texel);
                const LinearColor without = MsaaSceneColor(unlit, texel);
                sun = math::Min(sun, static_cast<double>((with.r - without.r) / with.r));
                point = math::Max(point, static_cast<double>((with.b - without.b) / with.b));
                const LinearColor visible = MsaaSceneColor(pointLit, texel);
                visiblePoint = math::Min(visiblePoint,
                                         static_cast<double>((visible.b - without.b) / visible.b));
                return with;
            },
            [&unlit](usize texel) noexcept { return MsaaSceneColor(unlit, texel); });
        printf("    scene LS baked lights: the sun adds at least %.4f of the red channel, the "
               "occluded point light at most %.4f of the blue channel and the visible one at least "
               "%.4f, %u pixels\n",
               sun, point, visiblePoint, difference.pixels);
        check(difference.pixels != 0 && sun >= MinimumLightShare,
              "scene LS stationary sun lights the layered wall through its shadow channel");
        check(point <= OccludedTolerance,
              "scene LS stationary point light is occluded by its shadow channel");
        // 광원이 비추지 않아서 0인 것과 구별한다.
        check(difference.pixels != 0 && visiblePoint >= MinimumLightShare,
              "scene LS stationary point light reaches the wall through a visible channel");
    }

    const auto irradianceOf = [](const LayeredSceneImages& images, LayeredSceneWall wall) noexcept {
        return [&image = ImageOf(images.gbufferC, wall), preExposure = images.preExposure](
                   usize texel) noexcept { return SceneIrradiance(image, texel, preExposure); };
    };
    for (uint32 index = 0; index < LayeredSceneBoxCount; ++index) {
        // Unlit과 라이트맵이 없는 물체는 간접 조도가 없다.
        const LayeredSceneBox box = static_cast<LayeredSceneBox>(index);
        if (box != LayeredSceneBox::Unlit && box != LayeredSceneBox::ClothUnbaked) {
            ExpectIrradiance("baked irradiance of a shading model", BoxRegion(box),
                             ImageOf(layered.gbufferC, LayeredSceneWall::DefaultLit),
                             layered.preExposure,
                             irradianceOf(gbuffer, LayeredSceneWall::DefaultLit), check);
        }
    }

    const LayeredSceneWall singles[] = {LayeredSceneWall::SlabA, LayeredSceneWall::TiltA,
                                        LayeredSceneWall::TiltB, LayeredSceneWall::Profile,
                                        LayeredSceneWall::ProfileB};
    for (const LayeredSceneWall wall : singles) {
        ExpectIrradiance("baked irradiance of a slab", bare, ImageOf(layered.gbufferC, wall),
                         layered.preExposure, irradianceOf(gbuffer, wall), check);
    }

    const auto tiltA = irradianceOf(layered, LayeredSceneWall::TiltA);
    const auto tiltB = irradianceOf(layered, LayeredSceneWall::TiltB);
    check(CompareRegion(bare, tiltA, tiltB).mean >= MinimumContrast,
          "scene LS tilted slabs receive different baked irradiance");
    ExpectIrradiance(
        "baked irradiance of two mixed slabs", bare,
        ImageOf(layered.gbufferC, LayeredSceneWall::TiltMix), layered.preExposure,
        [&](usize texel) noexcept { return Mix(tiltA(texel), tiltB(texel), TiltForeground); },
        check);
}

} // namespace

void CheckLayeredScene(const LayeredSceneImages& gbuffer, const LayeredSceneImages& layered,
                       LayeredSceneLighting lighting, LayeredSceneCheck check) noexcept {
    const usize pixels =
        static_cast<usize>(LayeredSceneSize.x) * static_cast<usize>(LayeredSceneSize.y);
    const auto isReady = [&](const LayeredSceneImages& images) noexcept {
        bool ready = images.sceneColor.Size() == LayeredSceneWallCount &&
                     images.gbufferC.Size() == LayeredSceneWallCount;
        for (uint32 wall = 0; ready && wall < LayeredSceneWallCount; ++wall) {
            ready = images.sceneColor[wall].Size() == pixels * 8 &&
                    images.gbufferC[wall].Size() == pixels * 4;
        }

        return ready;
    };
    const bool ready = isReady(gbuffer) && isReady(layered);
    check(ready, "scene LS frames of both storages read back");
    if (!ready) {
        return;
    }

    const bool baked = lighting == LayeredSceneLighting::Baked;
    printf("    scene LS with %s lighting\n", baked ? "baked" : "dynamic");
    const auto colorOf = [](const LayeredSceneImages& images, LayeredSceneWall wall) noexcept {
        return [&image = ImageOf(images.sceneColor, wall)](usize texel) noexcept {
            return MsaaSceneColor(image, texel);
        };
    };

    // 셰이딩 모델 상자는 모든 프레임이 같은 장면이라 첫 프레임만 본다.
    for (uint32 index = 0; index < LayeredSceneBoxCount; ++index) {
        const LayeredSceneBox box = static_cast<LayeredSceneBox>(index);
        const Region region = BoxRegion(box);
        const bool eye = box == LayeredSceneBox::Eye;
        Expect("layered storage of a shading model", region,
               CompareRegion(region, colorOf(layered, LayeredSceneWall::DefaultLit),
                             colorOf(gbuffer, LayeredSceneWall::DefaultLit)),
               eye ? EyeMeanTolerance : MeanTolerance, eye ? EyePixelTolerance : PixelTolerance,
               check);
    }

    const auto slabA = colorOf(layered, LayeredSceneWall::SlabA);
    const auto slabB = colorOf(layered, LayeredSceneWall::SlabB);
    const auto tiltA = colorOf(layered, LayeredSceneWall::TiltA);
    const auto tiltB = colorOf(layered, LayeredSceneWall::TiltB);
    const auto profileA = colorOf(layered, LayeredSceneWall::Profile);
    const auto profileB = colorOf(layered, LayeredSceneWall::ProfileB);
    // 겉층 c가 불투명하면 아래층의 직접광은 (1 − c)², 하늘빛과 발광, 구운 확산은 1 − c가 남는다.
    const auto skyA = colorOf(layered, LayeredSceneWall::SlabASky);
    const auto coated = [&](usize texel) noexcept {
        return Mix(Mix(skyA(texel), slabA(texel), 1.0 - CoatCoverage), slabB(texel), CoatCoverage);
    };
    for (uint32 index = 0; index < WallRegionCount; ++index) {
        const Region region = WallRegion(index);
        const bool bare = index == LayeredSceneDecalCount;
        const struct {
            LayeredSceneWall wall;
            const char* name;
            bool everywhere;
        } singles[] = {
            {LayeredSceneWall::DefaultLit, "layered storage of a DefaultLit wall", true},
            {LayeredSceneWall::SlabA, "layered storage of a dielectric slab", true},
            {LayeredSceneWall::SlabB, "layered storage of a metal slab", true},
            {LayeredSceneWall::TiltA, "layered storage of a tilted slab", true},
            {LayeredSceneWall::TiltB, "layered storage of an oppositely tilted slab", true},
            // 산란이 decal 경계를 번지게 한다.
            {LayeredSceneWall::Profile, "layered storage of a scattering slab", false},
            {LayeredSceneWall::ProfileB, "layered storage of another scattering slab", false}};
        for (const auto& single : singles) {
            // GBuffer 저장의 decal은 base pass 뒤에 GBuffer를 바꾸므로 구운 확산에는 들어가지
            // 않는다. 다층 저장의 DBuffer decal은 들어간다.
            if (bare || (single.everywhere && !baked)) {
                Expect(single.name, region,
                       CompareRegion(region, colorOf(layered, single.wall),
                                     colorOf(gbuffer, single.wall)),
                       MeanTolerance, PixelTolerance, check);
            }
        }

        // 두 slab이 비슷해 보이면 아래 무게 합 비교가 아무것도 말하지 않는다(decal이 없는 자리).
        if (bare) {
            check(CompareRegion(region, slabA, slabB).mean >= MinimumContrast &&
                      CompareRegion(region, tiltA, tiltB).mean >= MinimumContrast &&
                      CompareRegion(region, profileA, profileB).mean >= MinimumContrast,
                  "scene LS slabs look different from each other");
            Expect("horizontal mix of two scattering slabs", region,
                   CompareRegion(region, colorOf(layered, LayeredSceneWall::ProfileMix),
                                 [&](usize texel) noexcept {
                                     return Mix(profileA(texel), profileB(texel), MixForeground);
                                 }),
                   MeanTolerance, PixelTolerance, check);
        }

        Expect("horizontal mix of two slabs", region,
               CompareRegion(region, colorOf(layered, LayeredSceneWall::Mix),
                             [&](usize texel) noexcept {
                                 return Mix(slabA(texel), slabB(texel), MixForeground);
                             }),
               MeanTolerance, PixelTolerance, check);
        Expect("horizontal mix of two tilted slabs", region,
               CompareRegion(region, colorOf(layered, LayeredSceneWall::TiltMix),
                             [&](usize texel) noexcept {
                                 return Mix(tiltA(texel), tiltB(texel), TiltForeground);
                             }),
               MeanTolerance, PixelTolerance, check);
        Expect("coat that covers part of the base", region,
               CompareRegion(region, colorOf(layered, LayeredSceneWall::Coat), coated),
               MeanTolerance, PixelTolerance, check);
    }

    if (baked) {
        CheckBakedLayeredScene(gbuffer, layered, check);
    }
}

} // namespace sandbox
