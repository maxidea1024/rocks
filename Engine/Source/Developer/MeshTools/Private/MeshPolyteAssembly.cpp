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
    if (!AreMeshVoxelSettingsValid(settings) ||
        !HasMeshAssemblyParts(input.parts, input.attachments)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    StaticMeshBuildResult displaced(temporary);
    auto moved = DisplaceStaticMesh(*input.mesh, settings, input.heightMaps, scheduler, temporary,
                                    displaced);
    if (!moved) {
        return Result<void>::Failure(moved.Error());
    }

    out.displacementTruncated = moved.Value().truncated;
    const StaticMeshBuildResult& mesh = moved.Value().displaced ? displaced : *input.mesh;
    if (!HasPolyteSections(mesh)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    PolyteSourceArrays arrays(temporary);
    if (auto filled = FillPolyteSource(mesh, {}, arrays); !filled) {
        return filled;
    }

    MeshAssemblySources sources(temporary);
    if (auto filled =
            FillMeshAssemblySources(mesh.sections.View(), input.parts, 0, temporary, sources);
        !filled) {
        return filled;
    }

    MeshAssemblyDagInput source;
    source.vertices = PolyteVerticesOf(mesh, arrays);
    source.indices = mesh.indices.View();
    source.triangleSections = arrays.sections.View();
    source.sources = &sources;
    source.attachments = input.attachments;
    PolyteDag dag(temporary);
    if (auto built = BuildMeshAssemblyDag(source, settings, scheduler, temporary, dag, out.issue);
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
        if (auto built = BuildMeshAssemblyDag(source, WithoutVoxels(settings), scheduler, temporary,
                                              dag, issue);
            !built) {
            return built;
        }

        if (issue != PolyteCookIssue::None) {
            out.issue = issue;
            return Result<void>::Success();
        }
    }

    if (auto made = TakeExpanded(dag, sources, input.maxTriangles, temporary, expanded); !made) {
        return made;
    }

    expanded.bounds =
        MeasureMeshAssemblyBounds(mesh.positions.View(), input.parts, input.attachments);
    if (out.issue != PolyteCookIssue::None) {
        return Result<void>::Success();
    }

    if (auto measured = MeasurePolyteUvDensities(expanded, out.uvDensities); !measured) {
        return measured;
    }

    return TakeFallback(dag, sources, settings, input.maxTriangles, temporary, out);
}

} // namespace rocks::mesh_cook
