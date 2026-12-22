#pragma once

#include <Base/Guid.h>
#include <Core/Text/Name.h>
#include <MaterialSchema/MaterialAssetReference.h>
#include <Meta/Annotations.h>

// Param Tex Object 노드의 속성이다(Docs/Design/MaterialSystem 19.6·19.13절, UE
// UMaterialExpressionSparseVolumeTextureObjectParameter —
// RE/Public/Materials/MaterialExpressionSparseVolumeTextureObject.h). 이름·기본값은 UE와 같다(b
// 접두를 떼고 camelCase).
namespace rocks::material {

ROCKS_STRUCT()
struct SparseVolumeTextureObjectParameterProperties {
    ROCKS_GENERATED_BODY()

    // 기대 클래스는 SparseVolumeTexture(파생 포함)다. 다른 클래스는 번역이 없는 에셋으로
    // 진단한다(6.14절 6항).
    ROCKS_PROPERTY(Edit, Category = "Sparse Volume Texture")
    MaterialAssetReference sparseVolumeTexture;
    ROCKS_PROPERTY(Edit, Category = "Material Parameter") Name parameterName;
    ROCKS_PROPERTY() Guid parameterId {};
    // 함수 안에서 호출 위치마다가 아니라 전역 scope 하나다(Docs/Design/MaterialSystem 9.2절 MD5
    // "공유" 표시 — 6.12절 MS2e2).
    ROCKS_PROPERTY(Edit, Category = "Material Parameter",
                   Help = "Shares one value across all call sites of the containing function.")
    bool shared = false;
    ROCKS_PROPERTY(Edit, Category = "Material Parameter") Name group;
    ROCKS_PROPERTY(Edit, Category = "Material Parameter") int32 sortPriority = 32;
};

} // namespace rocks::material
