#include "../Graph/PlantGraphOpener.h"
#include "../Graph/PlantNodeWorks.h"

#include <PlantGraph/Nodes/PlantBarkSheetSettings.generated.h>
#include <PlantGraphTools/Export/PlantBarkSheetNodes.h>

namespace rocks::plant {

namespace {

const nodegraph::GraphNode* FindBarkNode(const nodegraph::Graph& graph, const Guid& id) noexcept {
    for (const nodegraph::GraphNode& node : graph.nodes) {
        if (node.id == id) {
            return &node;
        }
    }

    return nullptr;
}

// node의 pin에 이은 것을 계산에 쓰는지다.
bool IsBarkPinOpen(const PlantGraphCatalog& catalog, const nodegraph::GraphNode& node,
                   uint32 openPins, Name pin) noexcept {
    const PlantNodeType* const type = catalog.Find(node.type);
    if (type == nullptr) {
        // 재경유다.
        return true;
    }

    for (uint32 index = 0; index < type->inputs.Size(); ++index) {
        if (catalog.InputKey(node.type, index) == pin) {
            return (openPins >> index & 1) != 0;
        }
    }

    return false;
}

} // namespace

Result<void> ListPlantBarkSheets(const PlantGraphNodeRegistry& nodes, ObjectRegistry& objects,
                                 const ObjectAccessContext& access,
                                 const nodegraph::GraphDocument& document, const Guid& target,
                                 Array<PlantBarkSheetNode>& out) noexcept {
    Allocator& allocator = out.GetAllocator();
    const nodegraph::Graph* main = nullptr;
    for (const nodegraph::Graph& graph : document.graphs) {
        main = graph.id == document.mainGraph ? &graph : main;
    }

    if (main == nullptr || document.domain != nodes.Catalog().Domain()) {
        return Result<void>::Success();
    }

    Array<PlantGraphProblem> problems(allocator);
    PlantGraphOpener opener(allocator, nodes, document, *main);
    if (auto opened = opener.Run({&target, 1}, problems); !opened) {
        return opened.Error() == ErrorCode::OutOfMemory ? Move(opened) : Result<void>::Success();
    }

    const nodegraph::Graph& graph = opener.Opened();
    Array<Guid> reached(allocator);
    if (auto added = reached.TryAppend(opener.Targets()); !added) {
        return added;
    }

    for (usize at = 0; at < reached.Size(); ++at) {
        const nodegraph::GraphNode* const node = FindBarkNode(graph, reached[at]);
        if (node == nullptr) {
            continue;
        }

        const PlantNodeType* const type = nodes.Catalog().Find(node->type);
        if (type != nullptr && type->type == PlantBarkSheetNodeType) {
            PlantBarkSheetNode found(allocator);
            found.node = node->id;
            const PlantSettingsSource source{.allocator = allocator,
                                             .objects = objects,
                                             .access = access,
                                             .record = node->properties.bytes.View()};
            if (auto loaded = LoadPlantSettings(source, found.settings); !loaded) {
                if (loaded.Error() == ErrorCode::OutOfMemory) {
                    return loaded;
                }

                found.error = loaded.Error();
            }

            if (auto added = out.TryPushBack(Move(found)); !added) {
                return added;
            }
        }

        uint32 openPins = 0;
        if (type != nullptr) {
            auto open = nodes.Catalog().OpenInputs(allocator, *node);
            if (!open) {
                return Result<void>::Failure(open.Error());
            }

            openPins = open.Value();
        }

        for (const nodegraph::GraphEdge& edge : graph.edges) {
            if (edge.toNode != node->id || reached.Contains(edge.fromNode) ||
                !IsBarkPinOpen(nodes.Catalog(), *node, openPins, edge.toPin)) {
                continue;
            }

            if (auto added = reached.TryPushBack(edge.fromNode); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::plant
