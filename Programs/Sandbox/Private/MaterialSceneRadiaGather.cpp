#include "MaterialSceneRadiaGather.h"

#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <stdio.h>

#include "MaterialSceneRadiaLighting.h"
#include "MaterialSceneRadiaOcclusion.h"
#include "MaterialSceneRadiaReflection.h"
#include "MaterialSceneRadiaRough.h"
#include "MaterialSceneRadiaSmoke.h"
#include "VolumetricFogTestSettings.h"

using namespace rocks;

namespace sandbox {

namespace {

using radia_test::IndirectIrradiance;
using radia_test::IsClearHit;
using radia_test::LargestError;
using radia_test::LargestRelativeError;
using radia_test::PixelAlpha;
using radia_test::PixelColor;
using radia_test::RadiaCameraRays;
using radia_test::RadiaFaceSum;
using radia_test::RadiaSceneLight;
using radia_test::RadiaSceneObjects;
using radia_test::RadiaShade;
using radia_test::RadiaSurfaceHit;
using radia_test::TraceObjects;

// 거리장 mip과 카드 캡처, radiosity와 화면의 누적이 끝나고도 남는 수다.
constexpr uint32 GatherWarmupFrames = 40;
constexpr uint32 GatherSettleFrames = 24;
// 빛이 바뀐 뒤 radiosity가 새 빛에 닿고 world probe를 모두 다시 추적하는 데 걸리는 수보다 넉넉하다.
constexpr uint32 GatherRelightFrames = 130;
// 장면 색을 평균하는 경우에 더하는 프레임 수다. 이력이 여러 번 바뀔 만큼이다.
constexpr uint32 GatherAveragedFrames = 48;

// 견줄 프레임과, 그 앞에 같은 설정으로 기다리는 수다.
struct GatherPhase {
    uint32 wait;
    RadiaGatherSceneStep step;
};

// 광선 추적 GI로 그리는 프레임이다. Radia의 광선 추적은 꺼서 스위치를 보지 않는 것도 확인한다.
constexpr RadiaGatherSceneStep RayTracedStep(RadiaGatherCheck check, uint32 bounces) noexcept {
    RadiaGatherSceneStep step;
    step.check = check;
    step.screenTraces = false;
    step.worldProbes = false;
    step.rayTracing = false;
    step.rayTracedBounces = bounces;
    return step;
}

constexpr GatherPhase GatherPhases[] = {
    // Radia의 장면이 없을 때 그려야 하므로 맨 앞이다.
    {GatherWarmupFrames, RayTracedStep(RadiaGatherCheck::RayTracedGi, 8)},
    {GatherSettleFrames, RayTracedStep(RadiaGatherCheck::RayTracedGiSingle, 1)},
    {GatherRelightFrames, {RadiaGatherCheck::Bounce, true, false, false, true}},
    {GatherSettleFrames, {RadiaGatherCheck::NoScreenTraces, false, false, false, true}},
    {GatherSettleFrames,
     {RadiaGatherCheck::DistanceFields, false, false, false, true, true, false, 0, false,
      RadiaTranslucencyCase::None, false}},
    // world probe도 새 방식으로 다시 추적하기를 기다린다.
    {GatherRelightFrames, {RadiaGatherCheck::HitLighting, false, false, false, true}},
    {GatherSettleFrames, {RadiaGatherCheck::NoWorldProbes, false, false, false, true, false}},
    {GatherSettleFrames, {RadiaGatherCheck::Occlusion, true, false, false, true, true, true}},
    {GatherSettleFrames,
     {RadiaGatherCheck::RayOcclusion, true, false, false, true, true, true, 0, false,
      RadiaTranslucencyCase::None, true, true}},
    {GatherSettleFrames, {RadiaGatherCheck::Reflection, true, false, false, true, true, false, 1}},
    {GatherSettleFrames,
     {RadiaGatherCheck::ReflectionHalf, true, false, false, true, true, false, 2}},
    {GatherSettleFrames,
     {RadiaGatherCheck::DistanceFields, true, false, false, true, true, false, 1, false,
      RadiaTranslucencyCase::None, false}},
    // 장면 색의 차이를 견주므로 표면의 빛이 화면을 따라 바뀌지 않게 화면 추적을 끈다.
    {GatherSettleFrames,
     {RadiaGatherCheck::Translucency, false, false, false, true, true, false, 0, false,
      RadiaTranslucencyCase::BoxOff}},
    {GatherWarmupFrames + GatherAveragedFrames,
     {RadiaGatherCheck::Translucency, false, false, false, true, true, false, 0, false,
      RadiaTranslucencyCase::BoxOn}},
    {GatherSettleFrames + GatherAveragedFrames,
     {RadiaGatherCheck::Translucency, false, false, false, true, true, false, 0, false,
      RadiaTranslucencyCase::BoxReflection}},
    {GatherSettleFrames + GatherAveragedFrames,
     {RadiaGatherCheck::Translucency, false, false, false, true, true, false, 0, false,
      RadiaTranslucencyCase::BoxFrontLayer}},
    {GatherSettleFrames,
     {RadiaGatherCheck::Translucency, false, false, false, true, true, false, 0, false,
      RadiaTranslucencyCase::FogOff}},
    {GatherWarmupFrames,
     {RadiaGatherCheck::Translucency, false, false, false, true, true, false, 0, false,
      RadiaTranslucencyCase::FogOn}},
    {GatherSettleFrames,
     {RadiaGatherCheck::Translucency, false, false, false, true, true, false, 0, false,
      RadiaTranslucencyCase::SmokeOff}},
    {GatherWarmupFrames,
     {RadiaGatherCheck::Translucency, false, false, false, true, true, false, 0, false,
      RadiaTranslucencyCase::SmokeCache}},
    {GatherSettleFrames,
     {RadiaGatherCheck::Translucency, false, false, false, true, true, false, 0, false,
      RadiaTranslucencyCase::SmokeSamples}},
    {GatherSettleFrames,
     {RadiaGatherCheck::Translucency, false, false, false, true, true, false, 0, false,
      RadiaTranslucencyCase::SmokeOccluded}},
    // 바닥의 카드를 다시 담고 빛이 다시 튕기기를 기다린다.
    {GatherWarmupFrames,
     {RadiaGatherCheck::MirrorFloor, true, false, false, true, true, false, 1, true}},
    // 옮기기 앞의 누적과 world probe를 다시 채운다.
    {GatherWarmupFrames, {RadiaGatherCheck::None, true, false, false, true, true, false, 1}},
    {0, {RadiaGatherCheck::Moved, true, true, false, true, true, false, 1}},
    {GatherRelightFrames, {RadiaGatherCheck::Sky, true, true, true, true}},
    // 하늘만 남은 방이다. 볼륨이 가려진 하늘을 안다.
    {GatherRelightFrames,
     {RadiaGatherCheck::Translucency, false, true, true, false, true, false, 0, false,
      RadiaTranslucencyCase::BoxOff}},
    {GatherWarmupFrames,
     {RadiaGatherCheck::Translucency, false, true, true, false, true, false, 0, false,
      RadiaTranslucencyCase::BoxOn}},
    {GatherRelightFrames, {RadiaGatherCheck::Dark, true, true, false, false}}};

constexpr uint32 GatherPixelStep = 6;
// 화면 probe의 보간과 카드의 해상도, 거리장의 둥근 모서리 때문에 화소마다는 다를 수 있다.
// 물체마다의 평균은 가깝다.
constexpr double GatherAverageTolerance = 0.25;
constexpr double GatherPixelTolerance = 0.7;
constexpr uint32 GatherWrongShare = 10;
// world probe는 구에 비춰 방향을 고치므로(UE와 같다), 그늘진 바닥의 누운 광선이 probe의 지평선
// 아래에 있는 밝은 바닥을 읽는다. 그늘진 바닥의 화소만 밝아지고 평균은 그대로다.
constexpr uint32 GatherWorldProbeWrongShare = 4;
// 화면 추적과 world probe는 결과를 조금만 바꾼다.
constexpr double GatherSameTolerance = 0.2;
// 한 번 튕긴 빛은 여러 번 튕긴 빛보다 어둡지만 대부분을 차지한다.
constexpr double GatherSingleMaximum = 0.95;
constexpr double GatherSingleMinimum = 0.3;
// 장면 색은 half 세 번과 곱셈의 오차 안에서 같다.
constexpr double GatherComposeTolerance = 0.02;
constexpr double GatherComposeFloor = 0.02;
constexpr double GatherShadowMargin = 15.0;
// 이력이 이어진 화소는 이만큼 넘게 센다. 처음 드러난 화소는 0이다.
constexpr double GatherFullFrames = 9.0;
constexpr double GatherKeptFrames = 1.0;
constexpr double GatherDarkFraction = 0.05;
const Vec3d GatherCameraMove(18.0, 30.0, 0.0);

usize PixelCount() noexcept {
    return static_cast<usize>(RadiaGatherSceneSize.x) * static_cast<usize>(RadiaGatherSceneSize.y);
}

const char* CheckName(RadiaGatherCheck check) noexcept {
    switch (check) {
    case RadiaGatherCheck::RayTracedGi:
        return "ray traced global illumination";
    case RadiaGatherCheck::RayTracedGiSingle:
        return "ray traced global illumination, one bounce";
    case RadiaGatherCheck::Bounce:
        return "bounced light";
    case RadiaGatherCheck::NoScreenTraces:
        return "no screen traces";
    case RadiaGatherCheck::DistanceFields:
        return "traced through distance fields";
    case RadiaGatherCheck::HitLighting:
        return "materials lit at ray hits";
    case RadiaGatherCheck::NoWorldProbes:
        return "no world probes";
    case RadiaGatherCheck::Occlusion:
        return "short range occlusion";
    case RadiaGatherCheck::RayOcclusion:
        return "short range occlusion, traced with rays";
    case RadiaGatherCheck::Reflection:
        return "traced reflections";
    case RadiaGatherCheck::ReflectionHalf:
        return "traced reflections, a ray for four pixels";
    case RadiaGatherCheck::Translucency:
        return "translucency volume";
    case RadiaGatherCheck::MirrorFloor:
        return "mirror floor";
    case RadiaGatherCheck::Moved:
        return "moved camera";
    case RadiaGatherCheck::Sky:
        return "sky light";
    case RadiaGatherCheck::Dark:
        return "lights off";
    case RadiaGatherCheck::None:
        break;
    }

    return "waiting";
}

Vec3d Multiplied(const Vec3d& left, const Vec3d& right) noexcept {
    return Vec3d(left.x * right.x, left.y * right.y, left.z * right.z);
}

// 화소의 확산 간접광(조도 ÷ π)을 조도로 읽는다.
Vec3d GatherIrradiance(const Array<uint8>& gather, usize index) noexcept {
    return PixelColor(gather, index) * math::Pi<double>;
}

RadiaSceneLight LightOf(const RadiaGatherSceneStep& step) noexcept {
    RadiaSceneLight light;
    light.sun = step.sun ? 1.0 : 0.0;
    if (step.sky) {
        light.sky = Vec3d(RadiaGatherSceneSky());
    }

    light.mirrorFloor = step.mirrorFloor;
    // 히트의 머티리얼을 비추면 해의 정반사가 거친 어림으로 줄지 않는다. Radia는 광선이 맞은 첫
    // 자리만 비추고 그 뒤는 surface cache를 읽는다. RayTraced GI는 튕기는 자리마다 비춘다.
    if (step.check == RadiaGatherCheck::HitLighting) {
        light.glossyHits = 1;
    } else if (step.rayTracedBounces > 0) {
        light.glossyHits = step.rayTracedBounces;
    }

    return light;
}

// 간접광을 경로 추적과 견준다.
void CheckAgainstPaths(const RadiaGatherSceneStep& step, const render::ViewDesc& view,
                       const Array<uint8>& gather, RadiaGatherSceneCheckFn check) noexcept {
    const RadiaCameraRays rays(view, RadiaGatherSceneSize);
    const RadiaSceneLight light = LightOf(step);
    const uint32 width = static_cast<uint32>(RadiaGatherSceneSize.x);
    const uint32 height = static_cast<uint32>(RadiaGatherSceneSize.y);
    RadiaFaceSum faces[RadiaSceneObjects];
    RadiaFaceSum distant;
    uint32 count = 0;
    for (uint32 row = GatherPixelStep / 2; row < height; row += GatherPixelStep) {
        for (uint32 column = GatherPixelStep / 2; column < width; column += GatherPixelStep) {
            const Vec3d direction = rays.DirectionOf(column, row);
            const RadiaSurfaceHit hit = TraceObjects(view.cameraLocation, direction);
            if (!hit.found || !IsClearHit(hit, view.cameraLocation, direction)) {
                continue;
            }

            const uint32 index = row * width + column;
            const Vec3d expected = IndirectIrradiance(hit, index + 1, light);
            const Vec3d value = GatherIrradiance(gather, index);
            faces[hit.object].Add(value, expected);
            ++count;
            if (LargestRelativeError(value, expected, 0.1) > GatherPixelTolerance) {
                distant.Add(value, expected);
            }
        }
    }

    printf("        %u pixels, %u far from the path tracer (red %.3f, path tracer %.3f)\n", count,
           distant.count, distant.AverageValue().x, distant.AverageExpected().x);
    const uint32 share = step.worldProbes ? GatherWorldProbeWrongShare : GatherWrongShare;
    check(count > 0 && distant.count * share <= count,
          "scene RG the indirect light is close to the path tracer at most pixels");
    for (uint32 object = 0; object < RadiaSceneObjects; ++object) {
        const RadiaFaceSum& face = faces[object];
        const Vec3d value = face.AverageValue();
        const Vec3d expected = face.AverageExpected();
        const double error = LargestRelativeError(value, expected, 0.02);
        printf("        %s: %u pixels, (%.3f, %.3f, %.3f), path tracer (%.3f, %.3f, %.3f), error "
               "%.3f\n",
               radia_test::RadiaObjectName(object), face.count, value.x, value.y, value.z,
               expected.x, expected.y, expected.z, error);
        check(face.count > 4 && error <= GatherAverageTolerance,
              "scene RG the average indirect light follows the path tracer");
    }
}

// 해가 닿지 않는 화소의 장면 색은 자체발광과 확산색 × 간접광, Deferred는 거친 반사의 합이다.
// 추적한 반사는 그 비율만큼 거친 반사를 대신한다.
void CheckComposition(const render::ViewDesc& view, const RadiaGatherSceneImages& images,
                      bool occluded, RadiaGatherSceneCheckFn check) noexcept {
    const Array<uint8>& gather = images.gather;
    const Vec3d diffuse = radia_test::LitConstantDiffuse();
    const RadiaCameraRays rays(view, RadiaGatherSceneSize);
    const uint32 width = static_cast<uint32>(RadiaGatherSceneSize.x);
    uint32 count = 0;
    double worst = 0.0;
    for (usize index = 0; index < PixelCount(); ++index) {
        const Vec3d direction = rays.DirectionOf(static_cast<uint32>(index) % width,
                                                 static_cast<uint32>(index) / width);
        const RadiaSurfaceHit hit = TraceObjects(view.cameraLocation, direction);
        if (!hit.found || !IsClearHit(hit, view.cameraLocation, direction) ||
            radia_test::ShadeOf(hit, GatherShadowMargin) != RadiaShade::Shadow) {
            continue;
        }

        Vec3d light = Multiplied(diffuse, PixelColor(gather, index));
        Vec3d open = Vec3d::Zero();
        if (occluded) {
            const usize occlusionRow = radia_test::RadiaGatherImageOcclusionRow(view.renderPath);
            open = PixelColor(gather, PixelCount() * occlusionRow + index);
            light = Multiplied(light, OcclusionTint(diffuse, open.Length()));
        }

        if (view.renderPath == render::RenderPath::Deferred) {
            const usize roughRow = radia_test::RadiaGatherImageRoughRow;
            Vec3d reflected = PixelColor(gather, PixelCount() * roughRow + index);
            if (!images.reflection.IsEmpty()) {
                reflected = reflected * (1.0 - PixelAlpha(images.reflection, index)) +
                            PixelColor(images.reflection, index);
            }

            light = light + RadiaRoughContribution(reflected, hit.normal, direction * -1.0,
                                                   occluded ? &open : nullptr);
        }

        const Vec3d expected = Vec3d::Splat(radia_test::RadiaSceneEmissive) + light;
        worst = math::Max(worst, LargestRelativeError(PixelColor(images.color, index), expected,
                                                      GatherComposeFloor));
        ++count;
    }

    printf("        composition: %u shadowed pixels, worst error %.4f\n", count, worst);
    check(count > 100, "scene RG sees shadowed surfaces");
    check(worst <= GatherComposeTolerance,
          "scene RG the scene color adds the indirect light times the surface colors");
}

struct GatherFrameCounts {
    uint32 surface = 0;
    uint32 fresh = 0;
    uint32 kept = 0;
    uint32 full = 0;
};

// 이 장치가 그리는 단계인가다.
bool DrawsPhase(const GatherPhase& phase, const RadiaGatherSceneRays& rays) noexcept {
    if (rays.floor == radia_test::RadiaRoomFloor::Terrain &&
        phase.step.check != RadiaGatherCheck::Bounce &&
        phase.step.check != RadiaGatherCheck::NoScreenTraces &&
        (phase.step.check != RadiaGatherCheck::DistanceFields || phase.step.reflection > 0)) {
        return false;
    }

    if (phase.step.check == RadiaGatherCheck::HitLighting || phase.step.rayTracedBounces > 0) {
        return rays.traces && rays.shadesHits;
    }

    return rays.traces || (phase.step.rayTracing && !phase.step.rayOcclusion);
}

// 표면 화소마다의 누적된 프레임 수를 센다.
GatherFrameCounts CountFrames(const render::ViewDesc& view, const Array<uint8>& gather) noexcept {
    const RadiaCameraRays rays(view, RadiaGatherSceneSize);
    const uint32 width = static_cast<uint32>(RadiaGatherSceneSize.x);
    GatherFrameCounts counts;
    for (usize index = 0; index < PixelCount(); ++index) {
        const Vec3d direction = rays.DirectionOf(static_cast<uint32>(index) % width,
                                                 static_cast<uint32>(index) / width);
        if (!TraceObjects(view.cameraLocation, direction).found) {
            continue;
        }

        const double frames = PixelAlpha(gather, index);
        ++counts.surface;
        counts.fresh += frames <= 0.0 ? 1u : 0u;
        counts.kept += frames > GatherKeptFrames ? 1u : 0u;
        counts.full += frames >= GatherFullFrames ? 1u : 0u;
    }

    printf("        history: %u surface pixels, %u new, %u kept, %u full\n", counts.surface,
           counts.fresh, counts.kept, counts.full);
    return counts;
}

// 기능(what)을 켠 그림과 끈 그림을 견준다. 완전히 같으면 설정이 아무 일도 하지 않은 것이다.
void CheckSameBrightness(const Array<uint8>& traced, const Array<uint8>& plain, const char* what,
                         RadiaGatherSceneCheckFn check) noexcept {
    Vec3d tracedSum = Vec3d::Zero();
    Vec3d plainSum = Vec3d::Zero();
    uint32 changed = 0;
    for (usize index = 0; index < PixelCount(); ++index) {
        const Vec3d first = PixelColor(traced, index);
        const Vec3d second = PixelColor(plain, index);
        tracedSum = tracedSum + first;
        plainSum = plainSum + second;
        changed += LargestError(first, second) > 0.0 ? 1u : 0u;
    }

    const double error = LargestRelativeError(plainSum, tracedSum, 1.0);
    printf("        %s change %u pixels and the average by %.3f\n", what, changed, error);
    check(changed > 0, "scene RG the setting reaches the probes");
    check(error <= GatherSameTolerance,
          "scene RG the setting keeps the brightness of the indirect light");
}

// 히트의 머티리얼을 비춘 그림은 정반사만큼 밝다. 밝기는 경로 추적과 견주고 여기서는 바뀐 것만 본다.
void CheckHitLightingChanges(const Array<uint8>& lit, const Array<uint8>& plain,
                             RadiaGatherSceneCheckFn check) noexcept {
    uint32 changed = 0;
    for (usize index = 0; index < PixelCount(); ++index) {
        changed += LargestError(PixelColor(lit, index), PixelColor(plain, index)) > 0.0 ? 1u : 0u;
    }

    printf("        materials lit at ray hits change %u pixels\n", changed);
    check(changed > 0, "scene RG the setting reaches the probes");
}

// 한 번 튕긴 간접광의 평균을 여덟 번 튕긴 것과 견준다.
void CheckSingleBounce(const Array<uint8>& many, const Array<uint8>& single,
                       RadiaGatherSceneCheckFn check) noexcept {
    double manySum = 0.0;
    double singleSum = 0.0;
    for (usize index = 0; index < PixelCount(); ++index) {
        manySum += PixelColor(many, index).MaxComponent();
        singleSum += PixelColor(single, index).MaxComponent();
    }

    const double share = singleSum / math::Max(manySum, 1.0e-6);
    printf("        one bounce has %.3f of the light of eight\n", share);
    check(manySum > 0.0 && share < GatherSingleMaximum && share > GatherSingleMinimum,
          "scene RG fewer bounces make the indirect light darker");
}

// 불이 꺼진 방에는 자체발광의 빛만 남는다.
void CheckDarkness(const RadiaGatherSceneState& state, const Array<uint8>& gather,
                   RadiaGatherSceneCheckFn check) noexcept {
    double lit = 0.0;
    double dark = 0.0;
    for (usize index = 0; index < PixelCount(); ++index) {
        lit += PixelColor(state.bounce, index).MaxComponent();
        dark += PixelColor(gather, index).MaxComponent();
    }

    printf("        the unlit room keeps %.4f of the light\n", dark / math::Max(lit, 1.0e-6));
    check(lit > 0.0 && dark <= lit * GatherDarkFraction,
          "scene RG the indirect light fades after the lights go out");
}

bool CopyImage(const Array<uint8>& source, Array<uint8>& target) noexcept {
    if (!target.TryResize(source.Size())) {
        return false;
    }

    platform::MemoryCopy(target.Data(), source.Data(), source.Size());
    return true;
}

bool IsBackfaceEmpty(const Array<uint8>& gather) noexcept {
    for (usize index = 0; index < PixelCount(); ++index) {
        if (PixelColor(gather, PixelCount() + index).LengthSquared() != 0.0) {
            return false;
        }
    }

    return true;
}

} // namespace

uint32 RadiaGatherSceneFrames(const RadiaGatherSceneRays& rays) noexcept {
    uint32 frames = 0;
    for (const GatherPhase& phase : GatherPhases) {
        frames += DrawsPhase(phase, rays) ? phase.wait + 1 : 0u;
    }

    return frames;
}

RadiaGatherSceneStep RadiaGatherSceneStepOf(uint32 frame,
                                            const RadiaGatherSceneRays& rays) noexcept {
    for (const GatherPhase& phase : GatherPhases) {
        if (!DrawsPhase(phase, rays)) {
            continue;
        }

        if (frame <= phase.wait) {
            RadiaGatherSceneStep step = phase.step;
            step.hitLighting = step.check == RadiaGatherCheck::HitLighting;
            step.check = frame == phase.wait ? step.check : RadiaGatherCheck::None;
            if (RadiaTranslucencyAverages(step.translucency) &&
                frame + GatherAveragedFrames > phase.wait) {
                step.averaged = frame + GatherAveragedFrames - phase.wait;
            }

            return step;
        }

        frame -= phase.wait + 1;
    }

    return RadiaGatherSceneStep{};
}

Vec3 RadiaGatherSceneSky() noexcept {
    return Vec3(0.6f, 0.9f, 1.5f);
}

render::ViewDesc MakeRadiaGatherSceneView(const RadiaGatherSceneStep& step,
                                          render::RenderPath path) noexcept {
    render::ViewDesc view = radia_test::MakeRadiaSceneView(RadiaGatherSceneSize);
    view.renderPath = path;
    view.post.dynamicGlobalIlluminationMethod = step.rayTracedBounces > 0
                                                    ? render::DynamicGiMethod::RayTraced
                                                    : render::DynamicGiMethod::Radia;
    if (step.rayTracedBounces > 0) {
        view.post.rayTracedGiMaxBounces = step.rayTracedBounces;
    }

    view.post.radia.finalGatherScreenTraces = step.screenTraces;
    if (step.reflection > 0) {
        view.post.reflectionMethod = render::ReflectionMethod::Radia;
        view.post.radia.reflectionMaxRoughness = 1.0f;
        // 화면에서 맞은 빛은 표면의 거친 반사를 담지 않아 경로 추적보다 어둡다. 한 경우는 끄고
        // 견준다.
        view.post.radia.reflectionScreenTraces = step.reflection != 1 || step.mirrorFloor;
    }

    if (step.translucency == RadiaTranslucencyCase::BoxFrontLayer) {
        // 불투명한 표면의 빛은 BoxOn과 같아야 한다. 그래서 추적하지 않는다.
        view.post.reflectionMethod = render::ReflectionMethod::Radia;
        view.post.radia.reflectionMaxRoughness = 0.0f;
        view.post.radia.reflectionScreenTraces = step.screenTraces;
        view.post.radia.reflectionFrontLayer = true;
    }

    if (step.moved) {
        view.cameraLocation = view.cameraLocation + GatherCameraMove;
    }

    return view;
}

uint32 RadiaGatherSceneRows(const RadiaGatherSceneStep& step, render::RenderPath path) noexcept {
    const uint32 occlusionRow = radia_test::RadiaGatherImageOcclusionRow(path);
    return static_cast<uint32>(RadiaGatherSceneSize.y) *
           (occlusionRow + (step.occlusion ? 1u : 0u));
}

render::RendererSystemSettings RadiaGatherSceneSettings(const RadiaGatherSceneStep& step) noexcept {
    RadiaLightingSceneStep lighting;
    lighting.radiosity = true;
    render::RendererSystemSettings settings = RadiaLightingSceneSettings(lighting);
    settings.volumetricFog = TestVolumetricFogSettings();
    // 작은 그림이라 probe를 촘촘히 놓는다.
    settings.radia.probe.downsample = 8;
    // 방 안에서도 광선이 world probe에 닿게 칸(25 cm, 50 cm)을 작게 한다.
    settings.radia.worldProbe.enabled = step.worldProbes;
    settings.radia.worldProbe.clipmaps = 2;
    settings.radia.worldProbe.clipmapExtent = 500.0f;
    settings.radia.worldProbe.gridResolution = 40;
    settings.radia.occlusion.enabled = step.occlusion;
    settings.radia.reflection.downsample = math::Max(step.reflection, 1u);
    settings.radia.rayTracing.enabled = step.rayTracing;
    settings.radia.rayTracing.shortRangeOcclusion = step.rayOcclusion;
    settings.radia.rayTracing.lighting = step.hitLighting ? render::RadiaRayLighting::HitLighting
                                                          : render::RadiaRayLighting::SurfaceCache;
    // 마지막 섞기는 이력에 담기지 않는다. 합성을 보는 그림에서는 끈다.
    settings.rayTracedGi.filter = step.check != RadiaGatherCheck::RayTracedGiSingle;
    SetRadiaTranslucencySettings(step.translucency, settings.radia.translucency);
    settings.heterogeneousVolume = RadiaSmokeSettings(step.translucency);
    return settings;
}

bool RadiaGatherSceneReflects(const RadiaGatherSceneStep& step, render::RenderPath path) noexcept {
    // 앞층만 추적하는 view도 불투명한 표면의 층을 만든다. 거칠기의 상한이 0이라 비어 있다.
    const bool layered =
        step.reflection > 0 || step.translucency == RadiaTranslucencyCase::BoxFrontLayer;
    return layered && path == render::RenderPath::Deferred;
}

bool AddRadiaGatherSceneAverage(const RadiaGatherSceneStep& step, const Array<uint8>& color,
                                RadiaGatherSceneState& state) noexcept {
    Array<Vec3d>& average = step.translucency == RadiaTranslucencyCase::BoxOn ? state.boxAverage
                            : step.translucency == RadiaTranslucencyCase::BoxReflection
                                ? state.probeAverage
                                : state.frontLayerAverage;
    if (color.Size() != PixelCount() * 8 || !average.TryResize(PixelCount())) {
        return false;
    }

    for (usize index = 0; index < PixelCount(); ++index) {
        const Vec3d share = PixelColor(color, index) * (1.0 / GatherAveragedFrames);
        average[index] = step.averaged == 1 ? share : average[index] + share;
    }

    return true;
}

void CheckRadiaGatherScene(const RadiaGatherSceneStep& step, render::RenderPath path,
                           const RadiaGatherSceneImages& images, RadiaGatherSceneState& state,
                           RadiaGatherSceneCheckFn check) noexcept {
    const Array<uint8>& gather = images.gather;
    printf("    scene RG %s, %s\n", path == render::RenderPath::Deferred ? "Deferred" : "Forward+",
           CheckName(step.check));
    const usize pixels =
        static_cast<usize>(RadiaGatherSceneSize.x) * RadiaGatherSceneRows(step, path);
    const usize reflected = RadiaGatherSceneReflects(step, path) ? PixelCount() : 0;
    const bool sized = gather.Size() == pixels * 8 && images.color.Size() == PixelCount() * 8 &&
                       images.reflection.Size() == reflected * 8 &&
                       images.reflectionFrames.Size() == reflected * 2;
    check(sized, "scene RG the images have their sizes");
    if (!sized) {
        return;
    }

    check(IsBackfaceEmpty(gather), "scene RG only two sided foliage gathers behind its surface");
    const render::ViewDesc view = MakeRadiaGatherSceneView(step, path);
    const GatherFrameCounts counts = CountFrames(view, gather);
    if (step.check == RadiaGatherCheck::Moved) {
        // 드러난 곳은 상자의 뒤와 화면의 가장자리뿐이다.
        check(counts.fresh > 0 && counts.fresh * 4 < counts.surface,
              "scene RG only uncovered pixels start their history again");
        check(counts.kept * 4 > counts.surface * 3,
              "scene RG the history follows the surfaces when the camera moves");
        if (reflected > 0) {
            CheckRadiaReflectionFrames(view, images.reflectionFrames, check);
        }

        return;
    }

    if (step.check == RadiaGatherCheck::Translucency) {
        CheckRadiaTranslucency(step.translucency, view,
                               RadiaTranslucencyImages{images.color, state.translucent,
                                                       state.boxAverage, state.probeAverage,
                                                       state.frontLayerAverage, images.volume,
                                                       images.volumeLayout},
                               LightOf(step), check);
        // 이종 볼륨의 세 경우는 모두 SmokeOff와, 상자의 두 반사는 모두 BoxOn과 견준다.
        if (!RadiaTranslucencyLightsSmoke(step.translucency) &&
            step.translucency != RadiaTranslucencyCase::BoxReflection) {
            check(CopyImage(images.color, state.translucent), "scene RG keeps the image before");
        }

        return;
    }

    if (step.check == RadiaGatherCheck::Occlusion || step.check == RadiaGatherCheck::RayOcclusion) {
        CheckRadiaOcclusion(view, RadiaGatherSceneSettings(step).radia, gather, check);
        CheckComposition(view, images, true, check);
        return;
    }

    if (step.reflection > 0) {
        if (reflected > 0) {
            const RadiaReflectionSurfaces surfaces = step.mirrorFloor
                                                         ? RadiaReflectionSurfaces::MirrorFloor
                                                         : RadiaReflectionSurfaces::Rough;
            CheckRadiaReflection(view, images.reflection, LightOf(step), surfaces, check);
        }

        if (step.check == RadiaGatherCheck::Reflection) {
            CheckComposition(view, images, false, check);
        }

        return;
    }

    if (step.check == RadiaGatherCheck::Dark) {
        CheckDarkness(state, gather, check);
        return;
    }

    check(counts.full * 100 >= counts.surface * 95, "scene RG a still view fills its history");
    if (step.check == RadiaGatherCheck::RayTracedGiSingle) {
        CheckSingleBounce(state.rayTraced, gather, check);
        CheckComposition(view, images, false, check);
        return;
    }

    CheckAgainstPaths(step, view, gather, check);
    if (path == render::RenderPath::Deferred &&
        (step.check == RadiaGatherCheck::NoWorldProbes || step.check == RadiaGatherCheck::Sky)) {
        CheckRadiaRoughReflection(view, gather, LightOf(step), check);
    }

    if (step.check == RadiaGatherCheck::Bounce) {
        CheckComposition(view, images, false, check);
        check(CopyImage(gather, state.bounce), "scene RG keeps the first image");
    } else if (step.check == RadiaGatherCheck::RayTracedGi) {
        check(CopyImage(gather, state.rayTraced), "scene RG keeps the ray traced image");
    } else if (step.check == RadiaGatherCheck::NoScreenTraces) {
        CheckSameBrightness(state.bounce, gather, "screen traces", check);
        check(CopyImage(gather, state.bounce), "scene RG keeps the image without screen traces");
    } else if (step.check == RadiaGatherCheck::DistanceFields) {
        CheckSameBrightness(state.bounce, gather, "distance fields", check);
    } else if (step.check == RadiaGatherCheck::HitLighting) {
        CheckHitLightingChanges(state.bounce, gather, check);
    } else if (step.check == RadiaGatherCheck::NoWorldProbes) {
        CheckSameBrightness(state.bounce, gather, "world probes", check);
    }
}

} // namespace sandbox
