#include <AssetNugget/NuggetKey.h>
#include <Base/InitializerList.h>
#include <Core/Text/NamePool.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <MeshTools/StaticMeshBakeShapeKey.h>
#include <MeshTools/StaticMeshLodAdjustment.h>
#include <Object/ObjectRegistry.h>

#include "MeshBuildSettingsKey.h"
#include "MeshCookCommon.h"
#include "StaticMeshLodInputs.h"

// 정적 메시 굽기 모양 키(Docs/Design/Ignis 14.9.10절).
namespace rocks {

namespace {

namespace static_mesh_bake_shape_key {

constexpr uint32 MaxAssemblyDepth = 16;

Result<ContentHash> ShapeKey(ObjectRegistry& registry, const ObjectAccessContext& access,
                             const StaticMesh& mesh, const StaticMeshLodAdjustment& adjustment,
                             uint32 depth) noexcept;

// 붙임의 변환과 부품 메시의 모양 키를 적는다.
Result<void> WriteAssembly(ObjectRegistry& registry, const ObjectAccessContext& access,
                           const MeshAssembly& assembly, uint32 depth,
                           NuggetKeyWriter& writer) noexcept {
    if (depth == MaxAssemblyDepth) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    writer.WriteList(assembly.parts.Size());
    for (usize index = 0; index < assembly.parts.Size(); ++index) {
        const ObjectHandle handle = assembly.parts[index].staticMesh.Handle();
        writer.WriteBool(!handle.IsNull());
        if (handle.IsNull()) {
            continue;
        }

        auto borrowed = registry.Resolve<StaticMesh>(access, handle);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto part = borrowed.Value().Get();
        if (!part) {
            return Result<void>::Failure(part.Error());
        }

        auto key = ShapeKey(registry, access, *part.Value(), {}, depth + 1);
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        writer.WriteDigest(key.Value());
    }

    writer.WriteList(assembly.attachments.Size());
    for (const MeshAssemblyAttachment& attachment : assembly.attachments) {
        const Transform& transform = attachment.transform;
        writer.WriteI64(attachment.part);
        for (const double value :
             {transform.translation.x, transform.translation.y, transform.translation.z,
              transform.rotation.x, transform.rotation.y, transform.rotation.z,
              transform.rotation.w, transform.scale.x, transform.scale.y, transform.scale.z}) {
            writer.WriteF64(value);
        }
    }

    return Result<void>::Success();
}

Result<ContentHash> ShapeKey(ObjectRegistry& registry, const ObjectAccessContext& access,
                             const StaticMesh& mesh, const StaticMeshLodAdjustment& adjustment,
                             uint32 depth) noexcept {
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
        auto written = input.empty ? Result<void>::Success()
                                   : mesh_cook::WriteSourceKey(writer, *names,
                                                               mesh_cook::InputData(mesh, input));
        if (!written) {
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

    if (!mesh.assembly.IsEmpty()) {
        if (auto written = WriteAssembly(registry, access, mesh.assembly, depth, writer);
            !written) {
            return Result<ContentHash>::Failure(written.Error());
        }
    }

    return writer.Finish();
}

} // namespace static_mesh_bake_shape_key

} // namespace

Result<ContentHash>
ComputeStaticMeshBakeShapeKey(ObjectRegistry& registry, const ObjectAccessContext& access,
                              const StaticMesh& mesh,
                              const StaticMeshLodAdjustment& adjustment) noexcept {
    return static_mesh_bake_shape_key::ShapeKey(registry, access, mesh, adjustment, 0);
}

} // namespace rocks
