#include "MaterialSceneLayered.h"

#include "MaterialSceneMsaa.h"

#include <Core/Math/MathUtility.h>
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
    default:
        return "";
    }
}

Vec3d BoxFront(LayeredSceneBox box) noexcept {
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

// region 안 화소마다 expected(열, 행)와 actual의 상대 오차다. 채널마다 재고 큰 쪽의 밝기로 나눈다.
template <typename Expected>
Difference CompareRegion(const Region& region, const Array<uint8>& actual,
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
            const LinearColor got = MsaaSceneColor(actual, texel);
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

render::RenderLightDesc LayeredSceneLight(uint32 index) noexcept {
    render::RenderLightDesc desc;
    desc.castShadows = false;
    if (index == 0) {
        desc.kind = render::RenderLightKind::Directional;
        desc.direction = Vec3d(-1.0, -0.4, 0.6).TryNormalize().Value();
        desc.tangent =
            (Vec3d(0.0, 0.0, 1.0) - desc.direction * Dot(Vec3d(0.0, 0.0, 1.0), desc.direction))
                .TryNormalize()
                .Value();
        desc.color = Vec3d(2.0, 1.9, 1.7);
        return desc;
    }

    desc.position = Vec3d(120.0, 60.0, -60.0);
    desc.attenuationRadius = 2000.0;
    desc.sourceRadius = 3.0f;
    desc.color = Vec3d(60000.0, 65000.0, 70000.0);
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

void CheckLayeredScene(const Array<uint8> (&gbuffer)[LayeredSceneWallCount],
                       const Array<uint8> (&layered)[LayeredSceneWallCount],
                       LayeredSceneCheck check) noexcept {
    const usize bytes =
        static_cast<usize>(LayeredSceneSize.x) * static_cast<usize>(LayeredSceneSize.y) * 8;
    bool ready = true;
    for (uint32 wall = 0; wall < LayeredSceneWallCount; ++wall) {
        ready = ready && gbuffer[wall].Size() == bytes && layered[wall].Size() == bytes;
    }

    check(ready, "scene LS frames of both storages read back");
    if (!ready) {
        return;
    }

    const auto colorOf = [](const Array<uint8>& image) noexcept {
        return [&image](usize texel) noexcept { return MsaaSceneColor(image, texel); };
    };

    // 셰이딩 모델 상자는 모든 프레임이 같은 장면이라 첫 프레임만 본다.
    for (uint32 index = 0; index < LayeredSceneBoxCount; ++index) {
        const LayeredSceneBox box = static_cast<LayeredSceneBox>(index);
        const Region region = BoxRegion(box);
        const bool eye = box == LayeredSceneBox::Eye;
        Expect("layered storage of a shading model", region,
               CompareRegion(region, layered[0], colorOf(gbuffer[0])),
               eye ? EyeMeanTolerance : MeanTolerance, eye ? EyePixelTolerance : PixelTolerance,
               check);
    }

    const auto imageOf = [](const Array<uint8>(&images)[LayeredSceneWallCount],
                            LayeredSceneWall wall) noexcept -> const Array<uint8>& {
        return images[static_cast<uint32>(wall)];
    };
    const Array<uint8>& slabA = imageOf(layered, LayeredSceneWall::SlabA);
    const Array<uint8>& slabB = imageOf(layered, LayeredSceneWall::SlabB);
    const auto weighted = [&slabA, &slabB](double weightB) noexcept {
        return [&slabA, &slabB, weightB](usize texel) noexcept {
            const LinearColor a = MsaaSceneColor(slabA, texel);
            const LinearColor b = MsaaSceneColor(slabB, texel);
            const float share = static_cast<float>(weightB);
            return LinearColor(a.r + (b.r - a.r) * share, a.g + (b.g - a.g) * share,
                               a.b + (b.b - a.b) * share, 1.0f);
        };
    };
    // 겉층 c가 불투명하면 아래층의 직접광은 (1 − c)², 하늘빛과 발광은 1 − c가 남는다.
    const Array<uint8>& skyA = imageOf(layered, LayeredSceneWall::SlabASky);
    const auto coated = [&slabA, &slabB, &skyA](usize texel) noexcept {
        const LinearColor a = MsaaSceneColor(slabA, texel);
        const LinearColor b = MsaaSceneColor(slabB, texel);
        const LinearColor sky = MsaaSceneColor(skyA, texel);
        const float coat = static_cast<float>(CoatCoverage);
        const auto channel = [coat](float base, float top, float indirect) noexcept {
            const float open = 1.0f - coat;
            return top * coat + (indirect + (base - indirect) * open) * open;
        };
        return LinearColor(channel(a.r, b.r, sky.r), channel(a.g, b.g, sky.g),
                           channel(a.b, b.b, sky.b), 1.0f);
    };
    for (uint32 index = 0; index < WallRegionCount; ++index) {
        const Region region = WallRegion(index);
        const struct {
            LayeredSceneWall wall;
            const char* name;
        } singles[] = {{LayeredSceneWall::DefaultLit, "layered storage of a DefaultLit wall"},
                       {LayeredSceneWall::SlabA, "layered storage of a dielectric slab"},
                       {LayeredSceneWall::SlabB, "layered storage of a metal slab"}};
        for (const auto& single : singles) {
            Expect(single.name, region,
                   CompareRegion(region, imageOf(layered, single.wall),
                                 colorOf(imageOf(gbuffer, single.wall))),
                   MeanTolerance, PixelTolerance, check);
        }

        // 두 slab이 비슷해 보이면 아래 무게 합 비교가 아무것도 말하지 않는다(decal이 없는 자리).
        if (index == LayeredSceneDecalCount) {
            const Difference contrast = CompareRegion(region, slabA, colorOf(slabB));
            check(contrast.mean >= MinimumContrast,
                  "scene LS slabs look different from each other");
        }

        Expect(
            "horizontal mix of two slabs", region,
            CompareRegion(region, imageOf(layered, LayeredSceneWall::Mix), weighted(MixForeground)),
            MeanTolerance, PixelTolerance, check);
        Expect("coat that covers part of the base", region,
               CompareRegion(region, imageOf(layered, LayeredSceneWall::Coat), coated),
               MeanTolerance, PixelTolerance, check);
    }
}

} // namespace sandbox
