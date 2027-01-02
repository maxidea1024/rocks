#include "../Graph/PlantNodeWorks.h"

#include <Core/Move.h>
#include <PlantGraph/Subgraph/PlantGraphPinSettings.generated.h>
#include <PlantGraph/Subgraph/PlantSubgraphSettings.generated.h>
#include <PlantGraphTools/Subgraph/PlantSubgraphRecord.h>

// Subgraph에 쓰는 노드의 설정을 읽고 쓴다(Docs/Design/Foliage 21.10절).
namespace rocks::plant {

Result<void> LoadPlantSubgraph(ObjectRegistry& objects, const ObjectAccessContext& access,
                               const nodegraph::GraphNode& node,
                               PlantSubgraphSettings& out) noexcept {
    return LoadPlantSettings({.allocator = out.inputs.GetAllocator(),
                              .objects = objects,
                              .access = access,
                              .record = node.properties.bytes.View()},
                             out);
}

Result<void> LoadPlantGraphPin(ObjectRegistry& objects, const ObjectAccessContext& access,
                               const nodegraph::GraphNode& node,
                               PlantGraphPinSettings& out) noexcept {
    return LoadPlantSettings({.allocator = out.name.GetAllocator(),
                              .objects = objects,
                              .access = access,
                              .record = node.properties.bytes.View()},
                             out);
}

Result<void> SavePlantSubgraph(ObjectRegistry& objects, const ObjectAccessContext& access,
                               const PlantSubgraphSettings& settings, Array<uint8>& out) noexcept {
    auto lease = objects.Types().AcquireValueType(GeneratedType<PlantSubgraphSettings>::Id(),
                                                  TypeKind::Struct);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    auto saved = SaveStructRecord(out.GetAllocator(), objects, access, lease.Value(), &settings);
    if (!saved) {
        return Result<void>::Failure(saved.Error());
    }

    out = Move(saved.Value());
    return Result<void>::Success();
}

} // namespace rocks::plant
