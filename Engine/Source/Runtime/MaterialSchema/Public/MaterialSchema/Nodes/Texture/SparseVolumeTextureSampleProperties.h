#pragma once

#include <MaterialSchema/MaterialAssetReference.h>
#include <MaterialSchema/Nodes/Texture/TextureNodeEnums.h>
#include <Meta/Annotations.h>

// Sparse Volume Texture Sample 노드의 속성이다(Docs/Design/MaterialSystem 19.6·19.13절, UE
// UMaterialExpressionSparseVolumeTextureSample —
// RE/Public/Materials/MaterialExpressionSparseVolumeTextureSample.h). 이름·기본값은 UE와 같다(b
// 접두를 떼고 camelCase).
namespace rocks::material {

ROCKS_STRUCT()
struct SparseVolumeTextureSampleProperties {
    ROCKS_GENERATED_BODY()

    // TODO(MPQ-SparseVolumeTexture): 대상 에셋 클래스가 생기면 그 클래스로 검사한다(19.4.3절).
    // 기대 클래스는 SparseVolumeTexture다(19.4.3절).
    ROCKS_PROPERTY(Edit, Category = "Sparse Volume Texture")
    MaterialAssetReference sparseVolumeTexture;
    ROCKS_PROPERTY(Edit, Category = "Texture Sample", DisplayName = "MipValueMode")
    TextureMipValueMode mipValueMode = TextureMipValueMode::None;
    ROCKS_PROPERTY(Edit, Category = "Texture Sample")
    SamplerSourceMode samplerSource = SamplerSourceMode::FromTextureAsset;
    ROCKS_PROPERTY(Edit, Category = "Texture Sample",
                   EnableIf = "mipValueMode == TextureMipValueMode::MipLevel || mipValueMode == "
                              "TextureMipValueMode::MipBias")
    int32 constMipValue {};
};

} // namespace rocks::material
