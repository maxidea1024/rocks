#pragma once

#include <MaterialSchema/MaterialAssetReference.h>
#include <MaterialSchema/MaterialTraitEnums.h>
#include <Meta/Annotations.h>

// Surface From Shading Model 노드의 속성이다(Docs/Design/MaterialSystem 19.6·19.13절, UE
// UMaterialExpressionSubstrateShadingModels — RE/Public/Materials/MaterialExpressionSubstrate.h).
// 이름·기본값은 UE와 같다(b 접두를 떼고 camelCase).
namespace rocks::material {

ROCKS_STRUCT()
struct SurfaceFromShadingModelProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Shading Model", DisplayName = "Single Shading Model")
    ShadingModelPreset shadingModelOverride = ShadingModelPreset::DefaultLit;
    // subsurface profile 에셋(SubsurfaceProfile — 역할 SubsurfaceProfile, 비면 기본 profile,
    // Renderer 32.6.5절).
    ROCKS_PROPERTY(Edit, Category = "Material") MaterialAssetReference subsurfaceProfile;
};

} // namespace rocks::material
