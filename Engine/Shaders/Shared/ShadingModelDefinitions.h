// shading model 번호와 GBuffer D를 쓰는 모델 집합이다(Docs/Design/Renderer 14.2절 결정 RN5·32.3절
// RS9a1 — UE SHADINGMODELID_*, ShadingCommon.ush:20–35, HasCustomGBufferData,
// DeferredShadingCommon.ush:345–358).
// HLSL(Shading/SurfaceAttributes.rsh·BasePass/GBufferPass.rsf)은 전처리 정의로, C++(RenderData
// ShadingModel·Renderer/GBufferEncoding.h)는 열거 값 대조(static_assert)로 같은 값을 쓴다.
#pragma once

#define SHADINGMODEL_UNLIT 0
#define SHADINGMODEL_DEFAULT_LIT 1
#define SHADINGMODEL_SUBSURFACE 2
#define SHADINGMODEL_CLEAR_COAT 4
#define SHADINGMODEL_SUBSURFACE_PROFILE 5
#define SHADINGMODEL_TWOSIDED_FOLIAGE 6
#define SHADINGMODEL_HAIR 7
#define SHADINGMODEL_CLOTH 8
#define SHADINGMODEL_EYE 9
#define SHADINGMODEL_SINGLE_LAYER_WATER 10
#define SHADINGMODEL_THIN_TRANSLUCENT 11
// UE SHADINGMODELID_SUBSTRATE_TOON과 같은 번호다(Docs/Design/ToonShading 6.4절).
#define SHADINGMODEL_TOON 13

// GBuffer D(custom data)를 쓰는 shading model의 비트 집합(1 << 번호)이다. 렌더러가 평가하는 모델만
// 넣는다(RS9a1 — Subsurface·ClearCoat·TwoSidedFoliage·Cloth, RS9b1b3 — SubsurfaceProfile, RS9b5a —
// Eye, RS9c — Hair, ToonShading TO3 — Toon). 머티리얼 생성 정의 MATERIAL_SHADING_MODELS(같은 비트 집합)와 겹치면
// GBuffer PS가 D를 쓴다.
#define SHADINGMODEL_CUSTOM_DATA_MASK                                                              \
    ((1 << SHADINGMODEL_SUBSURFACE) | (1 << SHADINGMODEL_CLEAR_COAT) |                             \
     (1 << SHADINGMODEL_SUBSURFACE_PROFILE) | (1 << SHADINGMODEL_TWOSIDED_FOLIAGE) |               \
     (1 << SHADINGMODEL_CLOTH) | (1 << SHADINGMODEL_EYE) | (1 << SHADINGMODEL_HAIR) |              \
     (1 << SHADINGMODEL_TOON))

// 다층 표면 base pass(Docs/Design/LayeredSurface 8.6절)에서 화소 데이터가 네 단어인 모델(Cloth의 fuzz)과 PS 저장
// 이미지에 쓰는 모델(넷째 단어, Eye의 산란 데이터)의 비트 집합이다. 나머지 모델은 세 단어 안이다.
#define SHADINGMODEL_LAYERED_FOUR_WORD_MASK (1 << SHADINGMODEL_CLOTH)
#define SHADINGMODEL_LAYERED_STORAGE_MASK                                                          \
    ((1 << SHADINGMODEL_CLOTH) | (1 << SHADINGMODEL_EYE))

// SubsurfaceProfile 표면의 opacity가 이 값 이하이면 DefaultLit로 바꾸고 D를 0으로 둔다(UE
// SSSS_OPACITY_THRESHOLD_EPS — SubsurfaceProfileCommon.ush:32, SetGBufferForShadingModel
// ShadingModelsMaterial.ush:61–88, Docs/Design/Renderer 32.6.5절). 값이다(UE의
// SUBSURFACE_PROFILE_OPACITY_THRESHOLD는 이 검사를 켜는 스위치라 이름을 따르지 않는다). float
// 접미사는 HLSL·C++ 비교가 같은 float 값이 되게 한다. 머티리얼 exporter(MaterialCompiler
// SurfaceExporter.cpp ExportProfileThreshold)와 렌더러 CPU 규칙(GBufferEncoding.cpp)이 이 정의를
// 쓴다.
#define SUBSURFACE_PROFILE_OPACITY_EPS 0.1f

// SSS 투과 그림자를 받는 shading model의 비트 집합이다(UE IsSubsurfaceModel 가운데 렌더러가
// 평가하는 모델 — DeferredShadingCommon.ush:325–333, 32.3절). 광원 그림자 표본 때 opacity로 정한
// density의 SSS 갈래 PCF를 함께 부른다. Eye(RS9b5a)·Hair(RS9c)는 density가 1이다(UE bIsEyeOrHair).
// SubsurfaceProfile은 투과 광학 깊이 갈래다(32.6.19절). Toon은 density가 profile의 소멸 계수라 이
// 집합에 없다(ToonShading 6.1절).
#define SHADINGMODEL_SUBSURFACE_SHADOW_MASK                                                        \
    ((1 << SHADINGMODEL_SUBSURFACE) | (1 << SHADINGMODEL_TWOSIDED_FOLIAGE) |                       \
     (1 << SHADINGMODEL_EYE) | (1 << SHADINGMODEL_HAIR))
