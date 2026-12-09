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

// GBuffer D(custom data)를 쓰는 shading model의 비트 집합(1 << 번호)이다. 렌더러가 평가하는 모델만
// 넣는다(RS9a1 — Subsurface·ClearCoat·TwoSidedFoliage·Cloth. SubsurfaceProfile·Eye는 RS9b, Hair는
// RS9c에서 더한다). 머티리얼 생성 정의 MATERIAL_SHADING_MODELS(같은 비트 집합)와 겹치면 GBuffer
// PS가 D를 쓴다.
#define SHADINGMODEL_CUSTOM_DATA_MASK                                                              \
    ((1 << SHADINGMODEL_SUBSURFACE) | (1 << SHADINGMODEL_CLEAR_COAT) |                             \
     (1 << SHADINGMODEL_TWOSIDED_FOLIAGE) | (1 << SHADINGMODEL_CLOTH))

// SSS 투과 그림자를 받는 shading model의 비트 집합이다(UE IsSubsurfaceModel 가운데 렌더러가
// 평가하는 모델 — DeferredShadingCommon.ush:325–333, 32.3절). 광원 그림자 표본 때 opacity로 정한
// density의 SSS 갈래 PCF를 함께 부른다. SubsurfaceProfile·Eye·Hair는 RS9b·RS9c에서 더한다.
#define SHADINGMODEL_SUBSURFACE_SHADOW_MASK                                                        \
    ((1 << SHADINGMODEL_SUBSURFACE) | (1 << SHADINGMODEL_TWOSIDED_FOLIAGE))
