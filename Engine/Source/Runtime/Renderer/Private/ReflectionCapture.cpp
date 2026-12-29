#include <Renderer/ReflectionCapture.h>

#include <Core/Math/MathUtility.h>

namespace rocks::render {

namespace {

double CaptureSaturate(double value) noexcept {
    return math::Clamp(value, 0.0, 1.0);
}

// HLSL smoothstep(a, b, x)다(a < b).
double CaptureSmoothStep(double low, double high, double value) noexcept {
    const double t = CaptureSaturate((value - low) / (high - low));
    return t * t * (3.0 - 2.0 * t);
}

// 행 벡터 v · M의 xyz다(w = 0 — 방향·변위).
Vec3d CaptureTransformDirection(const Vec3d& value, const Mat4d& matrix) noexcept {
    const Vector4<double> r0 = matrix.Row(0);
    const Vector4<double> r1 = matrix.Row(1);
    const Vector4<double> r2 = matrix.Row(2);
    return Vec3d(value.x * r0.x + value.y * r1.x + value.z * r2.x,
                 value.x * r0.y + value.y * r1.y + value.z * r2.y,
                 value.x * r0.z + value.y * r1.z + value.z * r2.z);
}

} // namespace

Mat4d ReflectionCaptureFaceRotation(uint32 face) noexcept {
    Vec3d up(0.0, 1.0, 0.0);
    Vec3d direction;
    switch (face) {
    case 0:
        direction = Vec3d(1.0, 0.0, 0.0);
        break;
    case 1:
        direction = Vec3d(-1.0, 0.0, 0.0);
        break;
    case 2:
        up = Vec3d(0.0, 0.0, -1.0);
        direction = Vec3d(0.0, 1.0, 0.0);
        break;
    case 3:
        up = Vec3d(0.0, 0.0, 1.0);
        direction = Vec3d(0.0, -1.0, 0.0);
        break;
    case 4:
        direction = Vec3d(0.0, 0.0, 1.0);
        break;
    case 5:
        direction = Vec3d(0.0, 0.0, -1.0);
        break;
    default:
        return Mat4d::Identity();
    }

    // UE FBasisVectorMatrix(right, up, dir, 0): 행 i = (right[i], up[i], dir[i], 0).
    const Vec3d right = Cross(up, direction);
    return Mat4d::FromRows(Vector4<double>(right.x, up.x, direction.x, 0.0),
                           Vector4<double>(right.y, up.y, direction.y, 0.0),
                           Vector4<double>(right.z, up.z, direction.z, 0.0),
                           Vector4<double>(0.0, 0.0, 0.0, 1.0));
}

bool ReflectionCaptureExcludesSky(const RenderSkyLightDesc& sky) noexcept {
    return sky.present && sky.diffuse != RenderSkyLightDiffuse::Baked;
}

double ReflectionCaptureSkyAlpha(double distance, double skyDistanceThreshold,
                                 bool skyLightPresent) noexcept {
    if (!skyLightPresent) {
        return 1.0;
    }

    if (!math::IsFinite(distance)) {
        return 0.0;
    }

    const double low = ReflectionCaptureSkyFadeStart * skyDistanceThreshold;
    if (!(skyDistanceThreshold > low)) {
        // 문턱 0이다 — smoothstep(0, 0, x)는 x > 0이면 1(UE HLSL 결과와 같은 쪽).
        return distance > skyDistanceThreshold ? 0.0 : 1.0;
    }

    return 1.0 - CaptureSmoothStep(low, skyDistanceThreshold, distance);
}

void ReflectionCaptureFullyRough(Vec3d& diffuseColor, Vec3d& specularColor) noexcept {
    diffuseColor += specularColor * ReflectionCaptureFullyRoughDiffuseScale;
    specularColor = Vec3d();
}

ReflectionCaptureShading MakeReflectionCaptureShading(const RenderReflectionCaptureDesc& desc,
                                                      const ReflectionCaptureSlotUse& use,
                                                      const Vec3d& origin) noexcept {
    ReflectionCaptureShading shading;
    shading.shape = desc.shape;
    shading.position = desc.position - origin;
    shading.radius = desc.influenceRadius;
    shading.brightness = desc.brightness;
    shading.arraySlot = use.slot;
    shading.fade = static_cast<double>(use.fade);
    shading.blendSlot = use.blendSlot;
    shading.blend = static_cast<double>(use.blend);
    shading.worldToBox = desc.worldToBox;
    shading.boxScales = desc.boxScales;
    shading.boxTransitionDistance = desc.boxTransitionDistance;
    shading.captureOffset = desc.captureOffset;
    return shading;
}

double ReflectionCaptureBlendedBrightness(const ReflectionCaptureShading& capture,
                                          Span<const float> slotBrightness) noexcept {
    // 범위 밖 slot은 내용이 없는 slot으로 본다.
    const auto brightnessOf = [slotBrightness](uint32 slot) noexcept {
        return slot < slotBrightness.Size() ? static_cast<double>(slotBrightness[slot]) : -1.0;
    };
    const double current = brightnessOf(capture.arraySlot);
    if (capture.blendSlot == ReflectionCaptureNoSlot) {
        return current;
    }

    const double old = brightnessOf(capture.blendSlot);
    if (current < 0.0) {
        return old;
    }

    return old < 0.0 ? current : old * (1.0 - capture.blend) + current * capture.blend;
}

double ReflectionCaptureBoxDistance(const Vec3d& mins, const Vec3d& maxs,
                                    const Vec3d& point) noexcept {
    const double values[3] = {point.x, point.y, point.z};
    const double low[3] = {mins.x, mins.y, mins.z};
    const double high[3] = {maxs.x, maxs.y, maxs.z};
    double distance = 0.0;
    for (int axis = 0; axis < 3; ++axis) {
        distance += values[axis] < low[axis] ? math::Abs(values[axis] - low[axis]) : 0.0;
        distance += values[axis] > high[axis] ? math::Abs(values[axis] - high[axis]) : 0.0;
    }

    return distance;
}

Vec3d ReflectionCaptureSphereLookup(const Vec3d& ray, const Vec3d& position,
                                    const ReflectionCaptureShading& capture,
                                    double normalizedDistance, double& alpha) noexcept {
    const Vec3d local = position - capture.position;
    const double b = Dot(ray, local);
    const double c = Dot(local, local) - capture.radius * capture.radius;
    const double determinant = b * b - c;
    if (!(determinant >= 0.0)) {
        return ray;
    }

    const double farIntersection = math::Sqrt(determinant) - b;
    const double x = CaptureSaturate(ReflectionCaptureSphereFadeScale * normalizedDistance -
                                     ReflectionCaptureSphereFadeBias);
    alpha = 1.0 - x * x * (3.0 - 2.0 * x);
    return local + ray * farIntersection - capture.captureOffset;
}

Vec3d ReflectionCaptureBoxLookup(const Vec3d& ray, const Vec3d& position,
                                 const ReflectionCaptureShading& capture, double& alpha) noexcept {
    const Vec3d localStart =
        CaptureTransformDirection(position - capture.position, capture.worldToBox);
    const Vec3d localRay = CaptureTransformDirection(ray, capture.worldToBox);
    const double starts[3] = {localStart.x, localStart.y, localStart.z};
    const double directions[3] = {localRay.x, localRay.y, localRay.z};
    double intersection = 0.0;
    bool first = true;
    for (int axis = 0; axis < 3; ++axis) {
        // HLSL rcp(0) = ±무한 — 그 축의 먼 교점은 +무한이라 min에서 빠진다(같은 결과).
        if (directions[axis] == 0.0) {
            continue;
        }

        const double inverse = 1.0 / directions[axis];
        const double a = inverse * (-1.0 - starts[axis]);
        const double bValue = inverse * (1.0 - starts[axis]);
        const double furthest = a > bValue ? a : bValue;
        intersection = first || furthest < intersection ? furthest : intersection;
        first = false;
    }

    const Vec3d intersectPosition = position + ray * intersection;
    const Vec3d projected = intersectPosition - (capture.position + capture.captureOffset);
    const double shrink = ReflectionCaptureBoxShrinkScale * capture.boxTransitionDistance;
    const Vec3d extent = capture.boxScales - Vec3d(shrink, shrink, shrink);
    const Vec3d scaled(localStart.x * capture.boxScales.x, localStart.y * capture.boxScales.y,
                       localStart.z * capture.boxScales.z);
    const double distance = ReflectionCaptureBoxDistance(-extent, extent, scaled);
    const double width = ReflectionCaptureBoxFadeScale * capture.boxTransitionDistance;
    alpha =
        width > 0.0 ? 1.0 - CaptureSmoothStep(0.0, width, distance) : (distance > 0.0 ? 0.0 : 1.0);
    return projected;
}

} // namespace rocks::render
