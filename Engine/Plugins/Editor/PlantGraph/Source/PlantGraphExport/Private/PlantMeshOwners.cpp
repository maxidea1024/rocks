#include "PlantMeshOwners.h"

#include "PlantAssetAccess.h"

#include <AssetDatabase/AssetIndex.h>
#include <PlantGraph/PlantGraph.generated.h>
#include <PlantGraph/PlantGraphInstance.generated.h>

namespace rocks::plant {

namespace {

// 노드가 지워졌는지는 그래프만 안다.
bool HasNode(const nodegraph::GraphDocument& document, const Guid& id) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.id == id) {
                return true;
            }
        }
    }

    return false;
}

const PlantExportRecord* FindMeshRecord(const Array<PlantExportRecord>& records, AssetId owner,
                                        AssetId mesh) noexcept {
    for (const PlantExportRecord& record : records) {
        if (record.graph == owner.value && record.mesh.asset == mesh) {
            return &record;
        }
    }

    return nullptr;
}

} // namespace

Result<void> FindOtherPlantOwner(AssetService& service, AssetId mesh, AssetId self,
                                 String& path) noexcept {
    path.Clear();
    Array<const AssetIndexEntry*> users(path.GetAllocator());
    if (auto listed = service.Index().Referencers(mesh, AllDependencyKinds, users); !listed) {
        return listed;
    }

    EditorPackageSet& packages = service.Packages();
    for (const AssetIndexEntry* const user : users) {
        const bool isInstance = user->type == GeneratedType<PlantGraphInstance>::Id();
        if (user->id == self || (!isInstance && user->type != GeneratedType<PlantGraph>::Id())) {
            continue;
        }

        auto package = packages.Open(user->id);
        auto object = package
                          ? packages.Registry().FindChild(packages.Access(), package.Value(), "")
                          : Move(package);
        bool isOwner = false;
        auto read = object ? Result<void>::Success() : Result<void>::Failure(object.Error());
        if (read && isInstance) {
            read = ReadPlantAsset<PlantGraphInstance>(
                packages.Registry(), packages.Access(), object.Value(),
                [&](const PlantGraphInstance& instance) noexcept {
                    isOwner = FindMeshRecord(instance.exports, user->id, mesh) != nullptr;
                    return Result<void>::Success();
                });
        } else if (read) {
            read = ReadPlantAsset<PlantGraph>(
                packages.Registry(), packages.Access(), object.Value(),
                [&](const PlantGraph& graph) noexcept {
                    const PlantExportRecord* const record =
                        FindMeshRecord(graph.exports, user->id, mesh);
                    isOwner = record != nullptr && HasNode(graph.document, record->node);
                    return Result<void>::Success();
                });
        }

        // 읽을 수 없는 그래프는 아무것도 막지 않는다.
        if (!read && read.Error() == ErrorCode::OutOfMemory) {
            return read;
        }

        if (isOwner) {
            return path.TryAssign(user->path.View());
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::plant
