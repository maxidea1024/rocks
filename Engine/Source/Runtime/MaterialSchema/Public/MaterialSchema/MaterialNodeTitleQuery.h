#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>

namespace rocks::nodegraph {

class GraphReadView;
class NodePropertyReader;

} // namespace rocks::nodegraph

namespace rocks::material {

// 노드 제목 hook(MaterialNodeDefinition::title)에 주는 값이다(Docs/Design/MaterialEditor 13.6절
// MED76·MED77).
struct MaterialNodeTitleQuery {
    // 노드가 든 문서다(다른 노드의 이름을 보이는 노드가 읽는다).
    const nodegraph::GraphReadView& view;
    nodegraph::NodePropertyReader& properties;
    // 노드 종류의 메뉴 이름이다.
    StringView menuName;
    Allocator& allocator;
};

} // namespace rocks::material
