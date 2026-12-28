// sky light cube 표본이다(Docs/Design/Renderer 30.2절 RS7a2·53.6절 FU6 — UE ReflectionEnvironmentShared.ush
// ComputeReflectionCaptureMipFromRoughness·GetSkyLightReflection). cube를 인자로 받아 조명(SkyLighting.rsh)과 머티리얼
// 값 공급이 같이 쓴다. 상수는 공유 slot SkyLight(SkyLightConstants)다.
#ifndef ROCKS_SKY_LIGHTING_CUBE_RSH
#define ROCKS_SKY_LIGHTING_CUBE_RSH

#include "/Engine/Generated/RendererShaders/SkyLightConstants.rsh"

// mip ↔ roughness 휴리스틱(UE REFLECTION_CAPTURE_ROUGHEST_MIP 1·ROUGHNESS_MIP_SCALE 1.2)이다.
static const float SkyLightingRoughestMip = 1.0;
static const float SkyLightingRoughnessMipScale = 1.2;
static const float SkyLightingMinRoughness = 0.001;

bool SkyLightingPresent() {
    return skyLightColor.w > 0.0;
}

// sky light 확산을 라이트맵에 구운 상태다(skyLightParameters.y — C++ RenderSkyLightDiffuse 값, Renderer 30.6.9절
// RS7e1).
static const uint SkyLightingDiffuseDynamic = 0u;
static const uint SkyLightingDiffuseBaked = 1u;
static const uint SkyLightingDiffuseBakedInLightmap = 2u;
static const uint SkyLightingDiffuseOccludedInLightmap = 3u;

// 이 화소에 sky light 확산을 더하는가다. 확산을 모두 구웠으면(Static sky light) 어디에도 더하지 않는다. Stationary sky
// light는 base pass가 이미 다룬 화소(hasBakedSkyDiffuse)에 더하지 않는다: 라이트맵에 구웠거나(LQ), 라이트맵·볼륨
// 표본이 하늘 가림을 곱해 더했다. 반사는 SkyLightingPresent만 본다.
bool SkyLightingDiffusePresent(bool hasBakedSkyDiffuse) {
    const uint mode = (uint)skyLightParameters.y;
    const bool isStationary = mode == SkyLightingDiffuseBakedInLightmap || mode == SkyLightingDiffuseOccludedInLightmap;
    return SkyLightingPresent() && mode != SkyLightingDiffuseBaked && !(isStationary && hasBakedSkyDiffuse);
}

// 라이트맵 화소의 sky 확산을 라이트맵 표본(StaticLighting/LightmapSample.rsh)이 더하는가다(30.6.9절 RS7e2d).
bool SkyLightingOccludedInLightmap() {
    return SkyLightingPresent() && (uint)skyLightParameters.y == SkyLightingDiffuseOccludedInLightmap;
}

// 볼륨 정책 화소의 sky 확산을 볼륨 표본(StaticLighting/VolumeLightmapSample.rsh)이 더하는가다(30.6.10절 RS7e4).
bool SkyLightingAddedByVolumeLightmap() {
    const uint mode = (uint)skyLightParameters.y;
    return SkyLightingPresent() &&
           (mode == SkyLightingDiffuseBakedInLightmap || mode == SkyLightingDiffuseOccludedInLightmap);
}

// 그 확산에 구운 하늘 가림을 곱하는가다(UE ShouldSkyLightApplyPrecomputedBentNormalShadowing).
bool SkyLightingAppliesOcclusion() {
    return skyLightParameters.z > 0.0;
}

// UE ComputeReflectionCaptureMipFromRoughness다(cubeMaxMip = skyLightParameters.x — log₂N).
float SkyLightingMipFromRoughness(float roughness, float cubeMaxMip) {
    const float levelFrom1x1 =
        SkyLightingRoughestMip - SkyLightingRoughnessMipScale * log2(max(roughness, SkyLightingMinRoughness));
    return cubeMaxMip - 1.0 - levelFrom1x1;
}

// UE GetSkyLightReflection(× SkyLightColor)다. sky light가 없으면(skyLightColor.w = 0) 부르지 않는다.
float3 SkyLightingCubeReflection(TextureCube<float4> cube, SamplerState cubeSampler, float3 reflection,
                                 float roughness) {
    const float mip = SkyLightingMipFromRoughness(roughness, skyLightParameters.x);
    return cube.SampleLevel(cubeSampler, reflection, mip).rgb * skyLightColor.rgb;
}

#endif
