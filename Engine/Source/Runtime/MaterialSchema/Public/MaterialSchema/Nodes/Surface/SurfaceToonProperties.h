#pragma once

#include <MaterialSchema/MaterialAssetReference.h>
#include <Meta/Annotations.h>

// Surface Toon 노드의 속성이다(Docs/Design/MaterialSystem 19.6·19.13절, UE
// UMaterialExpressionSubstrateToonBSDF — RE/Public/Materials/MaterialExpressionSubstrate.h).
// 이름·기본값은 UE와 같다(b 접두를 떼고 camelCase).
namespace rocks::material {

ROCKS_STRUCT()
struct SurfaceToonProperties {
    ROCKS_GENERATED_BODY()

    // toon profile 에셋(ToonProfile — 역할 ToonProfile, 비면 기본 profile, ToonShading 4절).
    ROCKS_PROPERTY(Edit, Category = "Material") MaterialAssetReference toonProfile;
};

} // namespace rocks::material
