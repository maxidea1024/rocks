#include <MaterialCook/MaterialLayerNodePlace.h>

namespace rocks {

MaterialLayerNodePlace FindMaterialLayerNode(const nodegraph::GraphDocument& document,
                                             const NamePool& names) noexcept {
    // pool에 없는 이름의 노드는 문서에도 없다.
    const auto attributeLayers = names.TryFind(AttributeLayersNodeTypeName);
    const auto layerStack = names.TryFind(LayerStackNodeTypeName);
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            const bool isStack = layerStack && node.type == layerStack.Value();
            if (isStack || (attributeLayers && node.type == attributeLayers.Value())) {
                return {.graph = &graph, .node = &node, .isStack = isStack};
            }
        }
    }

    return {};
}

} // namespace rocks
