#include <AssetNugget/NuggetKey.h>
#include <Core/Text/NamePool.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <MeshTools/StaticMeshBakeShapeKey.h>
#include <MeshTools/StaticMeshLodAdjustment.h>
#include <Object/ObjectRegistry.h>

#include "MeshBuildSettingsKey.h"
#include "MeshCookCommon.h"
#include "StaticMeshLodInputs.h"

// 정적 메시 굽기 모양 키(Docs/Design/Ignis 14.9.10절).
namespace rocks {

Result<ContentHash>
ComputeStaticMeshBakeShapeKey(ObjectRegistry& registry, const ObjectAccessContext& access,
                              const StaticMesh& mesh,
                              const StaticMeshLodAdjustment& adjustment) noexcept {
    NamePool* names = registry.Names();
    if (names == nullptr) {
        return Result<ContentHash>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = mesh.sourceLods.GetAllocator();
    Array<mesh_cook::LodInput> inputs(allocator);
    if (auto selected = mesh_cook::SelectLodInputs(mesh, Name(), adjustment, inputs, nullptr);
        !selected) {
        return Result<ContentHash>::Failure(selected.Error());
    }

    NuggetKeyWriter writer;
    writer.WriteI64(mesh.lightMapResolution);
    writer.WriteI64(mesh.lightMapCoordinateIndex);
    writer.WriteList(inputs.Size());
    for (const mesh_cook::LodInput& input : inputs) {
        writer.WriteBool(input.baked);
        if (auto written =
                mesh_cook::WriteSourceKey(writer, *names, mesh_cook::InputData(mesh, input));
            !written) {
            return Result<ContentHash>::Failure(written.Error());
        }

        if (auto written =
                mesh_cook::WriteBuildSettingsKey(registry, access, allocator, writer, input.build);
            !written) {
            return Result<ContentHash>::Failure(written.Error());
        }

        // 축소하는 LOD만 쓴다. 축소가 없는 메시의 키는 축소기가 생기기 전과 같아 이미 구운 결과를
        // 버리지 않는다.
        if (input.reduces) {
            mesh_cook::WriteReductionKey(writer, input);
        }
    }

    return writer.Finish();
}

} // namespace rocks
