#include "RenderLightReader.h"

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <World/Actor.generated.h>
#include <World/Environment/HeightFogComponent.generated.h>
#include <World/Environment/HeightFogComponent.h>
#include <World/Environment/HeightFogSettings.generated.h>
#include <World/Component.generated.h>
#include <World/Lights/DirectionalLightComponent.generated.h>
#include <World/Lights/DirectionalLightComponent.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LightComponentBase.generated.h>
#include <World/Lights/LocalLightComponent.generated.h>
#include <World/Lights/PointLightComponent.generated.h>
#include <World/Lights/PointLightComponent.h>
#include <World/Lights/RectLightComponent.generated.h>
#include <World/Lights/RectLightComponent.h>
#include <World/Lights/SkyLightComponent.generated.h>
#include <World/Lights/SkyLightComponent.h>
#include <World/Lights/SpotLightComponent.generated.h>
#include <World/Lights/SpotLightComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks {

namespace {

Vec3d ToVector(const LinearColor& color) noexcept {
    return Vec3d(color.r, color.g, color.b);
}

// lighting channel 비트다(채널 0–2).
uint32 ChannelBits(const LightingChannels& channels) noexcept {
    return (channels.channel0 ? 1u : 0u) | (channels.channel1 ? 2u : 0u) |
           (channels.channel2 ? 4u : 0u);
}

// −X축(광원이 비추는 방향의 반대)과 그에 수직인 Z축이다(UE −GetDirection·광원 Z축, scale 제외).
void FillFrame(const LightComponent& light, render::RenderLightDesc& desc) noexcept {
    const Vec3d forward = light.Direction();
    desc.direction = -forward;
    const Vec3d up = light.WorldMatrix().GetScaledAxis(2);
    // Gram-Schmidt: shear·0 scale로 Z가 X와 수직이 아니거나 퇴화했어도 단위 수직 틀을 만든다.
    auto tangent = (up - desc.direction * Dot(up, desc.direction)).TryNormalize();
    if (!tangent) {
        const Vec3d helper =
            math::Abs(desc.direction.z) < 0.9 ? Vec3d(0.0, 0.0, 1.0) : Vec3d(1.0, 0.0, 0.0);
        tangent = (helper - desc.direction * Dot(helper, desc.direction)).TryNormalize();
    }

    desc.tangent = tangent ? tangent.Value() : Vec3d(1.0, 0.0, 0.0);
}

// 세 종류가 같이 쓰는 값이다(색 × 밝기 × 온도, scale, channel).
void FillCommon(const LightComponent& light, render::RenderLightDesc& desc) noexcept {
    LinearColor color = light.LinearLightColor() * light.ComputeLightBrightness();
    if (light.UsesTemperature()) {
        color = color * LinearColor::FromColorTemperature(light.Temperature());
    }

    desc.color = ToVector(color);
    desc.position = light.WorldLocation();
    FillFrame(light, desc);
    desc.specularScale = light.SpecularScale();
    desc.diffuseScale = light.DiffuseScale();
    desc.lightingChannels = ChannelBits(light.LightingChannels());
    // 그림자(Renderer 26.2절 — 정적 그림자는 bake 단계라 동적만). Static 광원은 동적 그림자가
    // 없다(UE — 정적 광원은 bake만).
    desc.castShadows = light.CastsShadows() && light.CastsDynamicShadows() &&
                       light.Mobility() != ComponentMobility::Static;
    desc.shadowBias = light.ShadowBias();
    desc.shadowSlopeBias = light.ShadowSlopeBias();
    desc.shadowResolutionScale = light.ShadowResolutionScale();
    desc.shadowSharpen = light.ShadowSharpen();
}

// point·spot 공통(반경, falloff, source 크기)이다.
void FillPoint(const PointLightComponent& light, render::RenderLightDesc& desc) noexcept {
    FillCommon(light, desc);
    desc.attenuationRadius = light.AttenuationRadius();
    desc.falloffExponent = light.UsesInverseSquaredFalloff() ? 0.0f : light.LightFalloffExponent();
    desc.sourceRadius = light.SourceRadius();
    desc.softSourceRadius = light.SoftSourceRadius();
    desc.sourceLength = light.SourceLength();
}

template <class T, class Function>
bool TryRead(World& world, ObjectHandle component, Function&& function) noexcept {
    return world.With<T>(component, function).IsOk();
}

} // namespace

RenderLightRead ReadRenderLight(World& world, ObjectHandle component) noexcept {
    RenderLightRead read;
    // height fog(Renderer 28.2절 — UE FExponentialHeightFogSceneInfo 변환, SceneCore.cpp:399–407).
    if (TryRead<HeightFogComponent>(world, component, [&](HeightFogComponent& fog) noexcept {
            const HeightFogSettings& settings = fog.Settings();
            render::RenderHeightFogDesc& desc = read.fog;
            read.role = RenderLightRole::Fog;
            desc.present = fog.IsFogVisible();
            desc.density[0] = settings.fogDensity / HeightFogComponent::DensityArtistScale;
            desc.heightFalloff[0] =
                settings.fogHeightFalloff / HeightFogComponent::DensityArtistScale;
            desc.density[1] =
                settings.secondFogData.fogDensity / HeightFogComponent::DensityArtistScale;
            desc.heightFalloff[1] =
                settings.secondFogData.fogHeightFalloff / HeightFogComponent::DensityArtistScale;
            desc.height[0] = fog.FogHeight();
            desc.height[1] = fog.SecondFogHeight();
            desc.inscatteringColor = ToVector(settings.fogInscatteringLuminance);
            desc.directionalInscatteringColor = ToVector(settings.directionalInscatteringLuminance);
            desc.directionalInscatteringExponent = settings.directionalInscatteringExponent;
            desc.directionalInscatteringStartDistance =
                settings.directionalInscatteringStartDistance;
            desc.maxOpacity = settings.fogMaxOpacity;
            desc.startDistance = settings.startDistance;
            desc.endDistance = settings.endDistance;
            desc.cutoffDistance = settings.fogCutoffDistance;
        })) {
        return read;
    }

    if (TryRead<SkyLightComponent>(world, component, [&](SkyLightComponent& sky) noexcept {
            read.role = RenderLightRole::Sky;
            read.sky.present = true;
            read.sky.color = ToVector(sky.LinearLightColor() * sky.Intensity());
            read.sky.lowerHemisphereIsBlack = sky.IsLowerHemisphereBlack();
            read.sky.lowerHemisphereColor = ToVector(sky.LowerHemisphereColor());
        })) {
        return read;
    }

    if (TryRead<RectLightComponent>(world, component, [&](RectLightComponent&) noexcept {
            read.role = RenderLightRole::Unsupported;
        })) {
        return read;
    }

    // spot은 point 파생이라 먼저 본다(UE FSpotLightSceneProxy — 원뿔 cos와 역차).
    if (TryRead<SpotLightComponent>(world, component, [&](SpotLightComponent& spot) noexcept {
            read.role = RenderLightRole::Light;
            read.light.kind = render::RenderLightKind::Spot;
            FillPoint(spot, read.light);
            const SpotLightComponent::ConeAngles cone = spot.ClampedConeAngles();
            const float cosOuter = math::Cos(cone.outerRadians);
            const float cosInner = math::Cos(cone.innerRadians);
            read.light.cosOuterCone = cosOuter;
            read.light.invCosConeDifference = 1.0f / (cosInner - cosOuter);
        })) {
        return read;
    }

    if (TryRead<PointLightComponent>(world, component, [&](PointLightComponent& point) noexcept {
            read.role = RenderLightRole::Light;
            read.light.kind = render::RenderLightKind::Point;
            FillPoint(point, read.light);
        })) {
        return read;
    }

    (void)TryRead<DirectionalLightComponent>(
        world, component, [&](DirectionalLightComponent& sun) noexcept {
            read.role = RenderLightRole::Light;
            read.light.kind = render::RenderLightKind::Directional;
            FillCommon(sun, read.light);
            // source 각은 반각의 sin이다(UE DirectionalLightComponent.cpp:402–403).
            read.light.sourceRadius =
                math::Sin(0.5f * math::DegreesToRadians(sun.LightSourceAngle()));
            read.light.softSourceRadius =
                math::Sin(0.5f * math::DegreesToRadians(sun.LightSourceSoftAngle()));
            read.light.forwardShadingPriority = sun.ForwardShadingPriority();
            // UE ComputeWholeSceneDynamicShadowRadius(DirectionalLightComponent.cpp:198–208):
            // Movable이면 Movable 거리, 아니면 Stationary 거리(기본 0 — CSM 없음).
            read.light.dynamicShadowDistance = sun.Mobility() == ComponentMobility::Movable
                                                   ? sun.DynamicShadowDistanceMovableLight()
                                                   : sun.DynamicShadowDistanceStationaryLight();
            read.light.dynamicShadowCascades =
                sun.DynamicShadowCascades() > 0 ? static_cast<uint32>(sun.DynamicShadowCascades())
                                                : 0u;
            read.light.cascadeDistributionExponent = sun.CascadeDistributionExponent();
            read.light.cascadeTransitionFraction = sun.CascadeTransitionFraction();
            read.light.shadowCascadeBiasDistribution = sun.ShadowCascadeBiasDistribution();
        });
    return read;
}

} // namespace rocks
