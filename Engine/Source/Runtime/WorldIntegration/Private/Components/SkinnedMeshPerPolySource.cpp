#include "SkinnedMeshPerPolySource.h"

#include <AssetRuntime/Package.h>
#include <Core/Diagnostics/Log.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshCollisionSource.h>
#include <Mesh/SkeletalMesh/SkeletalMeshValidation.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

// per-poly 충돌 원천 읽기다(Docs/Design/PhysicsModule 9.9.1절 PH9e2a — UE
// USkeletalMesh::GetPhysicsTriMeshData).
namespace rocks {

namespace {

constexpr LogCategory LogSkinnedPerPoly{"WorldIntegration.SkinnedMeshLoad"};
// per-poly 원천 LOD다(UE LODRenderData[0]).
constexpr uint32 PerPolySourceLod = 0;

void DeferPerPoly(SkinnedMeshShared& out, TriangleMeshDeferral reason) noexcept {
    out.perPolyDeferral = reason;
}

} // namespace

Result<void> ReadSkinnedPerPolySource(const SkeletalMesh& mesh, const Package* package,
                                      SkinnedMeshShared& out) noexcept {
    out.perPolyCollisionEnabled = mesh.enablePerPolyCollision;
    if (!mesh.enablePerPolyCollision) {
        return Result<void>::Success();
    }

    const Array<SkinnedRenderLod>& lods = mesh.renderData.lods;
    if (lods.IsEmpty()) {
        DeferPerPoly(out, TriangleMeshDeferral::NoRenderLods);
        return Result<void>::Success();
    }

    const SkinnedRenderLod& lod = lods[PerPolySourceLod];
    if (lod.data.IsEmpty()) {
        DeferPerPoly(out, TriangleMeshDeferral::NoRenderStreams);
        return Result<void>::Success();
    }

    // 렌더 몫을 버렸으면 손상·bulk 없음이다(그쪽이 Warning을 남겼다).
    if (out.lods.IsEmpty() || package == nullptr) {
        DeferPerPoly(out, TriangleMeshDeferral::CorruptRenderData);
        return Result<void>::Success();
    }

    auto bytes = package->BulkBytes(lod.data);
    if (!bytes) {
        if (bytes.Error() == ErrorCode::Unsupported) {
            DeferPerPoly(out, TriangleMeshDeferral::StreamedLod);
            return Result<void>::Success();
        }

        Log::Warning(LogSkinnedPerPoly,
                     "Skinned mesh {Mesh} per-poly collision LOD bulk could not be read: {Error}",
                     mesh.Id(), ErrorCodeName(bytes.Error()));
        DeferPerPoly(out, TriangleMeshDeferral::CorruptRenderData);
        return Result<void>::Success();
    }

    MeshDiagnostic failure;
    if (auto valid = ValidateSkinnedRenderLodBulk(lod, PerPolySourceLod, bytes.Value(), &failure);
        !valid) {
        Log::Warning(LogSkinnedPerPoly,
                     "Skinned mesh {Mesh} per-poly collision LOD is corrupt: {Error} ({Issue}, "
                     "item {Item})",
                     mesh.Id(), ErrorCodeName(valid.Error()), MeshIssueName(failure.issue),
                     failure.count);
        DeferPerPoly(out, TriangleMeshDeferral::CorruptRenderData);
        return Result<void>::Success();
    }

    Allocator& allocator = out.lods.GetAllocator();
    auto made = SharedPtr<SkeletalMeshPerPolySource>::TryMake(allocator, allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto extracted = ExtractSkeletalMeshPerPolySource(lod, bytes.Value(), *made.Value());
        !extracted) {
        if (extracted.Error() == ErrorCode::OutOfMemory) {
            return extracted;
        }

        Log::Warning(LogSkinnedPerPoly,
                     "Skinned mesh {Mesh} per-poly collision source is corrupt: {Error}", mesh.Id(),
                     ErrorCodeName(extracted.Error()));
        DeferPerPoly(out, TriangleMeshDeferral::CorruptRenderData);
        return Result<void>::Success();
    }

    out.perPolyCollision = SharedPtr<const SkeletalMeshPerPolySource>(Move(made.Value()));
    return Result<void>::Success();
}

} // namespace rocks
