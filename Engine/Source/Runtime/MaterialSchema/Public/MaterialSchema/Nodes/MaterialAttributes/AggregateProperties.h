#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <MaterialSchema/MaterialAssetReference.h>
#include <MaterialSchema/Nodes/MaterialAttributes/MaterialAttributesNodeEnums.h>
#include <Meta/Annotations.h>

// Aggregate 노드의 속성이다(Docs/Design/MaterialSystem 19.6·19.13절, UE
// UMaterialExpressionAggregate — RE/Public/Materials/MaterialExpressionAggregate.h). 이름·기본값은
// UE와 같다(b 접두를 떼고 camelCase).
namespace rocks::material {

ROCKS_STRUCT()
struct AggregateProperties {
    ROCKS_GENERATED_BODY()

    explicit AggregateProperties(Allocator& allocator) noexcept : attributeNames(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Material Aggregate")
    AggregateKind kind = AggregateKind::MaterialAttributes;
    // 사용자 aggregate 에셋(MaterialAggregate — 참조 선언 역할 Aggregate, 19.4.3절·6.12절 개정
    // 88)이다. kind가 UserDefined일 때만 번역이 읽는다.
    ROCKS_PROPERTY(Edit, Category = "Material Aggregate",
                   EnableIf = "kind == AggregateKind::UserDefined")
    MaterialAssetReference userAggregate;
    ROCKS_PROPERTY(Edit, Category = "Material Aggregate", DisplayName = "Attributes")
    Array<Name> attributeNames;
};

} // namespace rocks::material
