#include <MaterialCook/MaterialOutputNode.h>
#include <MaterialSchema/MaterialGraphTypes.h>

namespace rocks {

bool HasMaterialOutput(const nodegraph::GraphDocument& document, const NamePool& names) noexcept {
    auto domain = names.TryFind(material::MaterialDomainName);
    auto output = names.TryFind(material::MaterialOutputNodeTypeName);
    if (!domain || !output || !(document.domain == domain.Value())) {
        return false;
    }

    for (const nodegraph::Graph& graph : document.graphs) {
        if (graph.id != document.mainGraph) {
            continue;
        }

        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.type == output.Value()) {
                return true;
            }
        }
    }

    return false;
}

} // namespace rocks
