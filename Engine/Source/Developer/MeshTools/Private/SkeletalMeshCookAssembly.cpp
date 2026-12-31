#include "SkeletalMeshCookAssembly.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogCategory.h>

#include "MeshCookCommon.h"
#include "SkinBoneReplacement.h"

namespace rocks::mesh_cook {

namespace {

namespace skeletal_mesh_cook_assembly {

constexpr LogCategory LogSkeletalAssembly{"SkeletalMeshCook"};

// 계층을 나눠 만들 스케줄러와 그 임시 할당기다.
struct Workers {
    explicit Workers(const CookContext& context) noexcept
        : scheduler(context.scratch != nullptr ? context.scheduler : nullptr),
          scratch(scheduler != nullptr ? *context.scratch : *context.allocator) {
    }

    WorkerScheduler* scheduler;
    Allocator& scratch;
};

} // namespace skeletal_mesh_cook_assembly

} // namespace

Result<void> BuildSkeletalMeshAssembly(CookContext& context, NamePool& names,
                                       const SkeletalMeshAssemblyArgs& args,
                                       SkeletalMeshAssemblyBuild& build,
                                       SkinnedAssemblyLods& lods) noexcept {
    using namespace skeletal_mesh_cook_assembly;
    Allocator& allocator = *context.allocator;
    const Workers workers(context);
    if (auto built = BuildMeshAssemblyParts(context, names, *args.assembly, workers.scheduler,
                                            workers.scratch, build.parts);
        !built) {
        return built;
    }

    Array<PolyteAttachment> attachments(allocator);
    if (auto copied = attachments.TryAppend(args.assembly->attachments.View()); !copied) {
        return CookFail(context, AssetDiagnosticCode::None, copied.Error());
    }

    if (auto removed = skin_bones::RemoveAttachmentBones(
            *args.bones, args.plan->bonesToRemove.View(), args.plan->bakePose.View(),
            args.base->inverseBindMatrices.View(), allocator, attachments.View());
        !removed) {
        const bool invalid = removed.Error() == ErrorCode::InvalidArgument;
        if (invalid) {
            Log::Error(LogSkeletalAssembly,
                       "{Path}: the bake pose of the removed bones flattens an attachment",
                       context.entry->path.View());
        }

        return CookFail(context,
                        invalid ? AssetDiagnosticCode::InvalidSetting : AssetDiagnosticCode::None,
                        removed.Error());
    }

    if (auto bound = BindSkinnedAssembly(*args.base, attachments.View(), allocator, build.mesh);
        !bound) {
        return CookFail(context, AssetDiagnosticCode::None, bound.Error());
    }

    if (auto built = BuildSkinnedAssemblyLods(build.mesh, build.parts.shapes.View(), *args.settings,
                                              MeshAssemblyMaxTriangles, workers.scheduler,
                                              workers.scratch, lods);
        !built) {
        return CookFail(context, AssetDiagnosticCode::None, built.Error());
    }

    // 보통 메시는 원래 LOD 0을 그리면 되지만 조립 메시의 원래 LOD 0에는 부품이 없다.
    if (lods.issue != PolyteCookIssue::None) {
        Log::Error(LogSkeletalAssembly, "{Path} puts too many materials in one cluster",
                   context.entry->path.View());
        return CookFail(context, AssetDiagnosticCode::PolyteTooManyMaterials,
                        ErrorCode::Unsupported);
    }

    if (lods.lostParts) {
        Log::Warning(LogSkeletalAssembly,
                     "{Path}: no triangle of the parts is left in LOD 0 after the reduction. Raise "
                     "the fallback target",
                     context.entry->path.View());
    }

    if (lods.limitedTriangles != 0) {
        Log::Warning(LogSkeletalAssembly,
                     "{Path}: LOD 0 keeps {Kept} triangles of the parts, fewer than the fallback "
                     "settings ask for",
                     context.entry->path.View(), lods.limitedTriangles);
    }

    return Result<void>::Success();
}

Result<void> BuildSkeletalMeshAssemblyPolyte(CookContext& context,
                                             const MeshAssemblyInput& assembly,
                                             const SkeletalMeshAssemblyBuild& build,
                                             const SkinnedMeshBuildResult& expanded,
                                             const VirtualGeometrySettings& settings,
                                             MeshPolyteBuild& out) noexcept {
    const skeletal_mesh_cook_assembly::Workers workers(context);
    if (auto built =
            BuildSkinnedAssemblyPolyte(build.mesh, build.parts.shapes.View(), expanded.mesh,
                                       settings, workers.scheduler, workers.scratch, out);
        !built) {
        return CookFail(context, AssetDiagnosticCode::None, built.Error());
    }

    MergeUnmergedParts(assembly, out.unmergedParts);
    return Result<void>::Success();
}

} // namespace rocks::mesh_cook
