#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <EditorBackend/GraphEditing/GraphNodePlace.h>

namespace rocks::editor {

// 대리 편집이 바꿀 노드 하나와 문서에 쓸 설명이다(빈 글이면 설명을 지운다).
struct GraphNodeDescriptionEdit {
    explicit GraphNodeDescriptionEdit(Allocator& allocator) noexcept : description(allocator) {
    }

    GraphNodePlace place;
    String description;
};

} // namespace rocks::editor
