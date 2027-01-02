#include "../Graph/PlantNodeWorks.h"

#include <PlantGraph/Nodes/PlantExportSettings.generated.h>
#include <PlantGraphTools/Export/PlantExportNodes.h>

namespace rocks::plant {

Result<void> ListPlantExports(const PlantGraphNodeRegistry& nodes, ObjectRegistry& objects,
                              const ObjectAccessContext& access,
                              const nodegraph::GraphDocument& document,
                              Array<PlantExportNode>& out) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            const PlantNodeType* const type = nodes.Catalog().Find(node.type);
            if (type == nullptr || type->type != PlantExportNodeType) {
                continue;
            }

            PlantExportNode found(out.GetAllocator());
            found.node = node.id;
            const PlantSettingsSource source{.allocator = out.GetAllocator(),
                                             .objects = objects,
                                             .access = access,
                                             .record = node.properties.bytes.View()};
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
    }

    return Result<void>::Success();
}

} // namespace rocks::plant
