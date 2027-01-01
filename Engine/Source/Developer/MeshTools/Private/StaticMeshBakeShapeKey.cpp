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

namespace StaticMeshBakeShapeKey_cpp {

namespace {

constexpr uint32 MaxAssemblyDepth = 16;

Result<ContentHash> ShapeKey(ObjectRegistry& registry, const ObjectAccessContext& access,
                             const StaticMesh& mesh, const StaticMeshLodAdjustment& adjustment,
                             uint32 depth) noexcept;

// 정점과 UV에 닿지 않는 설정을 기본값으로 바꾼다.
MeshBuildSettings KeepUvSettings(const MeshBuildSettings& settings) noexcept {
    constexpr MeshBuildSettings Defaults;
    MeshBuildSettings kept = settings;
    kept.buildReversedIndexBuffer = Defaults.buildReversedIndexBuffer;
    kept.useHighPrecisionTangentBasis = Defaults.useHighPrecisionTangentBasis;
    kept.generateDistanceFieldAsIfTwoSided = Defaults.generateDistanceFieldAsIfTwoSided;
    kept.distanceFieldResolutionScale = Defaults.distanceFieldResolutionScale;
    kept.maxRadiaMeshCards = Defaults.maxRadiaMeshCards;
    kept.supportFaceRemap = Defaults.supportFaceRemap;
    return kept;
}

// 굽기 LOD마다 원본 정체성과 유효 빌드 설정을 적는다. isForUvs면 UV에 닿지 않는 설정을 뺀다.
Result<void> WriteLods(ObjectRegistry& registry, const ObjectAccessContext& access,
                       const StaticMesh& mesh, const StaticMeshLodAdjustment& adjustment,
                       bool isForUvs, NuggetKeyWriter& writer) noexcept {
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
        if (!input.empty) {
            if (auto written =
                    mesh_cook::WriteSourceKey(writer, *names, mesh_cook::InputData(mesh, input));
                !written) {
                return written;
            }
        }

        const MeshBuildSettings build = isForUvs ? KeepUvSettings(input.build) : input.build;
        if (auto written =
                mesh_cook::WriteBuildSettingsKey(registry, access, allocator, writer, build);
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
    NuggetKeyWriter writer;
    writer.WriteI64(mesh.lightMapResolution);
    writer.WriteI64(mesh.lightMapCoordinateIndex);
    auto written = WriteLods(registry, access, mesh, adjustment, false, writer);
    if (written && !mesh.assembly.IsEmpty()) {
        written = WriteAssembly(registry, access, mesh.assembly, depth, writer);
    }

    return written ? writer.Finish() : Result<ContentHash>::Failure(written.Error());
}

} // namespace

} // namespace StaticMeshBakeShapeKey_cpp

Result<ContentHash>
ComputeStaticMeshBakeShapeKey(ObjectRegistry& registry, const ObjectAccessContext& access,
                              const StaticMesh& mesh,
                              const StaticMeshLodAdjustment& adjustment) noexcept {
    return StaticMeshBakeShapeKey_cpp::ShapeKey(registry, access, mesh, adjustment, 0);
}

Result<ContentHash>
ComputeStaticMeshLightmapUvKey(ObjectRegistry& registry, const ObjectAccessContext& access,
                               const StaticMesh& mesh,
                               const StaticMeshLodAdjustment& adjustment) noexcept {
    NuggetKeyWriter writer;
    auto written =
        StaticMeshBakeShapeKey_cpp::WriteLods(registry, access, mesh, adjustment, true, writer);
    return written ? writer.Finish() : Result<ContentHash>::Failure(written.Error());
}

} // namespace rocks
