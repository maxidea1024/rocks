#include "PolyteGroupReduction.h"

#include <Core/Math/MathUtility.h>
#include <MeshReduction/MeshSimplify.h>

#include "PolyteAreaKeeping.h"
#include "PolyteClusterAppend.h"
#include "PolyteMergedReduction.h"
#include "PolyteVoxelGroup.h"
#include "PolyteWorkMesh.h"

namespace rocks::polyte_build {

namespace {

namespace polyte_group_reduction {

// 부모 하나에 넣을 삼각형 목표다. 나눈 수가 부모 수를 넘으면 낮추고, 하한에 닿으면 그만둔다.
constexpr uint32 TargetTriangles = PolyteClusterMaxTriangles - 2;
constexpr uint32 MinTargetTriangles = PolyteClusterMaxTriangles / 2;
constexpr uint32 TargetStep = 2;

// 부모 수가 자식의 이 비율(4분의 3) 이하면 목표 수가 아니어도 더 거친 방법을 쓰지 않는다.
constexpr uint32 GoodEnoughNumerator = 3;
constexpr uint32 GoodEnoughDenominator = 4;

// 위상을 보지 않는 축소의 오차는 실제보다 작게 나오므로 키운다.
constexpr float IgnoredTopologyErrorScale = 2.0f;

// 줄이고 나눈 한 번의 결과다.
struct Attempt {
    explicit Attempt(Allocator& allocator) noexcept
        : positions(allocator), attributes(allocator), indices(allocator), clusters(allocator) {
    }

    Array<Vec3> positions;
    Array<float> attributes;
    Array<uint32> indices;
    MeshClusterList clusters;
    float error = 0.0f;
};

uint32 TriangleCount(const Attempt& attempt) noexcept {
    return static_cast<uint32>(attempt.indices.Size() / 3);
}

uint32 ClusterCount(const Attempt& attempt) noexcept {
    return static_cast<uint32>(attempt.clusters.clusters.Size());
}

Result<void> CopyWork(const WorkMesh& work, Attempt& out) noexcept {
    out.positions.Clear();
    out.attributes.Clear();
    out.indices.Clear();
    out.error = 0.0f;
    if (!out.positions.TryAppend(work.positions.View()) ||
        !out.attributes.TryAppend(work.attributes.View()) ||
        !out.indices.TryAppend(work.indices.View())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

// work를 target개까지 줄여 cluster로 나눈다.
Result<void> ReduceAndSplit(const WorkMesh& work, const ReductionWeights& weights,
                            Span<const uint8> flags, uint32 target, MeshSimplifyMode mode,
                            Attempt& out) noexcept {
    if (auto copied = CopyWork(work, out); !copied) {
        return copied;
    }

    if (target < work.TriangleCount()) {
        MeshSimplifyInput input;
        input.positions = out.positions.View();
        input.attributes = out.attributes.View();
        input.attributeWeights = Span<const float>(weights.values, work.format.AttributeCount());
        input.attributeStride = work.format.Stride();
        input.vertexFlags = flags;
        input.indices = out.indices.View();
        input.targetTriangles = target;
        input.mode = mode;
        auto reduced = SimplifyMesh(input);
        if (!reduced) {
            return Result<void>::Failure(reduced.Error());
        }

        out.error = reduced.Value().error;
        if (mode == MeshSimplifyMode::IgnoreTopology) {
            out.error *= IgnoredTopologyErrorScale;
        }

        if (auto resized =
                out.indices.TryResize(static_cast<usize>(reduced.Value().triangleCount) * 3);
            !resized) {
            return resized;
        }
    }

    return BuildMeshClusters(out.positions.View(), out.indices.View(), PolyteClusterLimits(),
                             out.clusters);
}

bool IsBetter(const Attempt& candidate, const Attempt& best) noexcept {
    return ClusterCount(candidate) != 0 &&
           (ClusterCount(best) == 0 || ClusterCount(candidate) < ClusterCount(best));
}

// 부모가 parentCount개 이하가 될 때까지 목표를 낮춰 가며 줄인다. best에는 cluster가 가장 적은
// 결과가 남는다(하나도 쓸 수 없으면 비어 있다).
Result<void> ReduceToCount(const WorkMesh& work, const ReductionWeights& weights,
                           Span<const uint8> flags, uint32 parentCount, MeshSimplifyMode mode,
                           Attempt& best) noexcept {
    Allocator& allocator = work.positions.GetAllocator();
    uint32 target = parentCount * TargetTriangles;
    while (target >= parentCount * MinTargetTriangles) {
        Attempt attempt(allocator);
        if (auto done = ReduceAndSplit(work, weights, flags, target, mode, attempt); !done) {
            return done;
        }

        const uint32 triangles = TriangleCount(attempt);
        const uint32 clusters = ClusterCount(attempt);
        if (IsBetter(attempt, best)) {
            best = Move(attempt);
        }

        // 더 줄지 않으면 목표를 낮춰도 같다.
        if (clusters <= parentCount || triangles > target) {
            break;
        }

        const auto scaled =
            static_cast<uint32>(static_cast<uint64>(target) * parentCount / clusters);
        target = math::Min(target - parentCount * TargetStep, scaled);
    }

    return Result<void>::Success();
}

// best(이음매를 넘어 줄인 결과)보다 많이 나쁘지 않으면 UV 이음매를 지킨 결과로 바꾼다. 이음매를
// 넘으면 UV가 조각 밖으로 나가 다른 조각의 색을 읽는다.
Result<void> PreferUvSeams(const WorkMesh& work, const ReductionWeights& weights,
                           uint32 parentCount, Attempt& best) noexcept {
    Attempt kept(work.positions.GetAllocator());
    if (auto done = ReduceToCount(work, weights, work.uvSeamFlags.View(), parentCount,
                                  MeshSimplifyMode::CrossSeams, kept);
        !done) {
        return done;
    }

    const bool accepted = ClusterCount(best) == 0 || (ClusterCount(kept) <= ClusterCount(best) &&
                                                      AcceptsUvSeams(work, kept.error, best.error));
    if (ClusterCount(kept) != 0 && accepted) {
        best = Move(kept);
    }

    return Result<void>::Success();
}

Result<void> ReduceMerged(const WorkMesh& work, const ReductionWeights& weights, uint32 childCount,
                          uint32 parentCount, Attempt& best) noexcept {
    // KeepSeams는 쓰지 않는다: 셋 넘게 나뉜 정점을 전혀 접지 못해 나머지 부분이 지나치게
    // 거칠어진다.
    constexpr MeshSimplifyMode Modes[] = {MeshSimplifyMode::CrossSeams,
                                          MeshSimplifyMode::IgnoreTopology};
    for (const MeshSimplifyMode mode : Modes) {
        if (auto done = ReduceToCount(work, weights, work.flags.View(), parentCount, mode, best);
            !done) {
            return done;
        }

        if (mode == MeshSimplifyMode::CrossSeams && work.hasUvSeams) {
            if (auto done = PreferUvSeams(work, weights, parentCount, best); !done) {
                return done;
            }
        }

        const uint32 clusters = ClusterCount(best);
        if (clusters != 0 && (clusters <= parentCount || clusters * GoodEnoughDenominator <=
                                                             childCount * GoodEnoughNumerator)) {
            break;
        }
    }

    return Result<void>::Success();
}

// 자식이 모두 삼각형인 묶음을 삼각형으로 줄인다.
Result<void> ReduceTriangles(const GroupReductionInput& input, GroupReduction& out) noexcept {
    Allocator& allocator = out.parents.clusters.GetAllocator();
    out.parents.format = input.set->format;
    WorkMesh work(allocator);
    if (auto merged = MergePolyteClusters(*input.set, input.children, input.locked, work);
        !merged) {
        return merged;
    }

    const auto childCount = static_cast<uint32>(input.children.Size());
    const uint32 parentCount = (work.TriangleCount() + 2 * PolyteClusterMaxTriangles - 1) /
                               (2 * PolyteClusterMaxTriangles);
    if (parentCount == 0 || parentCount >= childCount) {
        return Result<void>::Success();
    }

    const ReductionWeights weights = ChooseReductionWeights(work, input.lerpUvs);
    Attempt best(allocator);
    if (auto done = ReduceMerged(work, weights, childCount, parentCount, best); !done) {
        return done;
    }

    if (ClusterCount(best) == 0 || ClusterCount(best) >= childCount) {
        return Result<void>::Success();
    }

    if (input.preserveArea) {
        Array<double> areas(allocator);
        if (auto filled = FillArray(areas, input.sectionCount, 0.0); !filled) {
            return filled;
        }

        AddSectionAreas(work, work.positions.View(), work.indices.View(), areas.View());
        if (auto widened =
                WidenOpenBorders(work, areas.View(), best.positions.View(), best.indices.View());
            !widened) {
            return widened;
        }
    }

    CorrectReducedAttributes(work, best.attributes.View());
    work.positions = Move(best.positions);
    work.attributes = Move(best.attributes);
    if (auto appended = AppendPolyteClusters(work, best.clusters, out.parents, out.issue);
        !appended) {
        return appended;
    }

    out.error = best.error;
    for (const PolyteCluster& parent : out.parents.clusters) {
        if (input.maxEdgeLengthFactor > 0.0f) {
            out.error = math::Max(out.error, parent.edgeLength / input.maxEdgeLengthFactor);
        }
    }

    out.reduced = true;
    return Result<void>::Success();
}

} // namespace polyte_group_reduction

} // namespace

Result<void> ReducePolyteGroup(const GroupReductionInput& input, GroupReduction& out) noexcept {
    const bool voxels = input.voxels != nullptr && input.voxels->enabled;
    bool allTriangles = true;
    for (const uint32 child : input.children) {
        allTriangles = allTriangles && !input.set->clusters[child].IsVoxels();
    }

    if (allTriangles &&
        (!voxels || input.voxels->level == 0 || input.voxels->level > input.level + 1)) {
        if (auto done = polyte_group_reduction::ReduceTriangles(input, out); !done) {
            return done;
        }
    }

    if (voxels) {
        // 삼각형이 있으면 그 오차보다 작은 voxel만 값어치가 있다.
        const float limit = out.reduced ? out.error : PolyteRootError;
        if (auto done = VoxelizeGroup(input, limit, out); !done) {
            return Result<void>::Failure(done.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::polyte_build
