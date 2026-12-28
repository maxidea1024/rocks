#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <EditorBackend/GraphEditing/GraphNodeDescriptionEdit.h>
#include <EditorBackend/GraphEditing/GraphNodePlace.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks::editor {

// 대리 편집이 바꿀 노드 하나와 문서에 쓸 속성 Record다. 바꾸기 전 속성은 view의 노드에 있다.
struct GraphNodePropertyEdit {
    explicit GraphNodePropertyEdit(Allocator& allocator) noexcept : properties(allocator) {
    }

    GraphNodePlace place;
    Array<uint8> properties;
};

// 편집 하나가 쓸 노드들과 함께 실행할 명령이다(Docs/Design/NodeGraph 11.4.13절 GD-V110). 처리기
// 호출 동안만 유효하다.
struct GraphNodePropertyChange {
    // 바꾸기 전 문서다.
    const nodegraph::GraphReadView& view;
    // 처리기가 properties를 고칠 수 있다(같은 schema의 Record). 보이지 않는 노드를 뒤에 더하면 같은
    // 편집으로 함께 쓴다(이미 있는 노드를 또 더하지 않는다).
    Array<GraphNodePropertyEdit>& nodes;
    // 설명이 바뀔 노드다. 처리기가 뒤에 더할 수 있다(있는 것은 고치지 않는다).
    Array<GraphNodeDescriptionEdit>& descriptions;
    // 속성을 쓰기 전과 쓴 뒤에 실행할 명령이다. 사라질 핀의 간선은 before에서 끊고, 새 핀의 간선은
    // after에서 잇는다.
    nodegraph::GraphCommandList& before;
    nodegraph::GraphCommandList& after;
};

} // namespace rocks::editor
