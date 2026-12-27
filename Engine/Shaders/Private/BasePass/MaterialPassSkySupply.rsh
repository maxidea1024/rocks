// 머티리얼 pass의 하늘·주 방향 광원 공급 함수다(Docs/Design/Renderer 53.6절 FU6). 공급 기능 SKY의 함수형 문맥 값
// 10개와 LIGHT의 주 방향 광원 값 둘, specular profile 색(MaterialPass<이름> — 생성 표 MaterialContext.rsh)을 정의한다. MeshPassCommon.rsh가
// MaterialPassSupply.rsh 뒤에 include한다.
//
// 광원의 방향과 조도는 Scene 상수라 모든 메시 pass와 단계에서 같은 값이다(정점 변위에 써도 depth와 base pass의
// 위치가 같다). LUT와 cubemap에서 읽는 값은 pass 원문이 MESH_PASS_SKY_VALUES를 1로 정의했을 때만이다(색을 내는 base
// pass와 반투명·물). 그 밖의 pass는 0이고 공중 원근은 (0, 0, 0, 1), specular profile은 흰색이다. 값은 노출 전이다.
#pragma once

#include "/Engine/Generated/RendererShaders/SceneConstants.rsh"

#ifndef MESH_PASS_SKY_VALUES
#define MESH_PASS_SKY_VALUES 0
#endif

float3 MaterialPassAtmosphereLightDirectionOf(uint lightIndex) {
    return lightIndex == 0u ? sceneAtmosphereLight0Direction.xyz : sceneAtmosphereLight1Direction.xyz;
}

float3 MaterialPassAtmosphereLightGroundOf(uint lightIndex) {
    return lightIndex == 0u ? sceneAtmosphereLight0Ground.xyz : sceneAtmosphereLight1Ground.xyz;
}

#define MaterialPassAtmosphericLightVector(c) MaterialPassAtmosphereLightDirectionOf(0u)
#define MaterialPassAtmosphericLightColor(c) MaterialPassAtmosphereLightGroundOf(0u)
#define MaterialPassSkyAtmosphereLightDirection(c, a0) MaterialPassAtmosphereLightDirectionOf((a0))
#define MaterialPassSkyAtmosphereLightIlluminanceOnGround(c, a0) MaterialPassAtmosphereLightGroundOf((a0))
#define MaterialPassMainDirectionalLightIlluminance(c) (sceneMainLightIlluminance.xyz)
#define MaterialPassMainDirectionalLightDirection(c) (sceneMainLightDirection.xyz)

#if MESH_PASS_SKY_VALUES

#include "/Engine/Private/Common/AlphaHoldout.rsh"
#include "/Engine/Private/Lighting/SkyLightingCube.rsh"
#define SPECULAR_PROFILE_ATLAS forwardLight_specularProfileAtlas
#include "/Engine/Private/Shading/SpecularProfile.rsh"
#include "/Engine/Private/Sky/SkyAtmosphereLookup.rsh"

// 노드의 위치 입력(translated world 또는 머티리얼 Double world)을 translated world로 맞춘다.
float3 MaterialPassSkyTranslated(float3 translated) {
    return translated;
}

float3 MaterialPassSkyTranslated(MaterialDouble3 world) {
    return MaterialPassRelativeFromDouble(world, cameraPositionHigh) - cameraPositionLow;
}

float2 MaterialPassSkyNdc(MaterialInputs c) {
    const float2 viewUv = MaterialPassViewportUvOf(c);
    return float2(viewUv.x * 2.0 - 1.0, 1.0 - viewUv.y * 2.0);
}

// 한 점의 광원 조도다(UE SkyAtmosphereLightIlluminance): 우주 조도 × 그 점에서 광원 쪽 투과율(행성에 막히면 0).
float3 MaterialPassSkyLightIlluminanceAt(float3 translated, uint lightIndex) {
    float3 illuminance = float3(0.0, 0.0, 0.0);
    if (SkyAtmospherePresent()) {
        const float3 planetPosition =
            atmosphereCameraPlanetKm.xyz + (translated - atmosphereSkyCameraTranslated.xyz) * 0.00001;
        const float3 outerSpace =
            lightIndex == 0u ? sceneAtmosphereLight0OuterSpace.xyz : sceneAtmosphereLight1OuterSpace.xyz;
        illuminance = outerSpace * SkyAtmosphereTransmittanceTo(skyTransmittanceLut, planetPosition,
                                                                MaterialPassAtmosphereLightDirectionOf(lightIndex));
    }

    return illuminance;
}

// 이 화소의 원반 휘도다(UE SkyAtmosphereLightDiskLuminance): 반사 capture view는 0이다(태양 specular를 이미 따로
// 계산한다). overrideCosHalfApex가 0 이상이면 광원의 cos 반각 대신 쓴다.
float3 MaterialPassSkyLightDiskOf(MaterialInputs c, uint lightIndex, float overrideCosHalfApex) {
    float3 luminance = float3(0.0, 0.0, 0.0);
    if (SkyAtmospherePresent() && reflectionCaptureParameters.x == 0u) {
        const float4 light = lightIndex == 0u ? atmosphereLight0Direction : atmosphereLight1Direction;
        const float3 disk = lightIndex == 0u ? atmosphereLight0DiskLuminance.xyz : atmosphereLight1DiskLuminance.xyz;
        luminance = SkyLightDiskLuminance(skyTransmittanceLut, SkyPixelRayStart(MaterialPassSkyNdc(c)), -c.cameraVector,
                                          light.xyz, overrideCosHalfApex >= 0.0 ? overrideCosHalfApex : light.w, disk);
    }

    return luminance;
}

// 방향의 하늘 휘도다(UE SkyAtmosphereViewLuminance). 대기를 주 pass에 그리지 않는 view(반사 capture 제외)와 대기
// holdout은 0이다.
float3 MaterialPassSkyViewLuminanceOf(float3 direction) {
    float3 luminance = float3(0.0, 0.0, 0.0);
    if (SkyAerialPerspectiveOnSurfaces() && !SkyAtmosphereHoldoutActive()) {
        luminance = SkyViewLuminance(skyViewLut, direction);
    }

    return luminance;
}

// 공중 원근 (내산란, 투과율)이다(UE SkyAtmosphereAerialPerspective): 화면 위치는 이 화소의 것, 거리는 주어진
// 위치의 것이다. 대기 holdout이면 내산란만 0이다.
float4 MaterialPassSkyAerialPerspectiveAt(MaterialInputs c, float3 translated) {
    float4 value = float4(0.0, 0.0, 0.0, 1.0);
    if (SkyAerialPerspectiveOnSurfaces()) {
        value = SkyAerialPerspective(aerialPerspectiveVolume, translated, MaterialPassSkyNdc(c));
        value.rgb = SkyAtmosphereHoldoutActive() ? float3(0.0, 0.0, 0.0) : value.rgb;
    }

    return value;
}

// 먼 하늘빛이다(UE GetViewDistanceSkyLightColor — 대기가 없으면 LUT가 1×1 검정).
float3 MaterialPassSkyDistantLight() {
    return skyDistantLightLut.Load(int3(0, 0, 0)).rgb;
}

// sky light 표본이다(UE SkyLightEnvMapSample). sky light가 없으면 0이다.
float3 MaterialPassSkyLightSample(float3 direction, float roughness) {
    float3 radiance = float3(0.0, 0.0, 0.0);
    if (SkyLightingPresent()) {
        radiance = SkyLightingCubeReflection(forwardLight_skyLightCube, forwardLight_skyLightCubeSampler, direction,
                                             roughness);
    }

    return radiance;
}

// closure를 내지 않는 표면이 F0와 F90에 굽는 specular profile 색이다(LayeredSurface 12.3절): 보는 각도만 남기고
// 나머지 각도는 정면으로 본다.
float3 MaterialPassSpecularProfileOf(float profile, float NoV) {
    return SpecularProfileLight(profile, saturate(NoV), 1.0, 1.0, 1.0);
}

#define MaterialPassSkyAtmosphereLightIlluminance(c, a0, a1)                                                           \
    MaterialPassSkyLightIlluminanceAt(MaterialPassSkyTranslated((a0)), (a1))
#define MaterialPassSkyAtmosphereLightDiskLuminance(c, a0, a1) MaterialPassSkyLightDiskOf((c), (a0), (a1))
#define MaterialPassSkyAtmosphereViewLuminance(c, a0) MaterialPassSkyViewLuminanceOf((a0))
#define MaterialPassSkyAtmosphereAerialPerspective(c, a0)                                                              \
    MaterialPassSkyAerialPerspectiveAt((c), MaterialPassSkyTranslated((a0)))
#define MaterialPassSkyAtmosphereDistantLightScatteredLuminance(c) MaterialPassSkyDistantLight()
#define MaterialPassSkyLightEnvironmentSample(c, a0, a1) MaterialPassSkyLightSample((a0), (a1))
#define MaterialPassSpecularProfileReflectance(c, a0, a1) MaterialPassSpecularProfileOf((a0), (a1))

#else

#define MaterialPassSkyAtmosphereLightIlluminance(c, a0, a1) float3(0.0, 0.0, 0.0)
#define MaterialPassSkyAtmosphereLightDiskLuminance(c, a0, a1) float3(0.0, 0.0, 0.0)
#define MaterialPassSkyAtmosphereViewLuminance(c, a0) float3(0.0, 0.0, 0.0)
#define MaterialPassSkyAtmosphereAerialPerspective(c, a0) float4(0.0, 0.0, 0.0, 1.0)
#define MaterialPassSkyAtmosphereDistantLightScatteredLuminance(c) float3(0.0, 0.0, 0.0)
#define MaterialPassSkyLightEnvironmentSample(c, a0, a1) float3(0.0, 0.0, 0.0)
#define MaterialPassSpecularProfileReflectance(c, a0, a1) float3(1.0, 1.0, 1.0)

#endif
