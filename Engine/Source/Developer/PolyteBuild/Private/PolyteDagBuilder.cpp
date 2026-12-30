#include "PolyteDagBuilder.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <MeshReduction/MeshClusterBuild.h>
#include <Platform/FloatingPointEnvironment.h>
#include <PolyteBuild/PolyteAssembly.h>
#include <Task/ParallelFor.h>

#include "PolyteAttachedRoots.h"
#include "PolyteClusterAppend.h"
#include "PolyteSphereMath.h"
#include "PolyteWorkMesh.h"

namespace rocks::polyte_build {

namespace {

namespace polyte_dag_builder {

// 한 단계에서 cluster가 이 비율(64분의 1)보다 적게 줄면 멈춘 것으로 센다. 이어서 이만큼 멈추면
// 끝낸다. 줄지 않는 부분을 끝없이 다시 시도하지 않게 한다.
constexpr uint64 StallDivisor = 64;
constexpr uint32 MaxStalledLevels = 2;

// 하나 남은 voxel cluster를 줄일 brick 상한이다(UE ExtraVoxelLevels).
constexpr uint32 RootBrickLimits[] = {64, 32};

// 더 줄지 않을 때, 기다리는 붙임 가운데 가장 작은 오차의 이 배까지 함께 끼운다.
constexpr float ForcedErrorSpan = 2.0f;

Result<void> OutOfMemory() noexcept {
    return Result<void>::Failure(ErrorCode::OutOfMemory);
}

} // namespace polyte_dag_builder

} // namespace

DagBuilder::DagBuilder(const PolyteDagInput& settings, uint32 sectionCount, VoxelSurface& source,
                       const AttachedParts& parts, DroppedVoxels& dropped, Allocator& scratch,
                       PolyteDag& dag, PolyteDagIssue& issue) noexcept
    : settings_(settings), sectionCount_(sectionCount), source_(source), parts_(parts),
      dropped_(dropped), scratch_(scratch), dag_(dag), issue_(issue), voxelSource_(scratch),
      pending_(scratch), waiting_(scratch), unmerged_(scratch) {
}

Result<void> DagBuilder::Run(bool shrinkRoot) noexcept {
    using namespace polyte_dag_builder;
    if (auto built = BuildLeaves(); !built) {
        return built;
    }

    if (auto sorted = SortWaiting(); !sorted) {
        return sorted;
    }

    uint32 stalled = 0;
    bool exhausted = false;
    while (true) {
        const bool stuck = exhausted || PendingClusters() <= 1;
        auto joined = JoinAttachments(stuck);
        if (!joined) {
            return Result<void>::Failure(joined.Error());
        }

        if (joined.Value()) {
            stalled = 0;
            exhausted = false;
        } else if (stuck) {
            break;
        }

        const uint64 before = PendingClusters();
        if (before <= 1) {
            continue;
        }

        if (auto reduced = ReduceLevel(); !reduced) {
            return reduced;
        }

        const uint64 removed = before - PendingClusters();
        stalled = removed < before / StallDivisor ? stalled + 1 : 0;
        exhausted = removed == 0 || stalled >= MaxStalledLevels;
    }

    if (shrinkRoot) {
        if (auto shrunk = ShrinkVoxelRoot(); !shrunk) {
            return shrunk;
        }
    }

    return AddRoots();
}

float DagBuilder::ErrorOf(uint32 item) const noexcept {
    return IsAttachment(item) ? PlacementOf(item).Length(RootsOf(item).lodError)
                              : dag_.set.clusters[item].lodError;
}

uint64 DagBuilder::PendingClusters() const noexcept {
    uint64 count = 0;
    for (const uint32 item : pending_) {
        count += IsAttachment(item) ? RootsOf(item).clusters.Size() : 1;
    }

    return count;
}

Result<void> DagBuilder::BuildLeaves() noexcept {
    using namespace polyte_dag_builder;
    const WorkMesh& work = source_.Mesh();
    MeshClusterList list(scratch_);
    if (auto built = BuildMeshClusters(work.positions.View(), work.indices.View(),
                                       PolyteClusterLimits(), list);
        !built) {
        return built;
    }

    const auto first = static_cast<uint32>(dag_.set.clusters.Size());
    if (auto appended = AppendPolyteClusters(work, list, dag_.set, issue_); !appended) {
        return appended;
    }

    if (settings_.voxels.enabled) {
        if (auto built = source_.Build(); !built) {
            return built;
        }

        if (auto built = voxelSource_.Build(source_, parts_.surfaces, dag_.attachments.View());
            !built) {
            return built;
        }
    }

    leaves_.triangleCount = work.TriangleCount();
    for (uint32 index = first; index < dag_.set.clusters.Size(); ++index) {
        const PolyteCluster& cluster = dag_.set.clusters[index];
        leaves_.surfaceArea += static_cast<double>(cluster.surfaceArea);
        leaves_.boxMin = leaves_.empty ? cluster.boxMin
                                       : Vec3(math::Min(leaves_.boxMin.x, cluster.boxMin.x),
                                              math::Min(leaves_.boxMin.y, cluster.boxMin.y),
                                              math::Min(leaves_.boxMin.z, cluster.boxMin.z));
        leaves_.boxMax = leaves_.empty ? cluster.boxMax
                                       : Vec3(math::Max(leaves_.boxMax.x, cluster.boxMax.x),
                                              math::Max(leaves_.boxMax.y, cluster.boxMax.y),
                                              math::Max(leaves_.boxMax.z, cluster.boxMax.z));
        leaves_.empty = false;
        if (!pending_.TryPushBack(index)) {
            return OutOfMemory();
        }
    }

    return Result<void>::Success();
}

// 붙임을 오차가 작은 것부터 늘어놓는다. 합칠 수 없는 것은 따로 둔다.
Result<void> DagBuilder::SortWaiting() noexcept {
    using namespace polyte_dag_builder;
    for (uint32 attachment = 0; attachment < parts_.placements.Size(); ++attachment) {
        const uint32 item = attachment | AttachmentBit;
        const bool added =
            RootsOf(item).clusters.Size() > PolyteMaxPartRoots
                ? static_cast<bool>(unmerged_.TryPushBack(item))
                : static_cast<bool>(waiting_.TryPushBack(Waiting{ErrorOf(item), attachment}));
        if (!added) {
            return OutOfMemory();
        }
    }

    algo::Sort(waiting_.View(), [](const Waiting& a, const Waiting& b) noexcept {
        return a.lodError != b.lodError ? a.lodError < b.lodError : a.attachment < b.attachment;
    });
    return Result<void>::Success();
}

// 오차가 지금 단계와 맞는 붙임을 끼운다(11.3.3절). force면 하나 이상 끼운다. 끼운 것이 있으면
// 참이다.
Result<bool> DagBuilder::JoinAttachments(bool force) noexcept {
    using namespace polyte_dag_builder;
    if (nextWaiting_ == waiting_.Size()) {
        return Result<bool>::Success(false);
    }

    float limit = 0.0f;
    if (force) {
        limit = waiting_[nextWaiting_].lodError * ForcedErrorSpan;
    } else {
        Array<float> errors(scratch_);
        for (const uint32 item : pending_) {
            if (!errors.TryPushBack(ErrorOf(item))) {
                return Result<bool>::Failure(ErrorCode::OutOfMemory);
            }
        }

        algo::Sort(errors.View());
        limit = errors[errors.Size() / 2];
    }

    const usize before = nextWaiting_;
    for (; nextWaiting_ < waiting_.Size() && waiting_[nextWaiting_].lodError <= limit;
         ++nextWaiting_) {
        if (!pending_.TryPushBack(waiting_[nextWaiting_].attachment | AttachmentBit)) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<bool>::Success(nextWaiting_ != before);
}

// roots면 루트 묶음을 나눈다. 더 줄이지 않으므로 붙임도 하나로 센다. 어느 묶음에도 들지 않은 것은
// page에 놓이지 않으므로 혼자인 것도 묶는다.
Result<void> DagBuilder::GroupPending(bool roots, LevelGroups& groups) const noexcept {
    Array<LevelItem> items(scratch_);
    for (const uint32 pending : pending_) {
        LevelItem item;
        if (IsAttachment(pending)) {
            const PartRoots& part = RootsOf(pending);
            PlacementOf(pending).Box(part.boxMin, part.boxMax, item.boxMin, item.boxMax);
            item.weight = roots ? 1 : static_cast<uint32>(part.clusters.Size());
        } else {
            const PolyteCluster& cluster = dag_.set.clusters[pending];
            item.triangles = cluster.IsVoxels() ? nullptr : &cluster;
            item.boxMin = cluster.boxMin;
            item.boxMax = cluster.boxMax;
        }

        if (!items.TryPushBack(item)) {
            return polyte_dag_builder::OutOfMemory();
        }
    }

    return GroupPolyteLevel(dag_.set, items.View(), roots, groups);
}

Result<void> DagBuilder::ReduceLevel() noexcept {
    using namespace polyte_dag_builder;
    LevelGroups groups(scratch_);
    if (auto grouped = GroupPending(false, groups); !grouped) {
        return grouped;
    }

    Array<GroupReduction> results(scratch_);
    auto reduced = ReduceGroups(groups, results);
    for (const GroupReduction& result : results) {
        issue_ = issue_ == PolyteDagIssue::None ? result.issue : issue_;
    }

    if (!reduced) {
        return reduced;
    }

    Array<uint32> next(scratch_);
    for (const uint32 alone : groups.alone) {
        if (!next.TryPushBack(pending_[alone])) {
            return OutOfMemory();
        }
    }

    for (uint32 group = 0; group < groups.Count(); ++group) {
        uint32 items[PolyteGroupMaxClusters] = {};
        const Span<const uint32> children = groups.Children(group);
        for (usize index = 0; index < children.Size(); ++index) {
            items[index] = pending_[children[index]];
        }

        const Span<const uint32> itemList(items, children.Size());
        if (!results[group].reduced) {
            // 줄지 않은 것은 다음 단계에서 다른 이웃과 다시 묶는다.
            if (!next.TryAppend(itemList)) {
                return OutOfMemory();
            }

            continue;
        }

        if (auto added = AddParents(itemList, results[group], next); !added) {
            return added;
        }
    }

    pending_ = Move(next);
    return Result<void>::Success();
}

// 묶음마다 줄인다. 결과는 묶음 차례로 놓인다.
Result<void> DagBuilder::ReduceGroups(const LevelGroups& groups,
                                      Array<GroupReduction>& results) noexcept {
    if (!results.TryReserve(groups.Count())) {
        return polyte_dag_builder::OutOfMemory();
    }

    for (uint32 group = 0; group < groups.Count(); ++group) {
        (void)results.TryEmplaceBack(scratch_);
    }

    struct Batch {
        const DagBuilder* builder = nullptr;
        const LevelGroups* groups = nullptr;
        Span<GroupReduction> results;
        usize begin = 0;
        usize end = 0;
        ErrorCode error = ErrorCode::None;
    };

    const auto reduce = [&](usize begin, usize end) noexcept -> ErrorCode {
        Batch batch{this, &groups, results.View(), begin, end};
        platform::RunWithDeterministicFloatingPoint(
            [](void* context) noexcept {
                Batch& job = *static_cast<Batch*>(context);
                for (usize group = job.begin; group < job.end; ++group) {
                    if (auto done = job.builder->ReduceOne(*job.groups, static_cast<uint32>(group),
                                                           job.results[group]);
                        !done) {
                        job.error = done.Error();
                        return;
                    }
                }
            },
            &batch);
        return batch.error;
    };
    if (settings_.scheduler != nullptr) {
        return ParallelFor(*settings_.scheduler, scratch_, groups.Count(), reduce);
    }

    const ErrorCode error = reduce(0, groups.Count());
    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

Result<void> DagBuilder::ReduceOne(const LevelGroups& groups, uint32 group,
                                   GroupReduction& out) const noexcept {
    uint32 items[PolyteGroupMaxClusters] = {};
    const Span<const uint32> children = groups.Children(group);
    if (children.Size() > PolyteGroupMaxClusters) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    for (usize index = 0; index < children.Size(); ++index) {
        items[index] = pending_[children[index]];
    }

    return ReduceItems(Span<const uint32>(items, children.Size()), groups.Locked(group),
                       PolyteClusterMaxBricks, false, out);
}

Result<void> DagBuilder::ReduceItems(Span<const uint32> items, Span<const uint8> locked,
                                     uint32 brickLimit, bool shrinkRoot,
                                     GroupReduction& out) const noexcept {
    GroupReductionInput reduction;
    reduction.set = &dag_.set;
    reduction.children = items;
    reduction.locked = locked;
    reduction.sectionCount = sectionCount_;
    reduction.lerpUvs = settings_.lerpUvs;
    reduction.preserveArea = settings_.preserveArea;
    reduction.maxEdgeLengthFactor = settings_.maxEdgeLengthFactor;
    reduction.voxels = &settings_.voxels;
    reduction.voxelSource = &voxelSource_;
    reduction.dropped = &dropped_;
    reduction.brickLimit = brickLimit;
    reduction.shrinkRoot = shrinkRoot;
    bool placed = false;
    for (const uint32 item : items) {
        placed = placed || IsAttachment(item);
        reduction.level =
            math::Max(reduction.level,
                      IsAttachment(item) ? RootsOf(item).level : dag_.set.clusters[item].level);
    }

    return placed ? ReducePlaced(items, locked, reduction, out) : ReducePolyteGroup(reduction, out);
}

// 붙임을 메시 공간의 cluster로 펴서 줄인다.
Result<void> DagBuilder::ReducePlaced(Span<const uint32> items, Span<const uint8> locked,
                                      GroupReductionInput& reduction,
                                      GroupReduction& out) const noexcept {
    using namespace polyte_dag_builder;
    Allocator& allocator = out.parents.clusters.GetAllocator();
    PolyteClusterSet set(allocator);
    set.format = dag_.set.format;
    DroppedVoxels dropped(allocator);
    Array<uint32> children(allocator);
    Array<uint8> placedLocks(allocator);
    Array<const Placement*> placements(allocator);
    const auto add = [&](uint32 cluster, const Placement* placement) noexcept -> Result<void> {
        const auto number = static_cast<uint32>(children.Size());
        if (auto kept = dropped.Set(number, dropped_.Of(cluster)); !kept) {
            return kept;
        }

        return children.TryPushBack(number) ? placements.TryPushBack(placement) : OutOfMemory();
    };
    usize lockAt = 0;
    for (const uint32 item : items) {
        if (!IsAttachment(item)) {
            const PolyteCluster& cluster = dag_.set.clusters[item];
            const usize locks = cluster.IsVoxels() ? 0 : cluster.vertexCount;
            if (!AppendCluster(dag_.set, cluster, set) ||
                !placedLocks.TryAppend(locked.Slice(lockAt, locks)) || !add(item, nullptr)) {
                return OutOfMemory();
            }

            lockAt += locks;
            continue;
        }

        const PolyteAttachment& attachment = dag_.attachments[item & ~AttachmentBit];
        const Placement& placement = PlacementOf(item);
        for (const uint32 root : RootsOf(item).clusters) {
            const PolyteCluster& cluster = dag_.set.clusters[root];
            const usize locks = cluster.IsVoxels() ? 0 : cluster.vertexCount;
            if (!AppendPlacedCluster(dag_.set, cluster, attachment, placement, set) ||
                !placedLocks.TryResize(placedLocks.Size() + locks) || !add(root, &placement)) {
                return OutOfMemory();
            }
        }
    }

    reduction.set = &set;
    reduction.children = children.View();
    reduction.locked = placedLocks.View();
    reduction.placements = placements.View();
    reduction.dropped = &dropped;
    return ReducePolyteGroup(reduction, out);
}

// 하나만 남은 voxel cluster를 더 작게 줄인다. 아주 멀리서 픽셀보다 작은 voxel을 그리지 않게 한다.
Result<void> DagBuilder::ShrinkVoxelRoot() noexcept {
    using namespace polyte_dag_builder;
    for (const uint32 limit : RootBrickLimits) {
        if (!unmerged_.IsEmpty() || PendingClusters() != 1) {
            return Result<void>::Success();
        }

        const uint32 item = pending_[0];
        const uint32 root = IsAttachment(item) ? RootsOf(item).clusters[0] : item;
        if (dag_.set.clusters[root].brickCount <= limit) {
            continue;
        }

        GroupReduction result(scratch_);
        auto reduced = ReduceItems(Span<const uint32>(&item, 1), {}, limit, true, result);
        issue_ = issue_ == PolyteDagIssue::None ? result.issue : issue_;
        if (!reduced) {
            return reduced;
        }

        if (!result.reduced) {
            break;
        }

        Array<uint32> next(scratch_);
        if (auto added = AddParents(Span<const uint32>(&item, 1), result, next); !added) {
            return added;
        }

        pending_ = Move(next);
    }

    return Result<void>::Success();
}

// 묶음을 더하고 자식에 번호를 준다. 부모 자리는 호출자가 채운다.
Result<PolyteClusterGroup*> DagBuilder::AddGroup(Span<const uint32> items) noexcept {
    PolyteSphere spheres[PolyteGroupMaxClusters];
    PolyteSphere lodSpheres[PolyteGroupMaxClusters];
    PolyteClusterGroup group;
    group.firstChild = static_cast<uint32>(dag_.groupClusters.Size());
    group.firstAttachment = static_cast<uint32>(dag_.groupAttachments.Size());
    const auto number = static_cast<uint32>(dag_.groups.Size());
    for (usize index = 0; index < items.Size(); ++index) {
        const uint32 item = items[index];
        group.parentLodError = math::Max(group.parentLodError, ErrorOf(item));
        if (IsAttachment(item)) {
            const PartRoots& part = RootsOf(item);
            const Placement& placement = PlacementOf(item);
            const uint32 attachment = item & ~AttachmentBit;
            dag_.attachments[attachment].group = number;
            spheres[index] = placement.Sphere(part.sphere);
            lodSpheres[index] = placement.Sphere(part.lodSphere);
            group.level = math::Max(group.level, part.level);
            ++group.attachmentCount;
            if (!dag_.groupAttachments.TryPushBack(attachment)) {
                return Result<PolyteClusterGroup*>::Failure(ErrorCode::OutOfMemory);
            }

            continue;
        }

        PolyteCluster& child = dag_.set.clusters[item];
        child.group = number;
        spheres[index] = child.sphere;
        lodSpheres[index] = child.lodSphere;
        group.level = math::Max(group.level, child.level);
        ++group.childCount;
        if (!dag_.groupClusters.TryPushBack(item)) {
            return Result<PolyteClusterGroup*>::Failure(ErrorCode::OutOfMemory);
        }
    }

    group.sphere = EncloseSpheres(Span<const PolyteSphere>(spheres, items.Size()));
    group.lodSphere = EncloseSpheres(Span<const PolyteSphere>(lodSpheres, items.Size()));
    return dag_.groups.TryEmplaceBack(group);
}

Result<void> DagBuilder::AddParents(Span<const uint32> items, const GroupReduction& result,
                                    Array<uint32>& next) noexcept {
    auto added = AddGroup(items);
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
            return polyte_dag_builder::OutOfMemory();
        }
    }

    return Result<void>::Success();
}

// 남은 것을 루트로 삼는다.
Result<void> DagBuilder::AddRoots() noexcept {
    if (auto appended = pending_.TryAppend(unmerged_.View()); !appended) {
        return appended;
    }

    dag_.rootClusters = static_cast<uint32>(PendingClusters());
    if (pending_.IsEmpty()) {
        return Result<void>::Success();
    }

    LevelGroups groups(scratch_);
    if (auto grouped = GroupPending(true, groups); !grouped) {
        return grouped;
    }

    for (uint32 number = 0; number < groups.Count(); ++number) {
        uint32 items[PolyteGroupMaxClusters] = {};
        const Span<const uint32> children = groups.Children(number);
        if (children.Size() > PolyteGroupMaxClusters) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }

        for (usize index = 0; index < children.Size(); ++index) {
            items[index] = pending_[children[index]];
        }

        auto added = AddGroup(Span<const uint32>(items, children.Size()));
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        added.Value()->parentLodError = PolyteRootError;
        added.Value()->root = true;
    }

    return Result<void>::Success();
}

} // namespace rocks::polyte_build
