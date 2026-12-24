#include "MaterialSceneRadiaLighting.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <Platform/PlatformMath.h>
#include <stdio.h>

using namespace rocks;

namespace sandbox {

namespace {

using render::RadiaVisualization;

// 물체마다의 가운데와 반 크기(cm)다: 바닥(윗면 z = 0), 벽(+Y 면이 장면을 본다), 상자.
const Vec3d RadiaLightingCenters[RadiaLightingSceneObjects] = {
    Vec3d(0.0, 0.0, -20.0), Vec3d(0.0, -420.0, 130.0), Vec3d(110.0, -60.0, 120.0)};
const Vec3d RadiaLightingHalves[RadiaLightingSceneObjects] = {
    Vec3d(400.0, 400.0, 20.0), Vec3d(400.0, 20.0, 150.0), Vec3d(70.0, 70.0, 120.0)};
constexpr double RadiaLightingCubeHalf = 50.0;

const Vec3d RadiaLightingCamera(-330.0, 260.0, 380.0);
constexpr double RadiaLightingPitch = -40.0;
constexpr double RadiaLightingYaw = -38.0;
// 해를 향한 방향이다. 그림자가 카메라 쪽(−X, −Y)으로 진다.
const Vec3d RadiaLightingToSun(0.36, 0.48, 0.8);
const Vec3d RadiaLightingSunColor(6.0, 5.0, 4.0);

// M_LitConstant다: 금속의 반사가 확산에 더해진다(장면 RD와 같다).
const Vec3d RadiaLightingBaseColor(0.8, 0.5, 0.3);
constexpr double RadiaLightingMetallic = 0.25;
constexpr double RadiaLightingDielectricF0 = 0.04;
constexpr double RadiaLightingRoughSpecular = 0.45;
constexpr double RadiaLightingEmissive = 0.01;

// 면의 가장자리와 다른 물체에서 이만큼(cm) 안은 견주지 않는다.
constexpr double RadiaLightingEdgeMargin = 25.0;
constexpr double RadiaLightingMeshShadowMargin = 15.0;
constexpr double RadiaLightingGlobalShadowMargin = 20.0;
// 11·10 bit float와 8 bit 색의 오차를 더한 것이다.
constexpr double RadiaLightingRelativeTolerance = 0.06;
constexpr double RadiaLightingColorTolerance = 0.02;
constexpr double RadiaLightingNormalTolerance = 0.06;
// 틀려도 되는 화소의 비율이다(1 / 값).
constexpr uint32 RadiaLightingWrongShare = 100;

Vec3d LitConstantColor() noexcept {
    const Vec3d f0 = Vec3d::Splat(RadiaLightingDielectricF0 * (1.0 - RadiaLightingMetallic)) +
                     RadiaLightingBaseColor * RadiaLightingMetallic;
    return RadiaLightingBaseColor * (1.0 - RadiaLightingMetallic) + f0 * RadiaLightingRoughSpecular;
}

// 거리장 추적과 무관한 광선이 만난 면이다.
struct RadiaLightingHit {
    bool found = false;
    uint32 object = 0;
    double distance = 0.0;
    Vec3d position;
    Vec3d normal;
};

// 물체의 상자를 margin만큼 넓혀(음수면 줄여) 광선과 만나는 구간이다. 만나지 않으면 거짓이다.
bool CrossesObject(uint32 object, const Vec3d& start, const Vec3d& direction, double margin,
                   double& outEnter, uint32& outAxis) noexcept {
    double enter = 0.0;
    double leave = 1.0e9;
    uint32 axis = 3;
    for (uint32 index = 0; index < 3; ++index) {
        const double half = RadiaLightingHalves[object][index] + margin;
        const double relative = start[index] - RadiaLightingCenters[object][index];
        if (half <= 0.0) {
            return false;
        }

        if (math::Abs(direction[index]) < 1.0e-9) {
            if (math::Abs(relative) > half) {
                return false;
            }

            continue;
        }

        const double first = (-half - relative) / direction[index];
        const double second = (half - relative) / direction[index];
        const double nearest = math::Min(first, second);
        if (nearest > enter) {
            enter = nearest;
            axis = index;
        }

        leave = math::Min(leave, math::Max(first, second));
    }

    outEnter = enter;
    outAxis = axis;
    return enter < leave;
}

RadiaLightingHit TraceObjects(const Vec3d& start, const Vec3d& direction) noexcept {
    RadiaLightingHit hit;
    for (uint32 object = 0; object < RadiaLightingSceneObjects; ++object) {
        double enter = 0.0;
        uint32 axis = 3;
        if (CrossesObject(object, start, direction, 0.0, enter, axis) && axis < 3 &&
            (!hit.found || enter < hit.distance)) {
            hit.found = true;
            hit.object = object;
            hit.distance = enter;
            const double side = direction[axis] > 0.0 ? -1.0 : 1.0;
            hit.normal =
                Vec3d(axis == 0 ? side : 0.0, axis == 1 ? side : 0.0, axis == 2 ? side : 0.0);
        }
    }

    hit.position = start + direction * hit.distance;
    return hit;
}

// 면의 안쪽이고 다른 물체에서 멀어서, 거리장의 둥근 모서리가 결과를 바꾸지 않는 자리인가다.
bool IsClearHit(const RadiaLightingHit& hit, const Vec3d& start, const Vec3d& direction) noexcept {
    const Vec3d relative = hit.position - RadiaLightingCenters[hit.object];
    for (uint32 axis = 0; axis < 3; ++axis) {
        const double edge = RadiaLightingHalves[hit.object][axis] - math::Abs(relative[axis]);
        if (hit.normal[axis] == 0.0 && edge < RadiaLightingEdgeMargin) {
            return false;
        }
    }

    for (uint32 object = 0; object < RadiaLightingSceneObjects; ++object) {
        double enter = 0.0;
        uint32 axis = 3;
        if (object != hit.object &&
            CrossesObject(object, start, direction, RadiaLightingEdgeMargin, enter, axis) &&
            enter < hit.distance + RadiaLightingEdgeMargin) {
            return false;
        }
    }

    return true;
}

enum class RadiaLightingShade : uint8 {
    Lit,
    Shadow,
    Unknown
};

RadiaLightingShade ShadeOf(const RadiaLightingHit& hit, double margin) noexcept {
    if (Dot(hit.normal, RadiaLightingToSun) <= 0.0) {
        return RadiaLightingShade::Shadow;
    }

    bool close = false;
    for (uint32 object = 0; object < RadiaLightingSceneObjects; ++object) {
        double enter = 0.0;
        uint32 axis = 3;
        if (object == hit.object) {
            continue;
        }

        if (CrossesObject(object, hit.position, RadiaLightingToSun, -margin, enter, axis)) {
            return RadiaLightingShade::Shadow;
        }

        close =
            close || CrossesObject(object, hit.position, RadiaLightingToSun, margin, enter, axis);
    }

    return close ? RadiaLightingShade::Unknown : RadiaLightingShade::Lit;
}

Vec3d PixelColor(const Array<uint8>& image, uint32 index) noexcept {
    const uint16* halves = reinterpret_cast<const uint16*>(image.Data()) + usize{index} * 4;
    return Vec3d(static_cast<double>(platform::PlatformMath::HalfToFloat(halves[0])),
                 static_cast<double>(platform::PlatformMath::HalfToFloat(halves[1])),
                 static_cast<double>(platform::PlatformMath::HalfToFloat(halves[2])));
}

double LargestError(const Vec3d& left, const Vec3d& right) noexcept {
    return math::Max(math::Max(math::Abs(left.x - right.x), math::Abs(left.y - right.y)),
                     math::Abs(left.z - right.z));
}

// 성분마다의 상대 오차의 가장 큰 값이다. 0에 가까우면 floor에 견준다.
double LargestRelativeError(const Vec3d& value, const Vec3d& expected, double floor) noexcept {
    double error = 0.0;
    for (uint32 axis = 0; axis < 3; ++axis) {
        error = math::Max(error, math::Abs(value[axis] - expected[axis]) /
                                     math::Max(math::Abs(expected[axis]), floor));
    }

    return error;
}

const char* StepName(RadiaVisualization mode) noexcept {
    switch (mode) {
    case RadiaVisualization::Scene:
        return "scene";
    case RadiaVisualization::SurfaceCache:
        return "surface cache";
    case RadiaVisualization::GeometryNormals:
        return "geometry normals";
    case RadiaVisualization::Albedo:
        return "albedo";
    case RadiaVisualization::Normals:
        return "normals";
    case RadiaVisualization::Emissive:
        return "emissive";
    case RadiaVisualization::CardWeights:
        return "card weights";
    case RadiaVisualization::DirectLighting:
        return "direct lighting";
    case RadiaVisualization::DirectLightingUpdates:
        return "direct lighting updates";
    case RadiaVisualization::None:
    case RadiaVisualization::CardPlacement:
        break;
    }

    return "unknown";
}

// 견줄 프레임들이다.
constexpr RadiaLightingSceneStep RadiaLightingSteps[] = {
    {RadiaVisualization::GeometryNormals, false, true},
    {RadiaVisualization::Albedo, false, true},
    {RadiaVisualization::Normals, false, true},
    {RadiaVisualization::DirectLighting, false, true},
    {RadiaVisualization::Scene, false, true},
    {RadiaVisualization::SurfaceCache, false, true},
    {RadiaVisualization::GeometryNormals, true, true},
    {RadiaVisualization::Albedo, true, true},
    {RadiaVisualization::Normals, true, true},
    {RadiaVisualization::DirectLighting, true, true},
    {RadiaVisualization::Scene, true, true},
    {RadiaVisualization::SurfaceCache, true, true},
    {RadiaVisualization::Emissive, true, true},
    {RadiaVisualization::CardWeights, true, true},
    {RadiaVisualization::DirectLightingUpdates, true, true},
    {RadiaVisualization::DirectLighting, true, false},
    {RadiaVisualization::Scene, false, false}};
constexpr uint32 RadiaLightingStepCount =
    static_cast<uint32>(sizeof(RadiaLightingSteps) / sizeof(RadiaLightingSteps[0]));

// 화소 하나의 오차가 허용값의 몇 배인가다.
double PixelError(RadiaVisualization mode, const Vec3d& value, const RadiaLightingHit& hit,
                  bool lit) noexcept {
    const double cosine = lit ? math::Max(Dot(hit.normal, RadiaLightingToSun), 0.0) : 0.0;
    const Vec3d irradiance = RadiaLightingSunColor * cosine;
    const Vec3d albedo = LitConstantColor();
    switch (mode) {
    case RadiaVisualization::GeometryNormals:
    case RadiaVisualization::Normals:
        return LargestError(value, hit.normal * 0.5 + Vec3d::Splat(0.5)) /
               RadiaLightingNormalTolerance;
    case RadiaVisualization::Albedo:
        return LargestError(value, albedo) / RadiaLightingColorTolerance;
    case RadiaVisualization::Emissive:
        return LargestRelativeError(value, Vec3d::Splat(RadiaLightingEmissive), 1.0) /
               (RadiaLightingEmissive * RadiaLightingRelativeTolerance);
    case RadiaVisualization::DirectLighting:
        return LargestRelativeError(value, irradiance, 0.2) / RadiaLightingRelativeTolerance;
    case RadiaVisualization::DirectLightingUpdates:
        // 이번 프레임에 모두 비췄다.
        return LargestError(value, Vec3d::Splat(1.0)) / RadiaLightingColorTolerance;
    case RadiaVisualization::CardWeights:
        // 카드마다의 색은 정하지 않는다. 읽지 못한 곳만 검정이다.
        return value.LengthSquared() > 0.0 ? 0.0 : 2.0;
    default:
        break;
    }

    const Vec3d diffuse(albedo.x * irradiance.x, albedo.y * irradiance.y, albedo.z * irradiance.z);
    const Vec3d expected = diffuse * (1.0 / math::Pi<double>)+Vec3d::Splat(RadiaLightingEmissive);
    return LargestRelativeError(value, expected, 0.05) / RadiaLightingRelativeTolerance;
}

} // namespace

uint32 RadiaLightingSceneFrames() noexcept {
    return RadiaLightingWarmupFrames + RadiaLightingStepCount;
}

RadiaLightingSceneStep RadiaLightingSceneStepOf(uint32 frame) noexcept {
    return frame < RadiaLightingWarmupFrames
               ? RadiaLightingSceneStep{}
               : RadiaLightingSteps[math::Min(frame - RadiaLightingWarmupFrames,
                                              RadiaLightingStepCount - 1)];
}

Mat4d RadiaLightingSceneTransform(uint32 object) noexcept {
    return Mat4d::Scale(RadiaLightingHalves[object] * (1.0 / RadiaLightingCubeHalf)) *
           Mat4d::Translation(RadiaLightingCenters[object]);
}

render::RenderLightDesc RadiaLightingSceneSun() noexcept {
    render::RenderLightDesc light;
    light.kind = render::RenderLightKind::Directional;
    light.direction = RadiaLightingToSun;
    light.tangent = Vec3d(0.8, -0.6, 0.0);
    light.color = RadiaLightingSunColor;
    light.castShadows = true;
    light.dynamicShadowDistance = 2000.0;
    return light;
}

render::ViewDesc MakeRadiaLightingSceneView(const RadiaLightingSceneStep& step) noexcept {
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.cameraLocation = RadiaLightingCamera;
    view.cameraRotation = Rotator<double>(RadiaLightingPitch, RadiaLightingYaw, 0.0);
    view.renderSize = RadiaLightingSceneSize;
    view.bufferSize = view.renderSize;
    view.outputSize = view.renderSize;
    view.motionBlur = false;
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = 0.0f;
    view.post.screenSpaceReflectionIntensity = 0.0f;
    view.post.exposureMethod = render::AutoExposureMethod::Manual;
    view.post.applyPhysicalCameraExposure = false;
    view.radiaVisualization = step.mode;
    return view;
}

render::RendererSystemSettings
RadiaLightingSceneSettings(const RadiaLightingSceneStep& step) noexcept {
    render::RendererSystemSettings settings;
    settings.distanceFields.global.clipmapExtent = 600.0f;
    settings.distanceFields.global.clipmaps = 2;
    settings.distanceFields.global.staggeredUpdates = false;
    settings.radia.atlasSize = 2048;
    settings.radia.captureFactor = 1.0f;
    settings.radia.refreshFraction = 0.0f;
    settings.radia.texelDensityScale = 1000.0f;
    settings.radia.lighting.updateAll = true;
    settings.radia.lighting.meshDistanceFields = step.meshShadows;
    settings.radia.visualize.meshTraceDistance = step.meshTraces ? 100000.0f : 0.0f;
    return settings;
}

void CheckRadiaLightingScene(const RadiaLightingSceneStep& step, const Array<uint8>& image,
                             RadiaLightingSceneCheck check) noexcept {
    const uint32 width = static_cast<uint32>(RadiaLightingSceneSize.x);
    const uint32 height = static_cast<uint32>(RadiaLightingSceneSize.y);
    check(image.Size() == usize{width} * height * 8, "scene RL the image has its size");
    if (image.Size() != usize{width} * height * 8) {
        return;
    }

    const render::ViewDesc view = MakeRadiaLightingSceneView(step);
    const double tangent = platform::PlatformMath::Sin(view.horizontalFov * 0.5) /
                           platform::PlatformMath::Cos(view.horizontalFov * 0.5);
    const double aspect = static_cast<double>(height) / width;
    const Quatd rotation = view.cameraRotation.ToQuaternion();
    const double shadowMargin =
        step.meshShadows ? RadiaLightingMeshShadowMargin : RadiaLightingGlobalShadowMargin;
    const bool shaded = step.mode == RadiaVisualization::Scene ||
                        step.mode == RadiaVisualization::SurfaceCache ||
                        step.mode == RadiaVisualization::DirectLighting;
    uint32 surface = 0;
    uint32 unread = 0;
    uint32 compared[RadiaLightingSceneObjects] = {};
    uint32 shadowed = 0;
    uint32 wrong = 0;
    double worst = 0.0;
    for (uint32 index = 0; index < width * height; ++index) {
        const double x = ((index % width + 0.5) / width * 2.0 - 1.0) * tangent;
        const double y = (1.0 - (index / width + 0.5) / height * 2.0) * tangent * aspect;
        const Vec3d direction = rotation.RotateVector(Vec3d(1.0, x, y).TryNormalize().Value());
        const RadiaLightingHit hit = TraceObjects(view.cameraLocation, direction);
        if (!hit.found) {
            continue;
        }

        const Vec3d value = PixelColor(image, index);
        ++surface;
        // 카드가 없는 곳은 노랑, 읽지 못한 곳은 분홍이다. 이 장면의 빛은 어느 쪽과도 다르다.
        const bool marked = step.mode == RadiaVisualization::SurfaceCache &&
                            (LargestError(value, Vec3d(1.0, 1.0, 0.0)) < 0.01 ||
                             LargestError(value, Vec3d(1.0, 0.0, 1.0)) < 0.01);
        unread += marked ? 1u : 0u;
        if (!IsClearHit(hit, view.cameraLocation, direction)) {
            continue;
        }

        const RadiaLightingShade shade =
            shaded ? ShadeOf(hit, shadowMargin) : RadiaLightingShade::Lit;
        if (shade == RadiaLightingShade::Unknown) {
            continue;
        }

        ++compared[hit.object];
        shadowed += shade == RadiaLightingShade::Shadow ? 1u : 0u;
        const double error = PixelError(step.mode, value, hit, shade == RadiaLightingShade::Lit);
        worst = math::Max(worst, error);
        wrong += error <= 1.0 ? 0u : 1u;
    }

    const uint32 total = compared[0] + compared[1] + compared[2];
    printf("    scene RL %s, %s traces, %s shadows: %u surface pixels, compared %u floor, %u wall "
           "and %u box (%u in shadow), wrong %u, worst %.2f of the tolerance, unread %u\n",
           StepName(step.mode), step.meshTraces ? "mesh" : "global",
           step.meshShadows ? "mesh" : "global", surface, compared[0], compared[1], compared[2],
           shadowed, wrong, worst, unread);
    check(compared[0] > 200 && compared[1] > 50 && compared[2] > 20,
          "scene RL compares every object");
    check(!shaded || shadowed > 20, "scene RL sees the shadow of the box");
    check(wrong * RadiaLightingWrongShare <= total,
          "scene RL the traced image follows the material and the light");
    check(unread * RadiaLightingWrongShare <= surface,
          "scene RL the surface cache covers the surfaces");
}

} // namespace sandbox
