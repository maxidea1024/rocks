#pragma once

#include <Base/Guid.h>
#include <Core/Text/Name.h>
#include <MaterialSchema/MaterialAssetReference.h>
#include <MaterialSchema/Nodes/Vectors/VectorsNodeEnums.h>
#include <MaterialSchema/Nodes/VirtualTexture/VirtualTextureNodeEnums.h>
#include <Meta/Annotations.h>

// Runtime Virtual Texture Sample Parameter 노드의 속성이다(Docs/Design/MaterialSystem 19.6·19.13절,
// UE UMaterialExpressionRuntimeVirtualTextureSampleParameter —
// RE/Public/Materials/MaterialExpressionRuntimeVirtualTextureSampleParameter.h). 이름·기본값은 UE와
// 같다(b 접두를 떼고 camelCase).
namespace rocks::material {

ROCKS_STRUCT()
struct RuntimeVirtualTextureSampleParameterProperties {
    ROCKS_GENERATED_BODY()

    // TODO(MPQ-VirtualTexture): 대상 에셋 클래스가 생기면 그 클래스로 검사한다(19.4.3절).
    // 기대 클래스는 RuntimeVirtualTexture다(19.4.3절).
    ROCKS_PROPERTY(Edit, Category = "Virtual Texture") MaterialAssetReference virtualTexture;
    ROCKS_PROPERTY(Edit, Category = "Virtual Texture", DisplayName = "Virtual texture content")
    RuntimeVirtualTextureMaterialType materialType = RuntimeVirtualTextureMaterialType::BaseColor;
    ROCKS_PROPERTY(Edit, Category = "Virtual Texture", DisplayName = "Enable packed page table")
    bool singlePhysicalSpace = true;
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
