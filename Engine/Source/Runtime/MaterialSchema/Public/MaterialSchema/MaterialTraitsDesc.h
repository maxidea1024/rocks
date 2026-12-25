#pragma once

#include <MaterialSchema/MaterialDisplacementTraits.h>
#include <MaterialSchema/MaterialForwardTraits.h>
#include <MaterialSchema/MaterialPostProcessTraits.h>
#include <MaterialSchema/MaterialTraitEnums.h>
#include <MaterialSchema/MaterialTranslucencyTraits.h>
#include <Meta/Annotations.h>
#include <RenderData/MaterialEnums.h>

// 머티리얼 기본 속성(traits)이다(Docs/Design/MaterialSystem 4.2·4.6·19.9절). UE UMaterial의 그래프
// 밖 속성 가운데 19.9절에서 "필드"인 것 전부다. 번역(MATERIAL_* 정의)·셰이더
// 특성(MaterialShaderTraits)· 렌더 상태가 읽는다. 기본값은 UE UMaterial
// 생성자(RE/Private/Materials/Material.cpp:1137–)와 헤더 초기값과 같다. 이름은 camelCase이고 bool에
// b 접두를 쓰지 않는다.
//
// 사용 예:
//   MaterialTraitsDesc traits;
//   traits.blendMode = BlendMode::Masked;
//   traits.opacityMaskClipValue = 0.5f;
namespace rocks::material {

// UE OpacityMaskClipValue 기본값이다.
inline constexpr float DefaultOpacityMaskClipValue = 0.3333f;

ROCKS_STRUCT()
struct MaterialTraitsDesc {
    ROCKS_GENERATED_BODY()

    // 영역·블렌드 모드(Renderer 14.2절 번호표).
    ROCKS_PROPERTY(Edit, Category = "Material", DisplayName = "Material Domain")
    MaterialDomain domain = MaterialDomain::Surface;
    ROCKS_PROPERTY(Edit, Category = "Material",
                   EnableIf = "domain != MaterialDomain::LightFunction")
    BlendMode blendMode = BlendMode::Opaque;
    ROCKS_PROPERTY(Edit, Category = "Material", Advanced,
                   EnableIf = "blendMode == BlendMode::Masked || castDynamicShadowAsMasked || "
                              "((translucentCustomDepthWrites || outputTranslucentVelocity) && "
                              "blendMode != BlendMode::Opaque && blendMode != BlendMode::Masked)")
    float opacityMaskClipValue = DefaultOpacityMaskClipValue;
    ROCKS_PROPERTY(Edit, Category = "Material", EnableIf = "domain == MaterialDomain::Surface")
    bool twoSided = false;
    // Substrate thin 표면(UE bIsThinSurface).
    ROCKS_PROPERTY(Edit, Category = "Material", DisplayName = "Is Thin Surface",
                   EnableIf = "domain == MaterialDomain::Surface")
    bool thinSurface = false;
    // 출력 노드 Attributes 핀을 쓴다(UE bUseMaterialAttributes, 5.6절).
    ROCKS_PROPERTY(Edit, Category = "Material", EnableIf = "domain != MaterialDomain::PostProcess")
    bool useMaterialAttributes = false;
    // 노멀 입력이 tangent 공간이다(UE bTangentSpaceNormal).
    ROCKS_PROPERTY(Edit, Category = "Material", Advanced,
                   EnableIf = "domain != MaterialDomain::PostProcess")
    bool tangentSpaceNormal = true;
    ROCKS_PROPERTY(Edit, Category = "Material", Advanced,
                   DisplayName = "Allow Negative Emissive Color")
    bool allowNegativeEmissive = false;
    ROCKS_PROPERTY(Edit, Category = "Material", Advanced,
                   EnableIf = "domain == MaterialDomain::Surface")
    bool fullyRough = false;
    ROCKS_PROPERTY(Edit, Category = "Material", Advanced,
                   EnableIf = "domain == MaterialDomain::Surface")
    bool normalCurvatureToRoughness = false;
    ROCKS_PROPERTY(Edit, Category = "Layered Surface") bool roughnessTracking = true;
    // 엔진 기본 머티리얼(11.3절)이라 모든 사용 대상을 쿠킹한다(UE bUsedAsSpecialEngineMaterial).
    ROCKS_PROPERTY() bool engineDefaultMaterial = false;
    // 속성 집합 머티리얼(useMaterialAttributes) 숨은 변환의 shading model이다(UE
    // UMaterial::ShadingModel — ShadingModel 속성 칸이 없을 때, 6.12절 개정 58). 일반 그래프는
    // Surface 그래프가 정하므로 쓰지 않는다.
    ROCKS_PROPERTY(
        Edit, Category = "Material",
        EnableIf = "domain == MaterialDomain::Surface || domain == MaterialDomain::Volume")
    ShadingModelPreset shadingModel = ShadingModelPreset::DefaultLit;
    // Masked를 불투명으로 가정해도 되는가(UE bCanMaskedBeAssumedOpaque).
    ROCKS_PROPERTY() bool maskedAssumedOpaque = false;
    ROCKS_PROPERTY(Edit, Category = "Material", Advanced,
                   EnableIf = "blendMode == BlendMode::Masked || castDynamicShadowAsMasked || "
                              "((translucentCustomDepthWrites || outputTranslucentVelocity) && "
                              "blendMode != BlendMode::Opaque && blendMode != BlendMode::Masked)")
    bool ditherOpacityMask = false;
    ROCKS_PROPERTY(Edit, Category = "Material", Advanced, DisplayName = "Dithered LOD Transition")
    bool ditheredLodTransition = false;
    ROCKS_PROPERTY(Edit, Category = "Material", Advanced,
                   EnableIf = "blendMode == BlendMode::Translucent || blendMode == "
                              "BlendMode::TranslucentColoredTransmittance")
    bool castDynamicShadowAsMasked = false;
    ROCKS_PROPERTY(Edit, Category = "Material") bool castRayTracedShadows = true;
    // 머티리얼 정점 입력 UV 채널 수(UE NumCustomizedUVs, 0–8).
    ROCKS_PROPERTY(Edit, Category = "Material", Advanced, Min = 0, Max = 8,
                   DisplayName = "Num Customized UVs")
    uint8 customizedUvCount = 0;
    ROCKS_PROPERTY(Edit, Category = "Pixel Depth Offset")
    PixelDepthOffsetMode pixelDepthOffsetMode = PixelDepthOffsetMode::AlongCameraVector;
    // WPO 상한(cm, 0 = 상한 없음)과 primitive 설정과 무관한 평가(UE
    // MaxWorldPositionOffsetDisplacement· bAlwaysEvaluateWorldPositionOffset).
    ROCKS_PROPERTY(Edit, Category = "World Position Offset", Min = 0,
                   DisplayName = "Max World Position Offset Displacement")
    float maxWorldPositionOffset = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "World Position Offset")
    bool alwaysEvaluateWorldPositionOffset = false;
    ROCKS_PROPERTY(Edit, Category = "Material", Advanced,
                   EnableIf = "domain == MaterialDomain::Surface && (blendMode == "
                              "BlendMode::Opaque || blendMode == BlendMode::Masked)")
    bool hasPixelAnimation = false;
    ROCKS_PROPERTY(Edit, Category = "Translucency", DisplayName = "Output Depth and Velocity",
                   EnableIf = "domain != MaterialDomain::DeferredDecal && blendMode != "
                              "BlendMode::Opaque && blendMode != BlendMode::Masked")
    bool outputTranslucentVelocity = false;
    ROCKS_PROPERTY(Edit, Category = "Translucency",
                   EnableIf =
                       "outputTranslucentVelocity && domain != MaterialDomain::DeferredDecal && "
                       "blendMode != BlendMode::Opaque && blendMode != BlendMode::Masked",
                   DisplayName = "Velocity From Depth Only")
    bool translucencyVelocityFromDepth = false;
    ROCKS_PROPERTY(Edit, Category = "Material", Advanced, DisplayName = "Decal Response (DBuffer)",
                   EnableIf = "domain == MaterialDomain::Surface")
    DecalResponse decalResponse = DecalResponse::ColorNormalRoughness;
    ROCKS_PROPERTY(Edit, Category = "Translucency", Advanced, DisplayName = "Responsive AA",
                   EnableIf = "domain != MaterialDomain::DeferredDecal && blendMode != "
                              "BlendMode::Opaque && blendMode != BlendMode::Masked")
    bool responsiveAntialiasing = false;
    ROCKS_PROPERTY(Edit, Category = "Translucency",
                   EnableIf = "domain != MaterialDomain::DeferredDecal && blendMode != "
                              "BlendMode::Opaque && blendMode != BlendMode::Masked")
    bool screenSpaceReflections = false;
    ROCKS_PROPERTY(Edit, Category = "Translucency",
                   EnableIf = "domain != MaterialDomain::DeferredDecal && blendMode != "
                              "BlendMode::Opaque && blendMode != BlendMode::Masked")
    bool contactShadows = false;
    ROCKS_PROPERTY(
        Edit, Category = "Translucency", Advanced,
        EnableIf =
            "domain != MaterialDomain::PostProcess && domain != MaterialDomain::DeferredDecal && "
            "blendMode != BlendMode::Opaque && blendMode != BlendMode::Masked")
    bool disableDepthTest = false;
    ROCKS_PROPERTY(Edit, Category = "Translucency", Advanced) bool writeOnlyAlpha = false;
    ROCKS_PROPERTY(Edit, Category = "Material", Advanced,
                   DisplayName = "Generate Spherical Particle Normals")
    bool sphericalParticleNormals = false;
    ROCKS_PROPERTY(Edit, Category = "Material", Advanced,
                   DisplayName = "Emissive (Dynamic Area Light)")
    bool emissiveForAreaLighting = false;
    ROCKS_PROPERTY(Edit, Category = "Mobile", DisplayName = "Use Lightmap Directionality",
                   EnableIf = "domain == MaterialDomain::Surface")
    bool lightmapDirectionality = true;
    // 읽지 않는 옛 칸이다. 굴절을 쓰는지는 refractionMethod가 정한다(MaterialSystem 5.6.1절 개정
    // 172 — UsesDistortion). 이 칸을 쓰는 다른 작업이 병합되면 지운다.
    ROCKS_PROPERTY() bool usesDistortion = false;
    ROCKS_PROPERTY(Edit, Category = "Refraction")
    RefractionMethod refractionMethod = RefractionMethod::None;
    ROCKS_PROPERTY(Edit, Category = "Refraction")
    RefractionCoverageMode refractionCoverageMode = RefractionCoverageMode::CoverageAccountedFor;
    ROCKS_PROPERTY(Edit, Category = "Refraction") float refractionDepthBias = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Light Function Material",
                   DisplayName = "Compatible With Light Function Atlas")
    bool lightFunctionAtlasCompatible = false;
    ROCKS_PROPERTY(Edit, Category = "Mobile", Advanced, EnableIf = "blendMode != BlendMode::Opaque",
                   DisplayName = "Use Alpha to Coverage")
    bool alphaToCoverage = false;
    ROCKS_PROPERTY(Edit, Category = "Translucency", Advanced,
                   DisplayName = "Allow Custom Depth Writes")
    bool translucentCustomDepthWrites = false;
    ROCKS_PROPERTY(Edit, Category = "Translucency", Advanced,
                   DisplayName = "Allow Front Layer Translucency")
    bool frontLayerTranslucency = true;
    // GI 표면 캐시 공유(UE bCompatibleWithLumenCardSharing).
    ROCKS_PROPERTY(Edit, Category = "Material", Advanced) bool surfaceCacheSharing = false;
    ROCKS_PROPERTY(Edit, Category = "Material", Advanced) bool wireframe = false;
    ROCKS_PROPERTY(Edit, Category = "Material", Advanced)
    MaterialShadingRate shadingRate = MaterialShadingRate::Rate1x1;
    ROCKS_PROPERTY(Edit, Category = "Material", Advanced) bool allowVariableRateShading = true;
    ROCKS_PROPERTY(Edit, Category = "Translucency", DisplayName = "Apply Fogging",
                   EnableIf = "domain != MaterialDomain::DeferredDecal && blendMode != "
                              "BlendMode::Opaque && blendMode != BlendMode::Masked")
    bool translucencyVertexFog = true;
    ROCKS_PROPERTY(Edit, Category = "Translucency",
                   EnableIf = "translucencyVertexFog && domain != MaterialDomain::DeferredDecal && "
                              "blendMode != BlendMode::Opaque && blendMode != BlendMode::Masked")
    bool applyCloudFogging = false;
    ROCKS_PROPERTY(Edit, Category = "Material", Advanced,
                   EnableIf = "domain != MaterialDomain::DeferredDecal && (blendMode == "
                              "BlendMode::Opaque || blendMode == BlendMode::Masked)")
    bool isSky = false;
    ROCKS_PROPERTY(Edit, Category = "Translucency", DisplayName = "Compute Fog Per Pixel",
                   EnableIf = "domain != MaterialDomain::DeferredDecal && blendMode != "
                              "BlendMode::Opaque && blendMode != BlendMode::Masked")
    bool fogPerPixel = false;
    // TODO(MPQ-VirtualTexture): 가상 텍스처 단계가 읽는다(UE
    // bRelaxRuntimeVirtualTextureRestrictions).
    ROCKS_PROPERTY(Edit, Category = "Virtual Texture",
                   DisplayName = "Relax Runtime Virtual Texture Restrictions")
    bool relaxVirtualTextureRestrictions = false;
    ROCKS_PROPERTY(Edit, Category = "Polyte", FlattenStruct)
    MaterialDisplacementTraits displacement;
    ROCKS_PROPERTY(Edit, Category = "Translucency", FlattenStruct)
    MaterialTranslucencyTraits translucency;
    ROCKS_PROPERTY(Edit, Category = "Forward Shading", FlattenStruct) MaterialForwardTraits forward;
    ROCKS_PROPERTY(Edit, Category = "Post Process Material", FlattenStruct)
    MaterialPostProcessTraits postProcess;
};

// 굴절(distortion pass)을 쓰는가다(UE IsDistorted — Renderer 28.4절): 블렌드가
// Translucent·TranslucentColoredTransmittance·Additive·AlphaComposite이고 굴절 방식이 None이
// 아니다. UE도 bUsesDistortion을 굴절 방식에서 다시 정한다(Material.cpp:5392).
constexpr bool UsesDistortion(const MaterialTraitsDesc& desc) noexcept {
    return (desc.blendMode == BlendMode::Translucent ||
            desc.blendMode == BlendMode::TranslucentColoredTransmittance ||
            desc.blendMode == BlendMode::Additive || desc.blendMode == BlendMode::AlphaComposite) &&
           desc.refractionMethod != RefractionMethod::None;
}

// SingleLayerWater 머티리얼인가다(Renderer 32.13절 RS9d3b — UE
// ShadingModels.HasShadingModel(MSM_SingleLayerWater) 의 고전 머티리얼 칸). UE처럼 물은 Refraction
// 입력이 늘 활성이다(Material.cpp:7979).
constexpr bool IsSingleLayerWaterMaterial(const MaterialTraitsDesc& desc) noexcept {
    return desc.domain == MaterialDomain::Surface &&
           desc.shadingModel == ShadingModelPreset::SingleLayerWater;
}

// 굴절 방식 정의·굴절 입력을 내는가다: 굴절 투명 머티리얼(UsesDistortion) 또는 굴절 방식이 있는 물
// 머티리얼(Renderer 32.13절 RS9d3b — 물 pass가 물 뒤 장면을 같은 식으로 옮긴다).
constexpr bool UsesRefractionInput(const MaterialTraitsDesc& desc) noexcept {
    return UsesDistortion(desc) ||
           (IsSingleLayerWaterMaterial(desc) && desc.refractionMethod != RefractionMethod::None);
}

} // namespace rocks::material
