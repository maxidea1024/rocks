#include "StaticMeshCookAssembly.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>

#include "MeshCookCommon.h"
#include "MeshPolyteAssembly.h"
#include "StaticMeshCookPolyte.h"

namespace rocks::mesh_cook {

namespace {

namespace static_mesh_cook_assembly {

constexpr LogCategory LogStaticAssembly{"StaticMeshCook"};

// 바탕의 높이 그림과 빌드한 부품이다. shape가 나머지를 가리키므로 옮기지 않는다.
struct LoadedAssembly {
    explicit LoadedAssembly(Allocator& allocator) noexcept : maps(allocator), parts(allocator) {
    }

    LoadedAssembly(const LoadedAssembly&) = delete;
    LoadedAssembly& operator=(const LoadedAssembly&) = delete;

    MeshDisplacementMaps maps;
    MeshAssemblyParts parts;
    MeshAssemblyShapeInput shape;
};

// 나눠 만들 수 있는 문맥이면 그 scheduler와 scratch이고, 아니면 null과 문맥의 할당기다.
WorkerScheduler* SchedulerOf(const CookContext& context) noexcept {
    return context.scratch != nullptr ? context.scheduler : nullptr;
}

Allocator& ScratchOf(const CookContext& context) noexcept {
    return SchedulerOf(context) != nullptr ? *context.scratch : *context.allocator;
}

Result<void> Load(CookContext& context, NamePool& names, const StaticMeshBuildResult& mesh,
                  const VirtualGeometrySettings& settings,
                  Span<const MeshDisplacementSource> displacement,
                  const MeshAssemblyInput& assembly, LoadedAssembly& out) noexcept {
    if (auto loaded = LoadBaseDisplacement(context, mesh, settings, displacement, out.maps);
        !loaded) {
        return loaded;
    }

    if (auto built = BuildMeshAssemblyParts(context, names, assembly, SchedulerOf(context),
                                            ScratchOf(context), out.parts);
        !built) {
        return built;
    }

    out.shape.mesh = &mesh;
    out.shape.parts = out.parts.shapes.View();
    out.shape.attachments = assembly.attachments.View();
    out.shape.heightMaps = out.maps.slots.View();
    return Result<void>::Success();
}

// 보통 메시는 원래 LOD 0을 그리면 되지만 조립 메시의 원래 LOD 0에는 부품이 없다.
Result<void> CheckIssue(const CookContext& context, PolyteCookIssue issue) noexcept {
    if (issue != PolyteCookIssue::TooManyMaterials) {
        return Result<void>::Success();
    }

    Log::Error(LogStaticAssembly, "{Path} puts too many materials in one cluster",
               CookEntryPath(context));
    return CookFail(context, AssetDiagnosticCode::PolyteTooManyMaterials, ErrorCode::Unsupported);
}

} // namespace static_mesh_cook_assembly

} // namespace

Result<void> BuildStaticMeshAssembly(CookContext& context, NamePool& names,
                                     const StaticMeshBuildResult& mesh,
                                     const VirtualGeometrySettings& settings,
                                     Span<const MeshDisplacementSource> displacement,
                                     const MeshAssemblyInput& assembly, MeshPolyteBuild& out,
                                     StaticMeshBuildResult& expanded) noexcept {
    using namespace static_mesh_cook_assembly;
    LoadedAssembly loaded(*context.allocator);
    if (auto done = Load(context, names, mesh, settings, displacement, assembly, loaded); !done) {
        return done;
    }

    if (auto built = BuildAssemblyMeshPolyte(loaded.shape, settings, SchedulerOf(context),
                                             &ScratchOf(context), out, expanded);
        !built) {
        return CookFail(context, AssetDiagnosticCode::None, built.Error());
    }

    if (auto checked = CheckIssue(context, out.issue); !checked) {
        return checked;
    }

    MergeUnmergedParts(assembly, out.unmergedParts);
    return Result<void>::Success();
}

Result<void> ExpandStaticMeshAssembly(CookContext& context, NamePool& names,
                                      const StaticMeshBuildResult& mesh,
                                      const VirtualGeometrySettings& settings,
                                      Span<const MeshDisplacementSource> displacement,
                                      const MeshAssemblyInput& assembly,
                                      StaticMeshBuildResult& out) noexcept {
    using namespace static_mesh_cook_assembly;
    LoadedAssembly loaded(*context.allocator);
    if (auto done = Load(context, names, mesh, settings, displacement, assembly, loaded); !done) {
        return done;
    }

    auto expanded =
        ExpandAssemblyMesh(loaded.shape, settings, SchedulerOf(context), ScratchOf(context), out);
    return expanded ? CheckIssue(context, expanded.Value())
                    : CookFail(context, AssetDiagnosticCode::None, expanded.Error());
}

} // namespace rocks::mesh_cook
