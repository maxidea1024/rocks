#pragma once

#include <Base/Types.h>
#include <MaterialSchema/MaterialContextFeature.h>
#include <MaterialSchema/MaterialContextValue.h>
#include <MaterialSchema/MaterialQualityLevel.h>
#include <MaterialSchema/MaterialSurfaceLayout.h>
#include <MaterialSchema/MaterialTraitEnums.h>
#include <RenderData/MaterialEnums.h>

// 머티리얼 셰이더 특성의 고정 부분이다(Docs/Design/MaterialSystem 8.3절, 16절 MSR20 — custom 출력
// 이름을 뺀 칸과 그 수). pass 셰이더 타입의 거르기(materialShouldCompile)가 조합마다 할당 없이
// 읽는다(ReadMaterialShaderTraitsFixed). 칸의 뜻은 MaterialShaderTraits와 같다.
//
// 사용 예(RendererShaders 거르기):
//   MaterialShaderTraitsFixed traits;
//   usize consumed = 0;
//   if (!ReadMaterialShaderTraitsFixed(bytes, traits, consumed)) { return false; }
//   return traits.domain == MaterialDomain::Surface && traits.blendMode == BlendMode::Opaque;
namespace rocks::material {

// DeferredDecal 머티리얼이 쓰는 속성 비트다(Docs/Design/Renderer 30.5절 개정 133 — UE
// FDecalBlendDesc의 bWrite* 다섯, 연결 출력에서 정한다). 렌더러가 stage·대상 모드·블렌드 상태를
// 고른다.
inline constexpr uint8 MaterialDecalWriteBaseColor = 1u << 0;
inline constexpr uint8 MaterialDecalWriteNormal = 1u << 1;
// roughness·specular·metallic 묶음이다(UE bWriteRoughnessSpecularMetallic).
inline constexpr uint8 MaterialDecalWriteRoughness = 1u << 2;
inline constexpr uint8 MaterialDecalWriteEmissive = 1u << 3;
inline constexpr uint8 MaterialDecalWriteAmbientOcclusion = 1u << 4;
inline constexpr uint8 MaterialDecalWriteMask = (1u << 5) - 1u;

// DBuffer decal 응답 비트다(UE MATERIALDECALRESPONSEMASK — MaterialShared.cpp:2839–2855, 생성 원문
// MATERIAL_DECAL_RESPONSE_*).
inline constexpr uint8 MaterialDecalResponseColor = 1u << 0;
inline constexpr uint8 MaterialDecalResponseNormal = 1u << 1;
inline constexpr uint8 MaterialDecalResponseRoughness = 1u << 2;

// DecalResponse 값의 응답 비트다(UE 표 그대로).
inline constexpr uint8 MaterialDecalResponseMask(DecalResponse response) noexcept {
    switch (response) {
    case DecalResponse::None:
        return 0;
    case DecalResponse::ColorNormalRoughness:
        return MaterialDecalResponseColor | MaterialDecalResponseNormal |
               MaterialDecalResponseRoughness;
    case DecalResponse::Color:
        return MaterialDecalResponseColor;
    case DecalResponse::ColorNormal:
        return MaterialDecalResponseColor | MaterialDecalResponseNormal;
    case DecalResponse::ColorRoughness:
        return MaterialDecalResponseColor | MaterialDecalResponseRoughness;
    case DecalResponse::Normal:
        return MaterialDecalResponseNormal;
    case DecalResponse::NormalRoughness:
        return MaterialDecalResponseNormal | MaterialDecalResponseRoughness;
    case DecalResponse::Roughness:
        return MaterialDecalResponseRoughness;
    }

    return 0;
}

// Forward+ screen-space 반사 설정을 읽었는가와 그 값이다(Docs/Design/Renderer 34.2절 RS10d — 번역
// 대상 forwardScreenSpaceReflections, 생성 정의 FORWARD_SCREEN_SPACE_REFLECTIONS). Surface 도메인의
// 불투명·masked이고 fully rough가 아니며 Unlit 밖 shading model을 내는 머티리얼만 읽는다(UE
// MOBILE_USE_SSR). 렌더러는 None이 아닌 값이 자기 설정과 다르면 그리지 않는다.
enum class ForwardScreenSpaceReflectionUse : uint8 {
    None = 0,
    Off = 1,
    On = 2
};
inline constexpr uint8 LastForwardScreenSpaceReflectionUse = 2;
// 반투명 조명 방식의 마지막 값이다(TranslucencyLightingMode — 읽기 검사).
inline constexpr uint8 LastTranslucencyLightingMode =
    static_cast<uint8>(TranslucencyLightingMode::SurfacePerPixelLighting);

struct MaterialShaderTraitsFixed {
    MaterialDomain domain = MaterialDomain::Surface;
    BlendMode blendMode = BlendMode::Opaque;
    bool twoSided = false;
    uint32 shadingModels = 0;
    TranslucencyPass translucencyPass = TranslucencyPass::AfterDepthOfField;
    bool writesVelocity = false;
    bool castsShadow = true;
    bool usesWpo = false;
    bool usesPreviousWpo = false;
    bool usesPdo = false;
    bool usesOpacityMask = false;
    bool usesDistortion = false;
    MaterialContextFeatureMask vertexFeatures = NoMaterialContextFeatures;
    MaterialContextFeatureMask pixelFeatures = NoMaterialContextFeatures;
    MaterialCapabilityTier minimumTier = MaterialCapabilityTier::Mobile;
    // custom 출력 이름 수다(이름 자체는 읽지 않는다 — 길이만 검사하고 건너뛴다).
    uint32 customOutputCount = 0;
    bool engineDefaultMaterial = false;
    MaterialQualityLevel quality = MaterialQualityLevel::None;
    MaterialSurfaceLayout surface{};
    uint8 decalWrites = 0;
    DecalResponse decalResponse = DecalResponse::None;
    bool clearCoatBottomNormal = false;
    bool irisNormal = false;
    uint32 usedSceneTextures = 0;
    bool usesDBufferLookup = false;
    bool lightFunctionAtlasCompatible = false;
    ForwardScreenSpaceReflectionUse forwardScreenSpaceReflections =
        ForwardScreenSpaceReflectionUse::None;
    bool contactShadows = false;
    TranslucencyLightingMode translucencyLightingMode =
        TranslucencyLightingMode::SurfacePerPixelLighting;
    bool translucentCustomDepthWrites = false;
    bool postPreExposedOutput = false;
    bool isSky = false;
    bool alwaysEvaluatesWpo = false;
    bool responsiveAntialiasing = false;
    bool hasPixelAnimation = false;
    bool velocityFromDepth = false;
    bool usesTemporalResponsiveness = false;
    bool usesMotionVectorOffset = false;
    bool frontLayerTranslucency = false;
    bool composesTransmittance = false;
    bool usesTerrainGrass = false;
    bool usesDisplacement = false;
    bool castsRayTracedShadow = true;
    uint8 virtualTextureOutputs = 0;
    bool usesVirtualTexture = false;
    bool usesSurfaceMaterialTrace = false;
    bool animatesPixelShape = false;
};

} // namespace rocks::material
