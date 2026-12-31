#include "StaticMeshCookAssembly.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>

#include "MeshCookCommon.h"
#include "MeshCookPolyte.h"
#include "MeshPolyteAssembly.h"
#include "StaticMeshCookPolyte.h"

namespace rocks::mesh_cook {

namespace {

constexpr LogCategory LogStaticAssembly{"StaticMeshCook"};

} // namespace

Result<void> BuildStaticMeshAssembly(CookContext& context, NamePool& names,
                                     const StaticMeshBuildResult& mesh,
                                     const VirtualGeometrySettings& settings,
                                     Span<const MeshDisplacementSource> displacement,
                                     const MeshAssemblyInput& assembly, MeshPolyteBuild& out,
                                     StaticMeshBuildResult& expanded) noexcept {
    Allocator& allocator = *context.allocator;
    const bool threaded = context.scheduler != nullptr && context.scratch != nullptr;
    WorkerScheduler* const scheduler = threaded ? context.scheduler : nullptr;
    Allocator& scratch = threaded ? *context.scratch : allocator;
    MeshDisplacementMaps maps(allocator);
    if (auto loaded = LoadBaseDisplacement(context, mesh, settings, displacement, maps); !loaded) {
        return loaded;
    }

    MeshAssemblyParts parts(allocator);
    if (auto built = BuildMeshAssemblyParts(context, names, assembly, scheduler, scratch, parts);
        !built) {
        return built;
    }

    MeshAssemblyShapeInput input;
    input.mesh = &mesh;
    input.parts = parts.shapes.View();
    input.attachments = assembly.attachments.View();
    input.heightMaps = maps.slots.View();
    if (auto built = BuildAssemblyMeshPolyte(input, settings, scheduler, &scratch, out, expanded);
        !built) {
        return CookFail(context, AssetDiagnosticCode::None, built.Error());
    }

    // 보통 메시는 원래 LOD 0을 그리면 되지만 조립 메시의 원래 LOD 0에는 부품이 없다.
    if (out.issue == PolyteCookIssue::TooManyMaterials) {
        Log::Error(LogStaticAssembly, "{Path} puts too many materials in one cluster",
                   context.entry->path.View());
        return CookFail(context, AssetDiagnosticCode::PolyteTooManyMaterials,
                        ErrorCode::Unsupported);
    }

    MergeUnmergedParts(assembly, out.unmergedParts);
    return Result<void>::Success();
}

} // namespace rocks::mesh_cook
