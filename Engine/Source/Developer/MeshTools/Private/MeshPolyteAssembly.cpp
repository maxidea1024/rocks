#include "MeshPolyteAssembly.h"

#include "MeshPolyteEncode.h"
#include "MeshPolyteMesh.h"
#include "MeshPolyteSettings.h"
#include "MeshPolyteSource.h"

namespace rocks::mesh_cook {

namespace {

namespace mesh_polyte_assembly {

Result<void> TakeFallback(const PolyteDag& dag, const MeshAssemblySources& sources,
                          const VirtualGeometrySettings& settings, uint32 maxTriangles,
                          Allocator& scratch, MeshPolyteBuild& out) noexcept {
    PolyteFallbackMesh fallback(scratch);
    if (auto built = BuildMeshAssemblyFallback(dag, settings, maxTriangles, scratch, fallback,
                                               out.limitedFallbackTriangles);
        !built) {
        return built;
    }

    if (auto taken = TakePolyteMesh(fallback, sources.sections.View(), scratch, out.fallback);
        !taken) {
        return taken;
    }

    out.fallback.maxDeviation = fallback.error;
    out.fallbackError = fallback.error;
    out.hasFallback = !fallback.indices.IsEmpty();
    out.lostFallback = fallback.indices.IsEmpty();
    return Result<void>::Success();
}

Result<void> TakeExpanded(const PolyteDag& dag, const MeshAssemblySources& sources,
                          uint32 maxTriangles, Allocator& scratch,
                          StaticMeshBuildResult& out) noexcept {
    PolyteFallbackMesh mesh(scratch);
    if (auto expanded = ExpandMeshAssembly(dag, maxTriangles, scratch, mesh); !expanded) {
        return expanded;
    }

    if (auto taken = TakePolyteMesh(mesh, sources.sections.View(), scratch, out); !taken) {
        return taken;
    }

    out.maxDeviation = mesh.error;
    return Result<void>::Success();
}

// 계층을 만드는 데 드는 배열들이다. dag가 나머지를 가리키므로 옮기지 않는다.
struct AssemblySource {
    explicit AssemblySource(Allocator& scratch) noexcept
        : displaced(scratch), arrays(scratch), sources(scratch) {
    }

    AssemblySource(const AssemblySource&) = delete;
    AssemblySource& operator=(const AssemblySource&) = delete;

    // 민 바탕이다. 밀지 않으면 비어 있다.
    StaticMeshBuildResult displaced;
    // 밀었으면 displaced, 아니면 받은 바탕이다.
    const StaticMeshBuildResult* mesh = nullptr;
    bool truncated = false;
    PolyteSourceArrays arrays;
    MeshAssemblySources sources;
    MeshAssemblyDagInput dag;
};

// 바탕을 밀고 바탕과 부품을 계층의 입력으로 옮긴다.
Result<void> Prepare(const MeshAssemblyShapeInput& input, const VirtualGeometrySettings& settings,
                     WorkerScheduler* scheduler, Allocator& scratch, AssemblySource& out) noexcept {
    if (!AreMeshVoxelSettingsValid(settings) ||
        !HasMeshAssemblyParts(input.parts, input.attachments)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto moved = DisplaceStaticMesh(*input.mesh, settings, input.heightMaps, scheduler, scratch,
                                    out.displaced);
    if (!moved) {
        return Result<void>::Failure(moved.Error());
    }

    out.truncated = moved.Value().truncated;
    out.mesh = moved.Value().displaced ? &out.displaced : input.mesh;
    const StaticMeshBuildResult& mesh = *out.mesh;
    if (!HasPolyteSections(mesh)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto filled = FillPolyteSource(mesh, {}, out.arrays); !filled) {
        return filled;
    }

    if (auto filled =
            FillMeshAssemblySources(mesh.sections.View(), input.parts, 0, scratch, out.sources);
        !filled) {
        return filled;
    }

    out.dag.vertices = PolyteVerticesOf(mesh, out.arrays);
    out.dag.indices = mesh.indices.View();
    out.dag.triangleSections = out.arrays.sections.View();
    out.dag.sources = &out.sources;
    out.dag.attachments = input.attachments;
    return Result<void>::Success();
}

// voxel이 없는 계층에서 펼친 메시를 얻고 그 bounds를 잰다.
Result<void> TakeExpandedMesh(const MeshAssemblyShapeInput& input, const AssemblySource& source,
                              const PolyteDag& dag, Allocator& scratch,
                              StaticMeshBuildResult& out) noexcept {
    if (auto made = TakeExpanded(dag, source.sources, input.maxTriangles, scratch, out); !made) {
        return made;
    }

    out.bounds =
        MeasureMeshAssemblyBounds(source.mesh->positions.View(), input.parts, input.attachments);
    return Result<void>::Success();
}

} // namespace mesh_polyte_assembly

} // namespace

Result<void> BuildAssemblyMeshPolyte(const MeshAssemblyShapeInput& input,
                                     const VirtualGeometrySettings& settings,
                                     WorkerScheduler* scheduler, Allocator* scratch,
                                     MeshPolyteBuild& out,
                                     StaticMeshBuildResult& expanded) noexcept {
    using namespace mesh_polyte_assembly;
    Allocator& allocator = out.fallback.positions.GetAllocator();
    Allocator& temporary = scratch != nullptr ? *scratch : allocator;
    out = MeshPolyteBuild(allocator);
    expanded = StaticMeshBuildResult(expanded.positions.GetAllocator());
    AssemblySource source(temporary);
    if (auto prepared = Prepare(input, settings, scheduler, temporary, source); !prepared) {
        return prepared;
    }

    out.displacementTruncated = source.truncated;
    PolyteDag dag(temporary);
    if (auto built =
            BuildMeshAssemblyDag(source.dag, settings, scheduler, temporary, dag, out.issue);
        !built || out.issue != PolyteCookIssue::None) {
        return built;
    }

    if (auto warned = TakeMeshAssemblyWarnings(input.parts, input.attachments, dag, out); !warned) {
        return warned;
    }

    if (auto encoded = EncodeMeshPolyte(dag, settings, scheduler, temporary, out); !encoded) {
        return encoded;
    }

    if (MeshVoxelSettings(settings).enabled) {
        dag = PolyteDag(temporary);
        PolyteCookIssue issue = PolyteCookIssue::None;
        if (auto built = BuildMeshAssemblyDag(source.dag, WithoutVoxels(settings), scheduler,
                                              temporary, dag, issue);
            !built) {
            return built;
        }

        if (issue != PolyteCookIssue::None) {
            out.issue = issue;
            return Result<void>::Success();
        }
    }

    if (auto made = TakeExpandedMesh(input, source, dag, temporary, expanded); !made) {
        return made;
    }

    if (out.issue != PolyteCookIssue::None) {
        return Result<void>::Success();
    }

    if (auto measured = MeasurePolyteUvDensities(expanded, out.uvDensities); !measured) {
        return measured;
    }

    return TakeFallback(dag, source.sources, settings, input.maxTriangles, temporary, out);
}

Result<PolyteCookIssue> ExpandAssemblyMesh(const MeshAssemblyShapeInput& input,
                                           const VirtualGeometrySettings& settings,
                                           WorkerScheduler* scheduler, Allocator& scratch,
                                           StaticMeshBuildResult& expanded) noexcept {
    using namespace mesh_polyte_assembly;
    using IssueResult = Result<PolyteCookIssue>;
    expanded = StaticMeshBuildResult(expanded.positions.GetAllocator());
    AssemblySource source(scratch);
    if (auto prepared = Prepare(input, settings, scheduler, scratch, source); !prepared) {
        return IssueResult::Failure(prepared.Error());
    }

    PolyteDag dag(scratch);
    PolyteCookIssue issue = PolyteCookIssue::None;
    if (auto built = BuildMeshAssemblyDag(source.dag, WithoutVoxels(settings), scheduler, scratch,
                                          dag, issue);
        !built) {
        return IssueResult::Failure(built.Error());
    }

    if (issue == PolyteCookIssue::None) {
        if (auto made = TakeExpandedMesh(input, source, dag, scratch, expanded); !made) {
            return IssueResult::Failure(made.Error());
        }
    }

    return IssueResult::Success(issue);
}

} // namespace rocks::mesh_cook
