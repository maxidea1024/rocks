// Forward+ 직접광이다(Docs/Design/Renderer 24.5절 RS1d·25.3절 RS2a). 머티리얼 픽셀 문맥과 표면 속성을
// 직접광 공용 함수(Lighting/DirectLighting.rsh — Deferred 조명 pass와 같다)의 입력으로 바꾼다. 광원
// 데이터·grid는 base pass 파라미터(MeshPassParameters forwardLight — view별 사본)다.
//
// 사용 예(base pass PS — 아래 법선은 DBuffer·ApplyShadingModelSurfaceRules 뒤에 pass가 반드시 채운다. 빠뜨리면
// 켬 ClearCoat의 아래 법선이 기본값 +Z가 된다):
//   surface.clearCoatBottomNormal = EvaluateMaterialClearCoatBottomNormal(inputs);
//   const float3 direct = ForwardDirectLighting(inputs, surface);
//   sceneColor = float4((surface.emissive + direct) * preExposure, 0.0);
#pragma once

#include "/Engine/Generated/RendererShaders/MeshPassParameters.rsh"
#include "/Engine/Generated/RendererShaders/ViewConstants.rsh"

#define DIRECT_LIGHTING_LIGHT_DATA forwardLight_lightData
#define DIRECT_LIGHTING_LIGHT_GRID forwardLight_lightGrid
#define DIRECT_LIGHTING_SHADOW_ATLAS forwardLight_shadowAtlas
#define DIRECT_LIGHTING_SHADOW_SAMPLER forwardLight_shadowAtlasSampler
#define SUBSURFACE_PROFILE_ATLAS forwardLight_subsurfaceProfileAtlas
#define TOON_PROFILE_ATLAS forwardLight_toonProfileAtlas
#define SPECULAR_PROFILE_ATLAS forwardLight_specularProfileAtlas
#define DIRECT_LIGHTING_LIGHT_PROFILE_ATLAS forwardLight_lightProfileAtlas
#define DIRECT_LIGHTING_LIGHT_PROFILE_ATLAS_SAMPLER forwardLight_lightProfileAtlasSampler
#define DIRECT_LIGHTING_RECT_ATLAS forwardLight_rectLightAtlas
#define DIRECT_LIGHTING_RECT_ATLAS_SAMPLER forwardLight_rectLightAtlasSampler
#define DIRECT_LIGHTING_VIRTUAL_SHADOW_PAGES forwardLight_virtualShadowPages
#define DIRECT_LIGHTING_VIRTUAL_SHADOW_POOL forwardLight_virtualShadowPool
#include "/Engine/Private/Lighting/DirectLighting.rsh"
#define SKY_LIGHTING_CUBE forwardLight_skyLightCube
#define SKY_LIGHTING_CUBE_SAMPLER forwardLight_skyLightCubeSampler
#define SKY_LIGHTING_IRRADIANCE forwardLight_skyIrradiance
// 구운 조명을 받는 pass는 텍스처 한 장을 아끼려고 sky 조도를 광원 데이터에서 읽는다(Renderer 30.6.12절 — 16장
// 형식에서 머티리얼 텍스처의 자리가 는다).
#if defined(STATIC_LIGHTING_POLICY)
#if STATIC_LIGHTING_POLICY != STATIC_LIGHTING_POLICY_NONE
#define SKY_LIGHTING_IRRADIANCE_IN_LIGHT_DATA 1
#endif
#endif
#define REFLECTION_CAPTURES_CUBE_ARRAY forwardLight_reflectionCubeArray
#define REFLECTION_CAPTURES_CUBE_ARRAY_SAMPLER forwardLight_reflectionCubeArraySampler
#include "/Engine/Private/Lighting/SkyLighting.rsh"
#include "/Engine/Private/Lighting/ScreenIndirectDiffuse.rsh"
#include "/Engine/Private/Common/ViewMode.rsh"
#include "/Engine/Private/StaticLighting/StaticLightingMarks.rsh"

// 반사 capture face view의 표면 처리 배율이다(UE EnvBRDFApproxFullyRough — Renderer 30.3절 RS7b2).
static const float ForwardFullyRoughDiffuseScale = 0.45;

// view에 맞춘 셰이딩 값이다: 반사 capture face view면 roughness 1·diffuse += 0.45 F0·F0 = F90 = 0(UE
// RenderingReflectionCaptureMask — 직접광·sky specular가 0, BasePassPixelShader.usf:1284–1289). ClearCoat 아래
// 법선(32.4절 RS9a2)은 GBuffer D와 같은 차이 식을 float로 왕복한 값이다(UE forward도 GBuffer.CustomData를
// 자르지 않고 지난다 — 차이가 [0, 1] 밖이면 Deferred만 잘린다). 왕복 기준은 DBuffer를 적용한 픽셀 법선이라 아래
// 법선은 머티리얼 출력 그대로다. 아래 법선 원값은 pass가 surface.clearCoatBottomNormal에 한 번 채운다
// (EvaluateMaterialClearCoatBottomNormal — 직접광·sky가 custom 출력을 다시 평가하지 않는다).
ShadingParameters ForwardShadingParameters(MaterialInputs inputs, SurfaceAttributes surface) {
    // 보기 모드 재정의(42.5b절 RN6b)를 건 값이다.
    ShadingParameters shading = MakeViewShadingParameters(surface);
#if TOON_SHADING
    ApplyToonSurface(shading, surface);
#endif
#if CLEAR_COAT_BOTTOM_NORMAL
    shading.clearCoatBottomNormal = DecodeClearCoatBottomNormal(
        EncodeClearCoatBottomNormal(surface.clearCoatBottomNormal, inputs.pixelNormal), inputs.pixelNormal);
#else
    shading.clearCoatBottomNormal = inputs.pixelNormal;
#endif
#if defined(FORWARD_STATIC_LIGHTING_MARKS)
    // 구운 조명을 읽는 pass가 정의한다(30.6.10절 RS7e4, 30.7절 RS7e5).
    ApplyStaticLightingMarks(shading, FORWARD_STATIC_LIGHTING_MARKS);
#endif
    if (reflectionCaptureParameters.x != 0u) {
        shading.diffuseColor += ForwardFullyRoughDiffuseScale * shading.f0;
        shading.f0 = float3(0.0, 0.0, 0.0);
        shading.f90 = 0.0;
        shading.roughness = 1.0;
        shading.alpha = RoughnessToAlpha(1.0);
    }

    return shading;
}

// 머티리얼 표면의 직접광 입력이다. 법선은 양면 부호를 적용한 픽셀 노멀, 위치는 PDO를 옮긴 셰이딩
// 위치(MeshPassApplyPixelDepthOffset 뒤에 부른다)다. 정점 구름 그림자 칸(DIRECT_LIGHTING_CLOUD_SHADOW 2)은
// 1이다.
DirectLightingSurface ForwardDirectLightingSurface(MaterialInputs inputs, SurfaceAttributes surface) {
    DirectLightingSurface lit;
    lit.translatedWorldPosition = inputs.translatedWorldPosition;
    lit.normal = inputs.pixelNormal;
    lit.cameraVector = inputs.cameraVector;
    lit.svPosition = inputs.svPosition;
    lit.shading = ForwardShadingParameters(inputs, surface);
#if defined(FORWARD_OBJECT_SHADOW_RECEIVER)
    // 불투명 pass(Forward+ 불투명·물)만 정의한다(53.3절 — 반투명은 물체별 그림자를 받지 않는다).
    lit.shading.objectShadowReceiver = FORWARD_OBJECT_SHADOW_RECEIVER;
#endif
    // UE forward는 직접광에 AO 1을 넘긴다(ForwardLightingCommon.ush:357).
    lit.ambientOcclusion = 1.0;
    // GBuffer AO와 같은 식이다(Subsurface back scatter — 두 경로 같은 값, 32.3절).
    lit.gbufferAmbientOcclusion =
        GBufferAmbientOcclusion(MakeShadingParameters(surface).f0, saturate(surface.ambientOcclusion));
#if DIRECT_LIGHTING_CLOUD_SHADOW == 2
    lit.directionalCloudShadow = 1.0;
#endif
    return lit;
}

// 머티리얼 표면의 직접광(확산·반사 따로 — ThinTranslucent가 둘을 나눠 쓴다, 32.12절 RS9d2)이다.
LightingSplit ForwardDirectLightingSplit(MaterialInputs inputs, SurfaceAttributes surface) {
    // Reflections 보기 모드는 직접광이 없다(42.5b절 RN6b).
    LightingSplit lighting = MakeLightingSplit(float3(0.0, 0.0, 0.0), float3(0.0, 0.0, 0.0));
    if (ViewModeDirectLighting()) {
        lighting = EvaluateDirectLighting(ForwardDirectLightingSurface(inputs, surface));
    }

    return lighting;
}

// 머티리얼 표면의 직접광 합이다.
float3 ForwardDirectLighting(MaterialInputs inputs, SurfaceAttributes surface) {
    return LightingSplitSum(ForwardDirectLightingSplit(inputs, surface));
}

// 구운 조명을 읽는 표면의 직접광 합이다. staticShadows는 구운 그림자 채널 넷(SampleStaticShadows — Docs/Design/Renderer
// 30.6.7절 RS7e2b)이다.
float3 ForwardDirectLightingWithStaticShadows(MaterialInputs inputs, SurfaceAttributes surface, float4 staticShadows) {
    LightingSplit lighting = MakeLightingSplit(float3(0.0, 0.0, 0.0), float3(0.0, 0.0, 0.0));
    if (ViewModeDirectLighting()) {
        DirectLightingSurface lit = ForwardDirectLightingSurface(inputs, surface);
        lit.shading.staticShadows = staticShadows;
        lighting = EvaluateDirectLighting(lit);
    }

    return LightingSplitSum(lighting);
}

#if DIRECT_LIGHTING_CLOUD_SHADOW == 2
// 대표 directional 광원(번호 0)에 정점 구름 그림자 cloudShadow를 곱한 직접광이다(44.5d절 VC4b3b —
// 반투명·물 PS가 VS 보간 값을 넘긴다). staticShadows는 구운 그림자 채널 넷이고, 구운 조명을 읽지 않으면 1이다.
LightingSplit ForwardDirectLightingSplitWithCloudShadow(MaterialInputs inputs, SurfaceAttributes surface,
                                                        float cloudShadow, float4 staticShadows) {
    LightingSplit lighting = MakeLightingSplit(float3(0.0, 0.0, 0.0), float3(0.0, 0.0, 0.0));
    if (ViewModeDirectLighting()) {
        DirectLightingSurface lit = ForwardDirectLightingSurface(inputs, surface);
        lit.directionalCloudShadow = cloudShadow;
        lit.shading.staticShadows = staticShadows;
        lighting = EvaluateDirectLighting(lit);
    }

    return lighting;
}

float3 ForwardDirectLightingWithCloudShadow(MaterialInputs inputs, SurfaceAttributes surface, float cloudShadow,
                                            float4 staticShadows) {
    return LightingSplitSum(ForwardDirectLightingSplitWithCloudShadow(inputs, surface, cloudShadow, staticShadows));
}
#endif

// 정점 조명에서 빼고 화소에서 더하는 directional인가다(30.7.4절 RS7e5b). 정점은 화소의 구운 mask를 읽지 못한다.
bool ForwardVertexSkipsLight(ForwardLight light) {
#if defined(STATIC_LIGHTING_POLICY)
#if STATIC_LIGHTING_POLICY != STATIC_LIGHTING_POLICY_NONE
    return light.castsShadows && light.usesStaticShadow;
#else
    return false;
#endif
#else
    return false;
#endif
}

// ForwardVertexDirectLighting이 뺀 directional의 흰 확산 직접광(1/π)이다. shading은 표지와 staticShadows를 담은
// 값이다. cloudShadow는 정점 구름 그림자(번호 0)다.
float3 ForwardMaskedDirectionalDiffuse(MaterialInputs inputs, ShadingParameters shading, float cloudShadow) {
    float3 lighting = float3(0.0, 0.0, 0.0);
    if (!ViewModeDirectLighting()) {
        return lighting;
    }

    const float3 P = inputs.translatedWorldPosition;
    const float3 N = inputs.pixelNormal;
    const float viewDepth = mul(float4(P, 1.0), translatedWorldToView).z;
    const ForwardProfileTransmission noTransmission = (ForwardProfileTransmission)0;
    [loop] for (uint index = 0u; index < forwardLightCounts.x; ++index) {
        const ForwardLight light = LoadForwardLight(index);
        if (!ForwardVertexSkipsLight(light) || (light.channels & ForwardPrimitiveLightingChannels) == 0u) {
            continue;
        }

        const float NoL = saturate(dot(N, light.direction));
        const float shadow =
            ForwardLightShadowTerms(light, P, N, viewDepth, NoL, ShadowNoSubsurfaceDensity, noTransmission, false,
                                    false, ObjectShadowReceiverNone, EvaluateForwardStaticShadow(light, shading, viewDepth))
                .x;
        lighting += light.color * (NoL * shadow * (index == 0u ? cloudShadow : 1.0));
    }

    return lighting * (1.0 / Pi);
}

// 정점 forward 확산 직접광이다(Renderer 52.12절 TLV6b2 — UE GetForwardDirectLightingForVertexLighting,
// ForwardLightingCommon.ush:379–434). 흰 확산(1/π — 확산 색은 PS가 곱한다)이고 반사는 없다. directional은 Lambert NoL ×
// 동적 그림자 × (번호 0이면 정점 구름 그림자 directionalCloudShadow)이고 Rocks forward처럼 전부다(UE는 forward
// directional 하나 — 이름 있는 차이). light grid local은 UE GetSimpleDynamicLighting(역제곱이면 1/(d² + 1) × 반경
// mask, 아니면 radial 감쇠 — cone·광원 함수·IES·그림자 없음)이다. 조명 채널은 Rocks 픽셀 forward처럼 본다(UE 정점
// 경로는 보지 않는다 — 채널 0 밖 광원이 정점 조명 반투명만 비추지 않게, 52.12절 TLV6b 차이). 셀은 정점 clip 위치의 화면 좌표·view
// 깊이다(w ≤ 0이면 view 사각형 왼쪽 위). Reflections 보기 모드는 0이다(UE DirectLightingShowFlag).
float3 ForwardVertexDirectLighting(float3 P, float3 N, float4 clip, float directionalCloudShadow) {
    float3 lighting = float3(0.0, 0.0, 0.0);
    if (!ViewModeDirectLighting()) {
        return lighting;
    }

    const float viewDepth = mul(float4(P, 1.0), translatedWorldToView).z;
    const uint directionalCount = forwardLightCounts.x;
    const uint localCount = forwardLightCounts.y;
    const ForwardProfileTransmission noTransmission = (ForwardProfileTransmission)0;
    [loop] for (uint index = 0u; index < directionalCount; ++index) {
        const ForwardLight light = LoadForwardLight(index);
        if ((light.channels & ForwardPrimitiveLightingChannels) == 0u || ForwardVertexSkipsLight(light)) {
            continue;
        }

        const float NoL = saturate(dot(N, light.direction));
        float shadow = 1.0;
        if (light.castsShadows) {
            shadow =
                ForwardLightShadow(light, P, N, viewDepth, NoL, ShadowNoSubsurfaceDensity, noTransmission, false).x;
        }

        if (index == 0u) {
            shadow *= directionalCloudShadow;
        }

        lighting += light.color * (NoL * shadow);
    }

    if (localCount > 0u) {
        const float2 ndc = clip.w > 0.0 ? clip.xy / clip.w : float2(-1.0, 1.0);
        const float4 svPosition = float4(viewRectMin + (ndc * float2(0.5, -0.5) + 0.5) * renderSize, 0.0, 1.0);
        const uint cell = ForwardLightGridCell(svPosition, viewDepth);
        const uint cellCount = lightGridSize.x * lightGridSize.y * lightGridSize.z;
        const uint start = DIRECT_LIGHTING_LIGHT_GRID[cell * ForwardLightGridHeaderUints];
        const uint packed = DIRECT_LIGHTING_LIGHT_GRID[cell * ForwardLightGridHeaderUints + 1u];
        const bool overflow = (packed & ForwardLightGridOverflowBit) != 0u;
        const uint iterations = overflow ? localCount : packed;
        // 목록은 머리 전체 뒤다(반사 capture가 있으면 머리가 두 벌 — EvaluateDirectLighting과 같다).
        const uint headerCells = cellCount * (reflectionCaptureParameters.y > 0u ? 2u : 1u);
        const uint listBase = headerCells * ForwardLightGridHeaderUints + start;
        [loop] for (uint entry = 0u; entry < iterations; ++entry) {
            const uint lightIndex =
                directionalCount + (overflow ? entry : DIRECT_LIGHTING_LIGHT_GRID[listBase + entry]);
            const ForwardLight light = LoadForwardLight(lightIndex);
            if ((light.channels & ForwardPrimitiveLightingChannels) == 0u) {
                continue;
            }

            const float3 toLight = light.position - P;
            const float distSqr = dot(toLight, toLight);
            const float NoL = saturate(dot(N, toLight * rsqrt(distSqr)));
            float attenuation;
            if (light.falloffExponent == 0.0) {
                attenuation = Pow2(saturate(1.0 - Pow2(distSqr * Pow2(light.invRadius)))) / (distSqr + 1.0);
            } else {
                attenuation = pow(1.0 - saturate(distSqr * Pow2(light.invRadius)), light.falloffExponent);
            }

            lighting += light.color * (NoL * attenuation);
        }
    }

    return lighting * (1.0 / Pi);
}

// Forward+ 화면 AO 값이다(UE GetIndirectOcclusion — ForwardLightingCommon.ush:121–134, 30.4절 RS7c2). texel은
// trunc(svPosition.xy × invBufferSize × 텍스처 크기)라 1×1 흰 텍스처(AO 없음)도 같은 식으로 읽는다. capsule 자기 그림자
// lerp는 Rocks에 없다.
float ForwardIndirectOcclusion(float4 svPosition) {
    uint width = 0u;
    uint height = 0u;
    forwardLight_indirectOcclusion.GetDimensions(width, height);
    const int2 texel = int2(trunc(svPosition.xy * invBufferSize * float2(width, height)));
    return forwardLight_indirectOcclusion.Load(int3(texel, 0)).r;
}

// 머티리얼 표면의 sky light 기여다(30.2절 RS7a2 — UE forward base pass·투명 TLM_SurfaceForwardShading).
// Unlit과 렌더러가 평가하지 않는 모델은 0이다. indirectOcclusion은 화면 AO(불투명 base pass —
// ForwardIndirectOcclusion, 투명은 1)이고 sky diffuse와 반사 결과에 곱한다(UE BasePassPixelShader.usf:1371–1374·1504
// — 머티리얼 AO와 곱). 모델별 간접광은 32.3절 RS9a1이다(반사 capture face view는 specular를 지우므로 ClearCoat 두
// 층을 쓰지 않는다).
// 확산(sky SH)·반사(IBL)를 따로 돌려준다(ThinTranslucent — 32.12절 RS9d2). ssr은 Forward+ screen-space 반사(34.2절
// RS10d — 불투명 base pass만, 그 밖은 0)다.
// indirectIrradiance는 구운 확산이 준 빛의 휘도다(30.6.8절 RS7e3 — 구운 조명을 받지 않는 표면은 0).
LightingSplit ForwardSkyLightSplit(MaterialInputs inputs, SurfaceAttributes surface, float indirectIrradiance,
                                   float indirectOcclusion, float4 ssr) {
    LightingSplit result = MakeLightingSplit(float3(0.0, 0.0, 0.0), float3(0.0, 0.0, 0.0));
    ShadingParameters shading = ForwardShadingParameters(inputs, surface);
    shading.indirectIrradiance = indirectIrradiance;
    if (shading.shadingModel != ShadingModelUnlit && shading.supported) {
        const bool captureFace = reflectionCaptureParameters.x != 0u;
        const float roughness = captureFace ? 1.0 : saturate(surface.roughness);
        const float viewDepth = mul(float4(inputs.translatedWorldPosition, 1.0), translatedWorldToView).z;
        result = ForwardSkyLighting(shading, inputs.pixelNormal, inputs.cameraVector, roughness,
                                    saturate(surface.ambientOcclusion), indirectOcclusion,
                                    inputs.translatedWorldPosition, inputs.svPosition, viewDepth,
                                    !captureFace && SkyLightingUsesClearCoatLayers(shading), ssr);
    }

    return result;
}

float3 ForwardSkyLight(MaterialInputs inputs, SurfaceAttributes surface, float indirectIrradiance, float indirectOcclusion,
                       float4 ssr) {
    return LightingSplitSum(ForwardSkyLightSplit(inputs, surface, indirectIrradiance, indirectOcclusion, ssr));
}
