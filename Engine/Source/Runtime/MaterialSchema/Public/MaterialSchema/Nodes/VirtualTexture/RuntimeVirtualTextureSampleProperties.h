#pragma once

#include <MaterialSchema/MaterialAssetReference.h>
#include <MaterialSchema/Nodes/Vectors/VectorsNodeEnums.h>
#include <MaterialSchema/Nodes/VirtualTexture/VirtualTextureNodeEnums.h>
#include <Meta/Annotations.h>
#include <RenderData/VirtualTextureEnums.h>

// Runtime Virtual Texture Sample 노드의 속성이다(Docs/Design/MaterialSystem 19.6·19.13절, UE
// UMaterialExpressionRuntimeVirtualTextureSample —
// RE/Public/Materials/MaterialExpressionRuntimeVirtualTextureSample.h). 이름·기본값은 UE와 같다(b
// 접두를 떼고 camelCase).
namespace rocks::material {

ROCKS_STRUCT()
struct RuntimeVirtualTextureSampleProperties {
    ROCKS_GENERATED_BODY()

    // 기대 클래스는 RuntimeVirtualTexture다(19.4.3절).
    ROCKS_PROPERTY(Edit, Category = "Virtual Texture") MaterialAssetReference virtualTexture;
    ROCKS_PROPERTY(Edit, Category = "Virtual Texture", DisplayName = "Virtual texture content")
    VirtualTextureContent materialType = VirtualTextureContent::BaseColor;
    ROCKS_PROPERTY(Edit, Category = "Virtual Texture", DisplayName = "Enable adaptive page table")
    bool adaptive = false;
    ROCKS_PROPERTY(Edit, Category = "UV Coordinates")
    PositionOrigin worldPositionOriginType = PositionOrigin::Absolute;
    ROCKS_PROPERTY(Edit, Category = "Texture Sample")
    RuntimeVirtualTextureAddressMode textureAddressMode = RuntimeVirtualTextureAddressMode::Clamp;
    ROCKS_PROPERTY(Edit, Category = "Texture Sample")
    RuntimeVirtualTextureMipValueMode mipValueMode = RuntimeVirtualTextureMipValueMode::None;
    ROCKS_PROPERTY(Edit, Category = "Texture Sample",
                   EnableIf = "mipValueMode == RuntimeVirtualTextureMipValueMode::MipLevel")
    bool enableFeedback = true;
};

} // namespace rocks::material
