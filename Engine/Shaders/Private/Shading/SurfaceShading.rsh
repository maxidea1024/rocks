// SurfaceAttributes → 셰이딩 파라미터다(Docs/Design/EngineShaders 4.4절 A04·7.5절 — 골격). 고전 속성
// (baseColor·metallic·specular·roughness)을 단일 slab 파라미터(확산 albedo·F0·F90·α)로 바꾼다(결정
// SLD3, MS MD1). 식: DiffuseColor = baseColor·(1 − metallic), F0 = lerp(0.08·specular, baseColor,
// metallic)(Karis 2013 — specular 0.5 → 4%), F90 = 1(Schlick).
//
// shading model 분기: 렌더러가 평가하는 모델은 Unlit·DefaultLit과 GBuffer D 모델 다섯(Subsurface·ClearCoat·
// TwoSidedFoliage·Cloth — Docs/Design/Renderer 32.3절 RS9a1, SubsurfaceProfile — 32.6.5절 RS9b1b3, 조명은
// 32.6.13절 RS9b2 profile BxDF)이다. 다른 번호는 #error가 아니라 DefaultLit
// 값으로 채우고 supported = false로 알린다(진단 — 호출자가 디버그 색으로 표시할 수 있다).
#pragma once

#include "/Engine/Private/Shading/MicrofacetTerms.rsh"
#include "/Engine/Private/Shading/SurfaceAttributes.rsh"

// 다층 표면 closure를 평가하는가다(Docs/Design/LayeredSurface 8.7·10.2절). Layered/LayeredClosureLighting.rsf와, closure를 낸
// 머티리얼의 forward pass(MATERIAL_PASS_LAYERED_LIGHTING)가 1이다.
#ifndef LAYERED_SLAB_SHADING
#if defined(MATERIAL_LAYERED_CLOSURES) && defined(MATERIAL_PASS_LAYERED_LIGHTING)
#define LAYERED_SLAB_SHADING 1
#endif
#endif
#ifndef LAYERED_SLAB_SHADING
#define LAYERED_SLAB_SHADING 0
#endif

#if LAYERED_SLAB_SHADING
#include "/Engine/Private/Layered/LayeredSurfaceTypes.rsh"
#endif

// Toon 표면을 평가하는가다(Docs/Design/ToonShading 6.5절). 머티리얼 pass는 머티리얼이 Toon을 쓸 때만 1이고, Deferred는 Toon
// 전용 pass(Deferred/DeferredToonLighting.rsf)만 1로 정의한다.
#ifndef TOON_SHADING
#if defined(MATERIAL_SHADING_MODELS)
#if ((MATERIAL_SHADING_MODELS >> SHADINGMODEL_TOON) & 1) != 0
#define TOON_SHADING 1
#endif
#endif
#endif

#ifndef TOON_SHADING
#define TOON_SHADING 0
#endif

#if TOON_SHADING
#include "/Engine/Private/Shading/ToonSurface.rsh"
#endif

// 모든 광원을 모은 뒤 확산 ramp를 한 번만 읽는가다(ToonShading 6.2절 — Deferred Toon 직접광 pass의 퍼뮤테이션).
#ifndef TOON_UNIFIED_DIFFUSE
#define TOON_UNIFIED_DIFFUSE 0
#endif

// 비금속 F0 배율(specular 1 → 8%)이다.
static const float DielectricSpecularScale = 0.08;
// ClearCoat 바닥층 roughness 상한(UE — 여러 층의 SphereSinAlpha 역함수를 위해 254/255로 자른다,
// ShadingModelsMaterial.ush ClearCoat 갈래)이다.
static const float ClearCoatMaxBottomRoughness = 254.0 / 255.0;

// 조명 결과의 확산·반사 몫이다(Docs/Design/Renderer 32.6.13절 RS9b2b — UE FLightAccumulator의 산란 휘도는 확산
// 몫에서 만든다). 직접광(EvaluateDirectLighting)과 sky(ForwardSkyLighting·DeferredSkyLighting)가 돌려주고, 산란이
// 없는 호출자는 LightingSplitSum으로 합을 쓴다. 예: const float3 color = LightingSplitSum(EvaluateDirectLighting(lit));
struct LightingSplit {
    float3 diffuse;
    float3 specular;
#if TOON_UNIFIED_DIFFUSE
    // 광원 무게와 무게 × ramp 자리의 합이다.
    float2 toonRamp;
#endif
};

LightingSplit MakeLightingSplit(float3 diffuse, float3 specular) {
    LightingSplit split;
    split.diffuse = diffuse;
    split.specular = specular;
#if TOON_UNIFIED_DIFFUSE
    split.toonRamp = float2(0.0, 0.0);
#endif
    return split;
}

float3 LightingSplitSum(LightingSplit split) {
    return split.diffuse + split.specular;
}

// directional 물체별 그림자(Docs/Design/Renderer 53.3절)를 받는 방식이다: 받지 않음(반투명·볼륨), inset만, 자기 전용도
// (자기 전용 물체의 화소).
static const uint ObjectShadowReceiverNone = 0u;
static const uint ObjectShadowReceiverInset = 1u;
static const uint ObjectShadowReceiverSelf = 2u;

struct ShadingParameters {
    float3 diffuseColor;
    float3 f0;
    float f90;
    // 지각 roughness(하한 적용)와 GGX α다.
    float roughness;
    float alpha;
    uint shadingModel;
    // 이 모델을 렌더러가 평가할 수 있는가(아니면 DefaultLit 값이다).
    bool supported;
    // shading model별 값(UE GBuffer.BaseColor·Metallic·CustomData의 몫 — 32.3절): base color·metallic은
    // ClearCoat 투과율, subsurfaceColor는 Subsurface·TwoSidedFoliage 색·Cloth fuzz 색, opacity는
    // Subsurface·TwoSidedFoliage opacity, customData0·1은 ClearCoat·ClearCoatRoughness·Cloth다. specular는
    // ClearCoat 간접광 remap(UE GBuffer.Specular)이 읽는다.
    float3 baseColor;
    float metallic;
    float specular;
    float3 subsurfaceColor;
    float opacity;
    float customData0;
    float customData1;
    // SubsurfaceProfile의 profile 값(행/255 — Deferred는 GBuffer D r, Forward+는 머티리얼 profile 칸, 32.6.13절
    // RS9b2a)이다.
    float subsurfaceProfile;
    // ClearCoat 아래 법선(단위 world — 32.4절 RS9a2)이다. CLEAR_COAT_BOTTOM_NORMAL이 켜진 ClearCoat에서만 조명이
    // 읽는다(Deferred는 D 해독 값, Forward+는 ForwardShadingParameters의 float 왕복 값).
    float3 clearCoatBottomNormal;
    // Eye 법선 코드(32.10절 RS9b5a·32.10.4절 RS9b5b — SurfaceAttributes 같은 이름 칸)다. Eye BxDF가 IRIS_NORMAL에 맞게
    // 해독한다.
    float2 irisPlaneNormalCode;
    float2 irisCausticCode;
    // 물체별 그림자 받기(ObjectShadowReceiver*)다. MakeShadingParameters는 받지 않음이고 불투명 조명 pass가 채운다.
    uint objectShadowReceiver;
    // 구운 정적 그림자 채널 넷이다(1 = 빛 — Docs/Design/Renderer 30.6.7절 RS7e2b). 아래에서 채널을 말하는 표지가 모두
    // 거짓이면 읽지 않는다.
    float4 staticShadows;
    // 화소의 정적 조명 표지다(StaticLighting/StaticLightingMarks.rsh — 30.6.10절 RS7e4). MakeShadingParameters는 거짓이고
    // 불투명 조명 pass가 채운다. 차례로 채널 넷이 모두 유효함(라이트맵 화소), Stationary sky light의 확산을 base pass가
    // 이미 다룸, 채널 0만 directional의 한 점 그림자로 유효함, 채널 0이 볼륨 라이트맵의 태양 가림임(30.6.6절 "볼륨이
    // 메우는 몫")이다.
    bool hasStaticShadowMask;
    bool hasBakedSkyDiffuse;
    bool hasSingleSampleShadow;
    bool hasVolumeSunShadow;
    // 구운 확산이 앞면에 준 빛의 휘도다(Docs/Design/Renderer 30.6.8절 RS7e3). 구운 조명이 있는 view에서 반사 capture와
    // 섞는 데 쓴다. MakeShadingParameters는 0이고 불투명 조명 pass가 채운다.
    float indirectIrradiance;
#if LAYERED_SLAB_SHADING
    // 다층 표면 closure와 그 접선(Docs/Design/LayeredSurface 8.7절)이다. closure 조명 pass만 채우고 읽는다.
    LayeredSlab slab;
    float3 tangent;
#endif
#if TOON_SHADING
    // Toon 표면 값이다. MakeShadingParameters는 기본값만 두고 조명 pass가 ApplyToonSurface로 채운다.
    ToonSurface toon;
#endif
};

bool IsShadingModelSupported(uint shadingModel) {
    return shadingModel == ShadingModelUnlit || shadingModel == ShadingModelDefaultLit ||
           shadingModel == ShadingModelSubsurface || shadingModel == ShadingModelClearCoat ||
           shadingModel == ShadingModelSubsurfaceProfile || shadingModel == ShadingModelTwoSidedFoliage ||
           shadingModel == ShadingModelCloth || shadingModel == ShadingModelEye || shadingModel == ShadingModelHair ||
           shadingModel == ShadingModelThinTranslucent || shadingModel == ShadingModelSingleLayerWater ||
           (TOON_SHADING != 0 && shadingModel == ShadingModelToon);
}

// GBuffer에 담기는 값의 범위로 표면을 맞춘다(UE SetGBufferForShadingModel의 saturate·자름 — 두 경로가 같은 값을
// 쓰도록 GBuffer base pass와 Forward+가 모두 부른다, 32.3절): ClearCoat는 customData0·1을 [0, 1]로, 바닥층
// roughness를 254/255 아래로, Cloth는 customData0을 [0, 1]로, D를 쓰는 모델은 subsurfaceColor·opacity를
// [0, 1]로 자른다. SubsurfaceProfile은 profile 값을 [0, 1]로 자르고, opacity가 문턱
// (SUBSURFACE_PROFILE_OPACITY_EPS) 이하이면 DefaultLit이 된다(UE SetGBufferForShadingModel — D는 0,
// 32.6.5절).
SurfaceAttributes ApplyShadingModelSurfaceRules(SurfaceAttributes surface) {
    if (surface.shadingModel == ShadingModelClearCoat) {
        surface.customData0 = saturate(surface.customData0);
        surface.customData1 = saturate(surface.customData1);
        surface.roughness = clamp(surface.roughness, 0.0, ClearCoatMaxBottomRoughness);
    } else if (surface.shadingModel == ShadingModelCloth) {
        surface.customData0 = saturate(surface.customData0);
    } else if (surface.shadingModel == ShadingModelHair) {
        // UE Backlit = saturate(CustomData0)(32.11절 RS9c).
        surface.customData0 = saturate(surface.customData0);
    } else if (surface.shadingModel == ShadingModelEye) {
        // UE IrisMask = saturate(CustomData0), IrisDistance = saturate(CustomData1)(32.10절 RS9b5a). Eye에는
        // SubsurfaceProfile의 opacity 문턱 규칙이 없다.
        surface.customData0 = saturate(surface.customData0);
        surface.customData1 = saturate(surface.customData1);
    } else if (surface.shadingModel == ShadingModelToon) {
        // 패턴 UV와 profile 번호의 저장 범위다(ToonShading 6.4절).
        surface.customData0 = saturate(surface.customData0);
        surface.customData1 = saturate(surface.customData1);
        surface.subsurfaceProfile = saturate(surface.subsurfaceProfile);
    }

    if (ShadingModelUsesCustomData(surface.shadingModel)) {
        surface.subsurfaceColor = saturate(surface.subsurfaceColor);
        surface.opacity = saturate(surface.opacity);
    }

    if (surface.shadingModel == ShadingModelSubsurfaceProfile) {
        surface.subsurfaceProfile = saturate(surface.subsurfaceProfile);
        if (!(surface.opacity > SUBSURFACE_PROFILE_OPACITY_EPS)) {
            surface.shadingModel = ShadingModelDefaultLit;
        }
    }

    return surface;
}

ShadingParameters MakeShadingParameters(SurfaceAttributes surface) {
    ShadingParameters shading;
    const float metallic = saturate(surface.metallic);
    const float dielectricF0 = DielectricSpecularScale * saturate(surface.specular);
    shading.diffuseColor = surface.baseColor * (1.0 - metallic);
    shading.f0 = lerp(float3(dielectricF0, dielectricF0, dielectricF0), surface.baseColor, metallic);
    shading.f90 = 1.0;
    shading.roughness = max(saturate(surface.roughness), MinimumGgxRoughness);
    shading.alpha = RoughnessToAlpha(surface.roughness);
    shading.shadingModel = surface.shadingModel;
    shading.supported = IsShadingModelSupported(surface.shadingModel);
    shading.baseColor = surface.baseColor;
    shading.metallic = metallic;
    shading.specular = saturate(surface.specular);
    shading.subsurfaceColor = surface.subsurfaceColor;
    shading.opacity = surface.opacity;
    shading.customData0 = surface.customData0;
    shading.customData1 = surface.customData1;
    shading.subsurfaceProfile = surface.subsurfaceProfile;
    shading.clearCoatBottomNormal = surface.clearCoatBottomNormal;
    shading.irisPlaneNormalCode = surface.irisPlaneNormalCode;
    shading.irisCausticCode = surface.irisCausticCode;
    shading.objectShadowReceiver = ObjectShadowReceiverNone;
    shading.staticShadows = float4(1.0, 1.0, 1.0, 1.0);
    shading.hasStaticShadowMask = false;
    shading.hasBakedSkyDiffuse = false;
    shading.hasSingleSampleShadow = false;
    shading.hasVolumeSunShadow = false;
    shading.indirectIrradiance = 0.0;
#if LAYERED_SLAB_SHADING
    shading.slab = DefaultLayeredSlab();
    shading.tangent = float3(1.0, 0.0, 0.0);
#endif
#if TOON_SHADING
    shading.toon = DefaultToonSurface();
#endif
    if (surface.shadingModel == ShadingModelHair) {
        // Hair BSDF는 roughness를 [1/255, 1]로 자른다(UE HairShading ClampedRoughness — GGX 하한이 아니다, 32.11절 RS9c).
        shading.roughness = max(saturate(surface.roughness), 1.0 / 255.0);
    }

    if (surface.shadingModel == ShadingModelEye) {
        // 조명은 metallic 0이다(UE DecodeGBufferData·base pass — 저장한 B r은 IrisDistance, 32.10절 RS9b5a).
        const float dielectric = DielectricSpecularScale * shading.specular;
        shading.metallic = 0.0;
        shading.diffuseColor = surface.baseColor;
        shading.f0 = float3(dielectric, dielectric, dielectric);
    }

    if (surface.shadingModel == ShadingModelUnlit) {
        // Unlit은 조명을 받지 않는다(emissive만).
        shading.diffuseColor = float3(0.0, 0.0, 0.0);
        shading.f0 = float3(0.0, 0.0, 0.0);
        shading.f90 = 0.0;
    }

    return shading;
}
