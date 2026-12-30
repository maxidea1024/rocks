#pragma once

#include <Base/Guid.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <MaterialSchema/Nodes/Parameters/ParameterChannelNames.h>
#include <MaterialSchema/Nodes/Parameters/ParametersNodeEnums.h>
#include <Meta/Annotations.h>

// Channel Mask Parameter 노드의 속성이다(Docs/Design/MaterialSystem 19.6·19.13절, UE
// UMaterialExpressionChannelMaskParameter —
// RE/Public/Materials/MaterialExpressionChannelMaskParameter.h). 이름·기본값은 UE와 같다(b 접두를
// 떼고 camelCase).
namespace rocks::material {

ROCKS_STRUCT()
struct ChannelMaskParameterProperties {
    ROCKS_GENERATED_BODY()

    explicit ChannelMaskParameterProperties(Allocator& allocator) noexcept
        : channelNames(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Parameter") Name parameterName;
    ROCKS_PROPERTY() Guid parameterId {};
    // 함수 안에서 호출 위치마다가 아니라 전역 scope 하나다(Docs/Design/MaterialSystem 9.2절 MD5
    // "공유" 표시 — 6.12절 MS2e2).
    ROCKS_PROPERTY(Edit, Category = "Parameter",
                   Help = "Shares one value across all call sites of the containing function.")
    bool shared = false;
    ROCKS_PROPERTY(Edit, Category = "Parameter") Name group;
    ROCKS_PROPERTY(Edit, Category = "Parameter") int32 sortPriority = 32;
    ROCKS_PROPERTY(Edit, Category = "Vector Parameter")
    LinearColor defaultValue = LinearColor(1.0f, 0.0f, 0.0f, 0.0f);
    ROCKS_PROPERTY(Edit, Category = "Custom Primitive Data") bool useCustomPrimitiveData = false;
    ROCKS_PROPERTY(Edit, Category = "Custom Primitive Data", Min = 0) uint8 primitiveDataIndex = 0;
    ROCKS_PROPERTY(Edit, Category = "Parameter Customization") ParameterChannelNames channelNames;
    ROCKS_PROPERTY(Edit, Category = "Channel Mask Parameter")
    ChannelMaskParameterColor maskChannel = ChannelMaskParameterColor::Red;
};

} // namespace rocks::material
