// UI 머티리얼 pass의 문맥 공급이다(Docs/Design/UiToolkit 41.4절 결정 5·6, UE SlateVertexShader.usf·
// SlateElementPixelShader.usf). 공급 기능은 VIEW·VERTEX·USER_INTERFACE이고, 메시 pass의
// MaterialPassSupply.rsh(GpuScene·렌더 경로가 필요하다)를 쓰지 않는다. MaterialContext.rsh 뒤,
// MaterialCommon.rsh 앞에 include한다(생성 원문이 이 매크로를 부른다).
//
// 값 표(UE Slate가 장면 없는 view로 그릴 때와 같은 값):
//   위치(world·translated world·local·primitive)  (px, py, 0) — 대상 픽셀 좌표(UE WorldPosition = (px, py, 0))
//   카메라 위치·world view 원점                    0
//   view·카메라 변환                               단위 행렬
//   카메라 벡터                                    (0, 0, 1) (화면 쪽)
//   화면 위치                                      (픽셀 좌표 / 대상 크기, 0, 1) — 정점·픽셀 같은 뜻
//   viewSize                                       대상 크기(픽셀)
//   viewport UV·픽셀 위치                          픽셀 좌표 / 대상 크기, 픽셀 좌표(정점은 위치,
//                                                  픽셀은 SvPosition에서)
//   시간 셋                                        UiMaterialPass 상수(time·realTime·deltaTime)
//   TexCoord                                       0 uv, 1 uv, 2 (1, 1), 3 요소 픽셀 크기, 4 로컬 uv, 5 이상 0
//   정점 색                                        tint(정점 색)
//   노멀·tangent                                   (0, 0, 1)·(1, 0, 0), tangent 공간 = 단위
//   pass 정체·렌더 경로                            모두 거짓(UI pass는 장면 pass가 아니다)
//   그 밖                                          UE 기본값(문맥 구조체 0 초기화)
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"

// UI pass 상수다(UiMaterial.rsf가 정의한다 — 여기서는 이름만 쓴다).
//   UiMaterial.screen  xy 배율, zw 이동(픽셀 → clip)
//   UiMaterial.target  xy 대상 크기(픽셀), zw 그 역수
//   UiMaterial.time    x time, y realTime, z deltaTime

// 현재 단계의 TexCoord다(pass가 Evaluate* 전에 채운다).
static float2 MaterialPassTexCoords[MATERIAL_MAX_TEXCOORDS];

// 요소 정점의 UE Slate UV 채널(SlateVertexShader.usf:51–63)을 채운다.
void UiMaterialFillTexCoords(float2 uv, float4 material) {
    [unroll] for (uint channel = 0; channel < MATERIAL_MAX_TEXCOORDS; ++channel) {
        MaterialPassTexCoords[channel] = float2(0.0, 0.0);
    }

    MaterialPassTexCoords[0] = uv;
    MaterialPassTexCoords[1] = uv;
    MaterialPassTexCoords[2] = float2(1.0, 1.0);
    MaterialPassTexCoords[3] = material.zw;
    MaterialPassTexCoords[4] = material.xy;
}

// ---- VIEW ----

#define MaterialPassIsOrthographic(c) (1.0)
#define MaterialPassPixelDepth(c) (0.0)

// 픽셀 위치·viewport UV다. 정점 문맥에는 SvPosition이 없으므로 위치(대상 픽셀 좌표 — translated
// world xy)에서, 픽셀 문맥은 SvPosition에서 얻는다(base pass MaterialPassSupply.rsh와 같은 두 판).
float2 UiMaterialPixelPositionOf(MaterialVertexInputs c) {
    return c.translatedWorldPosition.xy;
}

float2 UiMaterialPixelPositionOf(MaterialInputs c) {
    return c.svPosition.xy;
}

float2 UiMaterialViewportUvOf(MaterialVertexInputs c) {
    return UiMaterialPixelPositionOf(c) * UiMaterial.target.zw;
}

float2 UiMaterialViewportUvOf(MaterialInputs c) {
    return UiMaterialPixelPositionOf(c) * UiMaterial.target.zw;
}

#define MaterialPassPixelPosition(c) UiMaterialPixelPositionOf((c))
#define MaterialPassViewportUv(c) UiMaterialViewportUvOf((c))
#define MaterialPassScalarBlueNoise(c) (0.0)
// UI에는 DOF가 없다(Renderer 51.5.9절 PP2d).
#define MaterialPassDepthOfFieldFunction(c, a0, a1) (0.0)

// 머티리얼 noise LUT 시스템 텍스처다(Docs/Design/UiToolkit 41.17절 — UE Slate 머티리얼이 묶는
// View.PerlinNoiseGradientTexture·PerlinNoise3DTexture). UiLaneRenderer가 RenderBase 내장 팩 텍스처
// (PerlinGradient2D·PerlinGradient3D)를 묶는다. 2D는 point·wrap, 3D는 bilinear·wrap 샘플러다. 쓰지
// 않는 머티리얼에서는 컴파일러가 지워 slot이 없다.
Texture2D uiMaterialPerlinNoiseGradient;
SamplerState uiMaterialPerlinNoiseGradientSampler;
Texture3D uiMaterialPerlinNoise3D;
SamplerState uiMaterialPerlinNoise3DSampler;
#define MaterialPassPerlinNoiseGradientTexture uiMaterialPerlinNoiseGradient
#define MaterialPassPerlinNoiseGradientTextureSampler uiMaterialPerlinNoiseGradientSampler
#define MaterialPassPerlinNoise3DTexture uiMaterialPerlinNoise3D
#define MaterialPassPerlinNoise3DTextureSampler uiMaterialPerlinNoise3DSampler

#define MaterialPassLightBakePass(c) (false)
#define MaterialPassVirtualizedGeometryPass(c) (false)
#define MaterialPassReflectionCapturePass(c) (false)
#define MaterialPassShadowPass(c) (false)
#define MaterialPassGlobalIlluminationPass(c) (false)
#define MaterialPassRayTracingPass(c) (false)
#define MaterialPassRenderPathDeferred(c) (false)
#define MaterialPassRenderPathForwardPlus(c) (false)
#define MaterialPassCapabilityTierSm6(c) (ROCKS_CAPABILITY_TIER_SM6 != 0)
#define MaterialPassCapabilityTierSm5(c) (ROCKS_CAPABILITY_TIER_SM5 != 0)
#define MaterialPassPostProcessVolumeFlagTest(c, a0) (0.0)
#define MaterialPassPreViewTranslation(c) MaterialDoublePromote(float3(0.0, 0.0, 0.0))
#define MaterialPassPreviousPreViewTranslation(c) MaterialDoublePromote(float3(0.0, 0.0, 0.0))
#define MaterialPassPeriodicWorldOrigin(c, a0) float3(0.0, 0.0, 0.0)
#define MaterialPassPeriodicWorldOriginPow2(c, a0) float3(0.0, 0.0, 0.0)

// view·카메라 변환은 단위 행렬이다.
#define MaterialPassTransformTranslatedWorldPositionToView(c, a0) (a0)
#define MaterialPassPreviousTransformTranslatedWorldPositionToView(c, a0) (a0)
#define MaterialPassTransformTranslatedWorldVectorToView(c, a0) (a0)
#define MaterialPassPreviousTransformTranslatedWorldVectorToView(c, a0) (a0)
#define MaterialPassTransformTranslatedWorldPositionToCamera(c, a0) (a0)
#define MaterialPassPreviousTransformTranslatedWorldPositionToCamera(c, a0) (a0)
#define MaterialPassTransformTranslatedWorldVectorToCamera(c, a0) (a0)
#define MaterialPassPreviousTransformTranslatedWorldVectorToCamera(c, a0) (a0)
#define MaterialPassTransformViewPositionToTranslatedWorld(c, a0) (a0)
#define MaterialPassPreviousTransformViewPositionToTranslatedWorld(c, a0) (a0)
#define MaterialPassTransformViewVectorToTranslatedWorld(c, a0) (a0)
#define MaterialPassPreviousTransformViewVectorToTranslatedWorld(c, a0) (a0)
#define MaterialPassTransformCameraPositionToTranslatedWorld(c, a0) (a0)
#define MaterialPassPreviousTransformCameraPositionToTranslatedWorld(c, a0) (a0)
#define MaterialPassTransformCameraVectorToTranslatedWorld(c, a0) (a0)
#define MaterialPassPreviousTransformCameraVectorToTranslatedWorld(c, a0) (a0)

// ---- VERTEX ----

#define MaterialPassTexCoord(c, a0) MaterialPassTexCoords[(uint)(a0)]
#define MaterialPassTransformTangentVectorToWorld(c, a0) (a0)
#define MaterialPassTransformTangentNormalToWorld(c, a0) normalize(a0)
#define MaterialPassTransformWorldVectorToTangent(c, a0) (a0)

// ---- USER_INTERFACE ----

// UI 머티리얼 글자(SDF)는 이 단계 밖이다(41.4절 제외).
#define MaterialPassFontSignedDistanceData(c) float4(0.0, 0.0, 0.0, 0.0)

// 단위 행렬이다.
static const float4x4 UiMaterialIdentity =
    float4x4(1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0);
static const float3x3 UiMaterialIdentity3 = float3x3(1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0);

// 두 문맥 구조체가 같이 가진 view·위치 칸이다(position = 대상 픽셀 좌표 (px, py, 0)).
#define UI_MATERIAL_FILL_COMMON_FIELDS(inputs, color, position)                                             \
    (inputs).deltaTime = UiMaterial.time.z;                                                                 \
    (inputs).time = UiMaterial.time.x;                                                                      \
    (inputs).realTime = UiMaterial.time.y;                                                                  \
    (inputs).cameraViewToTranslatedWorld = UiMaterialIdentity;                                              \
    (inputs).translatedWorldToCameraView = UiMaterialIdentity;                                              \
    (inputs).translatedWorldToView = UiMaterialIdentity;                                                    \
    (inputs).viewToTranslatedWorld = UiMaterialIdentity;                                                    \
    (inputs).cameraPosition = MaterialDoublePromote(float3(0.0, 0.0, 0.0));                                 \
    (inputs).worldViewOrigin = MaterialDoublePromote(float3(0.0, 0.0, 0.0));                                \
    (inputs).viewSize = UiMaterial.target.xy;                                                               \
    (inputs).sceneTexelSize = UiMaterial.target.zw;                                                         \
    (inputs).preExposure = 1.0;                                                                             \
    (inputs).oneOverPreExposure = 1.0;                                                                      \
    (inputs).resolutionFraction = 1.0;                                                                      \
    (inputs).resolutionFractionInverse = 1.0;                                                               \
    (inputs).materialTextureDerivativeMultiply = 1.0;                                                       \
    (inputs).vertexColor = (color);                                                                         \
    (inputs).vertexNormal = float3(0.0, 0.0, 1.0);                                                          \
    (inputs).vertexTangent = float3(1.0, 0.0, 0.0);                                                         \
    (inputs).tangentToWorld = UiMaterialIdentity3;                                                          \
    (inputs).translatedWorldPosition = (position);                                                          \
    (inputs).worldPosition = MaterialDoublePromote((position));                                             \
    (inputs).worldPositionNoShaderOffsets = MaterialDoublePromote((position));                              \
    (inputs).localPosition = (position);                                                                    \
    (inputs).primitivePosition = (position)
