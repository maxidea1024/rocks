#pragma once

#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <MaterialSchema/MaterialAssetReference.h>
#include <MaterialSchema/Nodes/Parameters/ParameterChannelNames.h>
#include <MaterialSchema/Nodes/Texture/TextureNodeEnums.h>
#include <Meta/Annotations.h>

// AAMasked Param2D 노드의 속성이다(Docs/Design/MaterialSystem 19.6·19.13절, UE
// UMaterialExpressionAntialiasedTextureMask —
// RE/Public/Materials/MaterialExpressionAntialiasedTextureMask.h). 이름·기본값은 UE와 같다(b 접두를
// 떼고 camelCase).
namespace rocks::material {

ROCKS_STRUCT()
struct AntialiasedTextureMaskProperties {
    ROCKS_GENERATED_BODY()

    explicit AntialiasedTextureMaskProperties(Allocator& allocator) noexcept
        : channelNames(allocator) {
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
    ROCKS_PROPERTY(Edit, Category = "Texture Sample Parameter") Name parameterName;
    ROCKS_PROPERTY() Guid parameterId {};
    // 함수 안에서 호출 위치마다가 아니라 전역 scope 하나다(Docs/Design/MaterialSystem 9.2절 MD5
    // "공유" 표시 — 6.12절 MS2e2).
    ROCKS_PROPERTY(Edit, Category = "Texture Sample Parameter",
                   Help = "Shares one value across all call sites of the containing function.")
    bool shared = false;
    ROCKS_PROPERTY(Edit, Category = "Texture Sample Parameter") Name group;
    ROCKS_PROPERTY(Edit, Category = "Texture Sample Parameter") int32 sortPriority = 32;
    ROCKS_PROPERTY(Edit, Category = "Antialiased Texture Mask", Min = 0.0, Max = 1.0)
    float threshold = 0.5f;
    ROCKS_PROPERTY(Edit, Category = "Antialiased Texture Mask")
    TextureColorChannel channel = TextureColorChannel::Alpha;
};

} // namespace rocks::material
