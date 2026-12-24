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
    case RadiaVisualization::IndirectLighting:
        return "indirect lighting";
    case RadiaVisualization::IndirectLightingUpdates:
        return "indirect lighting updates";
    case RadiaVisualization::RadiosityFrames:
        return "radiosity frames";
    case RadiaVisualization::None:
    case RadiaVisualization::CardPlacement:
        break;
    }

    return "unknown";
}

constexpr uint32 RadiaLightingWarmupFrames = 10;
// 간접광의 누적(RadiosityTestFrames)이 차고도 남는 수다.
constexpr uint32 RadiosityWarmupFrames = 24;
constexpr uint32 RadiosityTestFrames = 16;

// 직접광만 있을 때 견줄 프레임들이다.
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

// 간접광을 더해 견줄 프레임들이다.
constexpr RadiaLightingSceneStep RadiositySteps[] = {
    {RadiaVisualization::IndirectLighting, true, true, true},
    {RadiaVisualization::IndirectLightingUpdates, true, true, true},
    {RadiaVisualization::RadiosityFrames, true, true, true},
    {RadiaVisualization::Scene, true, true, true},
    {RadiaVisualization::IndirectLighting, false, true, true}};
constexpr uint32 RadiosityStepCount =
    static_cast<uint32>(sizeof(RadiositySteps) / sizeof(RadiositySteps[0]));
constexpr uint32 RadiosityFirstFrame =
    RadiaLightingWarmupFrames + RadiaLightingStepCount + RadiosityWarmupFrames;

// 되먹임의 readback(몇 프레임)과 캡처가 끝나고도 남는 수다.
constexpr uint32 FeedbackWarmupFrames = 16;

// 고해상도 페이지를 읽어 견줄 프레임들이다. 값은 거친 페이지일 때와 같아야 한다.
constexpr RadiaLightingSceneStep FeedbackSteps[] = {
    {RadiaVisualization::Albedo, true, true, false, true, true},
    {RadiaVisualization::Normals, true, true, false, true, true},
    {RadiaVisualization::DirectLighting, true, true, false, true, true},
    {RadiaVisualization::SurfaceCache, true, true, false, true, true}};
constexpr uint32 FeedbackStepCount =
    static_cast<uint32>(sizeof(FeedbackSteps) / sizeof(FeedbackSteps[0]));
constexpr uint32 FeedbackFirstFrame =
    RadiosityFirstFrame + RadiosityStepCount + FeedbackWarmupFrames;

// 간접광을 견주는 화소의 간격과, 화소마다 쏘는 경로 수, 직접광을 빼고 튕기는 횟수다.
constexpr uint32 RadiosityPixelStep = 8;
constexpr uint32 RadiosityPaths = 256;
constexpr uint32 RadiosityBounces = 4;
// probe 사이의 보간, 두 띠 SH, 광선의 치우침 때문에 화소마다는 크게 다를 수 있다. 물체마다의 평균은
// 가깝다.
constexpr double RadiosityAverageTolerance = 0.25;
constexpr double RadiosityPixelTolerance = 0.7;
constexpr uint32 RadiosityWrongShare = 10;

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
    case RadiaVisualization::IndirectLightingUpdates:
    case RadiaVisualization::RadiosityFrames:
        // 이번 프레임에 모두 비췄고, 누적이 모두 찼다.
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

Vec3d DirectIrradiance(const RadiaLightingHit& hit) noexcept {
    // 가장자리의 여유는 없다(기하 그대로).
    return ShadeOf(hit, 0.0) == RadiaLightingShade::Lit
               ? RadiaLightingSunColor * math::Max(Dot(hit.normal, RadiaLightingToSun), 0.0)
               : Vec3d::Zero();
}

// 두 정수에서 [0, 1)의 수를 낸다(PCG 출력 순열). 시험이 언제나 같은 경로를 쓴다.
double PathNumber(uint32& state) noexcept {
    state = state * 747796405u + 2891336453u;
    const uint32 word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return static_cast<double>((word >> 22u) ^ word) / 4294967296.0;
}

// 법선 둘레의 cosine 가중 방향이다. 법선은 축과 나란하다.
Vec3d CosineDirection(const Vec3d& normal, uint32& state) noexcept {
    const double radius = math::Sqrt(PathNumber(state));
    const double angle = PathNumber(state) * 2.0 * math::Pi<double>;
    const double height = math::Sqrt(math::Max(1.0 - radius * radius, 0.0));
    const Vec3d tangent(normal.y, normal.z, normal.x);
    return tangent * (radius * platform::PlatformMath::Cos(angle)) +
           Cross(normal, tangent) * (radius * platform::PlatformMath::Sin(angle)) + normal * height;
}

// 자리에 닿는 간접광의 조도다. 하늘빛이 없는 장면이라 빗나간 경로는 0이다.
Vec3d IndirectIrradiance(const RadiaLightingHit& surface, uint32 seed) noexcept {
    const Vec3d albedo = LitConstantColor();
    Vec3d sum = Vec3d::Zero();
    uint32 state = seed;
    for (uint32 path = 0; path < RadiosityPaths; ++path) {
        // 조도로 센다: 표면에서 나가는 밝기 × π = 반사율 × 조도 + 자체발광 × π.
        Vec3d weight = Vec3d::Splat(1.0);
        RadiaLightingHit hit = surface;
        for (uint32 bounce = 0; bounce < RadiosityBounces; ++bounce) {
            const Vec3d direction = CosineDirection(hit.normal, state);
            hit = TraceObjects(hit.position + hit.normal * 0.01, direction);
            if (!hit.found) {
                break;
            }

            const Vec3d direct = DirectIrradiance(hit);
            const double emitted = RadiaLightingEmissive * math::Pi<double>;
            sum = sum + Vec3d(weight.x * (albedo.x * direct.x + emitted),
                              weight.y * (albedo.y * direct.y + emitted),
                              weight.z * (albedo.z * direct.z + emitted));
            weight = Vec3d(weight.x * albedo.x, weight.y * albedo.y, weight.z * albedo.z);
        }
    }

    return sum * (1.0 / RadiosityPaths);
}

// 화소 가운데를 지나는 카메라 광선이다.
class RadiaLightingCameraRays {
public:
    explicit RadiaLightingCameraRays(const render::ViewDesc& view) noexcept
        : rotation_(view.cameraRotation.ToQuaternion()),
          tangent_(platform::PlatformMath::Sin(view.horizontalFov * 0.5) /
                   platform::PlatformMath::Cos(view.horizontalFov * 0.5)) {
    }

    Vec3d DirectionOf(uint32 column, uint32 row) const noexcept {
        const double width = RadiaLightingSceneSize.x;
        const double height = RadiaLightingSceneSize.y;
        const double x = ((column + 0.5) / width * 2.0 - 1.0) * tangent_;
        const double y = (1.0 - (row + 0.5) / height * 2.0) * tangent_ * height / width;
        return rotation_.RotateVector(Vec3d(1.0, x, y).TryNormalize().Value());
    }

private:
    Quatd rotation_;
    double tangent_;
};

// 물체 하나에서 견준 화소의 합이다.
struct RadiosityFace {
    Vec3d value = Vec3d::Zero();
    Vec3d expected = Vec3d::Zero();
    uint32 count = 0;
};

// 간접광이 더해진 그림(IndirectLighting·Scene)을 경로 추적과 견준다. 물체의 면은 셋이 보인다: 바닥,
// 벽의 앞면, 상자의 옆면과 윗면(상자는 하나로 센다).
void CheckRadiosity(const RadiaLightingSceneStep& step, const Array<uint8>& image,
                    RadiaLightingSceneCheck check) noexcept {
    const RadiaLightingCameraRays rays(MakeRadiaLightingSceneView(step));
    const uint32 width = static_cast<uint32>(RadiaLightingSceneSize.x);
    const uint32 height = static_cast<uint32>(RadiaLightingSceneSize.y);
    const Vec3d albedo = LitConstantColor();
    RadiosityFace faces[RadiaLightingSceneObjects];
    uint32 total = 0;
    uint32 wrong = 0;
    for (uint32 row = RadiosityPixelStep / 2; row < height; row += RadiosityPixelStep) {
        for (uint32 column = RadiosityPixelStep / 2; column < width; column += RadiosityPixelStep) {
            const Vec3d direction = rays.DirectionOf(column, row);
            const RadiaLightingHit hit = TraceObjects(RadiaLightingCamera, direction);
            if (!hit.found || !IsClearHit(hit, RadiaLightingCamera, direction)) {
                continue;
            }

            const uint32 index = row * width + column;
            Vec3d expected = IndirectIrradiance(hit, index + 1);
            if (step.mode == RadiaVisualization::Scene) {
                const RadiaLightingShade shade = ShadeOf(hit, RadiaLightingMeshShadowMargin);
                if (shade == RadiaLightingShade::Unknown) {
                    continue;
                }

                const Vec3d light = expected + DirectIrradiance(hit);
                expected = Vec3d(albedo.x * light.x, albedo.y * light.y, albedo.z * light.z) *
                           (1.0 / math::Pi<double>)+Vec3d::Splat(RadiaLightingEmissive);
            }

            const Vec3d value = PixelColor(image, index);
            RadiosityFace& face = faces[hit.object];
            face.value = face.value + value;
            face.expected = face.expected + expected;
            ++face.count;
            ++total;
            wrong += LargestRelativeError(value, expected, 0.1) > RadiosityPixelTolerance ? 1 : 0;
        }
    }

    printf("    scene RL with radiosity %s, %s traces: %u pixels, %u far from the path tracer\n",
           StepName(step.mode), step.meshTraces ? "mesh" : "global", total, wrong);
    check(total > 0 && wrong * RadiosityWrongShare <= total,
          "scene RL the bounced light is close to the path tracer at most pixels");
    const char* const names[RadiaLightingSceneObjects] = {"floor", "wall", "box"};
    for (uint32 object = 0; object < RadiaLightingSceneObjects; ++object) {
        const RadiosityFace& face = faces[object];
        const double scale = 1.0 / math::Max(face.count, 1u);
        const Vec3d value = face.value * scale;
        const Vec3d expected = face.expected * scale;
        const double error = LargestRelativeError(value, expected, 0.02);
        printf("        %s: %u pixels, (%.3f, %.3f, %.3f), path tracer (%.3f, %.3f, %.3f), error "
               "%.3f\n",
               names[object], face.count, value.x, value.y, value.z, expected.x, expected.y,
               expected.z, error);
        check(face.count > 4 && error <= RadiosityAverageTolerance,
              "scene RL the average bounced light follows the path tracer");
    }
}

} // namespace

uint32 RadiaLightingSceneFrames() noexcept {
    return FeedbackFirstFrame + FeedbackStepCount;
}

RadiaLightingSceneStep RadiaLightingSceneStepOf(uint32 frame) noexcept {
    if (frame >= FeedbackFirstFrame) {
        return FeedbackSteps[math::Min(frame - FeedbackFirstFrame, FeedbackStepCount - 1)];
    }

    if (frame >= RadiosityFirstFrame && frame < RadiosityFirstFrame + RadiosityStepCount) {
        return RadiositySteps[frame - RadiosityFirstFrame];
    }

    if (frame >= RadiaLightingWarmupFrames &&
        frame < RadiaLightingWarmupFrames + RadiaLightingStepCount) {
        return RadiaLightingSteps[frame - RadiaLightingWarmupFrames];
    }

    RadiaLightingSceneStep step;
    step.compares = false;
    step.feedback = frame >= RadiosityFirstFrame;
    step.meshTraces = step.feedback;
    step.radiosity = frame >= RadiaLightingWarmupFrames && !step.feedback;
    return step;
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
    settings.radia.radiosity.enabled = step.radiosity;
    settings.radia.radiosity.maxFrames = RadiosityTestFrames;
    // 화소마다 적고, 거친 페이지보다 고운 단계를 원하게 한다.
    settings.radia.feedback.enabled = step.feedback;
    settings.radia.feedback.tileSize = 1;
    settings.radia.feedback.levelBias = 2.0f;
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

    if (step.radiosity && (step.mode == RadiaVisualization::IndirectLighting ||
                           step.mode == RadiaVisualization::Scene)) {
        CheckRadiosity(step, image, check);
        return;
    }

    const RadiaLightingCameraRays rays(MakeRadiaLightingSceneView(step));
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
        const Vec3d direction = rays.DirectionOf(index % width, index / width);
        const RadiaLightingHit hit = TraceObjects(RadiaLightingCamera, direction);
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
        if (!IsClearHit(hit, RadiaLightingCamera, direction)) {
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
    printf(
        "    scene RL %s, %s traces, %s shadows%s: %u surface pixels, compared %u floor, %u wall "
        "and %u box (%u in shadow), wrong %u, worst %.2f of the tolerance, unread %u\n",
        StepName(step.mode), step.meshTraces ? "mesh" : "global",
        step.meshShadows ? "mesh" : "global", step.feedback ? ", feedback" : "", surface,
        compared[0], compared[1], compared[2], shadowed, wrong, worst, unread);
    check(compared[0] > 200 && compared[1] > 50 && compared[2] > 20,
          "scene RL compares every object");
    check(!shaded || shadowed > 20, "scene RL sees the shadow of the box");
    check(wrong * RadiaLightingWrongShare <= total,
          "scene RL the traced image follows the material and the light");
    check(unread * RadiaLightingWrongShare <= surface,
          "scene RL the surface cache covers the surfaces");
}

} // namespace sandbox
