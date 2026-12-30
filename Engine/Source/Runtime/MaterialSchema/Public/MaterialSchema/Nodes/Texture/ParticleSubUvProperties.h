#pragma once

#include <Core/Memory/Allocator.h>
#include <MaterialSchema/MaterialAssetReference.h>
#include <MaterialSchema/Nodes/Parameters/ParameterChannelNames.h>
#include <MaterialSchema/Nodes/Texture/TextureNodeEnums.h>
#include <Meta/Annotations.h>

// Particle SubUV 노드의 속성이다(Docs/Design/MaterialSystem 19.6·19.13절, UE
// UMaterialExpressionParticleSubUV — RE/Public/Materials/MaterialExpressionParticleSubUV.h).
// 이름·기본값은 UE와 같다(b 접두를 떼고 camelCase).
namespace rocks::material {

ROCKS_STRUCT()
struct ParticleSubUvProperties {
    ROCKS_GENERATED_BODY()

    explicit ParticleSubUvProperties(Allocator& allocator) noexcept : channelNames(allocator) {
    }

    // 기대 클래스는 Texture다(19.4.3절).
    ROCKS_PROPERTY(Edit, Category = "Texture Base") MaterialAssetReference texture;
    ROCKS_PROPERTY(Edit, Category = "Texture Base") SamplerType samplerType = SamplerType::Color;
    ROCKS_PROPERTY(Edit, Category = "Texture Base") bool isDefaultMeshpaintTexture = false;
    ROCKS_PROPERTY(Edit, Category = "Texture Sample", DisplayName = "MipValueMode")
    TextureMipValueMode mipValueMode = TextureMipValueMode::None;
    ROCKS_PROPERTY(Edit, Category = "Texture Sample")
    SamplerSourceMode samplerSource = SamplerSourceMode::FromTextureAsset;
    ROCKS_PROPERTY(Edit, Category = "Texture Sample")
    TextureGatherMode gatherMode = TextureGatherMode::None;
    ROCKS_PROPERTY(Edit, Category = "Texture Sample") bool automaticViewMipBias = true;
    ROCKS_PROPERTY(Edit, Category = "Parameter Customization") ParameterChannelNames channelNames;
    ROCKS_PROPERTY(Edit, Category = "Texture Sample") uint8 constCoordinate = 0;
    ROCKS_PROPERTY(Edit, Category = "Texture Sample",
                   EnableIf = "mipValueMode == TextureMipValueMode::MipLevel || mipValueMode == "
                              "TextureMipValueMode::MipBias")
    int32 constMipValue = -1;
    ROCKS_PROPERTY(Edit, Category = "Particle Sub UV") bool blend = true;
};

} // namespace rocks::material
