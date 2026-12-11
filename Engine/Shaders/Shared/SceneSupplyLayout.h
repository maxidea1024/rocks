// 반투명 pass scene 공급(MATERIAL_SUPPLY_SCENE)의 상수다(Docs/Design/Renderer 28.7절 RS5f·28.7.1절
// RS5f2 — UE TranslucentLightingShaders.usf EncodeSceneColorForMaterialNode, MaterialTemplate.ush
// DecodeSceneColorAndAlpharForMaterialNode·SceneTextureLookup, Common.ush
// CalcScreenUVFromOffsetFraction, DeferredShadingCommon.ush DecodeGBufferData, ShadingCommon.ush
// GetShadingModelColor). C++ CPU 기준(Renderer/SceneSupply.h)과 HLSL(장면 색 복사 PS·
// BasePass/MaterialPassSceneSupply.rsh)이 같은 값을 쓴다.
//
// 공용 헤더는 다른 헤더를 include하지 않는다: 이 헤더를 include하는 쪽이 먼저
// Shared/ShadingModelDefinitions.h(SHADINGMODEL_* 번호)를 include한다.
#pragma once

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_SCENE_SUPPLY_UINT static const uint
#define ROCKS_SCENE_SUPPLY_FLOAT static const float
#else
#include <Base/Types.h>
namespace rocks::render {
#define ROCKS_SCENE_SUPPLY_UINT inline constexpr rocks::uint32
#define ROCKS_SCENE_SUPPLY_FLOAT inline constexpr float
#endif

// 장면 색 복사 부호화다: rgb = pow(rgb × 배율, 지수)([0, 10]을 [0, 1]로 — 어두운 쪽 정밀도), 해독은
// pow(enc, 해독 지수) × 해독 배율 × oneOverPreExposure다(UE .1f·.25f, 4·10).
ROCKS_SCENE_SUPPLY_FLOAT SceneColorCopyEncodeScale = 0.1f;
ROCKS_SCENE_SUPPLY_FLOAT SceneColorCopyEncodeExponent = 0.25f;
ROCKS_SCENE_SUPPLY_FLOAT SceneColorCopyDecodeScale = 10.0f;
ROCKS_SCENE_SUPPLY_FLOAT SceneColorCopyDecodeExponent = 4.0f;
// CalcScreenUVFromOffsetFraction의 NDC clamp 한계다(UE ±.999f — BufferBilinearUVMinMax가 아니다).
ROCKS_SCENE_SUPPLY_FLOAT SceneScreenUvOffsetNdcLimit = 0.999f;
// UE CalcScreenUVFromOffsetFraction의 offset → NDC 배율이다(x 2, y −2 — 화면 y가 아래로).
ROCKS_SCENE_SUPPLY_FLOAT SceneScreenUvOffsetNdcScaleX = 2.0f;
ROCKS_SCENE_SUPPLY_FLOAT SceneScreenUvOffsetNdcScaleY = -2.0f;
// SceneTextureLookup이 값을 내는 id다(MaterialSchema SceneTextureId = UE ESceneTextureId — Renderer
// SceneSupply.cpp가 static_assert로 묶는다). AmbientOcclusion은 화면 AO(없으면 UE 흰 텍스처의 1)다.
// GBuffer id는 Deferred view만 GBuffer 값을 낸다(Forward+ view는 검정 해독 — UE SystemTextures.Black
// 대체, 28.7.1절).
ROCKS_SCENE_SUPPLY_UINT SceneTextureIdSceneDepth = 1;
ROCKS_SCENE_SUPPLY_UINT SceneTextureIdDiffuseColor = 2;
ROCKS_SCENE_SUPPLY_UINT SceneTextureIdSpecularColor = 3;
ROCKS_SCENE_SUPPLY_UINT SceneTextureIdSubsurfaceColor = 4;
ROCKS_SCENE_SUPPLY_UINT SceneTextureIdBaseColor = 5;
ROCKS_SCENE_SUPPLY_UINT SceneTextureIdSpecular = 6;
ROCKS_SCENE_SUPPLY_UINT SceneTextureIdMetallic = 7;
ROCKS_SCENE_SUPPLY_UINT SceneTextureIdWorldNormal = 8;
ROCKS_SCENE_SUPPLY_UINT SceneTextureIdSeparateTranslucency = 9;
ROCKS_SCENE_SUPPLY_UINT SceneTextureIdOpacity = 10;
ROCKS_SCENE_SUPPLY_UINT SceneTextureIdRoughness = 11;
ROCKS_SCENE_SUPPLY_UINT SceneTextureIdMaterialAO = 12;
ROCKS_SCENE_SUPPLY_UINT SceneTextureIdCustomDepth = 13;
ROCKS_SCENE_SUPPLY_UINT SceneTextureIdDecalMask = 21;
ROCKS_SCENE_SUPPLY_UINT SceneTextureIdShadingModelColor = 22;
ROCKS_SCENE_SUPPLY_UINT SceneTextureIdShadingModelId = 23;
ROCKS_SCENE_SUPPLY_UINT SceneTextureIdAmbientOcclusion = 24;
ROCKS_SCENE_SUPPLY_UINT SceneTextureIdCustomStencil = 25;
ROCKS_SCENE_SUPPLY_UINT SceneTextureIdStoredBaseColor = 26;
ROCKS_SCENE_SUPPLY_UINT SceneTextureIdStoredSpecular = 27;
ROCKS_SCENE_SUPPLY_UINT SceneTextureIdVelocity = 28;
ROCKS_SCENE_SUPPLY_UINT SceneTextureIdWorldTangent = 29;
ROCKS_SCENE_SUPPLY_UINT SceneTextureIdAnisotropy = 30;
ROCKS_SCENE_SUPPLY_UINT SceneTextureIdIsFirstPerson = 31;
// GBuffer를 읽는 id의 mask(1 << id)다(UE FMaterialCompilationOutput::GetGBufferMask —
// MaterialShared.h:962–984 그대로). DecalMask·Velocity는 번역기가 투명에서 막지만 mask는 UE와 같다.
ROCKS_SCENE_SUPPLY_UINT SceneTextureGBufferMask =
    (1u << SceneTextureIdDiffuseColor) | (1u << SceneTextureIdSpecularColor) |
    (1u << SceneTextureIdSubsurfaceColor) | (1u << SceneTextureIdBaseColor) |
    (1u << SceneTextureIdSpecular) | (1u << SceneTextureIdMetallic) | (1u << SceneTextureIdWorldNormal) |
    (1u << SceneTextureIdWorldTangent) | (1u << SceneTextureIdOpacity) | (1u << SceneTextureIdRoughness) |
    (1u << SceneTextureIdAnisotropy) | (1u << SceneTextureIdMaterialAO) | (1u << SceneTextureIdDecalMask) |
    (1u << SceneTextureIdShadingModelColor) | (1u << SceneTextureIdShadingModelId) |
    (1u << SceneTextureIdStoredBaseColor) | (1u << SceneTextureIdStoredSpecular) |
    (1u << SceneTextureIdVelocity) | (1u << SceneTextureIdIsFirstPerson);
// 유전체 F0 배율이다(UE ComputeF0 — DielectricSpecularToF0 = 0.08 × specular).
ROCKS_SCENE_SUPPLY_FLOAT SceneGBufferDielectricF0Scale = 0.08f;
// Rocks에 모델이 없는 UE shading model 번호다(ShadingCommon.ush:23·32·33 — 표·IsSubsurfaceModel이
// UE 번호를 그대로 쓴다).
ROCKS_SCENE_SUPPLY_UINT SceneShadingModelPreintegratedSkin = 3;
ROCKS_SCENE_SUPPLY_UINT SceneShadingModelSubstrate = 12;
ROCKS_SCENE_SUPPLY_UINT SceneShadingModelSubstrateToon = 13;
// UE IsSubsurfaceModel의 모델 집합(1 << 번호 — DeferredShadingCommon.ush:320–333)이다.
ROCKS_SCENE_SUPPLY_UINT SceneSubsurfaceModelMask =
    (1u << SHADINGMODEL_SUBSURFACE) | (1u << SceneShadingModelPreintegratedSkin) |
    (1u << SHADINGMODEL_SUBSURFACE_PROFILE) | (1u << SHADINGMODEL_TWOSIDED_FOLIAGE) |
    (1u << SHADINGMODEL_HAIR) | (1u << SHADINGMODEL_EYE) | (1u << SceneShadingModelSubstrateToon);
// UE GetShadingModelColor 표의 행 수(번호 0–12 — ShadingCommon.ush:76–92)다. 그 밖은 흰색이다.
ROCKS_SCENE_SUPPLY_UINT SceneShadingModelColorCount = 13;
// custom depth가 없을 때의 device Z다(UE SystemTextures.DepthDummy = 0 — 먼 깊이).
ROCKS_SCENE_SUPPLY_FLOAT SceneCustomDepthDummyDeviceZ = 0.0f;

// GetShadingModelColor 표다(번호 순 — Unlit 짙은 파랑, DefaultLit 초록, Subsurface 빨강,
// PreintegratedSkin 갈색, ClearCoat, SubsurfaceProfile 청록, TwoSidedFoliage 파랑, Hair, Cloth, Eye,
// SingleLayerWater, ThinTranslucent, Substrate). 한 목록을 두 언어가 펼친다.
#define ROCKS_SCENE_SHADING_MODEL_COLORS(ROW)                                                       \
    ROW(0.1f, 0.1f, 0.2f)                                                                           \
    ROW(0.1f, 1.0f, 0.1f)                                                                           \
    ROW(1.0f, 0.1f, 0.1f)                                                                           \
    ROW(0.6f, 0.4f, 0.1f)                                                                           \
    ROW(0.1f, 0.4f, 0.4f)                                                                           \
    ROW(0.2f, 0.6f, 0.5f)                                                                           \
    ROW(0.2f, 0.2f, 0.8f)                                                                           \
    ROW(0.6f, 0.1f, 0.5f)                                                                           \
    ROW(0.7f, 1.0f, 1.0f)                                                                           \
    ROW(0.3f, 1.0f, 1.0f)                                                                           \
    ROW(0.5f, 0.5f, 1.0f)                                                                           \
    ROW(1.0f, 0.8f, 0.3f)                                                                           \
    ROW(1.0f, 1.0f, 0.0f)

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_SCENE_SHADING_MODEL_COLOR_ROW(r, g, b) float3(r, g, b),
static const float3 SceneShadingModelColors[SceneShadingModelColorCount] = {
    ROCKS_SCENE_SHADING_MODEL_COLORS(ROCKS_SCENE_SHADING_MODEL_COLOR_ROW)};
#else
#define ROCKS_SCENE_SHADING_MODEL_COLOR_ROW(r, g, b) {r, g, b},
inline constexpr float SceneShadingModelColors[SceneShadingModelColorCount][3] = {
    ROCKS_SCENE_SHADING_MODEL_COLORS(ROCKS_SCENE_SHADING_MODEL_COLOR_ROW)};
#endif
#undef ROCKS_SCENE_SHADING_MODEL_COLOR_ROW
#undef ROCKS_SCENE_SHADING_MODEL_COLORS

#undef ROCKS_SCENE_SUPPLY_UINT
#undef ROCKS_SCENE_SUPPLY_FLOAT

#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif
