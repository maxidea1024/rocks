#pragma once

#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks {

// 레이어 노드의 종류다. 머티리얼은 둘 가운데 하나만, 하나만 가질 수 있다.
inline constexpr StringView AttributeLayersNodeTypeName = "Material.AttributeLayers";
inline constexpr StringView LayerStackNodeTypeName = "Material.LayerStack";

// 머티리얼의 레이어 노드가 있는 곳이다. 없으면 둘 다 null이다. 문서가 바뀌기 전까지만 쓴다.
struct MaterialLayerNodePlace {
    const nodegraph::Graph* graph = nullptr;
    const nodegraph::GraphNode* node = nullptr;
    // Layer Stack 노드다. 고를 수 있는 함수가 노드의 목록으로 정해진다.
    bool isStack = false;
};

// document의 레이어 노드를 찾는다. 번역이 거절하는 문서(레이어 노드가 여럿)에서는 처음 만나는
// 것이다. 쿠킹과 편집 화면이 같은 노드를 보게 하는 하나뿐인 규칙이다. names는 문서 Name이 속한
// pool이다.
//
// 사용 예:
//   const MaterialLayerNodePlace place = FindMaterialLayerNode(material.graph, *registry.Names());
//   if (place.node != nullptr) { ... place.graph->id, place.node->id ... }
ROCKS_MATERIALCOOK_API MaterialLayerNodePlace
FindMaterialLayerNode(const nodegraph::GraphDocument& document, const NamePool& names) noexcept;

} // namespace rocks
