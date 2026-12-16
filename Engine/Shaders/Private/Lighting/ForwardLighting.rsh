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
#define DIRECT_LIGHTING_LIGHT_PROFILE_ATLAS forwardLight_lightProfileAtlas
#define DIRECT_LIGHTING_LIGHT_PROFILE_ATLAS_SAMPLER forwardLight_lightProfileAtlasSampler
#define DIRECT_LIGHTING_RECT_ATLAS forwardLight_rectLightAtlas
#define DIRECT_LIGHTING_RECT_ATLAS_SAMPLER forwardLight_rectLightAtlasSampler
#include "/Engine/Private/Lighting/DirectLighting.rsh"
#define SKY_LIGHTING_CUBE forwardLight_skyLightCube
#define SKY_LIGHTING_CUBE_SAMPLER forwardLight_skyLightCubeSampler
#define SKY_LIGHTING_IRRADIANCE forwardLight_skyIrradiance
#define REFLECTION_CAPTURES_CUBE_ARRAY forwardLight_reflectionCubeArray
#define REFLECTION_CAPTURES_CUBE_ARRAY_SAMPLER forwardLight_reflectionCubeArraySampler
#include "/Engine/Private/Lighting/SkyLighting.rsh"
#include "/Engine/Private/Lighting/VoxelIndirectDiffuse.rsh"
#include "/Engine/Private/Common/ViewMode.rsh"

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
#if CLEAR_COAT_BOTTOM_NORMAL
    shading.clearCoatBottomNormal = DecodeClearCoatBottomNormal(
        EncodeClearCoatBottomNormal(surface.clearCoatBottomNormal, inputs.pixelNormal), inputs.pixelNormal);
#else
    shading.clearCoatBottomNormal = inputs.pixelNormal;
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

#if DIRECT_LIGHTING_CLOUD_SHADOW == 2
// 대표 directional 광원(번호 0)에 정점 구름 그림자 cloudShadow를 곱한 직접광이다(44.5d절 VC4b3b —
// 반투명·물 PS가 VS 보간 값을 넘긴다).
LightingSplit ForwardDirectLightingSplitWithCloudShadow(MaterialInputs inputs, SurfaceAttributes surface,
                                                        float cloudShadow) {
    LightingSplit lighting = MakeLightingSplit(float3(0.0, 0.0, 0.0), float3(0.0, 0.0, 0.0));
    if (ViewModeDirectLighting()) {
        DirectLightingSurface lit = ForwardDirectLightingSurface(inputs, surface);
        lit.directionalCloudShadow = cloudShadow;
        lighting = EvaluateDirectLighting(lit);
    }

    return lighting;
}

float3 ForwardDirectLightingWithCloudShadow(MaterialInputs inputs, SurfaceAttributes surface, float cloudShadow) {
    return LightingSplitSum(ForwardDirectLightingSplitWithCloudShadow(inputs, surface, cloudShadow));
}
#endif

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
LightingSplit ForwardSkyLightSplit(MaterialInputs inputs, SurfaceAttributes surface, float indirectOcclusion, float4 ssr) {
    LightingSplit result = MakeLightingSplit(float3(0.0, 0.0, 0.0), float3(0.0, 0.0, 0.0));
    const ShadingParameters shading = ForwardShadingParameters(inputs, surface);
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

float3 ForwardSkyLight(MaterialInputs inputs, SurfaceAttributes surface, float indirectOcclusion, float4 ssr) {
    return LightingSplitSum(ForwardSkyLightSplit(inputs, surface, indirectOcclusion, ssr));
}
