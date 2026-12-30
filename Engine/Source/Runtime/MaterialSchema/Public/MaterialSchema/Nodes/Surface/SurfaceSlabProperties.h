#pragma once

#include <MaterialSchema/MaterialAssetReference.h>
#include <MaterialSchema/Nodes/Surface/SurfaceNodeEnums.h>
#include <Meta/Annotations.h>

// Surface Slab 노드의 속성이다(Docs/Design/MaterialSystem 19.6·19.13절, UE
// UMaterialExpressionSubstrateSlabBSDF — RE/Public/Materials/MaterialExpressionSubstrate.h).
// 이름·기본값은 UE와 같다(b 접두를 떼고 camelCase).
namespace rocks::material {

ROCKS_STRUCT()
struct SurfaceSlabProperties {
    ROCKS_GENERATED_BODY()

    // subsurface profile 에셋(SubsurfaceProfile — 역할 SubsurfaceProfile, 비면 기본 profile,
    // Renderer 32.6.5절).
    ROCKS_PROPERTY(Edit, Category = "Material") MaterialAssetReference subsurfaceProfile;
    // 각도마다 반사 색을 바꾸는 에셋(SpecularProfile — 역할 SpecularProfile, 비면 바꾸지 않는다,
    // LayeredSurface 12.3절).
    ROCKS_PROPERTY(Edit, Category = "Material") MaterialAssetReference specularProfile;
    ROCKS_PROPERTY(Edit, Category = "Material", DisplayName = "Sub-Surface Type")
    SubsurfaceType subSurfaceType = SubsurfaceType::Diffusion;
};

} // namespace rocks::material
