#include "RenderLightReader.h"

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <World/Actor.generated.h>
#include <World/Environment/HeightFogComponent.generated.h>
#include <World/Environment/HeightFogComponent.h>
#include <World/Environment/DecalComponent.generated.h>
#include <World/Environment/DecalComponent.h>
#include <World/Environment/HeterogeneousVolumeComponent.generated.h>
#include <World/Environment/HeterogeneousVolumeComponent.h>
#include <World/Environment/LocalFogVolumeComponent.generated.h>
#include <World/Environment/LocalFogVolumeComponent.h>
#include <World/Environment/BoxReflectionCaptureComponent.generated.h>
#include <World/Environment/BoxReflectionCaptureComponent.h>
#include <World/Environment/PlaneReflectionCaptureComponent.generated.h>
#include <World/Environment/PlaneReflectionCaptureComponent.h>
#include <World/Environment/ReflectionCaptureComponent.generated.h>
#include <World/Environment/ReflectionCaptureComponent.h>
#include <World/Environment/ReflectionSourceType.generated.h>
#include <World/Environment/SphereReflectionCaptureComponent.generated.h>
#include <World/Environment/SphereReflectionCaptureComponent.h>
#include <World/Environment/SkyAtmosphereComponent.generated.h>
#include <World/Environment/SkyAtmosphereComponent.h>
#include <World/Environment/SkyAtmosphereSettings.generated.h>
#include <World/Environment/VolumetricCloudComponent.generated.h>
#include <World/Environment/VolumetricCloudComponent.h>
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
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/RenderHeightFogReader.h>
#include <WorldIntegration/Rendering/RenderSkyAtmosphereReader.h>
#include <WorldIntegration/Rendering/RenderVolumetricCloudReader.h>

namespace rocks {

namespace {

// 그림자를 만들지 않는 광원에 넣는 해상도 배율이다(렌더러는 양수만 받는다).
constexpr float NoShadowResolutionScale = 1.0f;

Vec3d ToVector(const LinearColor& color) noexcept {
    return Vec3d(color.r, color.g, color.b);
}

// lighting channel 비트다(채널 0–2).
uint32 ChannelBits(const LightingChannels& channels) noexcept {
    return (channels.channel0 ? 1u : 0u) | (channels.channel1 ? 2u : 0u) |
           (channels.channel2 ? 4u : 0u);
}

render::RenderLightMobility ToRenderMobility(ComponentMobility mobility) noexcept {
    switch (mobility) {
    case ComponentMobility::Static:
        return render::RenderLightMobility::Static;
    case ComponentMobility::Stationary:
        return render::RenderLightMobility::Stationary;
    case ComponentMobility::Movable:
        break;
    }

    return render::RenderLightMobility::Movable;
}

render::RenderRayShadowMode ToRenderRayShadow(RayTracedShadowMode mode) noexcept {
    switch (mode) {
    case RayTracedShadowMode::Disabled:
        return render::RenderRayShadowMode::Disabled;
    case RayTracedShadowMode::Enabled:
        return render::RenderRayShadowMode::Enabled;
    case RayTracedShadowMode::UseProjectSetting:
        break;
    }

    return render::RenderRayShadowMode::UseProjectSetting;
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
void FillCommon(const LightComponent& light, render::RenderLightDesc& desc,
                const LightProfileBrightness& profile) noexcept {
    LinearColor color = light.LinearLightColor() * light.ComputeLightBrightness(profile);
    if (light.UsesTemperature()) {
        color = color * LinearColor::FromColorTemperature(light.Temperature());
    }

    desc.color = ToVector(color);
    desc.position = light.WorldLocation();
    FillFrame(light, desc);
    desc.specularScale = light.SpecularScale();
    desc.diffuseScale = light.DiffuseScale();
    desc.indirectLightingScale = math::Max(light.IndirectLightingIntensity(), 0.0f);
    desc.lightingChannels = ChannelBits(light.LightingChannels());
    // 그림자(Renderer 26.2·30.6.6절)다. 구운 결과는 장면 서브시스템이 채운다.
    // 해상도 배율 0도 그림자가 없다(UE — 해상도 0인 그림자는 만들지 않는다).
    const float shadowResolutionScale = light.ShadowResolutionScale();
    desc.castShadows =
        light.CastsShadows() && light.CastsDynamicShadows() && shadowResolutionScale > 0.0f;
    desc.castStaticShadows = light.CastsShadows() && light.CastsStaticShadows();
    desc.mobility = ToRenderMobility(light.Mobility());
    desc.transmission = light.HasTransmission();
    // 물체별 반투명 그림자(Renderer 52.12절 TLV6c — UE CastTranslucentShadows)다.
    desc.castTranslucentShadows = light.CastsTranslucentShadows();
    // 볼륨 안개(Renderer 40.5a절 VF1 — UE LightComponent.cpp:1714 ≥ 0)다.
    desc.volumetricScatteringIntensity = math::Max(light.VolumetricScatteringIntensity(), 0.0f);
    desc.castVolumetricShadow = light.CastsVolumetricShadow();
    // 반투명 조명 볼륨(Renderer 52.6절 TLV2)이다.
    desc.affectTranslucentLighting = light.AffectsTranslucentLighting();
    // 컴포넌트가 받는 범위가 렌더러보다 넓은 값은 여기서 맞춘다(벗어난 desc는 광원째 거부된다).
    desc.shadowBias = math::Clamp(light.ShadowBias(), 0.0f, render::RenderLightMaxShadowBias);
    desc.shadowSlopeBias =
        math::Clamp(light.ShadowSlopeBias(), 0.0f, render::RenderLightMaxShadowBias);
    desc.shadowResolutionScale =
        shadowResolutionScale > 0.0f ? shadowResolutionScale : NoShadowResolutionScale;
    desc.shadowSharpen = math::Clamp(light.ShadowSharpen(), 0.0f, 1.0f);
    // contact shadow(Renderer 34.2절 RS10e)다.
    desc.contactShadowLength = light.ContactShadowLength();
    desc.contactShadowLengthInWorldSpace = light.ContactShadowLengthInWorldSpace();
    desc.contactShadowCastingIntensity = light.ContactShadowCastingIntensity();
    desc.contactShadowNonCastingIntensity = light.ContactShadowNonCastingIntensity();
    // 광선 추적 그림자(Docs/Design/RayScene 7장)다. 저장된 값이 범위 밖이어도 광원을 잃지 않는다.
    desc.rayShadow = ToRenderRayShadow(light.CastRayTracedShadows());
    desc.rayShadowSamples = static_cast<uint32>(
        math::Clamp(light.RayTracedShadowSamples(), 1, LightComponent::MaxRayTracedShadowSamples));
    // 광선 축 bloom(Renderer 40.5g절 LS1 — tint는 sRGB → 선형, UE FLinearColor(FColor))이다.
    desc.lightShaftBloom = light.IsLightShaftBloomEnabled();
    desc.bloomScale = light.BloomScale();
    desc.bloomThreshold = light.BloomThreshold();
    desc.bloomMaxBrightness = light.BloomMaxBrightness();
    desc.bloomTint = ToVector(LinearColor::FromSRGB(light.BloomTint()));
    // 광원 함수 값(32.14.7절 RS9e4 — 머티리얼 handle은 장면 연결이 채운다)이다.
    desc.lightFunctionScale = light.LightFunctionScale();
    desc.lightFunctionFadeDistance = light.LightFunctionFadeDistance();
    desc.lightFunctionDisabledBrightness = light.DisabledBrightness();
}

// point·spot 공통(반경, falloff, source 크기)이다.
void FillPoint(const PointLightComponent& light, render::RenderLightDesc& desc,
               const LightProfileBrightness& profile) noexcept {
    FillCommon(light, desc, profile);
    desc.attenuationRadius = light.AttenuationRadius();
    // 거리 fade(Renderer 53.4절)는 local 광원만 쓴다.
    desc.maxDrawDistance = light.MaxDrawDistance();
    desc.maxDistanceFadeRange = light.MaxDistanceFadeRange();
    desc.falloffExponent = light.UsesInverseSquaredFalloff() ? 0.0f : light.LightFalloffExponent();
    desc.sourceRadius = light.SourceRadius();
    desc.softSourceRadius = light.SoftSourceRadius();
    desc.sourceLength = light.SourceLength();
}

template <class T, class Function>
bool TryRead(World& world, ObjectHandle component, Function&& function) noexcept {
    return world.With<T>(component, function).IsOk();
}

// Sphere·Box 공통 capture 값이다(UE FReflectionCaptureProxy 생성자·SetTransform —
// ReflectionCaptureComponent.cpp:1403–1470).
void FillReflectionCapture(const ReflectionCaptureComponent& capture,
                           RenderLightRead& read) noexcept {
    render::RenderReflectionCaptureDesc& desc = read.capture;
    // 원천(30.3절 RS7b5a — UE ReflectionSourceType·Cubemap·SourceCubemapAngle)이다.
    read.specifiedTexture = capture.SourceType() == ReflectionSourceType::SpecifiedCubemap;
    read.texture = read.specifiedTexture ? capture.Cubemap().asset : AssetId{};
    desc.source = read.specifiedTexture ? render::RenderReflectionCaptureSource::SpecifiedCubemap
                                        : render::RenderReflectionCaptureSource::CapturedScene;
    desc.sourceCubemapAngle = static_cast<double>(capture.SourceCubemapAngle());
    const Mat4d localToWorld = capture.WorldMatrix();
    desc.position = capture.WorldLocation();
    desc.captureOffset = capture.CaptureOffset();
    desc.influenceRadius = capture.InfluenceBoundingRadius();
    desc.brightness = static_cast<double>(capture.Brightness());
    desc.boxScales = capture.WorldScale3D();
    // UE BoxTransform = LocalToRelativeWorld(이동 없음).Inverse()다.
    Mat4d localToRelative = localToWorld;
    localToRelative.SetRow(3, Vector4<double>(0.0, 0.0, 0.0, 1.0));
    if (auto inverse = localToRelative.TryInverse(); inverse) {
        desc.worldToBox = inverse.Value();
    } else {
        // 0 scale이다 — 반경 0으로 보내 렌더러가 거부하게 한다(계약 위반 Error 로그).
        desc.influenceRadius = 0.0;
    }

    // 실행 중 capture 값(Renderer 53.9절)이다. 음수 배율·거리는 UE UIMin 0에 맞춰 0으로 본다.
    const LinearColor& skyScale = capture.RuntimeSkylightScale();
    desc.runtimeCapture = capture.UsesRuntimeCapture();
    desc.runtimeSkyLightScale =
        Vec3(math::Max(skyScale.r, 0.0f), math::Max(skyScale.g, 0.0f), math::Max(skyScale.b, 0.0f));
    desc.maxViewDistance = static_cast<double>(math::Max(capture.MaxViewDistance(), 0.0f));
    desc.finiteFarPlane = capture.HasFiniteFarPlane();
}

} // namespace

RenderLightRead ReadRenderLight(World& world, ObjectHandle component,
                                const LightProfileBrightness& profile) noexcept {
    RenderLightRead read;
    // 지역 안개 볼륨(Renderer 40.5e절 LFV1 — UE FLocalFogVolumeSceneProxy: 균일 scale = 최대 축 ×
    // 500, 값은 속성 그대로).
    if (TryRead<LocalFogVolumeComponent>(
            world, component, [&](LocalFogVolumeComponent& fogVolume) noexcept {
                read.role = RenderLightRole::LocalFogVolume;
                render::RenderLocalFogVolumeDesc& desc = read.localFogVolume;
                desc.location = fogVolume.WorldLocation();
                desc.rotation = fogVolume.WorldQuaternion();
                desc.radius = fogVolume.FogRadius();
                desc.radialFogExtinction = fogVolume.RadialFogExtinction();
                desc.heightFogExtinction = fogVolume.HeightFogExtinction();
                desc.heightFogFalloff = fogVolume.HeightFogFalloff();
                desc.heightFogOffset = fogVolume.HeightFogOffset();
                desc.fogPhaseG = fogVolume.FogPhaseG();
                const LinearColor& albedo = fogVolume.FogAlbedo();
                const LinearColor& emissive = fogVolume.FogEmissive();
                desc.fogAlbedo = Vec3(albedo.r, albedo.g, albedo.b);
                desc.fogEmissive = Vec3(emissive.r, emissive.g, emissive.b);
                desc.fogStartDistance = fogVolume.FogStartDistance();
                desc.fogSortPriority = fogVolume.FogSortPriority();
                desc.visible = fogVolume.IsVisible();
            })) {
        return read;
    }

    // 이종 볼륨(Renderer 47.5a절 HV1 — UE FHeterogeneousVolumeSceneProxy: local bounds = 해상도 ÷
    // 2, 최소 voxel = 2 × world bounds 반 크기 ÷ 해상도의 최소, 계수는 속성 그대로).
    if (TryRead<HeterogeneousVolumeComponent>(
            world, component, [&](HeterogeneousVolumeComponent& volume) noexcept {
                read.role = RenderLightRole::HeterogeneousVolume;
                render::RenderHeterogeneousVolumeDesc& desc = read.heterogeneousVolume;
                const IntVec3& resolution = volume.VolumeResolution();
                const Vec3 extent(static_cast<float>(resolution.x) * 0.5f,
                                  static_cast<float>(resolution.y) * 0.5f,
                                  static_cast<float>(resolution.z) * 0.5f);
                desc.localToWorld = volume.WorldMatrix();
                desc.instanceToLocal = volume.FrameTransform().ToMatrix();
                desc.localBoundsExtent = extent;
                desc.localBoundsOrigin =
                    volume.IsPivotAtCentroid() ? Vec3(0.0f, 0.0f, 0.0f) : extent;
                desc.voxelResolution = resolution;
                const Vec3d& worldExtent = volume.Bounds().boxExtent;
                const double voxel = math::Min(2.0 * worldExtent.x / resolution.x,
                                               math::Min(2.0 * worldExtent.y / resolution.y,
                                                         2.0 * worldExtent.z / resolution.z));
                desc.minimumVoxelSize = static_cast<float>(math::Max(voxel, 0.001));
                desc.stepFactor = volume.StepFactor();
                desc.shadowStepFactor = volume.ShadowStepFactor();
                desc.shadowBiasFactor = volume.ShadowBiasFactor();
                desc.lightingDownsampleFactor = volume.LightingDownsampleFactor();
                desc.mipBias = volume.StreamingMipBias();
                // SVT 프레임은 0 쪽 버림이다(47.5g절 2).
                desc.sparseVolumeTextureFrame =
                    HeterogeneousVolumeComponent::SparseVolumeTextureFrameIndex(volume.Frame());
                desc.pivotAtCentroid = volume.IsPivotAtCentroid();
                desc.holdout = volume.IsHoldout();
                desc.castShadow = volume.CastsShadow();
                desc.lightingChannels = ChannelBits(volume.LightingChannels());
                desc.visible = volume.IsVisible();
                const Span<const float> values = volume.CustomPrimitiveData();
                static_assert(PrimitiveComponent::MaxCustomPrimitiveDataFloats ==
                                  render::RenderMaxCustomPrimitiveData,
                              "A component must not hold more values than the renderer takes");
                for (usize index = 0; index < values.Size(); ++index) {
                    desc.customPrimitiveData[index] = values[index];
                }

                // 머티리얼 handle은 장면 연결이 채운다.
                read.material = volume.Material().asset;
            })) {
        return read;
    }

    // decal(Renderer 30.5절 RS7d — UE FDeferredDecalSceneProxyDesc: 변환의 scale에 DecalSize를 곱한
    // 상자, fade는 게임이 도는 World에서만).
    if (TryRead<DecalComponent>(world, component, [&](DecalComponent& decal) noexcept {
            read.role = RenderLightRole::Decal;
            render::RenderDecalDesc& desc = read.decal;
            desc.decalToWorld = Mat4d::Scale(decal.DecalSize()) * decal.WorldMatrix();
            desc.sortOrder = decal.SortOrder();
            desc.fadeScreenSize = decal.FadeScreenSize();
            // 수명이 도는 World에서만 흐려진다(UE는 편집기에서 PIE만 — DecalComponent.cpp:191–194).
            desc.fading = (world.Kind() == WorldKind::Game || world.Kind() == WorldKind::Tryout) &&
                          (decal.FadeDuration() > 0.0f || decal.FadeInDuration() > 0.0f);
            desc.fadeOutSpawnTime = decal.FadeOutSpawnTime();
            desc.fadeInSpawnTime = decal.FadeInSpawnTime();
            // 지속 시간의 음수는 UE 식에서 0(그 방향 fade 없음)과 같다. 지연의 음수는 그대로다(이미
            // 그만큼 지난 상태 — 수명 = 지연 + 지속과 맞는다).
            desc.fadeStartDelay = decal.FadeStartDelay();
            desc.fadeDuration = math::Max(static_cast<double>(decal.FadeDuration()), 0.0);
            desc.fadeInStartDelay = decal.FadeInStartDelay();
            desc.fadeInDuration = math::Max(static_cast<double>(decal.FadeInDuration()), 0.0);
            const LinearColor& color = decal.DecalColor();
            desc.decalColor = Vec4(color.r, color.g, color.b, color.a);
            desc.visible = decal.IsVisible();
            // 머티리얼 handle은 장면 연결이 채운다.
            read.material = decal.Material().asset;
        })) {
        return read;
    }

    // height fog(Renderer 28.2절 — UE FExponentialHeightFogSceneInfo 변환, SceneCore.cpp:399–407).
    if (TryRead<HeightFogComponent>(world, component, [&](HeightFogComponent& fog) noexcept {
            read.role = RenderLightRole::Fog;
            read.fog = MakeRenderHeightFogDesc(fog);
        })) {
        return read;
    }

    if (TryRead<SkyAtmosphereComponent>(
            world, component, [&](SkyAtmosphereComponent& atmosphere) noexcept {
                read.role = RenderLightRole::SkyAtmosphere;
                read.atmosphere = MakeRenderSkyAtmosphereDesc(atmosphere);
            })) {
        return read;
    }

    // 볼륨 구름(Renderer 44.5a절 VC1)이다.
    if (TryRead<VolumetricCloudComponent>(world, component,
                                          [&](VolumetricCloudComponent& cloud) noexcept {
                                              read.role = RenderLightRole::VolumetricCloud;
                                              read.cloud = MakeRenderVolumetricCloudDesc(cloud);
                                              // 머티리얼 handle은 장면 연결이 채운다.
                                              read.material = cloud.Material().asset;
                                          })) {
        return read;
    }

    if (TryRead<SkyLightComponent>(world, component, [&](SkyLightComponent& sky) noexcept {
            read.role = RenderLightRole::Sky;
            read.sky.present = true;
            read.sky.color = ToVector(sky.LinearLightColor() * sky.Intensity());
            read.sky.castShadows = sky.CastsShadows();
            read.sky.volumetricScatteringIntensity =
                math::Max(sky.VolumetricScatteringIntensity(), 0.0f);
            read.sky.lowerHemisphereIsBlack = sky.IsLowerHemisphereBlack();
            read.sky.lowerHemisphereColor = ToVector(sky.LowerHemisphereColor());
            read.sky.lowerHemisphereCoverage = sky.LowerHemisphereColor().a;
            FillRenderCloudAmbientOcclusion(sky, read.sky);
            // capture 위치·방식(30.2절 RS7a — UE CapturePosition, real-time은 Static이 아닐
            // 때만)다.
            read.sky.capturePosition = sky.WorldLocation();
            read.sky.realTimeCapture =
                sky.UsesRealTimeCapture() && sky.Mobility() != ComponentMobility::Static;
            read.sky.cubemapResolution =
                sky.CubemapResolution() > 0 ? static_cast<uint32>(sky.CubemapResolution()) : 0u;
            read.sky.skyDistanceThreshold = static_cast<double>(sky.SkyDistanceThreshold());
            read.specifiedTexture = sky.SourceType() == SkyLightSourceType::SpecifiedCubemap;
            read.sky.source = read.specifiedTexture ? render::RenderSkyLightSource::SpecifiedCubemap
                                                    : render::RenderSkyLightSource::CapturedScene;
            // 지정 cube(30.3절 RS7b5a — handle은 장면 연결이 채운다)다.
            read.texture = read.specifiedTexture ? sky.Cubemap().asset : AssetId{};
            read.sky.sourceCubemapAngle = static_cast<double>(sky.SourceCubemapAngle());
        })) {
        return read;
    }

    // rect light(Renderer 32.14절 RS9e2b — UE FRectLightSceneProxy::GetLightShaderParameters): 색 ÷
    // (0.5 × 너비 × 높이), 반 크기 = (너비, 높이) × 0.5, 역제곱, barn door는 cos(각)·길이다. 범위는
    // setter와 편집 뒤 hook이 지킨다(너비·높이 1 이상, 각 0–88, 길이 0.1 이상).
    if (TryRead<RectLightComponent>(world, component, [&](RectLightComponent& rect) noexcept {
            read.role = RenderLightRole::Light;
            read.light.kind = render::RenderLightKind::Rect;
            FillCommon(rect, read.light, profile);
            read.profileTexture = rect.IesTexture().asset;
            read.material = rect.LightFunctionMaterial().asset;
            // UE FRectLightSceneProxy LightFunctionConeAngleTangent(RectLightSceneProxy.cpp:25).
            read.light.lightFunctionConeTan =
                rect.LightFunctionConeAngle() > 0.0f
                    ? math::Tan(math::DegreesToRadians(rect.LightFunctionConeAngle()))
                    : 0.0f;
            const double area = 0.5 * rect.SourceWidth() * rect.SourceHeight();
            read.light.color = read.light.color * (1.0 / area);
            read.light.attenuationRadius = rect.AttenuationRadius();
            read.light.maxDrawDistance = rect.MaxDrawDistance();
            read.light.maxDistanceFadeRange = rect.MaxDistanceFadeRange();
            read.light.falloffExponent = 0.0f;
            read.light.sourceRadius = 0.5f * rect.SourceWidth();
            read.light.sourceLength = 0.5f * rect.SourceHeight();
            read.light.rectBarnCosAngle = math::Cos(math::DegreesToRadians(rect.BarnDoorAngle()));
            read.light.rectBarnLength = rect.BarnDoorLength();
            // source texture(32.14.5절 RS9e2c — handle·크기는 장면 연결이 채운다).
            read.texture = rect.SourceTexture().asset;
            read.specifiedTexture = !read.texture.IsNull();
            read.textureDimension = graphics::TextureDimension::Texture2D;
            const Vec2 scale = rect.SourceTextureScale();
            const Vec2 offset = rect.SourceTextureOffset();
            read.light.rectSourceTextureScaleOffset[0] = scale.x;
            read.light.rectSourceTextureScaleOffset[1] = scale.y;
            read.light.rectSourceTextureScaleOffset[2] = offset.x;
            read.light.rectSourceTextureScaleOffset[3] = offset.y;
        })) {
        return read;
    }

    // 반사 capture(Renderer 30.3절 RS7b — UE FReflectionCaptureProxy,
    // ReflectionCaptureComponent.cpp: 1403–1470). Plane은 받지 않는다(53.9절 FUD17).
    if (TryRead<PlaneReflectionCaptureComponent>(world, component,
                                                 [&](PlaneReflectionCaptureComponent&) noexcept {
                                                     read.role = RenderLightRole::Unsupported;
                                                     read.planeReflectionCapture = true;
                                                 })) {
        return read;
    }

    if (TryRead<BoxReflectionCaptureComponent>(
            world, component, [&](BoxReflectionCaptureComponent& capture) noexcept {
                read.role = RenderLightRole::ReflectionCapture;
                FillReflectionCapture(capture, read);
                read.capture.shape = render::RenderReflectionCaptureShape::Box;
                read.capture.boxTransitionDistance =
                    static_cast<double>(capture.BoxTransitionDistance());
            })) {
        return read;
    }

    if (TryRead<SphereReflectionCaptureComponent>(
            world, component, [&](SphereReflectionCaptureComponent& capture) noexcept {
                read.role = RenderLightRole::ReflectionCapture;
                FillReflectionCapture(capture, read);
                read.capture.shape = render::RenderReflectionCaptureShape::Sphere;
            })) {
        return read;
    }

    // spot은 point 파생이라 먼저 본다(UE FSpotLightSceneProxy — 원뿔 cos와 역차).
    if (TryRead<SpotLightComponent>(world, component, [&](SpotLightComponent& spot) noexcept {
            read.role = RenderLightRole::Light;
            read.light.kind = render::RenderLightKind::Spot;
            FillPoint(spot, read.light, profile);
            read.profileTexture = spot.IesTexture().asset;
            read.material = spot.LightFunctionMaterial().asset;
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
            FillPoint(point, read.light, profile);
            read.profileTexture = point.IesTexture().asset;
            read.material = point.LightFunctionMaterial().asset;
        })) {
        return read;
    }

    (void)TryRead<DirectionalLightComponent>(
        world, component, [&](DirectionalLightComponent& sun) noexcept {
            read.role = RenderLightRole::Light;
            read.light.kind = render::RenderLightKind::Directional;
            // directional은 IES를 쓰지 않는다(UE와 같다 — profile 밝기도 넣지 않는다).
            FillCommon(sun, read.light, LightProfileBrightness{});
            read.material = sun.LightFunctionMaterial().asset;
            // source 각은 반각의 sin이다(UE DirectionalLightComponent.cpp:402–403). 360°를 넘는
            // 각의 음수 sin은 0으로 둔다(렌더러는 음수 크기를 받지 않는다).
            read.light.sourceRadius =
                math::Max(math::Sin(0.5f * math::DegreesToRadians(sun.LightSourceAngle())), 0.0f);
            read.light.softSourceRadius = math::Max(
                math::Sin(0.5f * math::DegreesToRadians(sun.LightSourceSoftAngle())), 0.0f);
            read.light.shadowSourceAngleFactor = math::Max(sun.ShadowSourceAngleFactor(), 0.0f);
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
            read.light.shadowDistanceFadeoutFraction = sun.ShadowDistanceFadeoutFraction();
            read.light.insetShadowsForMovableObjects = sun.UsesInsetShadowsForMovableObjects();
            // 대기 태양(Renderer 28.5절 — UE
            // IsUsedAsAtmosphereSunLight·GetAtmosphereSunLightIndex).
            read.light.atmosphereSunLightIndex = sun.IsAtmosphereSunLight()
                                                     ? sun.AtmosphereSunLightIndex()
                                                     : render::RenderNoAtmosphereSunLight;
            read.light.atmosphereSunDiskColorScale = ToVector(sun.AtmosphereSunDiskColorScale());
            FillRenderCloudLight(sun, read.light);
            // 대기 그림자·픽셀마다 투과율(Renderer 53.6절) — 값 그대로다.
            read.light.castShadowsOnAtmosphere = sun.CastsShadowsOnAtmosphere();
            read.light.perPixelAtmosphereTransmittance = sun.UsesPerPixelAtmosphereTransmittance();
            // 광선 축 가림(Renderer 40.5g절 LS1). 덮어쓰기 방향은 빛이 나가는 쪽이라 뒤집는다(UE
            // GetLightPositionForLightShafts — 원점 − 방향 × WORLD_MAX).
            read.light.lightShaftOcclusion = sun.IsLightShaftOcclusionEnabled();
            read.light.occlusionMaskDarkness = sun.OcclusionMaskDarkness();
            read.light.occlusionDepthRange = sun.OcclusionDepthRange();
            if (auto overridden = sun.LightShaftOverrideDirection().TryNormalize()) {
                read.light.lightShaftOverrideToLight = -overridden.Value();
            }
        });
    return read;
}

} // namespace rocks
