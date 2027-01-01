// 표면 속성 SurfaceAttributes다(Docs/Design/Renderer 14.1절 — 렌더러가 머티리얼에서 읽는 유일한
// 구조체, 엔진 셰이더 4.4절 A04·7.5절·SLR6). 필드 순서·타입은 RN 14.1절 표 순서다. 값은 선형이고
// 법선·tangent는 world 공간 단위 벡터다(머티리얼 번역기가 tangent 공간 노멀을 바꿔 넣는다).
// Material/MaterialCommon.rsh가 include한다(MS 7.2절).
//
// shading model 번호(RN 14.2절 결정 RN5)는 C++ RenderData와 공유하는 Shared/ShadingModelDefinitions.h
// 값이다(32.3절 RS9a1).
#pragma once

#include "/Engine/Shared/ShadingModelDefinitions.h"

static const uint ShadingModelUnlit = SHADINGMODEL_UNLIT;
static const uint ShadingModelDefaultLit = SHADINGMODEL_DEFAULT_LIT;
static const uint ShadingModelSubsurface = SHADINGMODEL_SUBSURFACE;
static const uint ShadingModelClearCoat = SHADINGMODEL_CLEAR_COAT;
static const uint ShadingModelSubsurfaceProfile = SHADINGMODEL_SUBSURFACE_PROFILE;
static const uint ShadingModelTwoSidedFoliage = SHADINGMODEL_TWOSIDED_FOLIAGE;
static const uint ShadingModelCloth = SHADINGMODEL_CLOTH;
static const uint ShadingModelEye = SHADINGMODEL_EYE;
static const uint ShadingModelHair = SHADINGMODEL_HAIR;
// RenderData ShadingModel::SingleLayerWater(UE MSM_SingleLayerWater) — DBuffer를 받지 않는다(30.5절
// RS7d3).
static const uint ShadingModelSingleLayerWater = SHADINGMODEL_SINGLE_LAYER_WATER;
// RenderData ShadingModel::ThinTranslucent(UE MSM_ThinTranslucent — 투명 전용, BxDF는 DefaultLit,
// 32.12절 RS9d2).
static const uint ShadingModelThinTranslucent = SHADINGMODEL_THIN_TRANSLUCENT;
// RenderData ShadingModel::Toon(Docs/Design/ToonShading)이다.
static const uint ShadingModelToon = SHADINGMODEL_TOON;

// 이 모델이 GBuffer D(custom data)를 쓰는가(UE HasCustomGBufferData — 렌더러가 평가하는 모델만)다.
bool ShadingModelUsesCustomData(uint shadingModel) {
    return ((uint(SHADINGMODEL_CUSTOM_DATA_MASK) >> shadingModel) & 1u) != 0u;
}

// 이 모델이 subsurface profile을 쓰는가(UE UseSubsurfaceProfile — SubsurfaceProfile·Eye, Docs/Design/Renderer
// 32.10절 RS9b5a)다. base color 1 조명 분리·화면 공간 산란·재합성·profile 번호가 이 판정을 쓴다. profile 투과와
// 반사 lobe는 SubsurfaceProfile만이다.
bool ShadingModelUsesSubsurfaceProfile(uint shadingModel) {
    return shadingModel == ShadingModelSubsurfaceProfile || shadingModel == ShadingModelEye;
}

// 이 모델이 SSS 투과 그림자를 받는가(UE IsSubsurfaceModel — 렌더러가 평가하는 모델만)다.
bool ShadingModelUsesSubsurfaceShadow(uint shadingModel) {
    return ((uint(SHADINGMODEL_SUBSURFACE_SHADOW_MASK) >> shadingModel) & 1u) != 0u;
}

// 막은 물체까지의 거리를 표면 안을 지나온 두께로 보는 모델인가다(Docs/Design/VirtualShadows 6.4절). 위의 모델 가운데
// Eye와 Hair는 두께를 재지 않는다.
bool ShadingModelMeasuresShadowThickness(uint shadingModel) {
    return shadingModel == ShadingModelSubsurface || shadingModel == ShadingModelTwoSidedFoliage;
}

// 기본값은 UE 5.8 머티리얼 속성 기본값과 같다(SRC/Runtime/Engine/Private/Materials/
// MaterialAttributeDefinitionMap.cpp — BaseColor 0, Metallic 0, Specular 0.5, Roughness 0.5,
// Anisotropy 0, Emissive 0, Opacity 1, OpacityMask 1, Normal (0,0,1), Tangent (1,0,0), CustomData0 1,
// CustomData1 0.1, AmbientOcclusion 1, SubsurfaceColor 1)이다.
static const float DefaultSurfaceSpecular = 0.5;
static const float DefaultSurfaceRoughness = 0.5;
static const float DefaultSurfaceCustomData0 = 1.0;
static const float DefaultSurfaceCustomData1 = 0.1;

struct SurfaceAttributes {
    float3 baseColor;
    float metallic;
    float specular;
    float roughness;
    float3 normal;
    float3 emissive;
    float ambientOcclusion;
    float opacity;
    float opacityMask;
    uint shadingModel;
    float customData0;
    float customData1;
    float3 tangent;
    float anisotropy;
    // UE MP_SubsurfaceColor(Subsurface·TwoSidedFoliage·Cloth의 색 — Docs/Design/MaterialSystem 6.11절,
    // 16절 MRD17).
    float3 subsurfaceColor;
    // ClearCoat 아래 법선(world — Docs/Design/Renderer 32.4절 RS9a2, UE ClearCoatBottomNormal 출력)이다.
    // CLEAR_COAT_BOTTOM_NORMAL이 켜진 ClearCoat에서만 읽는다. GBuffer pass는 머티리얼 출력(정규화하지 않을 수
    // 있다 — 없으면 픽셀 법선)을 넣고, Deferred 해독은 D z·a에서 되돌린 단위 벡터를 넣는다.
    float3 clearCoatBottomNormal;
    // subsurface profile 행 / 255다(Docs/Design/Renderer 32.6.5절 — UE GetSubsurfaceProfileId 값). SubsurfaceProfile·
    // Eye 모델만 읽는다. 0은 행 0(기본 profile 자리가 아닐 수 있다 — 머티리얼 기본은 쿠킹이 정한 행)이다.
    // Toon은 이 칸에 toon profile 번호 / 255를, customData0·1에 패턴 UV를 둔다(ToonShading 4.2절).
    float subsurfaceProfile;
    // Eye IrisPlaneNormal의 팔면체 코드(GBuffer D yz 값 — 32.10절 RS9b5a, UE ShadingModelsMaterial.ush:191–194)다.
    // TangentOutput 출력이 있으면 octahedron(normalize(출력)) × 0.5 + 0.5, 없으면 0(UE CustomData 기본값 —
    // 해독이 (0, 0, −1))이다. Eye만 읽는다(customData0 = IrisMask, customData1 = IrisDistance). IRIS_NORMAL이면
    // 홍채 법선의 픽셀 법선 기준 차이 코드다(32.10.4절 RS9b5b — Shading/IrisNormal.rsh).
    float2 irisPlaneNormalCode;
    // IRIS_NORMAL Eye의 caustic 법선 차이 코드(GBuffer B r·g 값 — 32.10.4절 RS9b5b)다. 끄면 읽지 않는다.
    float2 irisCausticCode;
};

// 기본 표면(DefaultLit)이다. normal·tangent·clearCoatBottomNormal 기본값은 world 축이다 — 머티리얼
// 생성 코드가 정점 법선·tangent로 바꾼다.
SurfaceAttributes DefaultSurfaceAttributes() {
    SurfaceAttributes surface;
    surface.baseColor = float3(0.0, 0.0, 0.0);
    surface.metallic = 0.0;
    surface.specular = DefaultSurfaceSpecular;
    surface.roughness = DefaultSurfaceRoughness;
    surface.normal = float3(0.0, 0.0, 1.0);
    surface.emissive = float3(0.0, 0.0, 0.0);
    surface.ambientOcclusion = 1.0;
    surface.opacity = 1.0;
    surface.opacityMask = 1.0;
    surface.shadingModel = ShadingModelDefaultLit;
    surface.customData0 = DefaultSurfaceCustomData0;
    surface.customData1 = DefaultSurfaceCustomData1;
    surface.tangent = float3(1.0, 0.0, 0.0);
    surface.anisotropy = 0.0;
    surface.subsurfaceColor = float3(1.0, 1.0, 1.0);
    surface.clearCoatBottomNormal = float3(0.0, 0.0, 1.0);
    surface.subsurfaceProfile = 0.0;
    surface.irisPlaneNormalCode = float2(0.0, 0.0);
    surface.irisCausticCode = float2(0.0, 0.0);
    return surface;
}
