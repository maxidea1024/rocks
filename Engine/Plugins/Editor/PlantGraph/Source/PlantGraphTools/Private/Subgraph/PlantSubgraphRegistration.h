#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <NodeGraph/NodeTypeDescriptor.h>

// Subgraph에 쓰는 세 노드의 서술이다(Docs/Design/Foliage 21.10절). PlantGraphCatalog가 등록한다.
namespace rocks::plant {

struct PlantSubgraphNodeInfo {
    StringView type;
    nodegraph::NodeMenuInfo menu;
    const TypeSchema& (*settings)() noexcept = nullptr;
    nodegraph::DynamicPinsFn pins = nullptr;
};

// Graph Input, Graph Output, Subgraph의 차례다. 정적 data다.
Span<const PlantSubgraphNodeInfo> PlantSubgraphNodes() noexcept;

} // namespace rocks::plant
