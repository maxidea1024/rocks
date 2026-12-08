// sky light 셰이딩이다(Docs/Design/Renderer 30.2절 RS7a2 — UE 5.8 ReflectionEnvironmentShared.ush GetSkySHDiffuse·
// GetSkyLightReflection·ComputeReflectionCaptureMipFromRoughness·GetOffSpecularPeakReflectionDir·GetSpecularOcclusion,
// BRDF.ush EnvBRDF·EnvBRDFApprox(Lazarov), DeferredShadingCommon.ush AOMultiBounce, BasePassPixelShader.usf GetSkyLighting·
// ForwardLightingCommon.ush GetImageBasedReflectionLighting(Forward), SkyLightingDiffuseShared.ush·
// ReflectionEnvironmentPixelShader.usf(Deferred)). 상수는 공유 slot SkyLight(SkyLightConstants)다. 자원 이름은 include
// 앞 매크로로 받는다:
//   SKY_LIGHTING_CUBE·SKY_LIGHTING_CUBE_SAMPLER(convolved cube — trilinear), SKY_LIGHTING_IRRADIANCE(SH 8×1
//   텍스처), Deferred만 SKY_LIGHTING_PREINTEGRATED_GF(128×32 RG16Unorm — Load bilinear).
// sky light가 없거나 capture가 아직 없으면(skyLightColor.w = 0) 기여는 0이다(UE처럼 상수 대체 없음).
#ifndef ROCKS_SKY_LIGHTING_RSH
#define ROCKS_SKY_LIGHTING_RSH

#include "/Engine/Generated/RendererShaders/SkyLightConstants.rsh"
#include "/Engine/Private/Shading/AmbientOcclusion.rsh"
#include "/Engine/Private/Shading/EnvironmentBrdf.rsh"

// mip ↔ roughness 휴리스틱(UE REFLECTION_CAPTURE_ROUGHEST_MIP 1·ROUGHNESS_MIP_SCALE 1.2)이다.
static const float SkyLightingRoughestMip = 1.0;
static const float SkyLightingRoughnessMipScale = 1.2;
static const float SkyLightingMinRoughness = 0.001;
// EnvBRDF의 F90 배율(UE saturate(50 F0.g) — 2% 미만 F0은 그림자로 본다)이다.
static const float SkyLightingF90Scale = 50.0;
// PreintegratedGF 크기(UE 128×32)다.
static const uint2 SkyLightingPreintegratedGfSize = uint2(128u, 32u);

bool SkyLightingPresent() {
    return skyLightColor.w > 0.0;
}

// UE GetSkySHDiffuse(max(0, ·))다.
float3 SkyLightingShDiffuse(float3 normal) {
    const float4 n = float4(normal, 1.0);
    const float4 b = n.xyzz * n.yzzx;
    const float c = n.x * n.x - n.y * n.y;
    const float3 intermediate0 = float3(dot(SKY_LIGHTING_IRRADIANCE.Load(int3(0, 0, 0)), n), dot(SKY_LIGHTING_IRRADIANCE.Load(int3(1, 0, 0)), n),
                                        dot(SKY_LIGHTING_IRRADIANCE.Load(int3(2, 0, 0)), n));
    const float3 intermediate1 = float3(dot(SKY_LIGHTING_IRRADIANCE.Load(int3(3, 0, 0)), b), dot(SKY_LIGHTING_IRRADIANCE.Load(int3(4, 0, 0)), b),
                                        dot(SKY_LIGHTING_IRRADIANCE.Load(int3(5, 0, 0)), b));
    const float3 intermediate2 = SKY_LIGHTING_IRRADIANCE.Load(int3(6, 0, 0)).xyz * c;
    return max(float3(0.0, 0.0, 0.0), intermediate0 + intermediate1 + intermediate2);
}

// UE ComputeReflectionCaptureMipFromRoughness다(cubeMaxMip = skyLightParameters.x — log₂N).
float SkyLightingMipFromRoughness(float roughness, float cubeMaxMip) {
    const float levelFrom1x1 =
        SkyLightingRoughestMip - SkyLightingRoughnessMipScale * log2(max(roughness, SkyLightingMinRoughness));
    return cubeMaxMip - 1.0 - levelFrom1x1;
}

// UE GetSkyLightReflection(× SkyLightColor)다.
float3 SkyLightingReflection(float3 reflection, float roughness) {
    const float mip = SkyLightingMipFromRoughness(roughness, skyLightParameters.x);
    return SKY_LIGHTING_CUBE.SampleLevel(SKY_LIGHTING_CUBE_SAMPLER, reflection, mip).rgb * skyLightColor.rgb;
}

// UE EnvBRDFApprox다(Lazarov 근사 — 공용 Shading/EnvironmentBrdf.rsh, F90 = saturate(50 F0.g)).
float3 SkyLightingEnvBrdfApprox(float3 specularColor, float roughness, float noV) {
    return EnvironmentBrdfApproxSpecular(specularColor, saturate(SkyLightingF90Scale * specularColor.g), noV,
                                         roughness);
}

// UE GetSpecularOcclusion·GetOffSpecularPeakReflectionDir다.
float SkyLightingSpecularOcclusion(float noV, float roughnessSquared, float ao) {
    // 두 값 모두 음수가 아니다 — max는 FXC의 음수 밑 경고만 피한다(값 같음).
    return saturate(pow(max(noV + ao, 0.0), roughnessSquared) - 1.0 + ao);
}

float3 SkyLightingOffSpecularPeak(float3 normal, float3 reflection, float roughness) {
    const float a = roughness * roughness;
    return lerp(normal, reflection, (1.0 - a) * (sqrt(1.0 - a) + a));
}

// Forward(불투명·투명 — UE forward base pass) sky 기여다. ao는 재질 AO, baseColor는 재질 색이다.
float3 ForwardSkyLighting(float3 normal, float3 cameraVector, float3 diffuseColor, float3 specularColor,
                          float3 baseColor, float roughness, float ao) {
    if (!SkyLightingPresent()) {
        return float3(0.0, 0.0, 0.0);
    }

    const float3 diffuse = SkyLightingShDiffuse(normal) * skyLightColor.rgb * diffuseColor *
                           AmbientOcclusionMultiBounce(baseColor, ao);
    const float3 reflection = 2.0 * dot(cameraVector, normal) * normal - cameraVector;
    const float noV = saturate(dot(normal, cameraVector));
    const float3 specular = SkyLightingReflection(reflection, roughness) *
                            SkyLightingEnvBrdfApprox(specularColor, roughness, noV) *
                            AmbientOcclusionMultiBounce(specularColor, ao);
    return diffuse + specular;
}

#ifdef SKY_LIGHTING_PREINTEGRATED_GF
// UE EnvBRDF(PreintegratedGF bilinear clamp — Load 넷, texel 중심 (i + 0.5) ÷ 크기)다.
float3 SkyLightingEnvBrdf(float3 specularColor, float roughness, float noV) {
    const float2 size = float2(SkyLightingPreintegratedGfSize);
    const float2 position = float2(noV, roughness) * size - 0.5;
    const float2 base = floor(position);
    const float2 fraction = position - base;
    const int2 maximum = int2(SkyLightingPreintegratedGfSize) - 1;
    const int2 p0 = clamp(int2(base), int2(0, 0), maximum);
    const int2 p1 = clamp(int2(base) + 1, int2(0, 0), maximum);
    const float2 top = lerp(SKY_LIGHTING_PREINTEGRATED_GF.Load(int3(p0.x, p0.y, 0)).rg,
                            SKY_LIGHTING_PREINTEGRATED_GF.Load(int3(p1.x, p0.y, 0)).rg, fraction.x);
    const float2 bottom = lerp(SKY_LIGHTING_PREINTEGRATED_GF.Load(int3(p0.x, p1.y, 0)).rg,
                               SKY_LIGHTING_PREINTEGRATED_GF.Load(int3(p1.x, p1.y, 0)).rg, fraction.x);
    const float2 ab = lerp(top, bottom, fraction.y);
    return specularColor * ab.x + saturate(SkyLightingF90Scale * specularColor.g) * ab.y;
}

// Deferred(UE movable sky light 경로) sky 기여다. ao는 GBuffer AO(화면 AO는 RS7c — 지금 1)다.
float3 DeferredSkyLighting(float3 normal, float3 cameraVector, float3 diffuseColor, float3 specularColor,
                           float roughness, float ao) {
    if (!SkyLightingPresent()) {
        return float3(0.0, 0.0, 0.0);
    }

    const float3 diffuse = ao * SkyLightingShDiffuse(normal) * skyLightColor.rgb * diffuseColor;
    const float noV = saturate(dot(normal, cameraVector));
    const float3 reflection = SkyLightingOffSpecularPeak(
        normal, 2.0 * dot(cameraVector, normal) * normal - cameraVector, roughness);
    const float3 specular = SkyLightingReflection(reflection, roughness) *
                            SkyLightingSpecularOcclusion(noV, roughness * roughness, ao) *
                            SkyLightingEnvBrdf(specularColor, roughness, noV);
    return diffuse + specular;
}
#endif

#endif
