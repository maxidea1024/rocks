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

namespace StaticMeshBakeShapeKey_cpp {

namespace {

// 굽기 LOD마다 원본 정체성과 유효 빌드 설정을 적는다.
Result<void> WriteLods(ObjectRegistry& registry, const ObjectAccessContext& access,
                       const StaticMesh& mesh, const StaticMeshLodAdjustment& adjustment,
                       NuggetKeyWriter& writer) noexcept {
    NamePool* names = registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = mesh.sourceLods.GetAllocator();
    Array<mesh_cook::LodInput> inputs(allocator);
    if (auto selected = mesh_cook::SelectLodInputs(mesh, Name(), adjustment, inputs, nullptr);
        !selected) {
        return Result<void>::Failure(selected.Error());
    }

    writer.WriteList(inputs.Size());
    for (const mesh_cook::LodInput& input : inputs) {
        writer.WriteBool(input.baked);
        if (auto written =
                mesh_cook::WriteSourceKey(writer, *names, mesh_cook::InputData(mesh, input));
            !written) {
            return Result<void>::Failure(written.Error());
        }

        if (auto written =
                mesh_cook::WriteBuildSettingsKey(registry, access, allocator, writer, input.build);
            !written) {
            return Result<void>::Failure(written.Error());
        }

        // 축소하는 LOD만 쓴다. 축소가 없는 메시의 키는 축소기가 생기기 전과 같아 이미 구운 결과를
        // 버리지 않는다.
        if (input.reduces) {
            mesh_cook::WriteReductionKey(writer, input);
        }
    }

    return Result<void>::Success();
}

} // namespace

} // namespace StaticMeshBakeShapeKey_cpp

Result<ContentHash>
ComputeStaticMeshBakeShapeKey(ObjectRegistry& registry, const ObjectAccessContext& access,
                              const StaticMesh& mesh,
                              const StaticMeshLodAdjustment& adjustment) noexcept {
    NuggetKeyWriter writer;
    writer.WriteI64(mesh.lightMapResolution);
    writer.WriteI64(mesh.lightMapCoordinateIndex);
    auto written =
        StaticMeshBakeShapeKey_cpp::WriteLods(registry, access, mesh, adjustment, writer);
    return written ? writer.Finish() : Result<ContentHash>::Failure(written.Error());
}

Result<ContentHash>
ComputeStaticMeshLightmapUvKey(ObjectRegistry& registry, const ObjectAccessContext& access,
                               const StaticMesh& mesh,
                               const StaticMeshLodAdjustment& adjustment) noexcept {
    NuggetKeyWriter writer;
    auto written =
        StaticMeshBakeShapeKey_cpp::WriteLods(registry, access, mesh, adjustment, writer);
    return written ? writer.Finish() : Result<ContentHash>::Failure(written.Error());
}

} // namespace rocks
