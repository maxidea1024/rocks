#include "MaterialSceneRadiaCommon.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Platform/PlatformMath.h>

using namespace rocks;

namespace sandbox::radia_test {

namespace {

// 물체마다의 가운데와 반 크기(cm)다: 바닥(윗면 z = 0), 벽(+Y 면이 장면을 본다), 상자, 반투명 상자.
constexpr uint32 ObjectCount = RadiaSceneObjects + 1;
const Vec3d ObjectCenters[ObjectCount] = {Vec3d(0.0, 0.0, -20.0), Vec3d(0.0, -420.0, 130.0),
                                          Vec3d(110.0, -60.0, 120.0), Vec3d(0.0, 190.0, 200.0)};
const Vec3d ObjectHalves[ObjectCount] = {Vec3d(400.0, 400.0, 20.0), Vec3d(400.0, 20.0, 150.0),
                                         Vec3d(70.0, 70.0, 120.0), Vec3d(60.0, 60.0, 60.0)};
constexpr double CubeHalf = 50.0;

const Vec3d RadiaCamera(-330.0, 260.0, 380.0);
constexpr double RadiaPitch = -40.0;
constexpr double RadiaYaw = -38.0;
// 해를 향한 방향이다. 그림자가 카메라 쪽(−X, −Y)으로 진다.
const Vec3d ToSun(0.36, 0.48, 0.8);
const Vec3d SunColor(6.0, 5.0, 4.0);

// M_LitConstant다: 금속의 반사가 확산에 더해진다(장면 RD와 같다).
const Vec3d BaseColor(0.8, 0.5, 0.3);
constexpr double Metallic = 0.25;
constexpr double DielectricF0 = 0.04;
constexpr double RoughSpecular = 0.45;
// M_SsrMirror의 색이다.
constexpr double MirrorColor = 0.9;
// 면의 가장자리와 다른 물체에서 이만큼(cm) 안은 견주지 않는다.
constexpr double EdgeMargin = 25.0;
// 화소마다 쏘는 경로 수와, 직접광을 빼고 튕기는 횟수다.
constexpr uint32 PathCount = 256;
constexpr uint32 PathBounces = 4;
// 거친 반사의 한 묶음은 방향 네 개이고, 방향마다 경로를 여럿 쏘아 probe의 칸처럼 평균을 낸다.
constexpr uint32 CompressedGroups = 24;
constexpr uint32 CompressedDirections = 4;
constexpr uint32 CompressedPaths = 8;
// probe가 구를 나눈 칸의 수(8 × 8)다. 칸 사이를 bilinear로 읽으므로 방향이 칸의 너비만큼 퍼진다.
constexpr double ProbeDirections = 64.0;
// 보이는 GGX 분포에서 남기는 비율이다(셰이더 RadiaRoughSampleRange와 같다).
constexpr double VisibleNormalRange = 0.9;

// 물체의 상자를 margin만큼 넓혀(음수면 줄여) 광선과 만나는 구간이다. 만나지 않으면 거짓이다.
bool CrossesObject(uint32 object, const Vec3d& start, const Vec3d& direction, double margin,
                   double& outEnter, uint32& outAxis) noexcept {
    double enter = 0.0;
    double leave = 1.0e9;
    uint32 axis = 3;
    for (uint32 index = 0; index < 3; ++index) {
        const double half = ObjectHalves[object][index] + margin;
        const double relative = start[index] - ObjectCenters[object][index];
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

// 정수 하나에서 [0, 1)의 수를 낸다(PCG 출력 순열). 시험이 언제나 같은 경로를 쓴다.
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

// 보이는 GGX 미세면의 법선이다(Heitz 2018 — 축과 나란한 법선 둘레). toCamera는 단위 벡터다.
Vec3d VisibleMicroNormal(const Vec3d& normal, const Vec3d& toCamera, double alpha,
                         uint32& state) noexcept {
    using platform::PlatformMath;
    const Vec3d tangent(normal.y, normal.z, normal.x);
    const Vec3d bitangent = Cross(normal, tangent);
    const Vec3d stretched = Vec3d(Dot(toCamera, tangent) * alpha, Dot(toCamera, bitangent) * alpha,
                                  Dot(toCamera, normal))
                                .NormalizedOr(Vec3d(0.0, 0.0, 1.0));
    const Vec3d side = Vec3d(-stretched.y, stretched.x, 0.0).NormalizedOr(Vec3d(1.0, 0.0, 0.0));
    const double radius = math::Sqrt(PathNumber(state) * VisibleNormalRange);
    const double angle = PathNumber(state) * 2.0 * math::Pi<double>;
    const double first = radius * PlatformMath::Cos(angle);
    const double lean = 0.5 * (1.0 + stretched.z);
    const double second = math::Lerp(math::Sqrt(math::Max(1.0 - first * first, 0.0)),
                                     radius * PlatformMath::Sin(angle), lean);
    const Vec3d bulge =
        side * first + Cross(stretched, side) * second +
        stretched * math::Sqrt(math::Max(1.0 - first * first - second * second, 0.0));
    return (tangent * (bulge.x * alpha) + bitangent * (bulge.y * alpha) +
            normal * math::Max(bulge.z, 0.0))
        .NormalizedOr(normal);
}

// probe의 칸을 bilinear로 읽는 만큼 방향을 흩는다. 칸은 같은 입체각의 정사각형으로 본다.
Vec3d ProbeDirection(const Vec3d& direction, uint32& state) noexcept {
    const double side = math::Sqrt(4.0 * math::Pi<double> / ProbeDirections);
    const Vec3d up = math::Abs(direction.z) < 0.9 ? Vec3d(0.0, 0.0, 1.0) : Vec3d(1.0, 0.0, 0.0);
    const Vec3d tangent = Cross(up, direction).NormalizedOr(Vec3d(0.0, 1.0, 0.0));
    const double across = PathNumber(state) + PathNumber(state) - 1.0;
    const double along = PathNumber(state) + PathNumber(state) - 1.0;
    return (direction + tangent * (across * side) + Cross(direction, tangent) * (along * side))
        .NormalizedOr(direction);
}

// 정반사의 D × V × F × π다. 조도에 곱하면 나가는 밝기 × π다. 셰이더처럼 F90은 1이다.
Vec3d GlossyReflectance(const Vec3d& normal, const Vec3d& toViewer, const Vec3d& toLight,
                        const Vec3d& f0, double roughness) noexcept {
    const double lit = Dot(normal, toLight);
    const double seen = Dot(normal, toViewer);
    if (lit <= 0.0 || seen <= 0.0) {
        return Vec3d::Zero();
    }

    const Vec3d half = (toViewer + toLight).NormalizedOr(normal);
    const double alpha = roughness * roughness;
    const double alpha2 = alpha * alpha;
    const double facing = Dot(normal, half);
    const double spread = facing * facing * (alpha2 - 1.0) + 1.0;
    const double distribution = alpha2 / (math::Pi<double> * spread * spread);
    const double viewerSide = lit * math::Sqrt(seen * seen * (1.0 - alpha2) + alpha2);
    const double lightSide = seen * math::Sqrt(lit * lit * (1.0 - alpha2) + alpha2);
    const double visibility = 0.5 / (viewerSide + lightSide);
    const double grazing =
        platform::PlatformMath::Pow(1.0 - math::Clamp(Dot(toViewer, half), 0.0, 1.0), 5.0);
    return (f0 * (1.0 - grazing) + Vec3d::Splat(grazing)) *
           (distribution * visibility * math::Pi<double>);
}

// start에서 direction 쪽으로 이어지는 경로 하나가 가져오는 빛 × π다.
Vec3d PathLight(Vec3d start, Vec3d direction, uint32& state,
                const RadiaSceneLight& light) noexcept {
    // 조도로 센다: 표면에서 나가는 밝기 × π = 반사율 × 조도 + 자체발광 × π.
    Vec3d sum = Vec3d::Zero();
    Vec3d weight = Vec3d::Splat(1.0);
    for (uint32 bounce = 0; bounce < PathBounces; ++bounce) {
        const RadiaSurfaceHit hit = TraceObjects(start, direction);
        if (!hit.found) {
            const Vec3d sky = light.sky * math::Pi<double>;
            sum = sum + Vec3d(weight.x * sky.x, weight.y * sky.y, weight.z * sky.z);
            break;
        }

        const Vec3d direct = DirectIrradiance(hit, light);
        const bool mirror = light.mirrorFloor && hit.object == RadiaSceneFloor;
        const Vec3d albedo =
            mirror ? Vec3d::Splat(MirrorColor * RoughSpecular) : LitConstantColor();
        const double emitted = mirror ? 0.0 : RadiaSceneEmissive * math::Pi<double>;
        Vec3d lit = albedo;
        if (bounce < light.glossyHits) {
            const Vec3d diffuse = mirror ? Vec3d::Zero() : LitConstantDiffuse();
            const Vec3d f0 = mirror ? Vec3d::Splat(MirrorColor) : LitConstantSpecular();
            const double roughness = mirror ? RadiaSceneMirrorRoughness : RadiaSceneRoughness;
            lit = diffuse + GlossyReflectance(hit.normal, direction * -1.0, ToSun, f0, roughness);
        }

        sum = sum + Vec3d(weight.x * (lit.x * direct.x + emitted),
                          weight.y * (lit.y * direct.y + emitted),
                          weight.z * (lit.z * direct.z + emitted));
        weight = Vec3d(weight.x * albedo.x, weight.y * albedo.y, weight.z * albedo.z);
        start = hit.position + hit.normal * 0.01;
        direction = CosineDirection(hit.normal, state);
    }

    return sum;
}

} // namespace

Mat4d RadiaSceneTransform(uint32 object) noexcept {
    return Mat4d::Scale(ObjectHalves[object] * (1.0 / CubeHalf)) *
           Mat4d::Translation(ObjectCenters[object]);
}

Vec3d RadiaSceneHalfSize(uint32 object) noexcept {
    return ObjectHalves[object];
}

Vec3d RadiaLightTangent(const Vec3d& direction) noexcept {
    // 방향과 가장 어긋난 축과의 외적이다.
    const Vec3d axis = math::Abs(direction.z) < 0.9 ? Vec3d(0.0, 0.0, 1.0) : Vec3d(1.0, 0.0, 0.0);
    return Cross(axis, direction).NormalizedOr(Vec3d(0.0, 1.0, 0.0));
}

render::RenderLightDesc RadiaSceneSun() noexcept {
    render::RenderLightDesc light;
    light.kind = render::RenderLightKind::Directional;
    light.direction = ToSun;
    light.tangent = Vec3d(0.8, -0.6, 0.0);
    light.color = SunColor;
    light.castShadows = true;
    light.dynamicShadowDistance = 2000.0;
    return light;
}

render::ViewDesc MakeRadiaSceneView(IntVec2 size) noexcept {
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.cameraLocation = RadiaCamera;
    view.cameraRotation = Rotator<double>(RadiaPitch, RadiaYaw, 0.0);
    view.renderSize = size;
    view.bufferSize = view.renderSize;
    view.outputSize = view.renderSize;
    view.motionBlur = false;
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = 0.0f;
    view.post.screenSpaceReflectionIntensity = 0.0f;
    view.post.exposureMethod = render::AutoExposureMethod::Manual;
    view.post.applyPhysicalCameraExposure = false;
    return view;
}

Vec3d RadiaSceneToSun() noexcept {
    return ToSun;
}

Vec3d RadiaSceneSunColor() noexcept {
    return SunColor;
}

Vec3d LitConstantDiffuse() noexcept {
    return BaseColor * (1.0 - Metallic);
}

Vec3d LitConstantColor() noexcept {
    return BaseColor * (1.0 - Metallic) + LitConstantSpecular() * RoughSpecular;
}

Vec3d LitConstantSpecular() noexcept {
    return Vec3d::Splat(DielectricF0 * (1.0 - Metallic)) + BaseColor * Metallic;
}

uint32 RadiaGatherImageOcclusionRow(render::RenderPath path) noexcept {
    return path == render::RenderPath::Deferred ? RadiaGatherImageRoughRow + 1
                                                : RadiaGatherImageRoughRow;
}

RadiaSurfaceHit TraceObject(uint32 object, const Vec3d& start, const Vec3d& direction) noexcept {
    RadiaSurfaceHit hit;
    double enter = 0.0;
    uint32 axis = 3;
    if (CrossesObject(object, start, direction, 0.0, enter, axis) && axis < 3) {
        hit.found = true;
        hit.object = object;
        hit.distance = enter;
        hit.position = start + direction * enter;
        const double side = direction[axis] > 0.0 ? -1.0 : 1.0;
        hit.normal = Vec3d(axis == 0 ? side : 0.0, axis == 1 ? side : 0.0, axis == 2 ? side : 0.0);
    }

    return hit;
}

RadiaSurfaceHit TraceObjects(const Vec3d& start, const Vec3d& direction) noexcept {
    RadiaSurfaceHit nearest;
    for (uint32 object = 0; object < RadiaSceneObjects; ++object) {
        const RadiaSurfaceHit hit = TraceObject(object, start, direction);
        if (hit.found && (!nearest.found || hit.distance < nearest.distance)) {
            nearest = hit;
        }
    }

    return nearest;
}

bool IsOpenPlace(const Vec3d& position, double margin) noexcept {
    for (uint32 object = 0; object < RadiaSceneObjects; ++object) {
        // 가장 먼 축에서 물체의 면까지의 거리다. 모서리 쪽은 조금 더 멀지만 넉넉하게 뺀다.
        double apart = -1.0e9;
        for (uint32 axis = 0; axis < 3; ++axis) {
            apart = math::Max(apart, math::Abs(position[axis] - ObjectCenters[object][axis]) -
                                         ObjectHalves[object][axis]);
        }

        if (apart < margin) {
            return false;
        }
    }

    return true;
}

bool IsClearSurface(const RadiaSurfaceHit& hit) noexcept {
    const Vec3d relative = hit.position - ObjectCenters[hit.object];
    for (uint32 axis = 0; axis < 3; ++axis) {
        const double edge = ObjectHalves[hit.object][axis] - math::Abs(relative[axis]);
        if (hit.normal[axis] == 0.0 && edge < EdgeMargin) {
            return false;
        }
    }

    return true;
}

bool IsClearHit(const RadiaSurfaceHit& hit, const Vec3d& start, const Vec3d& direction) noexcept {
    if (!IsClearSurface(hit)) {
        return false;
    }

    for (uint32 object = 0; object < RadiaSceneObjects; ++object) {
        double enter = 0.0;
        uint32 axis = 3;
        if (object != hit.object &&
            CrossesObject(object, start, direction, EdgeMargin, enter, axis) &&
            enter < hit.distance + EdgeMargin) {
            return false;
        }
    }

    return true;
}

RadiaShade ShadeOf(const RadiaSurfaceHit& hit, double margin) noexcept {
    if (Dot(hit.normal, ToSun) <= 0.0) {
        return RadiaShade::Shadow;
    }

    bool close = false;
    for (uint32 object = 0; object < RadiaSceneObjects; ++object) {
        double enter = 0.0;
        uint32 axis = 3;
        if (object == hit.object) {
            continue;
        }

        if (CrossesObject(object, hit.position, ToSun, -margin, enter, axis)) {
            return RadiaShade::Shadow;
        }

        close = close || CrossesObject(object, hit.position, ToSun, margin, enter, axis);
    }

    return close ? RadiaShade::Unknown : RadiaShade::Lit;
}

Vec3d PixelColor(const Array<uint8>& image, usize index) noexcept {
    const uint16* halves = reinterpret_cast<const uint16*>(image.Data()) + index * 4;
    return Vec3d(static_cast<double>(platform::PlatformMath::HalfToFloat(halves[0])),
                 static_cast<double>(platform::PlatformMath::HalfToFloat(halves[1])),
                 static_cast<double>(platform::PlatformMath::HalfToFloat(halves[2])));
}

double PixelAlpha(const Array<uint8>& image, usize index) noexcept {
    const uint16* halves = reinterpret_cast<const uint16*>(image.Data()) + index * 4;
    return static_cast<double>(platform::PlatformMath::HalfToFloat(halves[3]));
}

double LuminanceOf(const Vec3d& color) noexcept {
    return color.x * 0.2126 + color.y * 0.7152 + color.z * 0.0722;
}

double LargestError(const Vec3d& left, const Vec3d& right) noexcept {
    return math::Max(math::Max(math::Abs(left.x - right.x), math::Abs(left.y - right.y)),
                     math::Abs(left.z - right.z));
}

double LargestRelativeError(const Vec3d& value, const Vec3d& expected, double floor) noexcept {
    double error = 0.0;
    for (uint32 axis = 0; axis < 3; ++axis) {
        error = math::Max(error, math::Abs(value[axis] - expected[axis]) /
                                     math::Max(math::Abs(expected[axis]), floor));
    }

    return error;
}

Vec3d DirectIrradiance(const RadiaSurfaceHit& hit, const RadiaSceneLight& light) noexcept {
    // 가장자리의 여유는 없다(기하 그대로).
    return ShadeOf(hit, 0.0) == RadiaShade::Lit
               ? SunColor * (light.sun * math::Max(Dot(hit.normal, ToSun), 0.0))
               : Vec3d::Zero();
}

Vec3d IndirectIrradiance(const RadiaSurfaceHit& surface, uint32 seed,
                         const RadiaSceneLight& light) noexcept {
    Vec3d sum = Vec3d::Zero();
    uint32 state = seed;
    for (uint32 path = 0; path < PathCount; ++path) {
        const Vec3d direction = CosineDirection(surface.normal, state);
        sum = sum + PathLight(surface.position + surface.normal * 0.01, direction, state, light);
    }

    return sum * (1.0 / PathCount);
}

Vec3d TwoBandIndirectIrradiance(const RadiaSurfaceHit& surface, uint32 seed,
                                const RadiaSceneLight& light) noexcept {
    using platform::PlatformMath;
    const Vec3d& normal = surface.normal;
    const Vec3d tangent(normal.y, normal.z, normal.x);
    const Vec3d bitangent = Cross(normal, tangent);
    Vec3d sum = Vec3d::Zero();
    uint32 state = seed;
    for (uint32 path = 0; path < PathCount; ++path) {
        // 반구에서 고르게 고른다.
        const double height = PathNumber(state);
        const double angle = PathNumber(state) * 2.0 * math::Pi<double>;
        const double radius = math::Sqrt(math::Max(1.0 - height * height, 0.0));
        const Vec3d direction = tangent * (radius * PlatformMath::Cos(angle)) +
                                bitangent * (radius * PlatformMath::Sin(angle)) + normal * height;
        // cosine을 두 단계의 SH로 줄이면 1/4 + cosine/2이고, 고른 방향의 무게 2가 곱해진다.
        sum = sum +
              PathLight(surface.position + normal * 0.01, direction, state, light) * (0.5 + height);
    }

    return sum * (1.0 / PathCount);
}

RadiaSphereLight SphereLight(const Vec3d& position, uint32 seed,
                             const RadiaSceneLight& light) noexcept {
    using platform::PlatformMath;
    RadiaSphereLight sum;
    uint32 state = seed;
    for (uint32 path = 0; path < PathCount; ++path) {
        const double height = PathNumber(state) * 2.0 - 1.0;
        const double angle = PathNumber(state) * 2.0 * math::Pi<double>;
        const double radius = math::Sqrt(math::Max(1.0 - height * height, 0.0));
        const Vec3d direction(radius * PlatformMath::Cos(angle), radius * PlatformMath::Sin(angle),
                              height);
        const Vec3d radiance = PathLight(position, direction, state, light);
        sum.average = sum.average + radiance;
        sum.moment = sum.moment + direction * LuminanceOf(radiance);
    }

    const double scale = 1.0 / (PathCount * math::Pi<double>);
    return RadiaSphereLight{sum.average * scale, sum.moment * scale};
}

Vec3d ReflectedRadiance(const RadiaSurfaceHit& surface, const Vec3d& toCamera, double roughness,
                        uint32 seed, const RadiaSceneLight& light) noexcept {
    Vec3d sum = Vec3d::Zero();
    uint32 state = seed;
    for (uint32 path = 0; path < PathCount; ++path) {
        const Vec3d micro =
            VisibleMicroNormal(surface.normal, toCamera, roughness * roughness, state);
        const Vec3d direction = micro * (2.0 * Dot(micro, toCamera)) - toCamera;
        if (Dot(direction, surface.normal) > 0.0) {
            sum =
                sum + PathLight(surface.position + surface.normal * 0.01, direction, state, light);
        }
    }

    return sum * (1.0 / (PathCount * math::Pi<double>));
}

Vec3d CompressedReflectedRadiance(const RadiaSurfaceHit& surface, const Vec3d& toCamera,
                                  double roughness, uint32 seed,
                                  const RadiaSceneLight& light) noexcept {
    const Vec3d start = surface.position + surface.normal * 0.01;
    Vec3d sum = Vec3d::Zero();
    uint32 state = seed;
    for (uint32 group = 0; group < CompressedGroups; ++group) {
        Vec3d compressed = Vec3d::Zero();
        for (uint32 number = 0; number < CompressedDirections; ++number) {
            const Vec3d micro =
                VisibleMicroNormal(surface.normal, toCamera, roughness * roughness, state);
            const Vec3d direction = micro * (2.0 * Dot(micro, toCamera)) - toCamera;
            if (Dot(direction, surface.normal) <= 0.0) {
                continue;
            }

            Vec3d radiance = Vec3d::Zero();
            for (uint32 path = 0; path < CompressedPaths; ++path) {
                const Vec3d ray = ProbeDirection(direction, state);
                if (Dot(ray, surface.normal) > 0.0) {
                    radiance = radiance + PathLight(start, ray, state, light);
                }
            }

            radiance = radiance * (1.0 / (CompressedPaths * math::Pi<double>));
            compressed = compressed + radiance * (1.0 / (1.0 + LuminanceOf(radiance)));
        }

        compressed = compressed * (1.0 / CompressedDirections);
        sum = sum + compressed * (1.0 / math::Max(1.0 - LuminanceOf(compressed), 1.0e-3));
    }

    return sum * (1.0 / CompressedGroups);
}

RadiaCameraRays::RadiaCameraRays(const render::ViewDesc& view, IntVec2 size) noexcept
    : rotation_(view.cameraRotation.ToQuaternion()),
      tangent_(platform::PlatformMath::Sin(view.horizontalFov * 0.5) /
               platform::PlatformMath::Cos(view.horizontalFov * 0.5)),
      size_(size) {
}

Vec3d RadiaCameraRays::DirectionOf(double column, double row) const noexcept {
    const double width = size_.x;
    const double height = size_.y;
    const double x = ((column + 0.5) / width * 2.0 - 1.0) * tangent_;
    const double y = (1.0 - (row + 0.5) / height * 2.0) * tangent_ * height / width;
    return rotation_.RotateVector(Vec3d(1.0, x, y).TryNormalize().Value());
}

void RadiaFaceSum::Add(const Vec3d& pixel, const Vec3d& answer) noexcept {
    value = value + pixel;
    expected = expected + answer;
    ++count;
}

Vec3d RadiaFaceSum::AverageValue() const noexcept {
    return value * (1.0 / math::Max(count, 1u));
}

Vec3d RadiaFaceSum::AverageExpected() const noexcept {
    return expected * (1.0 / math::Max(count, 1u));
}

const char* RadiaObjectName(uint32 object) noexcept {
    const char* const names[ObjectCount] = {"floor", "wall", "box", "translucent box"};
    return object < ObjectCount ? names[object] : "unknown";
}

} // namespace sandbox::radia_test
