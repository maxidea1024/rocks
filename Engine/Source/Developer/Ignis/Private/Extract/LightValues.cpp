#include "LightValues.h"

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

static_assert(static_cast<uint8>(LightUnits::Nits) == static_cast<uint8>(BakeLightUnits::Nits) &&
                  static_cast<uint8>(LightUnits::EV) == static_cast<uint8>(BakeLightUnits::EV) &&
                  static_cast<uint8>(LightUnits::Lumens) ==
                      static_cast<uint8>(BakeLightUnits::Lumens) &&
                  static_cast<uint8>(LightUnits::Candelas) ==
                      static_cast<uint8>(BakeLightUnits::Candelas),
              "BakeLightUnits mirrors LightUnits");

// handle이 T(또는 파생)인지다.
template <class T>
bool IsA(World& world, ObjectHandle handle) noexcept {
    return world.Resolve<T>(handle).IsOk();
}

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

} // namespace

} // namespace light_values

BakeLightMobility ToBakeMobility(ComponentMobility mobility) noexcept {
    return mobility == ComponentMobility::Stationary ? BakeLightMobility::Stationary
                                                     : BakeLightMobility::Static;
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
        light.intensity = value.Intensity();
        light.intensityUnits = static_cast<BakeLightUnits>(value.IntensityUnits());
        light.indirectLightingIntensity = value.IndirectLightingIntensity();
        light.indirectLightingSaturation = value.LightBakeSettings().indirectLightingSaturation;
        light.useAreaShadowsForStationaryLight =
            value.LightBakeSettings().useAreaShadowsForStationaryLight;
        light.castShadow = value.CastsShadows() && value.CastsStaticShadows();
        light.useIesBrightness = value.UsesIesBrightness();
        light.iesBrightnessScale = value.IesBrightnessScale();
        out.lightFunction = !value.LightFunctionMaterial().asset.IsNull();
        // IES 밝기는 모든 종류가 쓰고(UE ComputeLightBrightness), 방향 테이블은 국소 광원만
        // 쓴다(UE GPU Lightmass 방향 광원 IESAtlasIndex = INDEX_NONE — 14.8.4절).
        out.ies = value.IesTexture().asset;
        out.iesTable = kind != LightKind::Directional;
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
                    light.innerConeAngle = value.InnerConeAngle();
                    light.outerConeAngle = value.OuterConeAngle();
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
            });
        break;
    case LightKind::Directional:
        specific = world.With<DirectionalLightComponent>(
            component, [&](DirectionalLightComponent& value) noexcept {
                light.lightSourceAngle = value.LightSourceAngle();
                light.lightSourceSoftAngle = value.LightSourceSoftAngle();
            });
        break;
    default:
        break;
    }

    return specific;
}

} // namespace rocks::bake_extract
