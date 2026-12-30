#include <MeshTools/StaticMeshReduction.h>
#include <Platform/FloatingPointEnvironment.h>

#include "MeshReductionWork.h"

// 정적 메시 LOD 축소(Docs/Design/MeshAnimationAssets 5.7.1절, UE QuadricMeshReduction.cpp
// ReduceMeshDescription).
namespace rocks {

namespace {

namespace static_mesh_reduction {

using namespace mesh_reduction;

Targets ChooseTargets(const MeshReductionSettings& settings, const WorkMesh& work) noexcept {
    Targets targets;
    targets.triangles = work.TriangleCount();
    targets.vertices = work.VertexCount();
    if (settings.terminationCriterion != MeshReductionTermination::Vertices) {
        targets.triangles = CountTarget(targets.triangles, settings.percentTriangles,
                                        settings.maxTriangles, StaticMeshReductionMinTriangles);
    }

    if (settings.terminationCriterion != MeshReductionTermination::Triangles) {
        targets.vertices = CountTarget(targets.vertices, settings.percentVertices,
                                       settings.maxVertices, StaticMeshReductionMinVertices);
    }

    return targets;
}

Result<void> Reduce(const StaticMeshBuildResult& base, const MeshReductionSettings& settings,
                    Allocator& scratch, StaticMeshBuildResult& out) noexcept {
    WorkOptions options;
    options.weldingThreshold = settings.weldingThreshold;
    WorkMesh work(scratch);
    if (auto built = BuildWorkMesh(base, options, scratch, work); !built) {
        return built;
    }

    const Targets targets = ChooseTargets(settings, work);
    if (work.indices.IsEmpty() ||
        (targets.triangles >= work.TriangleCount() && targets.vertices >= work.VertexCount())) {
        return CopyBase(base, out);
    }

    Attempt reduced(scratch);
    if (auto done = SimplifyToTargets(work, targets, SimplifyOptions(), scratch, reduced); !done) {
        return done;
    }

    return reduced.indices.IsEmpty() ? CopyBase(base, out)
                                     : BuildResult(base, work, reduced, scratch, out);
}

struct Job {
    const StaticMeshBuildResult* base = nullptr;
    const MeshReductionSettings* settings = nullptr;
    Allocator* scratch = nullptr;
    StaticMeshBuildResult* out = nullptr;
    Result<void> status = Result<void>::Success();
};

} // namespace static_mesh_reduction

} // namespace

Result<void> ReduceStaticMeshLod(const StaticMeshBuildResult& base,
                                 const MeshReductionSettings& settings, StaticMeshBuildResult& out,
                                 Allocator* scratch) noexcept {
    if (&base == &out || !mesh_reduction::ValidBase(base) ||
        !math::IsFinite(settings.weldingThreshold) || settings.weldingThreshold < 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = out.positions.GetAllocator();
    StaticMeshBuildResult result(allocator);
    static_mesh_reduction::Job job;
    job.base = &base;
    job.settings = &settings;
    job.scratch = scratch != nullptr ? scratch : &allocator;
    job.out = &result;
    if (IsMeshReductionActive(settings, base.VertexCount(),
                              static_cast<uint32>(base.indices.Size() / 3))) {
        platform::RunWithDeterministicFloatingPoint(
            [](void* context) noexcept {
                auto& reduce = *static_cast<static_mesh_reduction::Job*>(context);
                reduce.status = static_mesh_reduction::Reduce(*reduce.base, *reduce.settings,
                                                              *reduce.scratch, *reduce.out);
            },
            &job);
    } else {
        job.status = mesh_reduction::CopyBase(base, result);
    }

    if (!job.status) {
        return Result<void>::Failure(job.status.Error());
    }

    out = Move(result);
    return Result<void>::Success();
}

} // namespace rocks
