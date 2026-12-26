#pragma once

#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/InstancedStruct.h>
#include <Object/Object.h>

namespace rocks::editor {

// 그래프 노드 하나의 대리 객체다(Docs/Design/MaterialEditor 7장 MED19·MED20 — UE가
// UMaterialExpression을 Details에 넣는 자리). Rocks 노드의 속성은 객체가 아니라 Record 바이트라서,
// GraphNodeEditing이 노드마다 이 객체를 만들어 속성 struct 값과 설명의 사본을 담고 Inspector에
// 넘긴다. 고친 값은 GraphNodeEditing이 그래프 명령으로 문서에 쓴다. 저장하지 않는다.
//
// 주석 상자도 이 객체로 보인다(NodeGraph 11.4.12절 GD-V100): properties가 CommentBox다.
//
// 분류: 올린 속성 멤버는 자기 분류에 서고, 설명은 그 뒤 "Node" 분류다(7.4절). 형이 다른 노드를
// 함께 고르면 Inspector가 설명만 보인다(담긴 형이 다르면 올린 행이 없다).
ROCKS_CLASS()
class GraphNodeObject final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit GraphNodeObject(Allocator& allocator) noexcept : description(allocator) {
    }

    // 노드 종류의 속성 struct 값이다(NodeTypeDescriptor::propertiesStruct). 속성이 없는 종류이거나
    // 읽지 못한 Record면 비어 있다.
    ROCKS_PROPERTY(Edit, Category = "Node", FlattenStruct) InstancedStruct<> properties;
    // 노드 종류 이름이다(주석은 빈 이름). 보이지 않는다. 종류마다 보일 필드가 다른 도메인의 배치와
    // 값 칸이 읽는다(FieldHandle::ReadTarget).
    ROCKS_PROPERTY() Name nodeType;
    // 설명 행을 보이는지다. 주석은 설명이 없다(글이 자기 속성이다).
    ROCKS_PROPERTY() bool hasDescription = true;
    // 노드 설명이다(NodeLayout::bubble — UE UMaterialExpression::Desc).
    ROCKS_PROPERTY(Edit, Category = "Node", MultiLine, ShowIf = "hasDescription",
                   Help = "A note shown above the node in the graph.")
    String description;
};

} // namespace rocks::editor
