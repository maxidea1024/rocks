#pragma once

#include <MaterialSchema/MaterialAssetReference.h>
#include <Meta/Annotations.h>

// Surface Eye 노드의 속성이다(Docs/Design/MaterialSystem 19.6·19.13절, UE
// UMaterialExpressionSubstrateEyeBSDF — RE/Public/Materials/MaterialExpressionSubstrate.h).
// 이름·기본값은 UE와 같다(b 접두를 떼고 camelCase).
namespace rocks::material {

ROCKS_STRUCT()
struct SurfaceEyeProperties {
    ROCKS_GENERATED_BODY()

    // subsurface profile 에셋(SubsurfaceProfile — 역할 SubsurfaceProfile, 비면 기본 profile,
    // Renderer 32.6.5절).
    ROCKS_PROPERTY(Edit, Category = "Material") MaterialAssetReference subsurfaceProfile;
};

} // namespace rocks::material
