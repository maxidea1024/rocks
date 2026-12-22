#include "RenderLightReader.h"

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <World/Actor.generated.h>
#include <World/Environment/HeightFogComponent.generated.h>
#include <World/Environment/HeightFogComponent.h>
#include <World/Environment/HeightFogSettings.generated.h>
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
    desc.lightingChannels = ChannelBits(light.LightingChannels());
    // 그림자(Renderer 26.2절 — 정적 그림자는 bake 단계라 동적만). Static 광원은 동적 그림자가
    // 없다(UE — 정적 광원은 bake만).
    desc.castShadows = light.CastsShadows() && light.CastsDynamicShadows() &&
                       light.Mobility() != ComponentMobility::Static;
    desc.transmission = light.HasTransmission();
    // 물체별 반투명 그림자(Renderer 52.12절 TLV6c — UE CastTranslucentShadows)다.
    desc.castTranslucentShadows = light.CastsTranslucentShadows();
    // 볼륨 안개(Renderer 40.5a절 VF1 — UE LightComponent.cpp:1714 ≥ 0)다.
    desc.volumetricScatteringIntensity = math::Max(light.VolumetricScatteringIntensity(), 0.0f);
    desc.castVolumetricShadow = light.CastsVolumetricShadow();
    // 반투명 조명 볼륨(Renderer 52.6절 TLV2)이다.
    desc.affectTranslucentLighting = light.AffectsTranslucentLighting();
    desc.shadowBias = light.ShadowBias();
    desc.shadowSlopeBias = light.ShadowSlopeBias();
    desc.shadowResolutionScale = light.ShadowResolutionScale();
    desc.shadowSharpen = light.ShadowSharpen();
    // contact shadow(Renderer 34.2절 RS10e)다.
    desc.contactShadowLength = light.ContactShadowLength();
    desc.contactShadowLengthInWorldSpace = light.ContactShadowLengthInWorldSpace();
    desc.contactShadowCastingIntensity = light.ContactShadowCastingIntensity();
    desc.contactShadowNonCastingIntensity = light.ContactShadowNonCastingIntensity();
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
    desc.falloffExponent = light.UsesInverseSquaredFalloff() ? 0.0f : light.LightFalloffExponent();
    desc.sourceRadius = light.SourceRadius();
    desc.softSourceRadius = light.SoftSourceRadius();
    desc.sourceLength = light.SourceLength();
}

// 계수 색 × 배율을 [0, 1e38]로 자른다(UE FLinearColor::GetClamped — SkyAtmosphereCommonData.cpp
// InternalInit).
Vec3d ClampedCoefficients(const LinearColor& color, float scale) noexcept {
    constexpr double Max = 1.0e38;
    return Vec3d(math::Clamp(static_cast<double>(color.r) * scale, 0.0, Max),
                 math::Clamp(static_cast<double>(color.g) * scale, 0.0, Max),
                 math::Clamp(static_cast<double>(color.b) * scale, 0.0, Max));
}

// 대기 설정을 렌더 값으로 바꾼다(Renderer 28.5절 — UE FAtmosphereSetup::InternalInit,
// SkyAtmosphereCommonData.cpp:93–147. 작업 색공간이 sRGB라 계수 색공간 변환은 항등이다).
void FillAtmosphere(const SkyAtmosphereComponent& atmosphere,
                    render::RenderSkyAtmosphereDesc& desc) noexcept {
    // 대기 두께 하한(km — UE FMath::Max(0.1f, AtmosphereHeight))과 다중 산란 배율 상한이다.
    constexpr float MinAtmosphereHeightKm = 0.1f;
    constexpr float MaxMultiScatteringFactor = 100.0f;
    const SkyAtmosphereSettings& settings = atmosphere.Settings();
    desc.present = true;
    desc.bottomRadiusKm = settings.bottomRadius;
    desc.topRadiusKm =
        settings.bottomRadius + math::Max(MinAtmosphereHeightKm, settings.atmosphereHeight);
    desc.groundAlbedo = ToVector(LinearColor::FromSRGB(settings.groundAlbedo));
    desc.multiScatteringFactor =
        math::Clamp(settings.multiScatteringFactor, 0.0f, MaxMultiScatteringFactor);
    desc.rayleighScattering =
        ClampedCoefficients(settings.rayleighScattering, settings.rayleighScatteringScale);
    desc.rayleighDensityExpScale = -1.0f / settings.rayleighExponentialDistribution;
    desc.mieScattering = ClampedCoefficients(settings.mieScattering, settings.mieScatteringScale);
    desc.mieAbsorption = ClampedCoefficients(settings.mieAbsorption, settings.mieAbsorptionScale);
    desc.mieExtinction = desc.mieScattering + desc.mieAbsorption;
    desc.miePhaseG = settings.mieAnisotropy;
    desc.mieDensityExpScale = -1.0f / settings.mieExponentialDistribution;
    desc.absorptionExtinction =
        ClampedCoefficients(settings.otherAbsorption, settings.otherAbsorptionScale);
    // 텐트 → 두 직선(UE TentToCoefficients).
    const SkyAtmosphereTentDistribution& tent = settings.otherTentDistribution;
    if (tent.width > 0.0f && tent.tipValue > 0.0f) {
        const float slope = tent.tipValue / tent.width;
        desc.absorptionDensity0LayerWidth = tent.tipAltitude;
        desc.absorptionDensity0LinearTerm = slope;
        desc.absorptionDensity1LinearTerm = -slope;
        desc.absorptionDensity0ConstantTerm = tent.tipValue - tent.tipAltitude * slope;
        desc.absorptionDensity1ConstantTerm = tent.tipValue + tent.tipAltitude * slope;
    }

    desc.planetCenterKm = atmosphere.PlanetCenterKm();
    desc.skyLuminanceFactor = ToVector(settings.skyLuminanceFactor);
    desc.skyAndAerialPerspectiveLuminanceFactor =
        ToVector(settings.skyAndAerialPerspectiveLuminanceFactor);
    desc.aerialPerspectiveViewDistanceScale = settings.aerialPerspectiveViewDistanceScale;
    desc.heightFogContribution = math::Max(0.0f, settings.heightFogContribution);
    desc.aerialPerspectiveStartDepthKm = math::Max(0.0f, settings.aerialPerspectiveStartDepth);
    desc.traceSampleCountScale = settings.traceSampleCountScale;
    desc.transmittanceMinLightElevationAngle = settings.transmittanceMinLightElevationAngle;
    desc.renderInMainPass = settings.renderInMainPass;
    desc.holdout = settings.holdout;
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
                // 머티리얼 handle은 장면 연결이 채운다.
                read.material = volume.Material().asset;
            })) {
        return read;
    }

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
            desc.skyAtmosphereAmbientContributionColorScale =
                ToVector(settings.skyAtmosphereAmbientContributionColorScale);
            desc.directionalInscatteringExponent = settings.directionalInscatteringExponent;
            desc.directionalInscatteringStartDistance =
                settings.directionalInscatteringStartDistance;
            desc.maxOpacity = settings.fogMaxOpacity;
            desc.startDistance = settings.startDistance;
            desc.endDistance = settings.endDistance;
            desc.cutoffDistance = settings.fogCutoffDistance;
            desc.volumetricFog = settings.enableVolumetricFog;
            // 볼륨 안개 값(Renderer 40.5a절 VF1 — UE SceneCore.cpp:404–430)이다.
            desc.volumetricFogScatteringDistribution = math::Clamp(
                settings.volumetricFogScatteringDistribution, -render::RenderVolumetricFogMaxPhaseG,
                render::RenderVolumetricFogMaxPhaseG);
            const LinearColor albedo = LinearColor::FromSRGB(settings.volumetricFogAlbedo);
            desc.volumetricFogAlbedo = Vec3d(albedo.r, albedo.g, albedo.b);
            desc.volumetricFogEmissive =
                ToVector(settings.volumetricFogEmissive) * render::RenderVolumetricFogEmissiveScale;
            desc.volumetricFogExtinctionScale = settings.volumetricFogExtinctionScale;
            desc.volumetricFogDistance = math::Max(
                settings.volumetricFogStartDistance + settings.volumetricFogDistance, 0.0f);
            desc.volumetricFogStartDistance = settings.volumetricFogStartDistance;
            desc.volumetricFogNearFadeInDistanceInv =
                settings.volumetricFogNearFadeInDistance > 0.0f
                    ? 1.0f / settings.volumetricFogNearFadeInDistance
                    : render::RenderVolumetricFogNoNearFadeInv;
            desc.volumetricFogStaticLightingScatteringIntensity =
                settings.volumetricFogStaticLightingScatteringIntensity;
            desc.overrideLightColorsWithFogInscatteringColors =
                settings.overrideLightColorsWithFogInscatteringColors;
            desc.renderInMainPass = settings.renderInMainPass;
            desc.visibleInReflectionCaptures = settings.visibleInReflectionCaptures;
            desc.visibleInRealTimeSkyCaptures = settings.visibleInRealTimeSkyCaptures;
            desc.holdout = settings.holdout;
        })) {
        return read;
    }

    if (TryRead<SkyAtmosphereComponent>(world, component,
                                        [&](SkyAtmosphereComponent& atmosphere) noexcept {
                                            read.role = RenderLightRole::SkyAtmosphere;
                                            FillAtmosphere(atmosphere, read.atmosphere);
                                        })) {
        return read;
    }

    // 볼륨 구름(Renderer 44.5a절 VC1 — UE FVolumetricCloudSceneProxy: 거리는 km 그대로, 지면
    // albedo는 sRGB 8비트 → 선형). 숨겼으면 없음으로 보낸다(UE는 보이지 않으면 장면에 넣지 않는다).
    if (TryRead<VolumetricCloudComponent>(
            world, component, [&](VolumetricCloudComponent& cloud) noexcept {
                read.role = RenderLightRole::VolumetricCloud;
                render::RenderVolumetricCloudDesc& desc = read.cloud;
                desc.present = cloud.IsVisible();
                desc.layerBottomAltitudeKm = cloud.LayerBottomAltitude();
                desc.layerHeightKm = cloud.LayerHeight();
                desc.tracingStartMaxDistanceKm = cloud.TracingStartMaxDistance();
                desc.tracingStartDistanceFromCameraKm = cloud.TracingStartDistanceFromCamera();
                desc.tracingMaxDistanceMode =
                    cloud.TracingMaxDistanceMode() ==
                            VolumetricCloudTracingMaxDistanceMode::DistanceFromPointOfView
                        ? render::RenderVolumetricCloudTracingMaxDistanceMode::
                              DistanceFromPointOfView
                        : render::RenderVolumetricCloudTracingMaxDistanceMode::
                              DistanceFromCloudLayerEntryPoint;
                desc.tracingMaxDistanceKm = cloud.TracingMaxDistance();
                desc.planetRadiusKm = cloud.PlanetRadius();
                const LinearColor albedo = LinearColor::FromSRGB(cloud.GroundAlbedo());
                desc.groundAlbedo = Vec3d(albedo.r, albedo.g, albedo.b);
                desc.usePerSampleAtmosphericLightTransmittance =
                    cloud.UsesPerSampleAtmosphericLightTransmittance();
                desc.skyLightCloudBottomOcclusion = cloud.SkyLightCloudBottomOcclusion();
                desc.viewSampleCountScale = cloud.ViewSampleCountScale();
                desc.reflectionViewSampleCountScale = cloud.ReflectionViewSampleCountScale();
                desc.shadowViewSampleCountScale = cloud.ShadowViewSampleCountScale();
                desc.shadowReflectionViewSampleCountScale =
                    cloud.ShadowReflectionViewSampleCountScale();
                desc.shadowTracingDistanceKm = cloud.ShadowTracingDistance();
                desc.stopTracingTransmittanceThreshold = cloud.StopTracingTransmittanceThreshold();
                desc.aerialPerspectiveRayleighScatteringStartDistanceKm =
                    cloud.AerialPerspectiveRayleighScatteringStartDistance();
                desc.aerialPerspectiveRayleighScatteringFadeDistanceKm =
                    cloud.AerialPerspectiveRayleighScatteringFadeDistance();
                desc.aerialPerspectiveMieScatteringStartDistanceKm =
                    cloud.AerialPerspectiveMieScatteringStartDistance();
                desc.aerialPerspectiveMieScatteringFadeDistanceKm =
                    cloud.AerialPerspectiveMieScatteringFadeDistance();
                desc.holdout = cloud.IsHoldout();
                desc.renderInMainPass = cloud.RendersInMainPass();
                desc.visibleInRealTimeSkyCaptures = cloud.IsVisibleInRealTimeSkyCaptures();
                // 머티리얼 handle은 장면 연결이 채운다.
                read.material = cloud.Material().asset;
            })) {
        return read;
    }

    if (TryRead<SkyLightComponent>(world, component, [&](SkyLightComponent& sky) noexcept {
            read.role = RenderLightRole::Sky;
            read.sky.present = true;
            read.sky.color = ToVector(sky.LinearLightColor() * sky.Intensity());
            read.sky.volumetricScatteringIntensity =
                math::Max(sky.VolumetricScatteringIntensity(), 0.0f);
            read.sky.lowerHemisphereIsBlack = sky.IsLowerHemisphereBlack();
            read.sky.lowerHemisphereColor = ToVector(sky.LowerHemisphereColor());
            read.sky.lowerHemisphereCoverage = sky.LowerHemisphereColor().a;
            // 구름 sky AO(Renderer 44.5e절 VC5)다.
            read.sky.cloudAmbientOcclusion = sky.UsesCloudAmbientOcclusion();
            read.sky.cloudAmbientOcclusionStrength = sky.CloudAmbientOcclusionStrength();
            read.sky.cloudAmbientOcclusionExtentKm = sky.CloudAmbientOcclusionExtent();
            read.sky.cloudAmbientOcclusionMapResolutionScale =
                sky.CloudAmbientOcclusionMapResolutionScale();
            read.sky.cloudAmbientOcclusionApertureScale = sky.CloudAmbientOcclusionApertureScale();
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
    // setter가 지킨다(너비·높이 1 이상, 각 0–88, 길이 0.1 이상).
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
    // ReflectionCaptureComponent.cpp: 1403–1470). Plane은 별도 평면 식이 필요해 RS-T18이다.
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
            read.light.shadowDistanceFadeoutFraction = sun.ShadowDistanceFadeoutFraction();
            // 대기 태양(Renderer 28.5절 — UE
            // IsUsedAsAtmosphereSunLight·GetAtmosphereSunLightIndex).
            read.light.atmosphereSunLightIndex = sun.IsAtmosphereSunLight()
                                                     ? sun.AtmosphereSunLightIndex()
                                                     : render::RenderNoAtmosphereSunLight;
            read.light.atmosphereSunDiskColorScale = ToVector(sun.AtmosphereSunDiskColorScale());
            read.light.cloudScatteredLuminanceScale = ToVector(sun.CloudScatteredLuminanceScale());
            // 구름 그림자(Renderer 44.5d절 VC4) — 값 그대로(km), 쓰는 조건은 렌더러가 본다.
            read.light.castCloudShadows = sun.CastsCloudShadows();
            read.light.cloudShadowStrength = sun.CloudShadowStrength();
            read.light.cloudShadowOnAtmosphereStrength = sun.CloudShadowOnAtmosphereStrength();
            read.light.cloudShadowOnSurfaceStrength = sun.CloudShadowOnSurfaceStrength();
            read.light.cloudShadowDepthBias = sun.CloudShadowDepthBias();
            read.light.cloudShadowExtent = sun.CloudShadowExtent();
            read.light.cloudShadowMapResolutionScale = sun.CloudShadowMapResolutionScale();
            read.light.cloudShadowRaySampleCountScale = sun.CloudShadowRaySampleCountScale();
            read.light.castShadowsOnClouds = sun.CastsShadowsOnClouds();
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
