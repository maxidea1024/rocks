#pragma once

#include <Base/Compiler.h>
#include <Core/Math/Vector4.h>
#include <Core/Text/Name.h>
#include <MaterialSchema/MaterialAggregateAttributeType.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>

// 사용자 aggregate 칸 하나다(Docs/Design/MaterialSystem 6.12절 개정 88, UE
// FMaterialAggregateAttribute — RE/Public/Materials/MaterialAggregate.h:52–78). 이름·기본값은 UE와
// 같다. 번역만 읽는 값이라 MaterialAggregate가 EditorOnly 필드로 담는다.
//
// 사용 예(owner Borrow 안 — StructRefArray 규칙):
//   auto index = registry.AddElement(access, owner, pointer->attributes);
//   MaterialAggregateAttribute& roughness = pointer->attributes[index.Value()];
//   roughness.name = names.Acquire("Roughness").Value();
//   roughness.type = material::MaterialAggregateAttributeType::Float1;
//   roughness.defaultValue = Vec4{0.5f, 0.0f, 0.0f, 0.0f};
//   // 중첩 aggregate는 registry.SetElementReference(…, roughness.aggregate, nested)로 쓴다.
namespace rocks {

class MaterialAggregate;

ROCKS_STRUCT()
struct MaterialAggregateAttribute {
    ROCKS_GENERATED_BODY()

    // 칸 이름이다(Aggregate 노드 핀 이름과 같다 — 대소문자 구분, aggregate 안에서 유일).
    ROCKS_PROPERTY(Edit, Category = "Material Aggregate Attribute") Name name;
    ROCKS_PROPERTY(Edit, Category = "Material Aggregate Attribute")
    material::MaterialAggregateAttributeType type =
        material::MaterialAggregateAttributeType::Float4;
    // 중첩 aggregate다(type이 Aggregate일 때만 읽는다 — 순환은 번역 오류).
    ROCKS_PROPERTY(Edit, Category = "Material Aggregate Attribute",
                   ShowIf = "type == MaterialAggregateAttributeType::Aggregate")
    ObjectRef<MaterialAggregate> aggregate;
    // 칸 기본값이다(수 칸은 앞 성분 — Bool은 0이 아니면 참, UInt는 0쪽으로 자른 값).
    ROCKS_PROPERTY(Edit, Category = "Material Aggregate Attribute") Vec4 defaultValue {};
};

} // namespace rocks
