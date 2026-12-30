#include <PolyteBuild/PolyteDag.h>

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <MeshReduction/MeshClusterBuild.h>
#include <MeshReduction/MeshVertexOrder.h>
#include <Platform/FloatingPointEnvironment.h>
#include <Task/ParallelFor.h>

#include "PolyteBoxPartition.h"
#include "PolyteClusterAppend.h"
#include "PolyteGroupReduction.h"
#include "PolyteSourceInput.h"
#include "PolyteSphereMath.h"
#include "PolyteWorkMesh.h"

namespace rocks {

namespace {

namespace polyte_dag_build {

using namespace polyte_build;

// 한 단계에서 cluster가 이 비율(64분의 1)보다 적게 줄면 멈춘 것으로 센다. 이어서 이만큼 멈추면
// 끝낸다. 줄지 않는 부분을 끝없이 다시 시도하지 않게 한다.
constexpr usize StallDivisor = 64;
constexpr uint32 MaxStalledLevels = 2;

// voxel cluster 묶음의 가장 작은 크기다. 이보다 작으면 줄지 않아 같은 자리에서 멈춘다.
constexpr uint32 MinVoxelGroup = 8;

// 하나 남은 voxel cluster를 줄일 brick 상한이다(UE ExtraVoxelLevels).
constexpr uint32 RootBrickLimits[] = {64, 32};

constexpr uint32 NoOwner = NumericLimits<uint32>::Max();

Result<void> OutOfMemory() noexcept {
    return Result<void>::Failure(ErrorCode::OutOfMemory);
}

// 한 단계의 cluster를 이어 붙인 것이다. 묶기와 잠그기가 함께 쓴다.
struct Level {
    explicit Level(Allocator& allocator) noexcept
        : positions(allocator), indices(allocator), clusters(allocator), groups(allocator),
          groupStarts(allocator), children(allocator), locked(allocator), lockStarts(allocator) {
    }

    Array<Vec3> positions;
    Array<uint32> indices;
    Array<MeshCluster> clusters;
    // cluster마다의 묶음 번호다. 이번 단계에 줄이지 않는 cluster는 NoOwner다.
    Array<uint32> groups;
    // 묶음마다 children 안 시작 자리다(묶음 수 + 1개).
    Array<uint32> groupStarts;
    Array<uint32> children;
    // children 차례로 이어 붙인 정점마다의 잠금 표시와 묶음마다의 시작 자리다(묶음 수 + 1개).
    Array<uint8> locked;
    Array<usize> lockStarts;
    uint32 groupCount = 0;
};

class DagBuilder {
public:
    DagBuilder(const PolyteDagInput& input, Allocator& scratch, PolyteDag& out,
               PolyteDagIssue& issue) noexcept
        : input_(input), scratch_(scratch), dag_(out), issue_(issue), pending_(scratch),
          leaves_(scratch), voxelSource_(scratch), dropped_(scratch) {
    }

    Result<void> Run() noexcept {
        if (auto built = BuildLeaves(); !built) {
            return built;
        }

        uint32 stalled = 0;
        while (pending_.Size() > 1 && stalled < MaxStalledLevels) {
            const usize before = pending_.Size();
            if (auto reduced = ReduceLevel(); !reduced) {
                return reduced;
            }

            if (pending_.Size() == before) {
                break;
            }

            stalled = before - pending_.Size() < before / StallDivisor ? stalled + 1 : 0;
        }

        if (auto shrunk = ShrinkVoxelRoot(); !shrunk) {
            return shrunk;
        }

        return AddRoots();
    }

private:
    Result<void> BuildLeaves() noexcept {
        Array<float> attributes(scratch_);
        dag_.set.format = ChooseSourceFormat(input_.vertices, input_.explicitTangents);
        dag_.boneCount = input_.vertices.boneCount;
        dag_.set.voxelRoughness = input_.voxels.enabled && input_.voxels.normalDistribution;
        dag_.set.voxelCoverage = input_.voxels.enabled && input_.voxels.opacity;
        if (auto gathered = GatherAttributes(input_.vertices, dag_.set.format, attributes);
            !gathered) {
            return gathered;
        }

        WorkSource source;
        source.format = dag_.set.format;
        source.positions = input_.vertices.positions;
        source.attributes = attributes.View();
        source.indices = input_.indices;
        source.triangleSections = input_.triangleSections;
        WorkMesh& work = leaves_;
        if (auto built = BuildWorkMesh(source, work); !built) {
            return built;
        }

        MeshClusterList list(scratch_);
        if (auto built = BuildMeshClusters(work.positions.View(), work.indices.View(),
                                           PolyteClusterLimits(), list);
            !built) {
            return built;
        }

        if (auto appended = AppendPolyteClusters(work, list, dag_.set, issue_); !appended) {
            return appended;
        }

        if (input_.voxels.enabled) {
            if (auto built = voxelSource_.Build(work); !built) {
                return built;
            }
        }

        dag_.leafTriangles = work.TriangleCount();
        for (const uint16 section : input_.triangleSections) {
            sectionCount_ = math::Max(sectionCount_, uint32{section} + 1);
        }

        for (uint32 index = 0; index < dag_.set.clusters.Size(); ++index) {
            const PolyteCluster& cluster = dag_.set.clusters[index];
            dag_.surfaceArea += static_cast<double>(cluster.surfaceArea);
            const bool first = index == 0;
            dag_.boxMin = first ? cluster.boxMin
                                : Vec3(math::Min(dag_.boxMin.x, cluster.boxMin.x),
                                       math::Min(dag_.boxMin.y, cluster.boxMin.y),
                                       math::Min(dag_.boxMin.z, cluster.boxMin.z));
            dag_.boxMax = first ? cluster.boxMax
                                : Vec3(math::Max(dag_.boxMax.x, cluster.boxMax.x),
                                       math::Max(dag_.boxMax.y, cluster.boxMax.y),
                                       math::Max(dag_.boxMax.z, cluster.boxMax.z));
            if (!pending_.TryPushBack(index)) {
                return OutOfMemory();
            }
        }

        return Result<void>::Success();
    }

    // pending_의 정점과 삼각형을 이어 붙인다.
    Result<void> GatherLevel(Level& level) noexcept {
        for (const uint32 index : pending_) {
            const PolyteCluster& cluster = dag_.set.clusters[index];
            const auto firstVertex = static_cast<uint32>(level.positions.Size());
            MeshCluster item;
            item.firstTriangle = static_cast<uint32>(level.indices.Size() / 3);
            item.triangleCount = cluster.triangleCount;
            item.vertexCount = cluster.IsVoxels() ? 0 : cluster.vertexCount;
            if (!level.clusters.TryPushBack(item)) {
                return OutOfMemory();
            }

            // voxel에는 이웃과 함께 쓰는 정점이 없다.
            if (cluster.IsVoxels()) {
                continue;
            }

            if (!level.positions.TryAppend(dag_.set.Positions(cluster)) ||
                !level.indices.TryEnsureCapacity(level.indices.Size() +
                                                 static_cast<usize>(cluster.triangleCount) * 3)) {
                return OutOfMemory();
            }

            for (const uint8 vertex : dag_.set.Triangles(cluster)) {
                (void)level.indices.TryPushBack(firstVertex + vertex);
            }
        }

        return Result<void>::Success();
    }

    // 단계의 cluster를 묶음으로 나눈다. voxel cluster는 함께 쓰는 정점이 없으므로 따로
    // 묶는다(10.3.7절). 혼자 남은 voxel cluster의 묶음은 NoOwner다. keepLone이 참이면 그것도 묶음
    // 하나가 된다.
    Result<void> GroupLevel(Level& level, bool keepLone) noexcept {
        const usize count = pending_.Size();
        if (auto filled = FillArray(level.groups, count, uint32{0}); !filled) {
            return filled;
        }

        level.groupCount = 1;
        if (count > PolyteGroupMaxClusters) {
            level.groupCount = 0;
            Array<uint32> triangles(scratch_);
            Array<uint32> voxels(scratch_);
            for (uint32 at = 0; at < count; ++at) {
                Array<uint32>& kind =
                    dag_.set.clusters[pending_[at]].IsVoxels() ? voxels : triangles;
                if (!kind.TryPushBack(at)) {
                    return OutOfMemory();
                }
            }

            if (triangles.Size() == 1) {
                if (!voxels.TryPushBack(triangles[0])) {
                    return OutOfMemory();
                }

                triangles.Clear();
            }

            if (auto grouped = GroupTriangles(level, triangles.View()); !grouped) {
                return grouped;
            }

            if (auto grouped = GroupVoxels(level, voxels.View(), keepLone); !grouped) {
                return grouped;
            }
        }

        return ListChildren(level);
    }

    // which는 level.clusters의 번호다. 묶음 번호는 지금까지의 수에 이어 준다.
    Result<void> GroupTriangles(Level& level, Span<const uint32> which) noexcept {
        if (which.IsEmpty()) {
            return Result<void>::Success();
        }

        Array<MeshCluster> clusters(scratch_);
        Array<uint32> groups(scratch_);
        for (const uint32 at : which) {
            if (!clusters.TryPushBack(level.clusters[at])) {
                return OutOfMemory();
            }
        }

        if (auto filled = FillArray(groups, which.Size(), uint32{0}); !filled) {
            return filled;
        }

        uint32 added = 1;
        if (which.Size() > PolyteGroupMaxClusters) {
            auto grouped =
                PartitionMeshClusters(level.positions.View(), level.indices.View(), clusters.View(),
                                      PolyteGroupTargetClusters, groups.View());
            if (!grouped) {
                return Result<void>::Failure(grouped.Error());
            }

            added = grouped.Value();
        }

        for (usize index = 0; index < which.Size(); ++index) {
            level.groups[which[index]] = level.groupCount + groups[index];
        }

        level.groupCount += added;
        return Result<void>::Success();
    }

    Result<void> GroupVoxels(Level& level, Span<const uint32> which, bool keepLone) noexcept {
        if (which.Size() == 1 && !keepLone) {
            level.groups[which[0]] = NoOwner;
            return Result<void>::Success();
        }

        Array<PartitionBox> boxes(scratch_);
        for (const uint32 at : which) {
            const PolyteCluster& cluster = dag_.set.clusters[pending_[at]];
            if (!boxes.TryPushBack(PartitionBox{cluster.boxMin, cluster.boxMax, 0})) {
                return OutOfMemory();
            }
        }

        BoxPartitionLimits limits;
        limits.minItems = MinVoxelGroup;
        limits.maxItems = PolyteGroupMaxClusters;
        BoxPartition parts(scratch_);
        auto split = PartitionBoxes(boxes.View(), limits, parts);
        if (!split) {
            return Result<void>::Failure(split.Error());
        }

        // 수의 한도뿐이므로 늘 가를 수 있다.
        if (!split.Value()) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }

        for (uint32 part = 0; part < parts.PartCount(); ++part) {
            for (const uint32 index : parts.Part(part)) {
                level.groups[which[index]] = level.groupCount + part;
            }
        }

        level.groupCount += parts.PartCount();
        return Result<void>::Success();
    }

    Result<void> ListChildren(Level& level) noexcept {
        Array<uint32> next(scratch_);
        if (!FillArray(level.groupStarts, usize{level.groupCount} + 1, uint32{0}) ||
            !FillArray(level.children, level.groups.Size(), uint32{0})) {
            return OutOfMemory();
        }

        for (const uint32 group : level.groups) {
            if (group != NoOwner) {
                ++level.groupStarts[usize{group} + 1];
            }
        }

        for (uint32 group = 0; group < level.groupCount; ++group) {
            level.groupStarts[usize{group} + 1] += level.groupStarts[group];
        }

        if (!next.TryAppend(level.groupStarts.View())) {
            return OutOfMemory();
        }

        for (usize at = 0; at < level.groups.Size(); ++at) {
            if (level.groups[at] != NoOwner) {
                level.children[next[level.groups[at]]++] = static_cast<uint32>(at);
            }
        }

        return Result<void>::Success();
    }

    // 다른 묶음과 함께 쓰는 위치를 잠근다.
    Result<void> LockBorders(Level& level) noexcept {
        const usize vertices = level.positions.Size();
        Array<uint32> owners(scratch_);
        Array<uint32> firstGroup(scratch_);
        Array<uint8> shared(scratch_);
        Array<usize> starts(scratch_);
        if (!FillArray(owners, vertices, NoOwner) || !FillArray(firstGroup, vertices, NoOwner) ||
            !FillArray(shared, vertices, uint8{0}) || !level.locked.TryReserve(vertices) ||
            !level.lockStarts.TryReserve(usize{level.groupCount} + 1) ||
            !starts.TryReserve(level.clusters.Size())) {
            return OutOfMemory();
        }

        if (auto found = FindSharedPositions(level.positions.View(), owners.View()); !found) {
            return found;
        }

        usize vertex = 0;
        for (usize at = 0; at < level.clusters.Size(); ++at) {
            (void)starts.TryPushBack(vertex);
            const uint32 group = level.groups[at];
            for (uint32 index = 0; index < level.clusters[at].vertexCount; ++index, ++vertex) {
                const uint32 owner = owners[vertex];
                shared[owner] |= firstGroup[owner] != NoOwner && firstGroup[owner] != group ? 1 : 0;
                firstGroup[owner] = group;
            }
        }

        for (uint32 group = 0; group < level.groupCount; ++group) {
            (void)level.lockStarts.TryPushBack(level.locked.Size());
            for (uint32 at = level.groupStarts[group]; at < level.groupStarts[group + 1]; ++at) {
                const uint32 child = level.children[at];
                for (uint32 index = 0; index < level.clusters[child].vertexCount; ++index) {
                    (void)level.locked.TryPushBack(shared[owners[starts[child] + index]]);
                }
            }
        }

        (void)level.lockStarts.TryPushBack(level.locked.Size());
        return Result<void>::Success();
    }

    // 묶음마다 줄인다. 결과는 묶음 차례로 놓인다.
    Result<void> ReduceGroups(const Level& level, Array<GroupReduction>& results) noexcept {
        if (!results.TryReserve(level.groupCount)) {
            return OutOfMemory();
        }

        for (uint32 group = 0; group < level.groupCount; ++group) {
            (void)results.TryEmplaceBack(scratch_);
        }

        struct Batch {
            DagBuilder* builder = nullptr;
            const Level* level = nullptr;
            Span<GroupReduction> results;
            usize begin = 0;
            usize end = 0;
            ErrorCode error = ErrorCode::None;
        };

        const auto reduce = [&](usize begin, usize end) noexcept -> ErrorCode {
            Batch batch{this, &level, results.View(), begin, end};
            platform::RunWithDeterministicFloatingPoint(
                [](void* context) noexcept {
                    Batch& job = *static_cast<Batch*>(context);
                    for (usize group = job.begin; group < job.end; ++group) {
                        if (auto done =
                                job.builder->ReduceOne(*job.level, group, job.results[group]);
                            !done) {
                            job.error = done.Error();
                            return;
                        }
                    }
                },
                &batch);
            return batch.error;
        };
        if (input_.scheduler != nullptr) {
            return ParallelFor(*input_.scheduler, scratch_, level.groupCount, reduce);
        }

        const ErrorCode error = reduce(0, level.groupCount);
        return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
    }

    Result<void> ReduceOne(const Level& level, usize group, GroupReduction& out) noexcept {
        uint32 children[PolyteGroupMaxClusters] = {};
        const uint32 first = level.groupStarts[group];
        const uint32 count = level.groupStarts[group + 1] - first;
        if (count > PolyteGroupMaxClusters) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }

        for (uint32 index = 0; index < count; ++index) {
            children[index] = pending_[level.children[first + index]];
        }

        GroupReductionInput reduction;
        reduction.set = &dag_.set;
        reduction.children = Span<const uint32>(children, count);
        reduction.locked = level.locked.View().Slice(
            level.lockStarts[group], level.lockStarts[group + 1] - level.lockStarts[group]);
        for (const uint32 child : reduction.children) {
            reduction.level = math::Max(reduction.level, dag_.set.clusters[child].level);
        }

        SetVoxelInput(reduction);
        reduction.sectionCount = sectionCount_;
        reduction.lerpUvs = input_.lerpUvs;
        reduction.preserveArea = input_.preserveArea;
        reduction.maxEdgeLengthFactor = input_.maxEdgeLengthFactor;
        return ReducePolyteGroup(reduction, out);
    }

    void SetVoxelInput(GroupReductionInput& reduction) const noexcept {
        reduction.voxels = &input_.voxels;
        reduction.voxelSource = &voxelSource_;
        reduction.dropped = &dropped_;
    }

    // 하나만 남은 voxel cluster를 더 작게 줄인다. 아주 멀리서 픽셀보다 작은 voxel을 그리지 않게
    // 한다.
    Result<void> ShrinkVoxelRoot() noexcept {
        for (const uint32 limit : RootBrickLimits) {
            if (pending_.Size() != 1 || dag_.set.clusters[pending_[0]].brickCount <= limit) {
                continue;
            }

            const uint32 child = pending_[0];
            GroupReductionInput reduction;
            reduction.set = &dag_.set;
            reduction.children = Span<const uint32>(&child, 1);
            reduction.level = dag_.set.clusters[child].level;
            reduction.brickLimit = limit;
            reduction.shrinkRoot = true;
            SetVoxelInput(reduction);
            GroupReduction result(scratch_);
            auto reduced = ReducePolyteGroup(reduction, result);
            issue_ = issue_ == PolyteDagIssue::None ? result.issue : issue_;
            if (!reduced) {
                return reduced;
            }

            if (!result.reduced) {
                break;
            }

            Array<uint32> next(scratch_);
            if (auto added = AddParents(reduction.children, result, next); !added) {
                return added;
            }

            pending_ = Move(next);
        }

        return Result<void>::Success();
    }

    // 묶음을 더하고 자식에 번호를 준다. 부모 자리는 호출자가 채운다.
    Result<PolyteClusterGroup*> AddGroup(Span<const uint32> children) noexcept {
        PolyteSphere spheres[PolyteGroupMaxClusters];
        PolyteSphere lodSpheres[PolyteGroupMaxClusters];
        PolyteClusterGroup group;
        group.firstChild = static_cast<uint32>(dag_.groupClusters.Size());
        group.childCount = static_cast<uint32>(children.Size());
        const auto number = static_cast<uint32>(dag_.groups.Size());
        for (usize index = 0; index < children.Size(); ++index) {
            PolyteCluster& child = dag_.set.clusters[children[index]];
            child.group = number;
            spheres[index] = child.sphere;
            lodSpheres[index] = child.lodSphere;
            group.parentLodError = math::Max(group.parentLodError, child.lodError);
            group.level = math::Max(group.level, child.level);
        }

        group.sphere = EncloseSpheres(Span<const PolyteSphere>(spheres, children.Size()));
        group.lodSphere = EncloseSpheres(Span<const PolyteSphere>(lodSpheres, children.Size()));
        if (!dag_.groupClusters.TryAppend(children)) {
            return Result<PolyteClusterGroup*>::Failure(ErrorCode::OutOfMemory);
        }

        return dag_.groups.TryEmplaceBack(group);
    }

    Result<void> ReduceLevel() noexcept {
        Level level(scratch_);
        if (auto gathered = GatherLevel(level); !gathered) {
            return gathered;
        }

        if (auto grouped = GroupLevel(level, false); !grouped) {
            return grouped;
        }

        if (auto lockedBorders = LockBorders(level); !lockedBorders) {
            return lockedBorders;
        }

        Array<GroupReduction> results(scratch_);
        auto reduced = ReduceGroups(level, results);
        for (const GroupReduction& result : results) {
            issue_ = issue_ == PolyteDagIssue::None ? result.issue : issue_;
        }

        if (!reduced) {
            return reduced;
        }

        Array<uint32> next(scratch_);
        for (usize at = 0; at < level.groups.Size(); ++at) {
            if (level.groups[at] == NoOwner && !next.TryPushBack(pending_[at])) {
                return OutOfMemory();
            }
        }

        for (uint32 group = 0; group < level.groupCount; ++group) {
            uint32 children[PolyteGroupMaxClusters] = {};
            const uint32 first = level.groupStarts[group];
            const uint32 count = level.groupStarts[group + 1] - first;
            for (uint32 index = 0; index < count; ++index) {
                children[index] = pending_[level.children[first + index]];
            }

            const GroupReduction& result = results[group];
            const Span<const uint32> childList(children, count);
            if (!result.reduced) {
                // 줄지 않은 cluster는 다음 단계에서 다른 이웃과 다시 묶는다.
                if (!next.TryAppend(childList)) {
                    return OutOfMemory();
                }

                continue;
            }

            if (auto added = AddParents(childList, result, next); !added) {
                return added;
            }
        }

        pending_ = Move(next);
        return Result<void>::Success();
    }

    Result<void> AddParents(Span<const uint32> children, const GroupReduction& result,
                            Array<uint32>& next) noexcept {
        auto added = AddGroup(children);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        PolyteClusterGroup& group = *added.Value();
        group.parentLodError = math::Max(group.parentLodError, result.error);
        group.firstParent = static_cast<uint32>(dag_.set.clusters.Size());
        group.parentCount = static_cast<uint32>(result.parents.clusters.Size());
        if (auto appended = AppendClusterSet(result.parents, dag_.set); !appended) {
            return appended;
        }

        for (uint32 index = 0; index < group.parentCount; ++index) {
            PolyteCluster& parent = dag_.set.clusters[group.firstParent + index];
            parent.lodSphere = group.lodSphere;
            parent.lodError = group.parentLodError;
            parent.level = group.level + 1;
            parent.generatingGroup = static_cast<uint32>(dag_.groups.Size() - 1);
            if (!result.droppedStarts.IsEmpty()) {
                const uint32 first = result.droppedStarts[index];
                const uint32 count = result.droppedStarts[usize{index} + 1] - first;
                if (auto kept = dropped_.Set(group.firstParent + index,
                                             result.dropped.View().Slice(first, count));
                    !kept) {
                    return kept;
                }
            }

            if (!next.TryPushBack(group.firstParent + index)) {
                return OutOfMemory();
            }
        }

        return Result<void>::Success();
    }

    // 남은 cluster를 루트로 삼는다.
    Result<void> AddRoots() noexcept {
        dag_.rootClusters = static_cast<uint32>(pending_.Size());
        if (pending_.IsEmpty()) {
            return Result<void>::Success();
        }

        Level level(scratch_);
        if (auto gathered = GatherLevel(level); !gathered) {
            return gathered;
        }

        // 어느 묶음에도 들지 않은 cluster는 page에 놓이지 않는다. 여기서는 하나라도 묶는다.
        if (auto grouped = GroupLevel(level, true); !grouped) {
            return grouped;
        }

        for (uint32 number = 0; number < level.groupCount; ++number) {
            uint32 children[PolyteGroupMaxClusters] = {};
            const uint32 first = level.groupStarts[number];
            const uint32 count = level.groupStarts[number + 1] - first;
            if (count > PolyteGroupMaxClusters) {
                return Result<void>::Failure(ErrorCode::Overflow);
            }

            for (uint32 index = 0; index < count; ++index) {
                children[index] = pending_[level.children[first + index]];
            }

            auto added = AddGroup(Span<const uint32>(children, count));
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            added.Value()->parentLodError = PolyteRootError;
            added.Value()->root = true;
        }

        return Result<void>::Success();
    }

    const PolyteDagInput& input_;
    Allocator& scratch_;
    PolyteDag& dag_;
    PolyteDagIssue& issue_;
    // 아직 묶이지 않은 cluster 번호다.
    Array<uint32> pending_;
    // 원본 메시와, 그 메시에 쏘는 광선 구조다. voxel을 재는 묶음만 광선 구조를 쓴다.
    WorkMesh leaves_;
    VoxelSource voxelSource_;
    // 묶음을 줄이며 뺀 칸이다. 다음 단계가 칸을 찾을 때 쓴다.
    DroppedVoxels dropped_;
    uint32 sectionCount_ = 0;
};

struct BuildJob {
    DagBuilder* builder = nullptr;
    ErrorCode error = ErrorCode::None;
};

} // namespace polyte_dag_build

} // namespace

Result<void> BuildPolyteDag(const PolyteDagInput& input, PolyteDag& out,
                            PolyteDagIssue* issue) noexcept {
    const PolyteVoxelSettings& voxels = input.voxels;
    const bool validVoxels =
        !voxels.enabled || (voxels.rayCount != 0 && voxels.rayBackUp >= 0.0f &&
                            math::IsFinite(voxels.rayBackUp) && !input.preserveArea);
    if (!validVoxels || !math::IsFinite(input.maxEdgeLengthFactor) ||
        !polyte_build::ValidSource(input.vertices, input.indices, input.triangleSections,
                                   input.explicitTangents)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = out.groups.GetAllocator();
    PolyteDag built(allocator);
    PolyteDagIssue found = PolyteDagIssue::None;
    polyte_dag_build::DagBuilder builder(
        input, input.scratch != nullptr ? *input.scratch : allocator, built, found);
    polyte_dag_build::BuildJob job{&builder};
    platform::RunWithDeterministicFloatingPoint(
        [](void* context) noexcept {
            auto& run = *static_cast<polyte_dag_build::BuildJob*>(context);
            auto done = run.builder->Run();
            run.error = done ? ErrorCode::None : done.Error();
        },
        &job);
    if (issue != nullptr) {
        *issue = found;
    }

    if (job.error != ErrorCode::None) {
        return Result<void>::Failure(job.error);
    }

    out = Move(built);
    return Result<void>::Success();
}

} // namespace rocks
