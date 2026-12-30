#include <Material/MaterialUnknownNodes.h>
#include <NodeGraph/NodeTypeRegistry.h>

// 등록되지 않은 종류의 노드 찾기다(Docs/Design/Terrain 14.6.1절).
namespace rocks {

Result<MaterialUnknownNodes>
FindUnknownMaterialNodes(const material::MaterialNodeSnapshot& nodes, NamePool& names,
                         const nodegraph::GraphDocument& document) noexcept {
    MaterialUnknownNodes out;
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.type.IsValid()) {
                auto type = names.Acquire(node.type);
                if (!type) {
                    return Result<MaterialUnknownNodes>::Failure(type.Error());
                }

                const StringView text = type.Value().View();
                if (text.StartsWith(nodegraph::CommonNodeTypePrefix) ||
                    nodes.Find(text) != nullptr) {
                    continue;
                }
            }

            if (out.count == 0) {
                out.node = node.id;
                out.type = node.type;
            }

            ++out.count;
        }
    }

    return Result<MaterialUnknownNodes>::Success(out);
}

} // namespace rocks
