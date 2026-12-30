#include "LightValues.h"

#include "IsComponent.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <World/Lights/DirectionalLightComponent.generated.h>
#include <World/Lights/DirectionalLightComponent.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LightComponent.h>
#include <World/Lights/LightUnits.h>
#include <World/Lights/PointLightComponent.generated.h>
#include <World/Lights/PointLightComponent.h>
#include <World/Lights/RectLightComponent.generated.h>
#include <World/Lights/RectLightComponent.h>
#include <World/Lights/SpotLightComponent.generated.h>
#include <World/Lights/SpotLightComponent.h>
#include <World/World.h>

// 광원 컴포넌트 값 읽기다(Docs/Design/Ignis 14.8.4절 "광원").
namespace rocks::bake_extract {

namespace light_values {

namespace {

// 행렬 축의 단위 벡터다(길이 0이면 fallback).
Vec3 UnitAxis(const Mat4d& matrix, int axis, const Vec3& fallback) noexcept {
    const Vec3d scaled = matrix.GetScaledAxis(axis);
    const double length = scaled.Length();
    if (!(length > 0.0)) {
        return fallback;
    }

    const Vec3d unit = scaled / length;
    return Vec3(static_cast<float>(unit.x), static_cast<float>(unit.y), static_cast<float>(unit.z));
}

// 광원 종류다(파생 먼저 — spot은 point의 파생).
enum class LightKind : uint8 {
    None,
    Directional,
    Point,
    Spot,
    Rect,
};

LightKind LightKindOf(World& world, ObjectHandle component) noexcept {
    if (IsA<SpotLightComponent>(world, component)) {
        return LightKind::Spot;
    }

    if (IsA<PointLightComponent>(world, component)) {
        return LightKind::Point;
    }

    if (IsA<RectLightComponent>(world, component)) {
        return LightKind::Rect;
    }

    if (IsA<DirectionalLightComponent>(world, component)) {
        return LightKind::Directional;
    }

    return LightKind::None;
}

// 유한한 0 이상 값으로 자른다(NaN은 0이다).
float ClampBrightness(float value) noexcept {
    return value > 0.0f ? math::Min(value, NumericLimits<float>::Max()) : 0.0f;
}

BakeLightType BakeTypeOf(LightKind kind) noexcept {
    switch (kind) {
    case LightKind::Directional:
        return BakeLightType::Directional;
    case LightKind::Spot:
        return BakeLightType::Spot;
    case LightKind::Rect:
        return BakeLightType::Rect;
    default:
        return BakeLightType::Point;
    }
}

// 정적 그림자의 반그림자 폭이다(Docs/Design/Ignis 14.15.7절 — UE GetUniformPenumbraSize,
// DirectionalLightComponent.cpp·PointLightComponent.cpp·RectLightComponent.cpp:302–314).
float UniformPenumbraSizeOf(const BakeLight& light) noexcept {
    constexpr float MinSize = 0.0001f;
    constexpr float MaxSize = 1.0f;
    constexpr float SizePerDegree = 0.05f;
    constexpr float SizePerCentimeter = 0.005f;
    constexpr float PointSize = 0.05f;
    // 면적 그림자는 값이 이미 보이는 비율이다.
    if (light.useAreaShadowsForStationaryLight) {
        return MaxSize;
    }

    if (light.type == BakeLightType::Directional) {
        return math::Clamp(light.lightSourceAngle * SizePerDegree, MinSize, MaxSize);
    }

    const float radius = light.type == BakeLightType::Rect
                             ? math::Sqrt(light.sourceWidth * light.sourceHeight)
                             : light.sourceRadius;
    return math::Clamp(radius == 0.0f ? PointSize : radius * SizePerCentimeter, MinSize, MaxSize);
}

} // namespace

} // namespace light_values

BakeLightMobility ToBakeMobility(ComponentMobility mobility) noexcept {
    return mobility == ComponentMobility::Stationary ? BakeLightMobility::Stationary
                                                     : BakeLightMobility::Static;
}

void SetBakeLightPosition(BakeLight& light, const Vec3d& position) noexcept {
    light.position = Vec3(static_cast<float>(position.x), static_cast<float>(position.y),
                          static_cast<float>(position.z));
    const Vec3d remainder = position - Vec3d(light.position);
    light.positionRemainder = Vec3(static_cast<float>(remainder.x), static_cast<float>(remainder.y),
                                   static_cast<float>(remainder.z));
}

bool IsBakeLightComponent(World& world, ObjectHandle component) noexcept {
    return light_values::LightKindOf(world, component) != light_values::LightKind::None;
}

Result<void> ReadLightValues(World& world, ObjectHandle component, LightValues& out) noexcept {
    using namespace light_values;
    const LightKind kind = LightKindOf(world, component);
    if (kind == LightKind::None) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    out = LightValues();
    BakeLight& light = out.light;
    light.type = BakeTypeOf(kind);
    auto common = world.With<LightComponent>(component, [&](LightComponent& value) noexcept {
        const ComponentMobility mobility = value.Mobility();
        out.bakeable = mobility != ComponentMobility::Movable && value.AffectsWorld();
        const Mat4d matrix = value.WorldMatrix();
        light.mobility = ToBakeMobility(mobility);
        out.worldPosition = matrix.Row(3).Xyz();
        const Vec3d direction = value.Direction();
        light.direction = Vec3(static_cast<float>(direction.x), static_cast<float>(direction.y),
                               static_cast<float>(direction.z));
        light.tangent = UnitAxis(matrix, 2, Vec3(0.0f, 0.0f, 1.0f));
        light.color = value.LinearLightColor();
        // 색온도는 런타임(RenderLightReader)과 같은 식으로 곱한다.
        if (value.UsesTemperature()) {
            light.color = light.color * LinearColor::FromColorTemperature(value.Temperature());
        }

        light.brightness = ClampBrightness(value.ComputeLightBrightness());
        out.intensity = value.Intensity();
        out.intensityUnits = value.IntensityUnits();
        out.hasIntensity = out.intensity > 0.0f || out.intensityUnits == LightUnits::EV;
        out.inRenderScene = value.ShouldAddToRenderScene();
        light.indirectLightingIntensity = value.IndirectLightingIntensity();
        light.indirectLightingSaturation = value.LightBakeSettings().indirectLightingSaturation;
        light.useAreaShadowsForStationaryLight =
            value.LightBakeSettings().useAreaShadowsForStationaryLight;
        light.castShadow = value.CastsShadows() && value.CastsStaticShadows();
        out.castsRealTimeShadow = value.CastsShadows() && value.CastsDynamicShadows();
        out.useIesBrightness = value.UsesIesBrightness();
        out.iesBrightnessScale = value.IesBrightnessScale();
        out.lightFunction = !value.LightFunctionMaterial().asset.IsNull();
        light.usesShadowChannel =
            value.CastsStaticShadows() && (value.CastsShadows() || out.lightFunction);
        // Directional은 IES를 쓰지 않는다(런타임 RenderLightReader와 같다).
        out.ies = kind != LightKind::Directional ? value.IesTexture().asset : AssetId{};
    });
    if (!common) {
        return common;
    }

    Result<void> specific = Result<void>::Success();
    switch (kind) {
    case LightKind::Point:
    case LightKind::Spot:
        specific =
            world.With<PointLightComponent>(component, [&](PointLightComponent& value) noexcept {
                light.attenuationRadius = value.AttenuationRadius();
                light.useInverseSquaredFalloff = value.UsesInverseSquaredFalloff();
                light.lightFalloffExponent = value.LightFalloffExponent();
                light.sourceRadius = value.SourceRadius();
                light.softSourceRadius = value.SoftSourceRadius();
                light.sourceLength = value.SourceLength();
            });
        if (specific && kind == LightKind::Spot) {
            specific =
                world.With<SpotLightComponent>(component, [&](SpotLightComponent& value) noexcept {
                    const SpotLightComponent::ConeAngles cone = value.ClampedConeAngles();
                    light.innerConeAngle = math::RadiansToDegrees(cone.innerRadians);
                    light.outerConeAngle = math::RadiansToDegrees(cone.outerRadians);
                });
        }

        break;
    case LightKind::Rect:
        specific =
            world.With<RectLightComponent>(component, [&](RectLightComponent& value) noexcept {
                light.attenuationRadius = value.AttenuationRadius();
                light.sourceWidth = value.SourceWidth();
                light.sourceHeight = value.SourceHeight();
                light.barnDoorAngle = value.BarnDoorAngle();
                light.barnDoorLength = value.BarnDoorLength();
                out.sourceTexture = value.SourceTexture().asset;
                out.sourceTextureScale = value.SourceTextureScale();
                out.sourceTextureOffset = value.SourceTextureOffset();
            });
        break;
    case LightKind::Directional:
        specific = world.With<DirectionalLightComponent>(
            component, [&](DirectionalLightComponent& value) noexcept {
                light.lightSourceAngle = value.LightSourceAngle();
                light.lightSourceSoftAngle = value.LightSourceSoftAngle();
                out.forwardShadingPriority = value.ForwardShadingPriority();
                out.atmosphereSunIndex =
                    value.IsAtmosphereSunLight() ? value.AtmosphereSunLightIndex() : -1;
            });
        break;
    default:
        break;
    }

    light.uniformPenumbraSize = UniformPenumbraSizeOf(light);
    return specific;
}

Result<float> LightBrightness(World& world, ObjectHandle component,
                              const LightProfileBrightness& profile) noexcept {
    float brightness = 0.0f;
    auto read = world.With<LightComponent>(component, [&](LightComponent& value) noexcept {
        brightness = light_values::ClampBrightness(value.ComputeLightBrightness(profile));
    });
    return read ? Result<float>::Success(brightness) : Result<float>::Failure(read.Error());
}

} // namespace rocks::bake_extract
