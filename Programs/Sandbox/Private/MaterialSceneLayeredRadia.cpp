#include "MaterialSceneLayeredRadia.h"

#include <Core/Math/MathUtility.h>
#include <stdio.h>

#include "MaterialSceneRadiaCommon.h"
#include "MaterialSceneRadiaGather.h"

using namespace rocks;

namespace sandbox {

namespace {

using radia_test::LargestError;
using radia_test::LargestRelativeError;
using radia_test::RadiaCameraRays;
using radia_test::RadiaSurfaceHit;

// 머티리얼을 바꾼 뒤 화면의 이력이 새 값으로 바뀌는 수와, 카드를 다시 담고 radiosity까지 새 빛에
// 닿는 수다.
constexpr uint32 LayeredRadiaSettleFrames = 40;
constexpr uint32 LayeredRadiaRelightFrames = 130;
constexpr uint32 LayeredRadiaAveragedFrames = 32;
constexpr uint32 LayeredRadiaImageCount = static_cast<uint32>(LayeredRadiaImage::Count);

struct LayeredRadiaPhase {
    uint32 wait;
    LayeredRadiaImage image;
    LayeredRadiaMaterial floor;
    LayeredRadiaMaterial wall;
};

constexpr LayeredRadiaPhase LayeredRadiaPhases[] = {
    {LayeredRadiaRelightFrames, LayeredRadiaImage::FloorA, LayeredRadiaMaterial::A,
     LayeredRadiaMaterial::Lit},
    {LayeredRadiaSettleFrames, LayeredRadiaImage::FloorB, LayeredRadiaMaterial::B,
     LayeredRadiaMaterial::Lit},
    {LayeredRadiaSettleFrames, LayeredRadiaImage::FloorMix, LayeredRadiaMaterial::Mix,
     LayeredRadiaMaterial::Lit},
    {LayeredRadiaSettleFrames, LayeredRadiaImage::FloorMixFirstOnly, LayeredRadiaMaterial::Mix,
     LayeredRadiaMaterial::Lit},
    {LayeredRadiaRelightFrames, LayeredRadiaImage::WallA, LayeredRadiaMaterial::Lit,
     LayeredRadiaMaterial::A},
    {LayeredRadiaRelightFrames, LayeredRadiaImage::WallB, LayeredRadiaMaterial::Lit,
     LayeredRadiaMaterial::B},
    {LayeredRadiaRelightFrames, LayeredRadiaImage::WallMix, LayeredRadiaMaterial::Lit,
     LayeredRadiaMaterial::Mix},
    {LayeredRadiaRelightFrames, LayeredRadiaImage::WallCoat, LayeredRadiaMaterial::Lit,
     LayeredRadiaMaterial::Coat}};
static_assert(sizeof(LayeredRadiaPhases) / sizeof(LayeredRadiaPhases[0]) == LayeredRadiaImageCount,
              "every image has its phase");

// M_LayerMix의 가로 비율(B)과 M_LayerCoat의 겉층 coverage(B)다.
constexpr double LayeredRadiaMixShare = 0.25;
constexpr double LayeredRadiaCoatShare = 0.4;
// B(거칠기 0.35)는 추적하고 A(0.6)는 거친 반사를 읽는 상한이다.
constexpr float LayeredRadiaMaxRoughness = 0.5f;
// 광선의 잡음이 평균 뒤에도 조금 남는다.
constexpr double LayeredRadiaMeanTolerance = 0.03;
constexpr double LayeredRadiaPixelTolerance = 0.15;
constexpr double LayeredRadiaBrightnessFloor = 0.05;
constexpr uint32 LayeredRadiaWrongShare = 20;
// closure 하나의 빛만 쓴 그림은 모두 구한 그림보다 이 배 넘게 벗어난다.
constexpr double LayeredRadiaFirstOnlyRatio = 2.0;
// 벽을 A에서 B로 바꾼 차이에 견준 오차와, 그 차이가 바닥의 밝기에서 차지해야 하는 몫이다.
constexpr double LayeredRadiaBounceTolerance = 0.15;
constexpr double LayeredRadiaBounceContrast = 0.04;
constexpr double LayeredRadiaShadowMargin = 15.0;

usize LayeredRadiaPixels() noexcept {
    return static_cast<usize>(RadiaGatherSceneSize.x) * static_cast<usize>(RadiaGatherSceneSize.y);
}

RadiaGatherSceneStep LayeredRadiaGatherStep() noexcept {
    RadiaGatherSceneStep step;
    // 화면 추적은 바닥의 색을 다시 읽어 색의 합이 어긋난다.
    step.screenTraces = false;
    step.worldProbes = false;
    step.occlusion = true;
    step.reflection = 1;
    return step;
}

// 가장자리에서 먼 바닥의 화소마다 visit(화소 번호, 만난 자리)를 부른다.
template <typename Visitor>
void ForEachFloorPixel(Visitor visit) noexcept {
    const render::ViewDesc view = MakeLayeredRadiaSceneView();
    const RadiaCameraRays rays(view, RadiaGatherSceneSize);
    const usize width = static_cast<usize>(RadiaGatherSceneSize.x);
    for (usize pixel = 0; pixel < LayeredRadiaPixels(); ++pixel) {
        const Vec3d direction = rays.DirectionOf(static_cast<double>(pixel % width),
                                                 static_cast<double>(pixel / width));
        const RadiaSurfaceHit hit = radia_test::TraceObjects(view.cameraLocation, direction);
        if (hit.found && hit.object == radia_test::RadiaSceneFloor &&
            radia_test::IsClearHit(hit, view.cameraLocation, direction)) {
            visit(pixel, hit);
        }
    }
}

// 섞은 바닥이 단일 바닥 둘의 무게 합에서 벗어난 만큼이다.
struct LayeredRadiaFit {
    Vec3d value = Vec3d::Zero();
    Vec3d expected = Vec3d::Zero();
    double deviation = 0.0;
    uint32 count = 0;
    uint32 wrong = 0;
};

LayeredRadiaFit FitFloor(const LayeredRadiaSceneImages& images, LayeredRadiaImage image) noexcept {
    LayeredRadiaFit fit;
    ForEachFloorPixel([&](usize pixel, const RadiaSurfaceHit&) noexcept {
        const Vec3d expected =
            images.At(LayeredRadiaImage::FloorA, pixel) * (1.0 - LayeredRadiaMixShare) +
            images.At(LayeredRadiaImage::FloorB, pixel) * LayeredRadiaMixShare;
        const Vec3d value = images.At(image, pixel);
        fit.value = fit.value + value;
        fit.expected = fit.expected + expected;
        fit.deviation += LargestError(value, expected);
        fit.wrong += LargestRelativeError(value, expected, LayeredRadiaBrightnessFloor) >
                             LayeredRadiaPixelTolerance
                         ? 1u
                         : 0u;
        ++fit.count;
    });

    const double scale = 1.0 / math::Max(static_cast<double>(fit.count), 1.0);
    fit.value = fit.value * scale;
    fit.expected = fit.expected * scale;
    fit.deviation *= scale;
    return fit;
}

void CheckFloor(const LayeredRadiaSceneImages& images, LayeredRadiaSceneCheck check) noexcept {
    const LayeredRadiaFit all = FitFloor(images, LayeredRadiaImage::FloorMix);
    const LayeredRadiaFit first = FitFloor(images, LayeredRadiaImage::FloorMixFirstOnly);
    const double error = LargestRelativeError(all.value, all.expected, LayeredRadiaBrightnessFloor);
    printf("    scene LG floor: %u pixels, (%.4f, %.4f, %.4f), single slabs (%.4f, %.4f, %.4f), "
           "error %.4f, %u pixels far\n",
           all.count, all.value.x, all.value.y, all.value.z, all.expected.x, all.expected.y,
           all.expected.z, error, all.wrong);
    printf("    scene LG floor deviation: %.5f with every closure, %.5f with the first closure\n",
           all.deviation, first.deviation);
    check(all.count > 1000, "scene LG sees the floor");
    check(error <= LayeredRadiaMeanTolerance, "scene LG the mixed floor is as bright as its slabs");
    check(all.wrong * LayeredRadiaWrongShare <= all.count,
          "scene LG the mixed floor adds the light of each closure at most pixels");
    check(first.deviation > all.deviation * LayeredRadiaFirstOnlyRatio,
          "scene LG the light of the first closure alone misses the sum of the slabs");
}

// 벽의 카드가 share만큼 B이고 나머지가 A인가를, 그늘진 바닥에 튕긴 빛으로 본다.
void CheckWall(const LayeredRadiaSceneImages& images, LayeredRadiaImage image, double share,
               const char* what, LayeredRadiaSceneCheck check) noexcept {
    Vec3d first = Vec3d::Zero();
    Vec3d second = Vec3d::Zero();
    Vec3d value = Vec3d::Zero();
    uint32 count = 0;
    ForEachFloorPixel([&](usize pixel, const RadiaSurfaceHit& hit) noexcept {
        if (radia_test::ShadeOf(hit, LayeredRadiaShadowMargin) == radia_test::RadiaShade::Shadow) {
            first = first + images.At(LayeredRadiaImage::WallA, pixel);
            second = second + images.At(LayeredRadiaImage::WallB, pixel);
            value = value + images.At(image, pixel);
            ++count;
        }
    });

    const double scale = 1.0 / math::Max(static_cast<double>(count), 1.0);
    first = first * scale;
    second = second * scale;
    value = value * scale;
    const Vec3d expected = first * (1.0 - share) + second * share;
    const double contrast = LargestError(first, second);
    const double error = LargestError(value, expected) / math::Max(contrast, 1.0e-6);
    printf("    scene LG %s: %u shadowed pixels, (%.4f, %.4f, %.4f), single slabs (%.4f, %.4f, "
           "%.4f), slab difference %.4f, error %.3f of it\n",
           what, count, value.x, value.y, value.z, expected.x, expected.y, expected.z, contrast,
           error);
    check(count > 100, "scene LG sees the shadowed floor");
    check(contrast >= first.MaxComponent() * LayeredRadiaBounceContrast,
          "scene LG the wall colors the floor through its card");
    check(error <= LayeredRadiaBounceTolerance,
          "scene LG the card of a layered wall adds the colors of its closures");
}

} // namespace

uint32 LayeredRadiaSceneFrames() noexcept {
    uint32 frames = 0;
    for (const LayeredRadiaPhase& phase : LayeredRadiaPhases) {
        frames += phase.wait + LayeredRadiaAveragedFrames;
    }

    return frames;
}

LayeredRadiaStep LayeredRadiaSceneStepOf(uint32 frame) noexcept {
    LayeredRadiaStep step;
    for (const LayeredRadiaPhase& phase : LayeredRadiaPhases) {
        step = LayeredRadiaStep{phase.image, phase.floor, phase.wall, 0};
        const uint32 frames = phase.wait + LayeredRadiaAveragedFrames;
        if (frame < frames) {
            step.averaged = frame >= phase.wait ? frame - phase.wait + 1 : 0;
            break;
        }

        frame -= frames;
    }

    return step;
}

render::ViewDesc MakeLayeredRadiaSceneView() noexcept {
    render::ViewDesc view =
        MakeRadiaGatherSceneView(LayeredRadiaGatherStep(), render::RenderPath::Deferred);
    view.post.radia.reflectionMaxRoughness = LayeredRadiaMaxRoughness;
    return view;
}

render::RendererSystemSettings LayeredRadiaSceneSettings(const LayeredRadiaStep& step) noexcept {
    render::RendererSystemSettings settings = RadiaGatherSceneSettings(LayeredRadiaGatherStep());
    if (step.image == LayeredRadiaImage::FloorMixFirstOnly) {
        settings.radia.layeredClosures = 1;
    }

    return settings;
}

bool LayeredRadiaSceneImages::Add(const LayeredRadiaStep& step,
                                  const Array<uint8>& color) noexcept {
    const usize pixels = LayeredRadiaPixels();
    if (color.Size() != pixels * 8 || !average_.TryResize(pixels * LayeredRadiaImageCount)) {
        return false;
    }

    const usize base = pixels * static_cast<usize>(step.image);
    for (usize pixel = 0; pixel < pixels; ++pixel) {
        const Vec3d share =
            radia_test::PixelColor(color, pixel) * (1.0 / LayeredRadiaAveragedFrames);
        average_[base + pixel] = step.averaged == 1 ? share : average_[base + pixel] + share;
    }

    return true;
}

Vec3d LayeredRadiaSceneImages::At(LayeredRadiaImage image, usize pixel) const noexcept {
    return average_[LayeredRadiaPixels() * static_cast<usize>(image) + pixel];
}

void CheckLayeredRadiaScene(const LayeredRadiaSceneImages& images,
                            LayeredRadiaSceneCheck check) noexcept {
    CheckFloor(images, check);
    CheckWall(images, LayeredRadiaImage::WallMix, LayeredRadiaMixShare, "mixed wall", check);
    CheckWall(images, LayeredRadiaImage::WallCoat, LayeredRadiaCoatShare, "coated wall", check);
}

} // namespace sandbox
