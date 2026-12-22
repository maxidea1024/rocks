#include <Base/NumericLimits.h>
#include <IgnisCore/Estimate/BakeLightEmitter.h>

#include "BakeCapsuleLight.h"
#include "BakeLightColor.h"
#include "BakeRectLight.h"

#include <Core/Math/MathUtility.h>
#include <DeterministicMath/DeterministicMath.h>
#include <IgnisCore/Estimate/BakeSampling.h>

namespace rocks::ignis {

namespace BakeLightEmitter_cpp {

constexpr double HalfTurnDegrees = 180.0;
// 보는 점이 구 안에 들지 않게 반지름을 자르는 비(제곱)다.
constexpr double InsideClamp = 0.99;
// sin²이 이보다 작으면 휘도 / pdf를 색 / 거리²로 줄인다(UE PointLight_SampleLight).
constexpr double SmallSphereSinSquared = 0.001;

double Saturate(double value) noexcept {
    return math::Min(math::Max(value, 0.0), 1.0);
}

double CosDegrees(double degrees) noexcept {
    return deterministic::CosPi(degrees / HalfTurnDegrees);
}

bool IsSphereOrCapsule(BakeLightType type) noexcept {
    return type == BakeLightType::Point || type == BakeLightType::Spot;
}

// 광원 중심까지의 거리로 정하는 감쇠다(런타임 GetLocalLightAttenuation과 같다).
double FalloffOf(const BakeLightEmitter& emitter, double distanceSquared) noexcept {
    const BakeLight& light = *emitter.light;
    const double normalized = distanceSquared * emitter.inverseRadius * emitter.inverseRadius;
    if (!(normalized < 1.0)) {
        return 0.0;
    }

    if (light.useInverseSquaredFalloff || light.type == BakeLightType::Rect) {
        const double window = 1.0 - normalized * normalized;
        return window * window;
    }

    // 표본이 1 / 거리²을 곱하므로 되돌린다.
    return distanceSquared * deterministic::Pow(1.0 - normalized, light.lightFalloffExponent);
}

double SpotOf(const BakeLightEmitter& emitter, const Vec3d& toLight) noexcept {
    if (emitter.light->type != BakeLightType::Spot) {
        return 1.0;
    }

    const double cosine = -Dot(toLight, emitter.normal);
    if (!(cosine > emitter.cosOuterCone)) {
        return 0.0;
    }

    if (emitter.inverseConeRange == 0.0) {
        return 1.0;
    }

    const double falloff = Saturate((cosine - emitter.cosOuterCone) * emitter.inverseConeRange);
    return falloff * falloff;
}

double IesTexel(const BakeIesProfile& profile, double x, double y) noexcept {
    const double column = math::Min(math::Max(x, 0.0), profile.width - 1.0);
    const double row = math::Min(math::Max(y, 0.0), profile.height - 1.0);
    return profile.values[static_cast<usize>(row) * profile.width + static_cast<usize>(column)];
}

// IES 방향 배율이다. 가로는 수직각, 세로는 수평각이다(런타임 IesProfile.rsh와 같은 좌표).
double IesOf(const BakeLightEmitter& emitter, const Vec3d& toLight) noexcept {
    const Optional<BakeIesProfile>& optional = emitter.light->iesProfile;
    if (!optional) {
        return 1.0;
    }

    const BakeIesProfile& profile = *optional;
    const double cosine = math::Min(math::Max(Dot(toLight, emitter.normal), -1.0), 1.0);
    const double u = deterministic::Asin(cosine) / BakePi + 0.5;
    const double turn =
        deterministic::Atan2(-Dot(toLight, emitter.tangent), Dot(toLight, emitter.bitangent));
    const double v = turn / (2.0 * BakePi) + 0.5;
    const double x = u * profile.width - 0.5;
    const double y = v * profile.height - 0.5;
    const double column = deterministic::Floor(x);
    const double row = deterministic::Floor(y);
    const double weightX = x - column;
    const double weightY = y - row;
    const double top = IesTexel(profile, column, row) * (1.0 - weightX) +
                       IesTexel(profile, column + 1.0, row) * weightX;
    const double bottom = IesTexel(profile, column, row + 1.0) * (1.0 - weightX) +
                          IesTexel(profile, column + 1.0, row + 1.0) * weightX;
    return top * (1.0 - weightY) + bottom * weightY;
}

// 보는 점에서 본 국소 광원이다.
struct LocalView {
    // 닿을 수 있는지다(감쇠 범위 밖이거나 광원 중심과 겹치면 거짓).
    bool isLit = false;
    Vec3d toLight;
    Vec3d unitToLight;
    double distanceSquared = 0.0;
    // 거리 감쇠 × spot이다.
    double falloff = 0.0;
};

LocalView ViewLocal(const BakeLightEmitter& emitter, const Vec3& point) noexcept {
    LocalView view;
    view.toLight = emitter.position - Vec3d(point);
    view.distanceSquared = view.toLight.LengthSquared();
    if (!(view.distanceSquared > 0.0)) {
        return view;
    }

    view.unitToLight = view.toLight / math::Sqrt(view.distanceSquared);
    view.falloff = FalloffOf(emitter, view.distanceSquared) * SpotOf(emitter, view.unitToLight);
    view.isLit = view.falloff > 0.0;
    return view;
}

double SphereRadiusSquared(const BakeLight& light, double distanceSquared) noexcept {
    const double radius = light.sourceRadius;
    return math::Min(InsideClamp * distanceSquared, radius * radius);
}

BakeLightShape SampleSphere(const BakeLight& light, const LocalView& view, double u,
                            double v) noexcept {
    const double radiusSquared = SphereRadiusSquared(light, view.distanceSquared);
    const double sinSquared = radiusSquared / view.distanceSquared;
    const Vec3d local = SampleBakeCone(u, v, sinSquared);
    const double sideSquared = 1.0 - local.z * local.z;
    BakeLightShape out;
    out.isHit = true;
    out.direction = BakeTangentToWorld(local, view.unitToLight);
    out.distance = math::Sqrt(view.distanceSquared) *
                   (local.z - math::Sqrt(math::Max(sinSquared - sideSquared, 0.0)));
    out.inversePdf = BakeConeSolidAngle(sinSquared);
    // 작은 광원은 입체각이 약분되어 색 / 거리²만 남는다.
    out.radianceOverPdf = sinSquared < SmallSphereSinSquared
                              ? 1.0 / view.distanceSquared
                              : out.inversePdf / (BakePi * radiusSquared);
    return out;
}

BakeLightShape EvaluateSphere(const BakeLight& light, const LocalView& view,
                              const Vec3d& direction) noexcept {
    const double radiusSquared = SphereRadiusSquared(light, view.distanceSquared);
    const double forward = Dot(direction, view.toLight);
    const double depthSquared =
        radiusSquared - (view.toLight - direction * forward).LengthSquared();
    BakeLightShape out;
    if (!(depthSquared > 0.0) || !(forward > 0.0)) {
        return out;
    }

    out.isHit = true;
    out.direction = direction;
    out.distance = forward - math::Sqrt(depthSquared);
    out.radiance = 1.0 / (BakePi * radiusSquared);
    out.inversePdf = BakeConeSolidAngle(radiusSquared / view.distanceSquared);
    return out;
}

BakeLightShape SampleDirectional(const BakeLightEmitter& emitter, double u, double v) noexcept {
    BakeLightShape out;
    out.isHit = true;
    out.direction = BakeTangentToWorld(SampleBakeCone(u, v, emitter.sinSquared), -emitter.normal);
    out.distance = BakeInfiniteDistance;
    out.inversePdf = BakeConeSolidAngle(emitter.sinSquared);
    // 휘도를 원뿔 입체각으로 나누므로 각도가 바뀌어도 휘도 / pdf는 색 그대로다.
    out.radianceOverPdf = 1.0;
    return out;
}

BakeLightShape EvaluateDirectional(const BakeLightEmitter& emitter,
                                   const Vec3d& direction) noexcept {
    // 1 − cos은 float 방향의 길이 오차에 약하므로 외적의 sin²으로 견준다.
    BakeLightShape out;
    if (!(Dot(direction, emitter.normal) < 0.0) ||
        !(Cross(direction, emitter.normal).LengthSquared() < emitter.sinSquared)) {
        return out;
    }

    out.isHit = true;
    out.direction = direction;
    out.distance = BakeInfiniteDistance;
    out.inversePdf = BakeConeSolidAngle(emitter.sinSquared);
    out.radiance = 1.0 / out.inversePdf;
    return out;
}

BakeLightSample FinishSample(const BakeLightShape& shape, const Vec3& color,
                             double scale) noexcept {
    BakeLightSample out;
    out.direction = Vec3(shape.direction);
    out.distance = static_cast<float>(shape.distance);
    const float pdf = static_cast<float>(1.0 / shape.inversePdf);
    out.isDelta = !(shape.inversePdf > 0.0) || !math::IsFinite(pdf);
    out.pdf = out.isDelta ? 0.0f : pdf;
    out.radianceOverPdf = color * static_cast<float>(shape.radianceOverPdf * scale);
    return out;
}

BakeLightHit FinishHit(const BakeLightShape& shape, const Vec3& color, double scale) noexcept {
    const float pdf = static_cast<float>(1.0 / shape.inversePdf);
    BakeLightHit out;
    // 크기가 없는 광원은 방향으로 닿을 수 없다.
    if (!(shape.inversePdf > 0.0) || !math::IsFinite(pdf)) {
        return out;
    }

    out.isHit = true;
    out.radiance = color * static_cast<float>(shape.radiance * scale);
    out.pdf = pdf;
    out.distance = static_cast<float>(shape.distance);
    return out;
}

} // namespace BakeLightEmitter_cpp

BakeLightEmitter MakeBakeLightEmitter(const BakeLight& light) noexcept {
    using namespace BakeLightEmitter_cpp;
    BakeLightEmitter out;
    out.light = &light;
    Vec3 color = Vec3(light.color.r, light.color.g, light.color.b) * light.brightness;
    if (light.type == BakeLightType::Rect) {
        // 휘도 = 색 / (넓이 / 2)다(UE PathTracingLightParameters.inl·런타임 광원 데이터).
        const double area = 0.5 * light.sourceWidth * light.sourceHeight;
        color = area > 0.0 ? color * static_cast<float>(1.0 / area) : Vec3();
        out.cosBarnDoor = CosDegrees(light.barnDoorAngle);
    }

    out.colors[static_cast<uint8>(BakeLightUse::Direct)] = color;
    out.colors[static_cast<uint8>(BakeLightUse::Indirect)] =
        AdjustBakeSaturation(color, light.indirectLightingSaturation) *
        light.indirectLightingIntensity;
    out.position = Vec3d(light.position);
    out.normal = Vec3d(light.direction).NormalizedOr(Vec3d::UnitX());
    // 접선을 방향에 수직으로 맞춘다. 둘이 나란하면 아무 수직 벡터나 쓴다.
    const Vec3d tangent(light.tangent);
    out.tangent = (tangent - out.normal * Dot(tangent, out.normal))
                      .NormalizedOr(BakeTangentToWorld(Vec3d::UnitX(), out.normal));
    out.bitangent = Cross(out.normal, out.tangent);
    // 반지름이 0이면 어디에도 닿지 않는다(감쇠가 0이다).
    out.inverseRadius = light.attenuationRadius > 0.0f
                            ? 1.0 / light.attenuationRadius
                            : static_cast<double>(NumericLimits<float>::Max());
    if (light.type == BakeLightType::Spot) {
        const double cosInner = CosDegrees(light.innerConeAngle);
        out.cosOuterCone = CosDegrees(light.outerConeAngle);
        const double range = cosInner - out.cosOuterCone;
        out.inverseConeRange = range > 0.0 ? 1.0 / range : 0.0;
    }

    if (light.type == BakeLightType::Directional) {
        const double sine = deterministic::SinPi(light.lightSourceAngle * 0.5 / HalfTurnDegrees);
        out.sinSquared = sine * sine;
    }

    return out;
}

float EstimateBakeLight(const BakeLightEmitter& emitter, const Vec3& point,
                        BakeLightUse use) noexcept {
    using namespace BakeLightEmitter_cpp;
    const BakeLight& light = *emitter.light;
    const float power = BakeLuma(emitter.colors[static_cast<uint8>(use)]);
    if (light.type == BakeLightType::Directional) {
        return power;
    }

    const LocalView view = ViewLocal(emitter, point);
    if (!view.isLit) {
        return 0.0f;
    }

    double weight = view.falloff / view.distanceSquared;
    if (light.type == BakeLightType::Rect) {
        const double facing = math::Max(-Dot(view.unitToLight, emitter.normal), 0.0);
        weight *= facing * light.sourceWidth * light.sourceHeight;
    }

    return power * static_cast<float>(weight);
}

BakeLightSample SampleBakeLight(const BakeLightEmitter& emitter, const Vec3& point, float u,
                                float v, BakeLightUse use) noexcept {
    using namespace BakeLightEmitter_cpp;
    const BakeLight& light = *emitter.light;
    const Vec3& color = emitter.colors[static_cast<uint8>(use)];
    if (light.type == BakeLightType::Directional) {
        return FinishSample(SampleDirectional(emitter, u, v), color, 1.0);
    }

    const LocalView view = ViewLocal(emitter, point);
    if (!view.isLit) {
        return BakeLightSample{};
    }

    const double scale = view.falloff * IesOf(emitter, view.unitToLight);
    if (IsSphereOrCapsule(light.type)) {
        const BakeLightShape shape =
            light.sourceLength > 0.0f
                ? SampleBakeCapsule(view.toLight, emitter.tangent, light.sourceRadius,
                                    light.sourceLength, u, v)
                : SampleSphere(light, view, u, v);
        return shape.isHit ? FinishSample(shape, color, scale) : BakeLightSample{};
    }

    const BakeRectShape rect = SampleBakeRect(emitter, view.toLight, u, v);
    return rect.shape.isHit
               ? FinishSample(rect.shape, color * SampleBakeLightImage(light, rect.u, rect.v),
                              scale)
               : BakeLightSample{};
}

BakeLightHit EvaluateBakeLight(const BakeLightEmitter& emitter, const Vec3& point,
                               const Vec3& direction, BakeLightUse use) noexcept {
    using namespace BakeLightEmitter_cpp;
    const BakeLight& light = *emitter.light;
    const Vec3& color = emitter.colors[static_cast<uint8>(use)];
    const Vec3d toward(direction);
    if (light.type == BakeLightType::Directional) {
        const BakeLightShape shape = EvaluateDirectional(emitter, toward);
        return shape.isHit ? FinishHit(shape, color, 1.0) : BakeLightHit{};
    }

    const LocalView view = ViewLocal(emitter, point);
    if (!view.isLit) {
        return BakeLightHit{};
    }

    if (IsSphereOrCapsule(light.type)) {
        const BakeLightShape shape =
            light.sourceLength > 0.0f
                ? EvaluateBakeCapsule(view.toLight, emitter.tangent, light.sourceRadius,
                                      light.sourceLength, toward)
                : EvaluateSphere(light, view, toward);
        // IES 표를 읽는 값은 닿았을 때만 낸다.
        return shape.isHit
                   ? FinishHit(shape, color, view.falloff * IesOf(emitter, view.unitToLight))
                   : BakeLightHit{};
    }

    const BakeRectShape rect = EvaluateBakeRect(emitter, view.toLight, toward);
    return rect.shape.isHit
               ? FinishHit(rect.shape, color * SampleBakeLightImage(light, rect.u, rect.v),
                           view.falloff * IesOf(emitter, view.unitToLight))
               : BakeLightHit{};
}

} // namespace rocks::ignis
