#include "SkyCarrierSky.h"

#include "SkyCarrierSpawn.h"

#include <Core/Math/Color.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/SoftObjectRef.h>
#include <World/Actor.generated.h>
#include <World/Environment/SkyAtmosphere.generated.h>
#include <World/Environment/SkyAtmosphere.h>
#include <World/Environment/VolumetricCloud.generated.h>
#include <World/Environment/VolumetricCloud.h>
#include <World/Environment/VolumetricCloudComponent.generated.h>
#include <World/Lights/DirectionalLight.generated.h>
#include <World/Lights/DirectionalLight.h>
#include <World/Lights/DirectionalLightComponent.generated.h>
#include <World/Lights/DirectionalLightComponent.h>
#include <World/Lights/Light.generated.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LightComponentBase.generated.h>
#include <World/Lights/SkyLight.generated.h>
#include <World/Lights/SkyLight.h>
#include <World/Lights/SkyLightComponent.generated.h>
#include <World/Lights/SkyLightComponent.h>
#include <World/PostProcess/PostProcessComponent.generated.h>
#include <World/PostProcess/PostProcessComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace sandbox {

namespace {

using namespace sky_carrier;

// 하늘 한 벌이다.
struct Look {
    // 구름 층(km)이다. 구름의 높이는 머티리얼이 정하고, 이 층 밖의 구름은 그리지 않는다.
    float cloudBottom;
    float cloudHeight;
    float cloudTracing;
    // 시선과 해 쪽의 표본 수 배율, 해 쪽으로 살피는 거리(km)다.
    float viewSamples;
    float shadowSamples;
    float shadowTracing;
    // 구름이 -X로 흐르는 속도(cm/s)다: 머티리얼의 WindSpeed와 같아야 한다(그쪽은 무늬를 +X로 읽어
    // 나가 구름이 -X로 간다). 다르면 구름 가장자리에 자국이 끌린다.
    double cloudWind;
    // 해의 그림자 거리(cm)와 단계다.
    float shadowDistance;
    rocks::int32 shadowCascades;
    float cascadeExponent;
    // 구름이 땅에 그림자를 드리운다.
    bool cloudShadows;
    // 하늘빛을 찍는 자리다(월드 cm).
    rocks::Vec3d skyLightAt;
    // 노출 범위(EV100)다. 좁게 잡는다: 흰 구름이 화면을 채우면 자동 노출이 구름을 회색으로, 배를
    // 검게 만든다.
    float exposureMin;
    float exposureMax;
    // 움직임 흐림의 세기다.
    float motionBlur;
};

// SkyCarrierSkyKind의 순서다.
constexpr Look Looks[] = {
    // 윗면은 머티리얼이 정한다: 아래쪽 1 km 남짓이 구름 바다이고 멀리서만 층 꼭대기까지 솟는다
    // (M_CarrierClouds — 그 LayerBottom이 이 아래 끝과 같아야 한다). 뭉게 형태의 옆면과 골에 그늘이
    // 지게 표본을 늘린다: 기본값(15 km에 10개)은 간격이 1.5 km라 수십 m 굴곡의 그늘을 놓친다.
    // 그림자 거리는 배 전체(218 m)와 갑판이 들어가는 길이다. 하늘빛은 항모 자리에서 찍는다.
    {1.2f,
     2.8f,
     40.0f,
     8.0f,
     2.4f,
     4.0f,
     9000.0,
     60000.0f,
     4,
     3.0f,
     false,
     {0.0, 0.0, 300000.0},
     1.5f,
     2.1f,
     0.5f},
    // 능선을 스치는 조각까지 들어가게 층이 낮다. 그림자는 앞쪽 비탈의 나무까지 진다. 하늘빛은 호수
    // 위에서 찍는다. 볕과 그늘이 섞인 땅은 흰 구름보다 어두우므로 노출을 더 연다. 땅 가까이를
    // 빠르게 날면 풍경이 뭉개지기 쉬우므로 움직임 흐림을 줄인다.
    {0.3f,
     1.95f,
     36.0f,
     5.0f,
     2.0f,
     3.0f,
     1400.0,
     160000.0f,
     4,
     4.0f,
     true,
     {56000.0, 0.0, 60000.0},
     0.6f,
     1.8f,
     0.25f}};

// 구름 그림자 맵의 반지름(km)이다. 한 변이 이 4배를 덮는다.
constexpr float CloudShadowExtent = 6.0f;

// 해: 낮은 각도의 햇빛이 판 이음새와 덕트 깊이를 드러낸다. 우현 앞쪽에서 비춘다.
constexpr double SunPitchDegrees = -17.0;
constexpr double SunYawDegrees = -128.0;
constexpr float SunIntensityLux = 10.0f;
// 해 원반 휘도 배율이다. 원반이 64000 상한 아래라야 가장자리를 부드럽게 깎는 식이 살아 있고, 번진
// 빛도 하늘을 덮지 않는다.
constexpr float SunDiskScale = 0.22f;
constexpr float SunShaftScale = 0.12f;
// 렌즈 플레어의 세기, 상의 크기(화면 폭 %), 상을 만드는 가장 낮은 밝기(노출 뒤 r + g + b)다. 해
// 원반이 아주 밝아 세기가 1이면 상이 하얗게 포화되어 불투명한 공처럼 보인다.
constexpr float LensFlareIntensity = 0.07f;
constexpr float LensFlareBokehSize = 8.0f;
constexpr float LensFlareThreshold = 8.0f;
// 상 여덟 개의 색과 자리다. 자리(알파) 0.5가 화면의 가운데이고, 작으면 해의 맞은편, 크면 해 쪽이다.
// 가운데에서 멀수록 상이 크다. 맞은편에 큰 청록 하나와 호박색 둘, 해 쪽에 옅은 보라를 두고 사이를
// 고르지 않게 띄운다: 크기와 간격이 비슷하면 줄 세운 단추처럼 보인다.
constexpr rocks::usize LensFlareCount = 8;
constexpr rocks::LinearColor LensFlares[LensFlareCount] = {
    rocks::LinearColor(0.22f, 0.62f, 0.66f, 0.06f), rocks::LinearColor(1.00f, 0.62f, 0.24f, 0.21f),
    rocks::LinearColor(0.95f, 0.72f, 0.40f, 0.26f), rocks::LinearColor(0.30f, 0.55f, 0.95f, 0.36f),
    rocks::LinearColor(0.70f, 0.85f, 0.45f, 0.41f), rocks::LinearColor(1.00f, 0.80f, 0.55f, 0.57f),
    rocks::LinearColor(0.55f, 0.42f, 0.90f, 0.66f), rocks::LinearColor(0.40f, 0.30f, 0.62f, 0.78f)};

const Look& LookOf(SkyCarrierSkyKind kind) noexcept {
    return Looks[static_cast<rocks::usize>(kind)];
}

rocks::Result<void> SpawnClouds(rocks::World& world, SkyCarrierSkyKind kind,
                                SkyCarrierSkyParts& made) noexcept {
    // 구름은 처음 하늘의 머티리얼이 있을 때만 둔다.
    const rocks::AssetId first =
        kind == SkyCarrierSkyKind::Ship ? made.assets.shipClouds : made.assets.valleyClouds;
    if (first.IsNull()) {
        return rocks::Result<void>::Success();
    }

    auto clouds = world.SpawnActor<rocks::VolumetricCloud>(
        rocks::SpawnParams::At(rocks::Transform::Identity()));
    if (!clouds) {
        return Fail(clouds.Error());
    }

    auto root = RootOf(world, clouds.Value());
    if (!root) {
        return Fail(root.Error());
    }

    made.clouds = root.Value();
    return rocks::Result<void>::Success();
}

// 대기, 해, 하늘빛, 화면 효과다.
rocks::Result<void> SpawnLighting(rocks::World& world, SkyCarrierSkyParts& made) noexcept {
    if (auto sky = world.SpawnActor<rocks::SkyAtmosphere>(
            rocks::SpawnParams::At(rocks::Transform::Identity()));
        !sky) {
        return Fail(sky.Error());
    }

    auto sun = world.SpawnActorDeferred<rocks::DirectionalLight>(
        rocks::SpawnParams::At(rocks::Transform::Identity()));
    if (!sun) {
        return Fail(sun.Error());
    }

    auto sunRoot = RootOf(world, sun.Value());
    if (!sunRoot) {
        return Fail(sunRoot.Error());
    }

    const rocks::Quatd sunRotation =
        rocks::Rotator<double>(SunPitchDegrees, SunYawDegrees, 0.0).ToQuaternion();
    rocks::Result<void> lit = world.With<rocks::DirectionalLightComponent>(
        sunRoot.Value(), [&sunRotation](rocks::DirectionalLightComponent& light) noexcept {
            light.SetMobility(rocks::ComponentMobility::Movable);
            rocks::Result<void> result = light.SetRelativeRotation(sunRotation);
            if (result) {
                result = light.SetIntensity(SunIntensityLux);
            }

            if (result) {
                result = light.SetAtmosphereSunDiskColorScale(
                    rocks::LinearColor(SunDiskScale, SunDiskScale, SunDiskScale));
            }

            // 배가 해를 가릴 때 가장자리로 햇살 줄기가 샌다.
            if (result) {
                result = light.SetEnableLightShaftBloom(true);
            }

            if (result) {
                result = light.SetBloomScale(SunShaftScale);
            }

            return result;
        });
    if (!lit) {
        return lit;
    }

    if (auto finished = world.FinishSpawning(sun.Value()); !finished) {
        return finished;
    }

    made.sun = sunRoot.Value();

    // 아래쪽 반구도 살려 구름에서 올라오는 빛이 배 밑면을 채운다. 자리는 SetSkyCarrierSky가 정한다.
    auto skyLight = world.SpawnActorDeferred<rocks::SkyLight>(
        rocks::SpawnParams::At(rocks::Transform::Identity()));
    if (!skyLight) {
        return Fail(skyLight.Error());
    }

    auto skyRoot = RootOf(world, skyLight.Value());
    if (!skyRoot) {
        return Fail(skyRoot.Error());
    }

    made.skyLight = skyRoot.Value();
    rocks::Result<void> captured = world.With<rocks::SkyLightComponent>(
        skyRoot.Value(), [](rocks::SkyLightComponent& light) noexcept -> rocks::Result<void> {
            light.SetMobility(rocks::ComponentMobility::Movable);
            if (auto real = light.SetRealTimeCapture(true); !real) {
                return real;
            }

            return light.SetLowerHemisphereIsBlack(false);
        });
    if (!captured) {
        return captured;
    }

    if (auto finished = world.FinishSpawning(skyLight.Value()); !finished) {
        return finished;
    }

    auto effects = world.SpawnActor<rocks::Actor>();
    if (!effects) {
        return Fail(effects.Error());
    }

    auto post = world.AddComponent<rocks::PostProcessComponent>(effects.Value());
    if (!post) {
        return Fail(post.Error());
    }

    made.effects = post.Value();
    rocks::PostProcessSettings settings;
    settings.overrideAutoExposureBias = true;
    settings.autoExposureBias = 0.6f;
    settings.overrideAmbientOcclusionIntensity = true;
    settings.ambientOcclusionIntensity = 0.7f;
    settings.overrideAmbientOcclusionRadius = true;
    settings.ambientOcclusionRadius = 300.0f;
    // 해가 화면에 들어올 때만 렌즈 플레어가 생기게 한다. 문턱은 햇빛 받은 구름보다 높다.
    settings.overrideLensFlareIntensity = true;
    settings.lensFlareIntensity = LensFlareIntensity;
    settings.overrideLensFlareBokehSize = true;
    settings.lensFlareBokehSize = LensFlareBokehSize;
    settings.overrideLensFlareThreshold = true;
    settings.lensFlareThreshold = LensFlareThreshold;
    settings.overrideLensFlareTints = true;
    for (rocks::usize index = 0; index < LensFlareCount; ++index) {
        settings.lensFlareTints[index] = LensFlares[index];
    }

    // 반사의 단계는 옵션(render.ssr.quality)만 정한다. 기본값 50이면 High와 Ultra도 Medium으로
    // 돈다(픽셀마다 광선 하나라 점무늬가 보인다).
    settings.overrideScreenSpaceReflectionQuality = true;
    settings.screenSpaceReflectionQuality = 100.0f;
    rocks::SystemAllocator allocator;
    rocks::PostProcessAssets assets(allocator);
    assets.overrideLensFlareBokehShape = !made.assets.lensBokeh.IsNull();
    assets.lensFlareBokehShape.asset = made.assets.lensBokeh;
    return world.With<rocks::PostProcessComponent>(
        post.Value(), [&settings, &assets](rocks::PostProcessComponent& component) noexcept {
            component.SetUnbound(true);
            if (auto shaped = component.SetAssets(assets); !shaped) {
                return shaped;
            }

            return component.SetSettings(settings);
        });
}

rocks::Result<void> SetClouds(rocks::VolumetricCloudComponent& clouds, const Look& look,
                              rocks::AssetId material) noexcept {
    rocks::Result<void> result = clouds.SetLayerBottomAltitude(look.cloudBottom);
    if (result) {
        result = clouds.SetLayerHeight(look.cloudHeight);
    }

    if (result) {
        result = clouds.SetTracingMaxDistance(look.cloudTracing);
    }

    if (result) {
        result = clouds.SetViewSampleCountScale(look.viewSamples);
    }

    if (result) {
        result = clouds.SetShadowViewSampleCountScale(look.shadowSamples);
    }

    if (result) {
        result = clouds.SetShadowTracingDistance(look.shadowTracing);
    }

    if (result) {
        result = clouds.SetWindVelocity(rocks::Vec3d(-look.cloudWind, 0.0, 0.0));
    }

    if (result) {
        rocks::SystemAllocator allocator;
        rocks::SoftObjectRef<rocks::Object> reference(allocator);
        reference.asset = material;
        result = clouds.SetMaterial(reference);
    }

    return result;
}

rocks::Result<void> SetEffects(rocks::PostProcessComponent& effects, const Look& look) noexcept {
    rocks::PostProcessSettings settings = effects.Settings();
    settings.overrideAutoExposureMinBrightness = true;
    settings.autoExposureMinBrightness = look.exposureMin;
    settings.overrideAutoExposureMaxBrightness = true;
    settings.autoExposureMaxBrightness = look.exposureMax;
    settings.overrideMotionBlurAmount = true;
    settings.motionBlurAmount = look.motionBlur;
    return effects.SetSettings(settings);
}

rocks::Result<void> SetSun(rocks::DirectionalLightComponent& sun, const Look& look) noexcept {
    rocks::Result<void> result = sun.SetDynamicShadowDistanceMovableLight(look.shadowDistance);
    if (result) {
        result = sun.SetDynamicShadowCascades(look.shadowCascades);
    }

    if (result) {
        result = sun.SetCascadeDistributionExponent(look.cascadeExponent);
    }

    if (result) {
        result = sun.SetCloudShadowExtent(CloudShadowExtent);
    }

    if (result) {
        result = sun.SetCastCloudShadows(look.cloudShadows);
    }

    return result;
}

} // namespace

rocks::Result<void> SpawnSkyCarrierSky(rocks::World& world, SkyCarrierSkyKind kind,
                                       const SkyCarrierSkyAssets& assets,
                                       SkyCarrierSkyParts& parts) noexcept {
    parts.assets = assets;
    if (auto lit = SpawnLighting(world, parts); !lit) {
        return lit;
    }

    if (auto clouds = SpawnClouds(world, kind, parts); !clouds) {
        return clouds;
    }

    return SetSkyCarrierSky(world, parts, kind);
}

rocks::Result<void> SetSkyCarrierSky(rocks::World& world, const SkyCarrierSkyParts& parts,
                                     SkyCarrierSkyKind kind) noexcept {
    const Look& look = LookOf(kind);
    if (auto set = world.With<rocks::DirectionalLightComponent>(
            parts.sun,
            [&look](rocks::DirectionalLightComponent& sun) noexcept { return SetSun(sun, look); });
        !set) {
        return set;
    }

    if (auto moved = world.With<rocks::SkyLightComponent>(
            parts.skyLight,
            [&look](rocks::SkyLightComponent& light) noexcept {
                return light.SetRelativeLocation(look.skyLightAt);
            });
        !moved) {
        return moved;
    }

    if (auto set = world.With<rocks::PostProcessComponent>(
            parts.effects,
            [&look](rocks::PostProcessComponent& effects) noexcept {
                return SetEffects(effects, look);
            });
        !set) {
        return set;
    }

    const rocks::AssetId material =
        kind == SkyCarrierSkyKind::Ship ? parts.assets.shipClouds : parts.assets.valleyClouds;
    if (parts.clouds.IsNull() || material.IsNull()) {
        return rocks::Result<void>::Success();
    }

    return world.With<rocks::VolumetricCloudComponent>(
        parts.clouds, [&](rocks::VolumetricCloudComponent& clouds) noexcept {
            return SetClouds(clouds, look, material);
        });
}

} // namespace sandbox
