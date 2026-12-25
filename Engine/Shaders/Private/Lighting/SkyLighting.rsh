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
#include "/Engine/Private/Lighting/SkyLightingCube.rsh"
#include "/Engine/Private/Lighting/SkyLightingSh.rsh"
#include "/Engine/Private/Shading/AmbientOcclusion.rsh"
#include "/Engine/Private/Math/ScalarMath.rsh"
#include "/Engine/Private/Shading/EnvironmentBrdf.rsh"
#include "/Engine/Private/Shading/SurfaceShading.rsh"
#include "/Engine/Private/Shading/ClearCoatBottomNormal.rsh"
#include "/Engine/Private/Shading/HairShading.rsh"
#include "/Engine/Private/Lighting/ReflectionCaptures.rsh"
#include "/Engine/Shared/ViewFlagDefinitions.h"

// 1이면 Radia가 켜진 view(VIEW_FLAG_RADIA_GATHER)에서 sky 확산을 더하지 않는다. 화면 간접광의 광선이 하늘을 읽기
// 때문이다(37.5m절 6, UE ReflectionEnvironment·SkyLighting의 Lumen 갈래). 화면 간접광을 받지 않는 pass는 0이다.
#ifndef SKY_LIGHTING_DIFFUSE_FROM_SCREEN
#define SKY_LIGHTING_DIFFUSE_FROM_SCREEN 0
#endif

// 1이면 Radia view의 반사 capture와 sky 반사를 화면 간접광의 거친 반사로 바꾼다(37.5o절 4.3). 거친 반사의 칸이 있는
// Deferred 조명 pass만 1이다.
#ifndef SKY_LIGHTING_SPECULAR_FROM_SCREEN
#define SKY_LIGHTING_SPECULAR_FROM_SCREEN 0
#endif
#if SKY_LIGHTING_SPECULAR_FROM_SCREEN
#include "/Engine/Private/Lighting/ScreenIndirectSpecular.rsh"
#endif

// 1이면 Radia view에서 하늘 확산과 반사 환경을 간접광 볼륨과 그 world probe로 바꾼다(37.5p절 4.1·5). 볼륨을 묶는 반투명
// pass만 1이다. SKY_LIGHTING_RADIA_TRANSLUCENCY_DIRECTIONAL이 0이면 확산이 법선을 보지 않는다.
#ifndef SKY_LIGHTING_RADIA_TRANSLUCENCY
#define SKY_LIGHTING_RADIA_TRANSLUCENCY 0
#endif
#ifndef SKY_LIGHTING_RADIA_TRANSLUCENCY_DIRECTIONAL
#define SKY_LIGHTING_RADIA_TRANSLUCENCY_DIRECTIONAL 1
#endif
#if SKY_LIGHTING_RADIA_TRANSLUCENCY
#include "/Engine/Private/Lighting/RadiaTranslucencyLight.rsh"
#endif

bool SkyLightingDiffusePresent() {
    bool present = SkyLightingPresent();
#if SKY_LIGHTING_DIFFUSE_FROM_SCREEN
    present = present && (viewFlags & VIEW_FLAG_RADIA_GATHER) == 0u;
#endif
    return present;
}

// UE GetSkyLightReflection(× SkyLightColor)다.
float3 SkyLightingReflection(float3 reflection, float roughness) {
    return SkyLightingCubeReflection(SKY_LIGHTING_CUBE, SKY_LIGHTING_CUBE_SAMPLER, reflection, roughness);
}

// UE EnvBRDFApprox다(Lazarov 근사 — 공용 Shading/EnvironmentBrdf.rsh, F90 = saturate(50 F0.g)).
float3 SkyLightingEnvBrdfApprox(float3 specularColor, float roughness, float noV) {
    return EnvironmentBrdfApproxSpecular(specularColor, saturate(EnvironmentBrdfF90Scale * specularColor.g), noV,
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

// ClearCoat 간접광 상수다(UE RemapClearCoatDiffuseAndSpecularColor — ClearCoatCommon.ush:22–42, 위층 F0 —
// ReflectionEnvironmentPixelShader.usf:256).
static const float SkyLightingClearCoatF0 = 0.04;
static const float SkyLightingClearCoatMetalSpecular = 0.9;
static const float SkyLightingClearCoatAbsorptionFalloff = 0.85;
static const float SkyLightingClearCoatAbsorptionSquareBlend = -0.78;
static const float SkyLightingClearCoatRefractionRoughnessScale = 1.25;

// 간접광의 확산·반사 색이다.
struct SkyLightingColors {
    float3 diffuse;
    float3 specular;
};

// ClearCoat 두 층 간접광을 쓰는가다(Forward+ 반사 capture face view는 specular를 지우므로 쓰지 않는다 —
// ForwardSkyLight).
bool SkyLightingUsesClearCoatLayers(ShadingParameters shading) {
    return shading.shadingModel == ShadingModelClearCoat;
}

// ClearCoat 바닥층 법선이다(32.4절 RS9a2 — CLEAR_COAT_BOTTOM_NORMAL이 켜진 ClearCoat는 아래 법선, 나머지는 위 법선).
// sky 확산 SH 방향(UE SkyLightDiffuse GetClearCoatBottomNormal·forward InputBentNormal)과 바닥층 반사 방향이 쓴다.
float3 SkyLightingBottomNormal(ShadingParameters shading, float3 normal) {
#if CLEAR_COAT_BOTTOM_NORMAL
    if (shading.shadingModel == ShadingModelClearCoat) {
        return shading.clearCoatBottomNormal;
    }
#endif

    return normal;
}

// 간접광 확산·반사 색이다(Renderer 32.3절 RS9a1). ClearCoat 두 층이면 UE RemapClearCoatDiffuseAndSpecularColor
// (ClearCoatCommon.ush:22–42 — 위층 감쇠·굴절 흡수로 base color·specular를 바꿔 다시 계산, SpecularOverride 없음)다.
// roughness는 바닥층 roughness(UE GBuffer.Roughness)다. 확산 색의 모델별 덧셈은 SkyLightingIndirectDiffuseColor다.
SkyLightingColors SkyLightingSurfaceColors(ShadingParameters shading, float roughness, float noV, bool clearCoatLayers) {
    SkyLightingColors colors;
    colors.diffuse = shading.diffuseColor;
    colors.specular = shading.f0;
    if (!clearCoatLayers) {
        return colors;
    }

    const float refractionScale =
        ((noV * 0.5 + 0.5) * noV - 1.0) *
            saturate(SkyLightingClearCoatRefractionRoughnessScale -
                     SkyLightingClearCoatRefractionRoughnessScale * roughness) +
        1.0;
    const float3 absorptionColor = shading.baseColor * (1.0 / SkyLightingClearCoatMetalSpecular);
    const float3 absorption =
        absorptionColor *
        ((noV - 1.0) * SkyLightingClearCoatAbsorptionFalloff *
             (1.0 - lerp(absorptionColor, absorptionColor * absorptionColor, SkyLightingClearCoatAbsorptionSquareBlend)) +
         1.0);
    const float fresnelWeight = Pow5(1.0 - noV);
    const float fresnel = fresnelWeight + (1.0 - fresnelWeight) * SkyLightingClearCoatF0;
    const float clearCoat = shading.customData0;
    const float layerAttenuation = lerp(1.0, 1.0 - fresnel, clearCoat);
    const float3 baseColor = lerp(shading.baseColor * layerAttenuation,
                                  SkyLightingClearCoatMetalSpecular * absorption * refractionScale,
                                  shading.metallic * clearCoat);
    colors.diffuse = baseColor - baseColor * shading.metallic;
    const float specular = lerp(shading.specular, refractionScale, clearCoat);
    const float dielectricF0 = DielectricSpecularScale * specular;
    colors.specular = lerp(float3(dielectricF0, dielectricF0, dielectricF0), baseColor, shading.metallic);
    return colors;
}

// sky 확산에 곱하는 색이다(UE SkyLightDiffuse·forward DiffuseColorForIndirect — SkyLightingDiffuseShared.ush:107–126,
// BasePassPixelShader.usf:1328–1341): Subsurface는 subsurfaceColor를, Cloth는 fuzz 색 × cloth를 더한다.
float3 SkyLightingIndirectDiffuseColor(ShadingParameters shading, float3 diffuseColor) {
    if (shading.shadingModel == ShadingModelSubsurface) {
        return diffuseColor + shading.subsurfaceColor;
    }

    if (shading.shadingModel == ShadingModelCloth) {
        return diffuseColor + shading.subsurfaceColor * shading.customData0;
    }

#if TOON_SHADING
    if (shading.shadingModel == ShadingModelToon) {
        return diffuseColor * shading.toon.diffuseIndirectScale;
    }
#endif

    return diffuseColor;
}

// 뒷면 sky 확산이다(UE TwoSidedFoliage — SkyLightDiffuse의 SH(−N) × sky 색 × subsurfaceColor,
// SkyLightingDiffuseShared.ush:100–105, forward bEvaluateBackface SubsurfaceIndirectLighting × SubsurfaceColor). 가시도
// 배율은 호출자가 곱한다.
float3 SkyLightingBackfaceDiffuse(ShadingParameters shading, float3 normal) {
    if (shading.shadingModel != ShadingModelTwoSidedFoliage) {
        return float3(0.0, 0.0, 0.0);
    }

    return SkyLightingShDiffuse(-normal) * skyLightColor.rgb * shading.subsurfaceColor;
}

// Toon 간접 확산 배율이다(Docs/Design/ToonShading 6.3절 — 다른 모델은 1). sky 확산과 화면 공간 GI 확산 색에 곱한다.
float SkyLightingDiffuseScale(ShadingParameters shading) {
    float scale = 1.0;
#if TOON_SHADING
    scale = shading.shadingModel == ShadingModelToon ? shading.toon.diffuseIndirectScale : 1.0;
#endif
    return scale;
}

// Toon 간접 반사 배율이다(다른 모델은 1).
float SkyLightingSpecularScale(ShadingParameters shading) {
    float scale = 1.0;
#if TOON_SHADING
    scale = shading.shadingModel == ShadingModelToon ? shading.toon.specularIndirectScale : 1.0;
#endif
    return scale;
}

#if SKY_LIGHTING_RADIA_TRANSLUCENCY
// 간접광 볼륨의 조도 ÷ π다.
float3 ForwardRadiaTranslucencyDiffuse(ForwardRadiaTranslucency volume, float3 normal) {
#if SKY_LIGHTING_RADIA_TRANSLUCENCY_DIRECTIONAL
    return RadiaTranslucencyDiffuse(volume.light, normal);
#else
    return volume.light.average;
#endif
}
#endif

// Forward의 반사 환경이다: 반사 capture 합성 + 남은 알파 × sky 반사(없으면 0). Radia 간접광 볼륨이 있으면 그 world
// probe가 앞서고, 맨 위 층(topLayer)이면 앞층에 추적한 반사가 그보다 앞선다.
float3 ForwardReflectionEnvironment(float3 P, float3 reflection, float roughness, float startAlpha, float4 svPosition,
                                    float viewDepth, bool topLayer) {
    float3 environment = float3(0.0, 0.0, 0.0);
    bool found = false;
#if SKY_LIGHTING_RADIA_TRANSLUCENCY
    if (topLayer) {
        environment = ForwardRadiaFrontLayerReflection(svPosition.xy - viewRectMin, viewDepth, found) * startAlpha;
    }

    if (!found) {
        environment = ForwardRadiaProbeReflection(P, reflection, found) * startAlpha;
    }
#endif
    if (!found) {
        const float3 sky =
            SkyLightingPresent() ? SkyLightingReflection(reflection, roughness) : float3(0.0, 0.0, 0.0);
        environment = ReflectionCaptureComposite(P, reflection, roughness, startAlpha, sky, svPosition, viewDepth);
    }

    return environment;
}

// Forward(불투명·투명 — UE forward base pass) 간접광의 확산·반사 몫이다: sky diffuse + (반사 capture 합성 + 남은 알파 × sky
// 반사) × EnvBRDFApprox × AOMultiBounce(30.3절 RS7b3 — UE GetImageBasedReflectionLighting, 시작 알파 1). ao는 재질
// AO, roughness는 바닥층 roughness, P는 translated world 셰이딩 위치, svPosition·viewDepth는 grid 셀이다. sky light도
// capture도 없으면 0이다. clearCoatLayers면 Deferred와 같은 두 층(위층 반사 + (1 − F) 바닥층)과 색 remap을 쓴다 —
// UE forward 반사에는 없다(32.3절 차이, EnvBRDF는 Forward 근사). ClearCoat 아래 법선(32.4절 RS9a2)이 켜지면 확산 SH
// 방향과 두 층의 바닥층 반사 방향이 아래 법선의 거울 방향이고, 위층·NoV는 위 법선이다. ssr은 Forward+ screen-space
// 반사(34.2절 RS10d — rgb는 preExposure를 뺀 값, a는 IBL을 가리는 비율, 없으면 0)다: UE MobileLightingCommon.ush:561–606
// 처럼 SpecularIBL = IBL × (1 − a) + rgb 뒤 EnvBRDF이고 AO·간접 occlusion은 IBL에만 곱한다. ClearCoat는 바닥층만이다.
LightingSplit ForwardSkyLightingSurface(ShadingParameters shading, float3 normal, float3 cameraVector, float roughness,
                                        float ao, float indirectOcclusion, float3 P, float4 svPosition, float viewDepth,
                                        bool clearCoatLayers, float4 ssr) {
    const float noV = saturate(dot(normal, cameraVector));
    const SkyLightingColors colors = SkyLightingSurfaceColors(shading, roughness, noV, clearCoatLayers);
    const float3 diffuseColor = SkyLightingIndirectDiffuseColor(shading, colors.diffuse);
    const float3 bottomNormal = SkyLightingBottomNormal(shading, normal);
    float3 diffuse = float3(0.0, 0.0, 0.0);
    if (SkyLightingDiffusePresent()) {
        diffuse = SkyLightingShDiffuse(bottomNormal) * skyLightColor.rgb * diffuseColor +
                  SkyLightingBackfaceDiffuse(shading, normal);
    }

#if SKY_LIGHTING_RADIA_TRANSLUCENCY
    const ForwardRadiaTranslucency volume = LoadForwardRadiaTranslucency(svPosition.xy - viewRectMin, viewDepth);
    if (volume.weight > 0.0) {
        float3 indirect = ForwardRadiaTranslucencyDiffuse(volume, bottomNormal) * diffuseColor;
        if (shading.shadingModel == ShadingModelTwoSidedFoliage) {
            indirect += ForwardRadiaTranslucencyDiffuse(volume, -normal) * shading.subsurfaceColor;
        }

        diffuse = lerp(diffuse, indirect, volume.weight);
    }
#endif
    diffuse *= indirectOcclusion * AmbientOcclusionMultiBounce(shading.baseColor, ao);

    const float3 reflection = 2.0 * dot(cameraVector, normal) * normal - cameraVector;
    const float3 bottomReflection =
        clearCoatLayers ? 2.0 * dot(cameraVector, bottomNormal) * bottomNormal - cameraVector : reflection;
    const float3 occlusion = indirectOcclusion * AmbientOcclusionMultiBounce(colors.specular, ao);
    const float3 bottom =
        ForwardReflectionEnvironment(P, bottomReflection, roughness, 1.0, svPosition, viewDepth, !clearCoatLayers) *
            ((1.0 - ssr.a) * occlusion) +
        ssr.rgb;
    float3 specular;
    if (clearCoatLayers) {
        const float clearCoat = shading.customData0;
        const float clearCoatRoughness = shading.customData1;
        const float fresnel =
            EnvironmentBrdfApproxSpecular(float3(SkyLightingClearCoatF0, SkyLightingClearCoatF0, SkyLightingClearCoatF0),
                                          saturate(EnvironmentBrdfF90Scale * SkyLightingClearCoatF0), noV,
                                          clearCoatRoughness)
                .x *
            clearCoat;
        const float3 top =
            ForwardReflectionEnvironment(P, reflection, clearCoatRoughness, fresnel, svPosition, viewDepth, true);
        specular = bottom *
                       EnvironmentBrdfApproxSpecular(colors.specular,
                                                     saturate(EnvironmentBrdfF90Scale * colors.specular.g) * (1.0 - clearCoat),
                                                     noV, roughness) *
                       (1.0 - fresnel) +
                   top * occlusion;
    } else {
        specular = bottom * SkyLightingEnvBrdfApprox(colors.specular, roughness, noV) * SkyLightingSpecularScale(shading);
    }

    return MakeLightingSplit(diffuse, specular);
}

// Hair(32.11절 RS9c — UE forward BasePassPixelShader.usf:1345–1355·1499): sky 확산 색은 EvaluateEnvHair, SH 조회 방향은
// 그 가상 반사 방향이고 반사는 더하지 않는다. 다른 모델은 ForwardSkyLightingSurface다(한 변수로 돌려준다 — FXC X4000).
LightingSplit ForwardSkyLighting(ShadingParameters shading, float3 normal, float3 cameraVector, float roughness, float ao,
                          float indirectOcclusion, float3 P, float4 svPosition, float viewDepth,
                          bool clearCoatLayers, float4 ssr) {
    LightingSplit result = MakeLightingSplit(float3(0.0, 0.0, 0.0), float3(0.0, 0.0, 0.0));
    if (shading.shadingModel == ShadingModelHair) {
        float3 lookup;
        const float3 hairColor = HairEnvDiffuseColor(shading, cameraVector, normal, lookup);
        float3 indirect = float3(0.0, 0.0, 0.0);
        if (SkyLightingDiffusePresent()) {
            indirect = SkyLightingShDiffuse(lookup) * skyLightColor.rgb;
        }

#if SKY_LIGHTING_RADIA_TRANSLUCENCY
        const ForwardRadiaTranslucency volume = LoadForwardRadiaTranslucency(svPosition.xy - viewRectMin, viewDepth);
        indirect = lerp(indirect, ForwardRadiaTranslucencyDiffuse(volume, lookup), volume.weight);
#endif
        result.diffuse =
            indirect * hairColor * indirectOcclusion * AmbientOcclusionMultiBounce(shading.baseColor, ao);
    } else {
        result = ForwardSkyLightingSurface(shading, normal, cameraVector, roughness, ao, indirectOcclusion, P, svPosition,
                                           viewDepth, clearCoatLayers, ssr);
    }

    return result;
}

#ifdef SKY_LIGHTING_PREINTEGRATED_GF
#define PREINTEGRATED_GF_TABLE SKY_LIGHTING_PREINTEGRATED_GF
#include "/Engine/Private/Shading/PreintegratedGf.rsh"

// UE EnvBRDF(PreintegratedGF bilinear clamp — 공용 Shading/PreintegratedGf.rsh)다.
float3 SkyLightingEnvBrdfF90(float3 specularColor, float f90, float roughness, float noV) {
    return PreintegratedEnvBrdfF90(specularColor, f90, roughness, noV);
}

float3 SkyLightingEnvBrdf(float3 specularColor, float roughness, float noV) {
    return PreintegratedEnvBrdf(specularColor, roughness, noV);
}

// Deferred(UE movable sky light 경로) sky 기여의 확산·반사 몫이다. gbufferAo는 GBuffer AO, screenAo는 화면 AO(30.4절 RS7c1 — 꺼지면
// 1)다. diffuse는 min(GBuffer AO, 화면 AO)(UE GetSkyLightVisibilityData OcclusionCombineMode 0), specular occlusion·반사
// 합성의 AO는 곱(UE ReflectionEnvironment — GBufferAO × AmbientOcclusion)이다. P·svPosition·viewDepth는 반사 capture
// 합성 입력이다(30.3절 RS7b3 — UE ReflectionEnvironmentPixelShader: 시작 알파 = specular occlusion, off-specular
// 방향, 결과 × EnvBRDF). roughness는 바닥층 roughness다. 모델별(32.3절 RS9a1): 확산 색 덧셈·TwoSidedFoliage 뒷면 SH
// (UE SkyLightDiffuse), ClearCoat는 색 remap과 두 층(ReflectionEnvironmentPixelShader.usf:232–268 — 바닥층 합성 ×
// (F0·A + F90·B·(1 − coat)) × (1 − F), 위층은 off-specular 없는 반사 방향·coat roughness·시작 알파 F × specular
// occlusion, F = EnvBRDF(0.04, coat roughness).x × coat). ClearCoat 아래 법선(32.4절 RS9a2)이 켜지면 확산 SH 방향은
// 아래 법선, 바닥층 반사 방향은 아래 법선의 거울 방향(off-specular 없음 — ReflectionEnvironmentPixelShader.usf:
// 201–208)이고, 위층·NoV·specular occlusion은 위 법선이다.
// ssr은 screen-space 반사(34.2절 RS10b — rgb는 preExposure 곱, a는 맞음 비율, 없으면 0)다. UE ReflectionEnvironment
// 순서로 SSR이 위, capture·sky가 (1 − a) 아래다(ClearCoat 바닥층은 SSR × (1 − coat), 윗층은 SSR × F).
// Radia view(SKY_LIGHTING_SPECULAR_FROM_SCREEN)는 capture·sky 자리에 화면 probe의 거친 반사를 쓰고, ClearCoat의 바닥층은
// 그것만 받는다(37.5o절 4.3).
LightingSplit DeferredSkyLightingSurface(ShadingParameters shading, float3 normal, float3 cameraVector, float roughness,
                                         float gbufferAo, float screenAo, float3 P, float4 svPosition, float viewDepth,
                                         float4 ssr) {
    const bool sky = SkyLightingPresent();

    const float ao = gbufferAo * screenAo;
    const float noV = saturate(dot(normal, cameraVector));
    const bool clearCoatLayers = SkyLightingUsesClearCoatLayers(shading);
    const SkyLightingColors colors = SkyLightingSurfaceColors(shading, roughness, noV, clearCoatLayers);
    const float3 diffuseColor = SkyLightingIndirectDiffuseColor(shading, colors.diffuse);
    const float3 bottomNormal = SkyLightingBottomNormal(shading, normal);
    float3 diffuse = float3(0.0, 0.0, 0.0);
    if (SkyLightingDiffusePresent()) {
        diffuse = min(gbufferAo, screenAo) * (SkyLightingShDiffuse(bottomNormal) * skyLightColor.rgb * diffuseColor +
                                              SkyLightingBackfaceDiffuse(shading, normal));
    }

    const float3 mirror = 2.0 * dot(cameraVector, normal) * normal - cameraVector;
    float3 reflection = SkyLightingOffSpecularPeak(normal, mirror, roughness);
#if CLEAR_COAT_BOTTOM_NORMAL
    if (clearCoatLayers) {
        reflection = 2.0 * dot(cameraVector, bottomNormal) * bottomNormal - cameraVector;
    }
#endif

    float occlusion = SkyLightingSpecularOcclusion(noV, roughness * roughness, ao);
    const float3 ssrColor = ssr.rgb / preExposure;
    // UE CompositeReflections — ClearCoat는 바닥층 SSR을 coat 비율로 (0, 1)에 섞는다.
    const float bottomCoat = clearCoatLayers ? shading.customData0 : 0.0;
    float3 environment = float3(0.0, 0.0, 0.0);
    float3 bottom = float3(0.0, 0.0, 0.0);
    // ClearCoat 위층이 받는 빛이다. capture·sky를 쓰는 view는 아래에서 coat의 거칠기로 구한다.
    float3 topRadiance = float3(0.0, 0.0, 0.0);
    bool fromScreen = false;
#if SKY_LIGHTING_SPECULAR_FROM_SCREEN
    fromScreen = ScreenIndirectFromRadia();
    if (fromScreen) {
        occlusion *= ScreenIndirectSpecularVisibility(reflection, roughness, svPosition);
        const float3 rough = ScreenIndirectRoughReflection(svPosition) * occlusion;
        topRadiance = ssrColor + rough * (1.0 - ssr.a);
        environment = clearCoatLayers ? rough : rough * (1.0 - ssr.a);
        bottom = clearCoatLayers ? rough : topRadiance;
    }
#endif
    if (!fromScreen) {
        const float3 skyReflection = sky ? SkyLightingReflection(reflection, roughness) : float3(0.0, 0.0, 0.0);
        const float bottomStart = lerp(1.0 - ssr.a, 1.0, bottomCoat) * occlusion;
        environment =
            ReflectionCaptureComposite(P, reflection, roughness, bottomStart, skyReflection, svPosition, viewDepth);
        bottom = ssrColor * (1.0 - bottomCoat) + environment;
    }

    float3 specular;
    if (clearCoatLayers) {
        const float clearCoat = shading.customData0;
        const float clearCoatRoughness = shading.customData1;
        const float fresnel =
            SkyLightingEnvBrdf(float3(SkyLightingClearCoatF0, SkyLightingClearCoatF0, SkyLightingClearCoatF0),
                               clearCoatRoughness, noV)
                .x *
            clearCoat;
        float3 top = topRadiance * fresnel;
        if (!fromScreen) {
            const float3 topReflection =
                sky ? SkyLightingReflection(mirror, clearCoatRoughness) : float3(0.0, 0.0, 0.0);
            top = ssrColor * fresnel +
                  ReflectionCaptureComposite(P, mirror, clearCoatRoughness, fresnel * (1.0 - ssr.a) * occlusion,
                                             topReflection, svPosition, viewDepth);
        }

        specular = bottom *
                       SkyLightingEnvBrdfF90(colors.specular,
                                             saturate(EnvironmentBrdfF90Scale * colors.specular.g) * (1.0 - clearCoat),
                                             roughness, noV) *
                       (1.0 - fresnel) +
                   top;
    } else {
#if TOON_SHADING
        // Toon은 근사 식과 profile 배율이다(UE SubstrateEvaluation.ush Toon 환경광).
        const float3 toonBrdf =
            SkyLightingEnvBrdfApprox(colors.specular, roughness, noV) * SkyLightingSpecularScale(shading);
#if TOON_REFLECTION_QUANTIZATION
        // SSR은 계단으로 나눈 뒤에 더한다(UE).
        specular = ToonQuantizeReflection(shading.toon, environment * toonBrdf) + ssrColor * toonBrdf;
#else
        specular = bottom * toonBrdf;
#endif
#else
        specular = bottom * SkyLightingEnvBrdf(colors.specular, roughness, noV);
#endif
    }

    return MakeLightingSplit(diffuse, specular);
}

// Hair(32.11절 RS9c — UE SkyLightingDiffuseShared.ush:113–120, ReflectionEnvironmentPixelShader.usf:650): sky 확산 색은
// EvaluateEnvHair(가중 1), SH 조회 방향은 그 가상 반사 방향이고 반사 합성은 하지 않는다. 다른 모델은
// DeferredSkyLightingSurface다(한 변수로 돌려준다 — FXC X4000).
LightingSplit DeferredSkyLighting(ShadingParameters shading, float3 normal, float3 cameraVector, float roughness,
                           float gbufferAo, float screenAo, float3 P, float4 svPosition, float viewDepth,
                           float4 ssr) {
    LightingSplit result = MakeLightingSplit(float3(0.0, 0.0, 0.0), float3(0.0, 0.0, 0.0));
    if (shading.shadingModel == ShadingModelHair) {
        float3 lookup;
        const float3 hairColor = HairEnvDiffuseColor(shading, cameraVector, normal, lookup);
        if (SkyLightingDiffusePresent()) {
            result.diffuse = min(gbufferAo, screenAo) * SkyLightingShDiffuse(lookup) * skyLightColor.rgb * hairColor;
        }
    } else {
        result = DeferredSkyLightingSurface(shading, normal, cameraVector, roughness, gbufferAo, screenAo, P, svPosition,
                                            viewDepth, ssr);
    }

    return result;
}
#endif

#endif
