#include "MaterialSceneRayShadow.h"

#include "MaterialSceneRadiaCommon.h"
#include "RaySceneReference.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Shared/RaySceneLayout.h>
#include <stdio.h>

namespace sandbox {

using namespace rocks;

namespace {

using platform::PlatformMath;

constexpr double CubeHalf = 50.0;
// 바닥(윗면 z = 0), 상자, 떠 있는 기울인 상자, 벽이다.
const Vec3d ObjectCenters[RayShadowSceneObjects] = {
    Vec3d(0.0, 0.0, -10.0), Vec3d(-20.0, -90.0, 50.0), Vec3d(60.0, 110.0, 110.0),
    Vec3d(290.0, 0.0, 120.0)};
const Vec3d ObjectHalves[RayShadowSceneObjects] = {Vec3d(420.0, 420.0, 10.0),
                                                   Vec3d(45.0, 45.0, 50.0), Vec3d(50.0, 40.0, 30.0),
                                                   Vec3d(10.0, 300.0, 130.0)};
constexpr uint32 TiltedObject = 2;

const Vec3d Camera(-430.0, -20.0, 330.0);
constexpr double CameraPitch = -32.0;
constexpr double CameraYaw = 4.0;
constexpr double CameraFovDegrees = 45.0;
constexpr double LocalRadius = 1500.0;
// 크기가 있는 광원이 픽셀마다 쏘는 광선 수다.
constexpr uint32 SoftSamples = 64;
// 반그림자의 반경이 화면에서 네 픽셀쯤이다. 더 좁으면 잡음 제거가 섞을 이웃과 이력이 없다.
constexpr float SunHalfAngleSine = 0.25f;
constexpr float SphereRadius = 80.0f;
constexpr float RectHalfWidth = 110.0f;
constexpr float RectHalfHeight = 80.0f;
constexpr double SpotOuterDegrees = 42.0;
constexpr double SpotInnerDegrees = 30.0;
// 두 빛 모두 화면의 왼쪽에서 와, 그림자가 물체 뒤에 숨지 않고 오른쪽 바닥에 진다.
const Vec3d ToSun = Vec3d(0.1, -0.6, 0.8).NormalizedOr(Vec3d(0.0, 0.0, 1.0));
const Vec3d LocalPosition(20.0, -330.0, 330.0);
const Vec3d LocalTarget(20.0, 30.0, 20.0);

// CPU의 설정이다. 크기가 있는 광원은 SoftGrid² 방향의 평균을 SoftStride 픽셀마다 구한다.
constexpr uint32 SoftGrid = 12;
constexpr int32 SoftStride = 2;
// 시작 점을 이만큼(cm) 옮겨도 답이 같은 픽셀만 견준다. 그림자의 윤곽이 빠진다.
constexpr double EdgeShift = 0.4;
constexpr double StartLift = 0.1;
constexpr double DirectionalReach = 1.0e6;
// 빛이 이보다 약한 픽셀은 견주지 않는다.
constexpr double MinimumLight = 0.02;
// 크기가 0이면 화면의 값이 이 비율 안에서 같다(half의 반올림).
constexpr double HardTolerance = 0.01;
// 크기가 있으면 표본 64개의 잡음만큼 다르다.
constexpr double SoftPixelTolerance = 0.12;
constexpr double SoftMeanTolerance = 0.03;
constexpr double SoftBiasTolerance = 0.01;
constexpr uint32 MinimumHardPixels = 2000;
constexpr uint32 MinimumShadowPixels = 200;
constexpr uint32 MinimumSoftPixels = 2000;
constexpr uint32 MinimumPenumbraPixels = 300;
// 그림자 맵의 화면과의 차이(빛의 평균에 대한 비율)다.
constexpr double MappedMeanLimit = 0.1;
// 잡음을 없앤 마지막 프레임의 평균 오차는 광선 하나의 화면의 이 비율과 이 값보다 작다. 스펙대로
// 따로 구현한 CPU 모의실험의 값은 가장 큰 방향광이 0.0348(표준편차 0.0009), 비율은 0.31이다.
constexpr double DenoisedShareLimit = 0.35;
constexpr double DenoisedMeanLimit = 0.04;
// 여럿을 켠 화면과 따로 그린 화면의 합의 차이(빛의 합에 대한 비율)다. 잡음만큼만 다르다.
constexpr double SeveralMeanLimit = 0.05;
constexpr double SeveralBiasLimit = 0.02;

bool IsSoft(uint32 light) noexcept {
    return light >= RayShadowSceneFirstSoft && light < RayShadowSceneSoftEnd;
}

render::RenderLightKind KindOf(uint32 light) noexcept {
    constexpr render::RenderLightKind Kinds[RayShadowSceneLights] = {
        render::RenderLightKind::Directional, render::RenderLightKind::Point,
        render::RenderLightKind::Spot,        render::RenderLightKind::Directional,
        render::RenderLightKind::Point,       render::RenderLightKind::Spot,
        render::RenderLightKind::Rect,        render::RenderLightKind::Directional};
    return Kinds[light];
}

const char* NameOf(uint32 light) noexcept {
    constexpr const char* Names[RayShadowSceneLights] = {
        "directional", "point",     "spot", "wide directional",
        "sphere",      "wide spot", "rect", "stationary directional"};
    return Names[light];
}

struct TraceScene {
    explicit TraceScene(Allocator& allocator) noexcept : box(allocator) {
        ready = box.BuildBox(Vec3d::Splat(CubeHalf));
        for (uint32 object = 0; object < RayShadowSceneObjects; ++object) {
            instances[object].mesh = &box;
            instances[object].localToWorld = RayShadowSceneTransform(object);
            for (uint32& flags : instances[object].sectionFlags) {
                flags = render::RayGeometryCastShadow;
            }
        }
    }

    RayTestHit Trace(const Vec3d& start, const Vec3d& direction, double reach,
                     uint32 mask) const noexcept {
        RayTestRay ray;
        ray.start = start;
        ray.direction = direction;
        ray.maximum = reach;
        ray.mask = mask;
        return TraceRayTestScene(instances, ray);
    }

    RayTestMesh box;
    RayTestInstance instances[RayShadowSceneObjects];
    bool ready = false;
};

struct LightSample {
    Vec3d direction;
    double reach = 0.0;
    double weight = 1.0;
};

// normal에 수직인 두 단위 벡터다.
void MakeAxes(const Vec3d& normal, Vec3d& first, Vec3d& second) noexcept {
    const Vec3d helper = math::Abs(normal.z) < 0.9 ? Vec3d(0.0, 0.0, 1.0) : Vec3d(1.0, 0.0, 0.0);
    first = Cross(helper, normal).NormalizedOr(Vec3d(1.0, 0.0, 0.0));
    second = Cross(normal, first);
}

// 자리에서 본 광원의 (u, v) 표본이다. 원뿔과 구는 입체각에 고르고, 사각형은 면적에 고르게 골라
// 입체각의 비율을 곱한다.
LightSample SampleLight(const render::RenderLightDesc& light, const Vec3d& position, double u,
                        double v) noexcept {
    LightSample sample;
    if (light.kind == render::RenderLightKind::Rect) {
        const Vec3d axisX = Cross(light.tangent, light.direction);
        const Vec3d toPoint =
            light.position + axisX * ((u * 2.0 - 1.0) * static_cast<double>(light.sourceRadius)) +
            light.tangent * ((v * 2.0 - 1.0) * static_cast<double>(light.sourceLength)) - position;
        sample.reach = toPoint.Length();
        sample.direction = toPoint * (1.0 / sample.reach);
        sample.weight =
            math::Max(Dot(sample.direction, light.direction), 0.0) / (sample.reach * sample.reach);
        return sample;
    }

    const bool directional = light.kind == render::RenderLightKind::Directional;
    const Vec3d toCenter = light.position - position;
    const double distance = directional ? 1.0 : toCenter.Length();
    const Vec3d axis = directional ? light.direction : toCenter * (1.0 / distance);
    const double sine = static_cast<double>(light.sourceRadius) / distance;
    const double cosine = 1.0 - u * (1.0 - math::Sqrt(1.0 - sine * sine));
    const double across = math::Sqrt(math::Max(1.0 - cosine * cosine, 0.0));
    const double angle = 2.0 * math::Pi<double> * v;
    Vec3d first;
    Vec3d second;
    MakeAxes(axis, first, second);
    sample.direction = (axis * cosine + first * (across * PlatformMath::Cos(angle)) +
                        second * (across * PlatformMath::Sin(angle)))
                           .NormalizedOr(axis);
    const double radius = static_cast<double>(light.sourceRadius);
    const double offset = distance * across;
    sample.reach = directional ? DirectionalReach
                               : distance * cosine -
                                     math::Sqrt(math::Max(radius * radius - offset * offset, 0.0));
    return sample;
}

// 크기가 0인 광원이 보이는가다. 시작 점을 옮기면 답이 바뀌는 자리는 거짓을 돌려준다.
bool HardVisibility(const TraceScene& scene, const render::RenderLightDesc& light,
                    const RayTestHit& hit, const Vec3d& position, bool& visible) noexcept {
    Vec3d first;
    Vec3d second;
    MakeAxes(hit.normal, first, second);
    const Vec3d shifts[] = {Vec3d(), first * EdgeShift, first * -EdgeShift, second * EdgeShift,
                            second * -EdgeShift};
    bool stable = true;
    for (uint32 index = 0; index < 5 && stable; ++index) {
        const Vec3d start = position + hit.normal * StartLift + shifts[index];
        const LightSample sample = SampleLight(light, start, 0.0, 0.0);
        const RayTestHit blocker =
            scene.Trace(start, sample.direction, sample.reach, render::RayMaskOpaqueShadow);
        stable = !blocker.ambiguous && (index == 0 || blocker.found != visible);
        visible = !blocker.found;
    }

    return stable;
}

double SoftVisibility(const TraceScene& scene, const render::RenderLightDesc& light,
                      const RayTestHit& hit, const Vec3d& position) noexcept {
    const Vec3d start = position + hit.normal * StartLift;
    double seen = 0.0;
    double total = 0.0;
    for (uint32 index = 0; index < SoftGrid * SoftGrid; ++index) {
        const LightSample sample = SampleLight(light, start, (index % SoftGrid + 0.5) / SoftGrid,
                                               (index / SoftGrid + 0.5) / SoftGrid);
        total += sample.weight;
        // 표면 뒤로 가는 방향은 막힌 것이다.
        if (Dot(sample.direction, hit.normal) > 0.0 &&
            !scene.Trace(start, sample.direction, sample.reach, render::RayMaskOpaqueShadow)
                 .found) {
            seen += sample.weight;
        }
    }

    return seen / total;
}

// 견줄 픽셀 하나다.
struct ShadowSample {
    int32 pixel = 0;
    // 자체발광과, 그림자가 없을 때 광원이 더하는 빛(빨강)이다.
    double unlit = 0.0;
    double full = 0.0;
    // CPU가 구한 보이는 비율이다.
    double expected = 0.0;
};

// 빛이 넉넉하고 CPU의 답이 뚜렷한 픽셀을 모은다. 할당에 실패하면 거짓이다.
bool GatherShadowSamples(const TraceScene& scene, uint32 light, const RayShadowSceneImages& images,
                         Array<ShadowSample>& samples) noexcept {
    const render::ViewDesc view = MakeRayShadowSceneView();
    const radia_test::RadiaCameraRays rays(view, RayShadowSceneSize);
    const render::RenderLightDesc desc = RayShadowSceneLight(light, RayShadowScenePhase::Traced);
    const Array<uint8>& unlit = images.Of(RayShadowSceneImage::Unlit);
    const Array<uint8>& unshadowed = images.Of(RayShadowSceneImage::Unshadowed);
    const bool soft = IsSoft(light);
    const int32 stride = soft ? SoftStride : 1;
    for (int32 y = 0; y < RayShadowSceneSize.y; y += stride) {
        for (int32 x = 0; x < RayShadowSceneSize.x; x += stride) {
            ShadowSample sample;
            sample.pixel = y * RayShadowSceneSize.x + x;
            const usize pixel = static_cast<usize>(sample.pixel);
            sample.unlit = radia_test::PixelColor(unlit, pixel).x;
            sample.full = radia_test::PixelColor(unshadowed, pixel).x - sample.unlit;
            if (!(sample.full > MinimumLight)) {
                continue;
            }

            const Vec3d direction = rays.DirectionOf(x, y);
            const RayTestHit hit = scene.Trace(view.cameraLocation, direction, DirectionalReach,
                                               render::RayMaskOpaque);
            if (!hit.found || hit.ambiguous) {
                continue;
            }

            const Vec3d position = view.cameraLocation + direction * hit.distance;
            if (soft) {
                sample.expected = SoftVisibility(scene, desc, hit, position);
            } else {
                bool visible = false;
                if (!HardVisibility(scene, desc, hit, position, visible)) {
                    continue;
                }

                sample.expected = visible ? 1.0 : 0.0;
            }

            if (!samples.TryPushBack(sample)) {
                return false;
            }
        }
    }

    return true;
}

// 화면 하나가 CPU의 답에서 벗어난 만큼의 평균이다. 값이 유한하지 않으면 NaN이다.
double MeanShadowError(const Array<uint8>& image, const Array<ShadowSample>& samples) noexcept {
    double sum = 0.0;
    for (const ShadowSample& sample : samples) {
        const double lit =
            radia_test::PixelColor(image, static_cast<usize>(sample.pixel)).x - sample.unlit;
        sum += math::Abs(lit / sample.full - sample.expected);
    }

    return sum / math::Max(static_cast<double>(samples.Size()), 1.0);
}

bool SameBytes(const Array<uint8>& a, const Array<uint8>& b) noexcept {
    return a.Size() == b.Size() && platform::MemoryEquals(a.Data(), b.Data(), a.Size());
}

} // namespace

Mat4d RayShadowSceneTransform(uint32 object) noexcept {
    const Rotator<double> turn =
        object == TiltedObject ? Rotator<double>(20.0, 35.0, 15.0) : Rotator<double>(0.0, 0.0, 0.0);
    return Mat4d::Scale(ObjectHalves[object] * (1.0 / CubeHalf)) *
           MakeRotation(turn.ToQuaternion()) * Mat4d::Translation(ObjectCenters[object]);
}

bool BuildRayShadowSceneSteps(bool traces, Array<RayShadowSceneStep>& steps) noexcept {
    using Phase = RayShadowScenePhase;
    using Image = RayShadowSceneImage;
    const auto add = [&](Phase phase, Image image, uint32 light, bool comparesTraced = false,
                         bool comparesDenoised = false) noexcept {
        return steps
            .TryPushBack(RayShadowSceneStep{phase, image, light, comparesTraced, comparesDenoised})
            .IsOk();
    };
    bool ok = add(Phase::Unlit, Image::Unlit, 0);
    for (uint32 light = 0; ok && light < RayShadowSceneLights; ++light) {
        // 광선이 없으면 이 광원의 그림자는 물체별 그림자뿐이라 그림자 맵의 화면과 다르다.
        if (light == RayShadowSceneStationary && !traces) {
            continue;
        }

        ok = add(Phase::Unshadowed, Image::Unshadowed, light) &&
             add(Phase::Traced, Image::Traced, light) &&
             add(Phase::Mapped, Image::Mapped, light, true);
        if (!traces) {
            continue;
        }

        if (!IsSoft(light)) {
            ok = ok && add(Phase::Denoised, Image::DenoisedLast, light, false, true);
            continue;
        }

        ok = ok && add(Phase::Raw, Image::Raw, light);
        for (uint32 index = 0; ok && index < RayShadowSceneDenoisedFrames; ++index) {
            ok = add(Phase::Denoised, index == 0 ? Image::DenoisedFirst : Image::DenoisedLast,
                     light);
        }

        ok = ok && add(Phase::Restarted, Image::Restarted, light, false, true);
    }

    // 크기가 있는 광원을 모두 켠다. 마지막 프레임에는 첫 광원을 빼, 지난 신호의 층 수와 자리가
    // 이번과 다르다.
    for (uint32 index = 0; ok && traces && index < RayShadowSceneDenoisedFrames; ++index) {
        ok = add(Phase::Several, Image::Several, RayShadowSceneFirstSoft);
    }

    if (ok && traces) {
        steps[steps.Size() - 1].comparesSeveral = true;
        ok = add(Phase::Several, Image::Several, RayShadowSceneFirstSoft + 1);
        if (ok) {
            steps[steps.Size() - 1].comparesSeveral = true;
        }
    }

    return ok;
}

render::RenderLightDesc RayShadowSceneLight(uint32 light, RayShadowScenePhase phase) noexcept {
    const bool mapped =
        phase == RayShadowScenePhase::Mapped || phase == RayShadowScenePhase::Unshadowed;
    render::RenderLightDesc desc;
    desc.kind = KindOf(light);
    desc.castShadows = phase != RayShadowScenePhase::Unshadowed;
    desc.rayShadow =
        mapped ? render::RenderRayShadowMode::Disabled : render::RenderRayShadowMode::Enabled;
    desc.rayShadowSamples = IsSoft(light) && phase == RayShadowScenePhase::Traced ? SoftSamples : 1;
    if (desc.kind == render::RenderLightKind::Directional) {
        desc.direction = ToSun;
        desc.color = Vec3d(3.0, 2.5, 2.0);
        desc.dynamicShadowDistance = 1500.0;
        desc.sourceRadius = IsSoft(light) ? SunHalfAngleSine : 0.0f;
        // 그림자 맵의 화면은 견줄 기준이라 보통 태양으로 그린다.
        if (light == RayShadowSceneStationary && !mapped) {
            desc.mobility = render::RenderLightMobility::Stationary;
            desc.castStaticShadows = true;
            desc.precomputedValid = true;
            desc.shadowMapChannel = 0;
            desc.dynamicShadowDistance = 0.0;
        }
    } else {
        desc.position = LocalPosition;
        desc.direction = (LocalPosition - LocalTarget).NormalizedOr(Vec3d(0.0, 0.0, 1.0));
        desc.color = Vec3d(3.0e5, 2.5e5, 2.0e5);
        desc.attenuationRadius = LocalRadius;
        desc.sourceRadius = IsSoft(light) ? SphereRadius : 0.0f;
    }

    Vec3d bitangent;
    MakeAxes(desc.direction, desc.tangent, bitangent);
    if (desc.kind == render::RenderLightKind::Spot) {
        const double outer = PlatformMath::Cos(math::DegreesToRadians(SpotOuterDegrees));
        const double inner = PlatformMath::Cos(math::DegreesToRadians(SpotInnerDegrees));
        desc.cosOuterCone = static_cast<float>(outer);
        desc.invCosConeDifference = static_cast<float>(1.0 / (inner - outer));
    } else if (desc.kind == render::RenderLightKind::Rect) {
        desc.sourceRadius = RectHalfWidth;
        desc.sourceLength = RectHalfHeight;
    }

    return desc;
}

render::ViewDesc MakeRayShadowSceneView() noexcept {
    render::ViewDesc view = radia_test::MakeRadiaSceneView(RayShadowSceneSize);
    view.cameraLocation = Camera;
    view.cameraRotation = Rotator<double>(CameraPitch, CameraYaw, 0.0);
    view.horizontalFov = math::DegreesToRadians(CameraFovDegrees);
    view.renderPath = render::RenderPath::Deferred;
    return view;
}

void CheckRayShadowScene(uint32 light, const RayShadowSceneImages& images, bool traces,
                         RayShadowSceneCheckFn check) noexcept {
    const char* const name = NameOf(light);
    const Array<uint8>& tracedImage = images.Of(RayShadowSceneImage::Traced);
    const Array<uint8>& mappedImage = images.Of(RayShadowSceneImage::Mapped);
    if (!traces) {
        const bool same = SameBytes(tracedImage, mappedImage);
        if (!same) {
            printf("    scene RS %s light: the fallback differs from shadow maps\n", name);
        }

        check(same, "scene RS a device without rays reads shadow maps");
        return;
    }

    SystemAllocator allocator;
    const TraceScene scene(allocator);
    Array<ShadowSample> samples(allocator);
    const bool ready = scene.ready && GatherShadowSamples(scene, light, images, samples);
    check(ready, "scene RS the reference is built");
    if (!ready) {
        return;
    }

    const bool soft = IsSoft(light);
    uint32 shadowed = 0;
    uint32 penumbra = 0;
    uint32 wrong = 0;
    int32 firstWrong = -1;
    double worst = 0.0;
    double errorSum = 0.0;
    double biasSum = 0.0;
    for (const ShadowSample& sample : samples) {
        const double traced =
            radia_test::PixelColor(tracedImage, static_cast<usize>(sample.pixel)).x - sample.unlit;
        const double expected = sample.expected;
        shadowed += expected < 0.5 ? 1u : 0u;
        penumbra += expected > 0.1 && expected < 0.9 ? 1u : 0u;
        // half의 반올림은 전체 값에 비례한다.
        const double error = traced / sample.full - expected;
        const double tolerance =
            soft ? SoftPixelTolerance : HardTolerance + HardTolerance * sample.unlit / sample.full;
        errorSum += math::Abs(error);
        biasSum += error;
        worst = math::Max(worst, math::Abs(error));
        // NaN도 틀린 값이다.
        if (!(math::Abs(error) <= tolerance)) {
            firstWrong = firstWrong < 0 ? sample.pixel : firstWrong;
            ++wrong;
        }
    }

    const Array<uint8>& unlitImage = images.Of(RayShadowSceneImage::Unlit);
    const Array<uint8>& fullImage = images.Of(RayShadowSceneImage::Unshadowed);
    double lightSum = 0.0;
    double mappedSum = 0.0;
    for (int32 index = 0; index < RayShadowSceneSize.x * RayShadowSceneSize.y; ++index) {
        const usize pixel = static_cast<usize>(index);
        lightSum +=
            (radia_test::PixelColor(fullImage, pixel) - radia_test::PixelColor(unlitImage, pixel))
                .x;
        mappedSum += math::Abs((radia_test::PixelColor(tracedImage, pixel) -
                                radia_test::PixelColor(mappedImage, pixel))
                                   .x);
    }

    const uint32 compared = static_cast<uint32>(samples.Size());
    const double count = math::Max(static_cast<double>(compared), 1.0);
    const double mappedMean = mappedSum / math::Max(lightSum, 1.0e-6);
    printf("    scene RS %s light: %u pixels compared, %u in shadow, %u in penumbra; error mean "
           "%.4f, bias %.4f, worst %.4f; %u wrong (first at %d, %d); shadow maps differ by %.4f\n",
           name, compared, shadowed, penumbra, errorSum / count, biasSum / count, worst, wrong,
           firstWrong % RayShadowSceneSize.x, firstWrong / RayShadowSceneSize.x, mappedMean);
    check(compared >= (soft ? MinimumSoftPixels : MinimumHardPixels) &&
              (soft ? penumbra >= MinimumPenumbraPixels : shadowed >= MinimumShadowPixels),
          "scene RS the light makes shadows to compare");
    if (soft) {
        // 표본의 잡음은 드물게 크다.
        check(wrong * 50 <= compared, "scene RS soft shadows match the light's visible share");
        check(errorSum / count <= SoftMeanTolerance &&
                  math::Abs(biasSum / count) <= SoftBiasTolerance,
              "scene RS soft shadows are unbiased");
    } else {
        check(wrong == 0, "scene RS hard shadows match rays traced on the CPU");
    }

    check(mappedMean <= MappedMeanLimit, "scene RS traced shadows are close to shadow maps");
    check(!SameBytes(tracedImage, mappedImage), "scene RS traced shadows are not shadow maps");
}

void CheckRayShadowDenoise(uint32 light, const RayShadowSceneImages& images,
                           RayShadowSceneCheckFn check) noexcept {
    const Array<uint8>& last = images.Of(RayShadowSceneImage::DenoisedLast);
    if (!IsSoft(light)) {
        check(SameBytes(last, images.Of(RayShadowSceneImage::Traced)),
              "scene RS the denoiser leaves lights without a size alone");
        return;
    }

    SystemAllocator allocator;
    const TraceScene scene(allocator);
    Array<ShadowSample> samples(allocator);
    const bool ready = scene.ready && GatherShadowSamples(scene, light, images, samples);
    check(ready, "scene RS the reference is built");
    if (!ready) {
        return;
    }

    const double raw = MeanShadowError(images.Of(RayShadowSceneImage::Raw), samples);
    const double first = MeanShadowError(images.Of(RayShadowSceneImage::DenoisedFirst), samples);
    const double settled = MeanShadowError(last, samples);
    const double restarted = MeanShadowError(images.Of(RayShadowSceneImage::Restarted), samples);
    printf("    scene RS %s light with one ray: mean error %.4f raw, %.4f denoised, %.4f after %u "
           "frames, %.4f after the light is replaced\n",
           NameOf(light), raw, first, settled, RayShadowSceneDenoisedFrames, restarted);
    check(settled <= DenoisedMeanLimit && settled <= raw * DenoisedShareLimit,
          "scene RS the denoiser removes the noise of one ray");
    check(settled < first, "scene RS the denoiser gathers its previous frames");
    check(restarted > settled, "scene RS a new light starts without a history");
}

void CheckRayShadowSeveral(uint32 firstLight, const RayShadowSceneImages& images,
                           RayShadowSceneCheckFn check) noexcept {
    const Array<uint8>& unlitImage = images.Of(RayShadowSceneImage::Unlit);
    const Array<uint8>& severalImage = images.Of(RayShadowSceneImage::Several);
    double lightSum = 0.0;
    double errorSum = 0.0;
    double biasSum = 0.0;
    for (int32 index = 0; index < RayShadowSceneSize.x * RayShadowSceneSize.y; ++index) {
        const usize pixel = static_cast<usize>(index);
        const double unlit = radia_test::PixelColor(unlitImage, pixel).x;
        double expected = 0.0;
        for (uint32 light = firstLight; light < RayShadowSceneSoftEnd; ++light) {
            expected += radia_test::PixelColor(images.alone[light], pixel).x - unlit;
        }

        const double error = radia_test::PixelColor(severalImage, pixel).x - unlit - expected;
        lightSum += expected;
        errorSum += math::Abs(error);
        biasSum += error;
    }

    const double scale = 1.0 / math::Max(lightSum, 1.0e-6);
    printf("    scene RS %u lights together: mean error %.4f, bias %.4f of the light\n",
           RayShadowSceneSoftEnd - firstLight, errorSum * scale, biasSum * scale);
    // NaN도 틀린 값이다.
    check(lightSum > 0.0 && errorSum * scale <= SeveralMeanLimit &&
              math::Abs(biasSum * scale) <= SeveralBiasLimit,
          "scene RS several lights add up to the same lights drawn alone");
}

} // namespace sandbox
