#include "PolyteLevelGroups.h"

#include <Base/NumericLimits.h>
#include <MeshReduction/MeshClusterBuild.h>
#include <MeshReduction/MeshVertexOrder.h>
#include <PolyteBuild/PolyteDag.h>

#include "PolyteBoxPartition.h"
#include "PolyteWorkMesh.h"

namespace rocks::polyte_build {

namespace {

namespace polyte_level_groups {

// 상자로 묶는 것(voxel cluster, 붙임)의 가장 작은 묶음이다. 이보다 작으면 줄지 않아 같은 자리에서
// 멈춘다.
constexpr uint32 MinBoxGroup = 8;

constexpr uint32 NoGroup = NumericLimits<uint32>::Max();

Result<void> OutOfMemory() noexcept {
    return Result<void>::Failure(ErrorCode::OutOfMemory);
}

class Grouper {
public:
    Grouper(const PolyteClusterSet& set, Span<const LevelItem> items, LevelGroups& out) noexcept
        : set_(set), items_(items), out_(out), scratch_(out.starts.GetAllocator()),
          positions_(scratch_), indices_(scratch_), clusters_(scratch_), groups_(scratch_) {
    }

    Result<void> Run(bool keepAlone) noexcept {
        if (auto gathered = Gather(); !gathered) {
            return gathered;
        }

        if (auto grouped = Group(keepAlone); !grouped) {
            return grouped;
        }

        if (auto listed = ListChildren(); !listed) {
            return listed;
        }

        return LockBorders();
    }

private:
    // 삼각형 cluster의 정점과 삼각형을 이어 붙인다.
    Result<void> Gather() noexcept {
        for (const LevelItem& item : items_) {
            const auto firstVertex = static_cast<uint32>(positions_.Size());
            MeshCluster cluster;
            cluster.firstTriangle = static_cast<uint32>(indices_.Size() / 3);
            if (item.triangles != nullptr) {
                cluster.triangleCount = item.triangles->triangleCount;
                cluster.vertexCount = item.triangles->vertexCount;
            }

            if (!clusters_.TryPushBack(cluster)) {
                return OutOfMemory();
            }

            if (item.triangles == nullptr) {
                continue;
            }

            if (!positions_.TryAppend(set_.Positions(*item.triangles)) ||
                !indices_.TryEnsureCapacity(indices_.Size() +
                                            static_cast<usize>(cluster.triangleCount) * 3)) {
                return OutOfMemory();
            }

            for (const uint8 vertex : set_.Triangles(*item.triangles)) {
                (void)indices_.TryPushBack(firstVertex + vertex);
            }
        }

        return Result<void>::Success();
    }

    // 삼각형과 나머지를 따로 묶는다. 하나뿐인 삼각형 cluster는 상자로 묶는 쪽에 넣는다.
    Result<void> Group(bool keepAlone) noexcept {
        if (auto filled = FillArray(groups_, items_.Size(), uint32{0}); !filled) {
            return filled;
        }

        uint64 weight = 0;
        for (const LevelItem& item : items_) {
            weight += item.weight;
        }

        groupCount_ = 1;
        if (weight <= PolyteGroupMaxClusters) {
            return Result<void>::Success();
        }

        groupCount_ = 0;
        Array<uint32> triangles(scratch_);
        Array<uint32> boxes(scratch_);
        for (uint32 at = 0; at < items_.Size(); ++at) {
            Array<uint32>& kind = items_[at].triangles != nullptr ? triangles : boxes;
            if (!kind.TryPushBack(at)) {
                return OutOfMemory();
            }
        }

        if (triangles.Size() == 1) {
            if (!boxes.TryPushBack(triangles[0])) {
                return OutOfMemory();
            }

            triangles.Clear();
        }

        if (auto grouped = GroupTriangles(triangles.View()); !grouped) {
            return grouped;
        }

        return GroupBoxes(boxes.View(), keepAlone);
    }

    // which는 항목의 번호다. 묶음 번호는 지금까지의 수에 이어 준다.
    Result<void> GroupTriangles(Span<const uint32> which) noexcept {
        if (which.IsEmpty()) {
            return Result<void>::Success();
        }

        Array<MeshCluster> clusters(scratch_);
        Array<uint32> groups(scratch_);
        for (const uint32 at : which) {
            if (!clusters.TryPushBack(clusters_[at])) {
                return OutOfMemory();
            }
        }

        if (auto filled = FillArray(groups, which.Size(), uint32{0}); !filled) {
            return filled;
        }

        uint32 added = 1;
        if (which.Size() > PolyteGroupMaxClusters) {
            auto grouped =
                PartitionMeshClusters(positions_.View(), indices_.View(), clusters.View(),
                                      PolyteGroupTargetClusters, groups.View());
            if (!grouped) {
                return Result<void>::Failure(grouped.Error());
            }

            added = grouped.Value();
        }

        for (usize index = 0; index < which.Size(); ++index) {
            groups_[which[index]] = groupCount_ + groups[index];
        }

        groupCount_ += added;
        return Result<void>::Success();
    }

    Result<void> GroupBoxes(Span<const uint32> which, bool keepAlone) noexcept {
        if (which.Size() == 1 && items_[which[0]].weight == 1 && !keepAlone) {
            groups_[which[0]] = NoGroup;
            return out_.alone.TryPushBack(which[0]);
        }

        Array<PartitionBox> boxes(scratch_);
        for (const uint32 at : which) {
            const LevelItem& item = items_[at];
            if (!boxes.TryPushBack(PartitionBox{item.boxMin, item.boxMax, item.weight})) {
                return OutOfMemory();
            }
        }

        BoxPartitionLimits limits;
        limits.maxItems = PolyteGroupMaxClusters;
        limits.maxWeight = PolyteGroupMaxClusters;
        limits.minWeight = MinBoxGroup;
        BoxPartition parts(scratch_);
        auto split = PartitionBoxes(boxes.View(), limits, parts);
        if (!split) {
            return Result<void>::Failure(split.Error());
        }

        // 무게가 상한의 절반을 넘는 항목이 없으므로 늘 가를 수 있다.
        if (!split.Value()) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }

        for (uint32 part = 0; part < parts.PartCount(); ++part) {
            for (const uint32 index : parts.Part(part)) {
                groups_[which[index]] = groupCount_ + part;
            }
        }

        groupCount_ += parts.PartCount();
        return Result<void>::Success();
    }

    Result<void> ListChildren() noexcept {
        Array<uint32> next(scratch_);
        if (!FillArray(out_.starts, usize{groupCount_} + 1, uint32{0}) ||
            !FillArray(out_.children, groups_.Size(), uint32{0})) {
            return OutOfMemory();
        }

        for (const uint32 group : groups_) {
            if (group != NoGroup) {
                ++out_.starts[usize{group} + 1];
            }
        }

        for (uint32 group = 0; group < groupCount_; ++group) {
            out_.starts[usize{group} + 1] += out_.starts[group];
        }

        if (!next.TryAppend(out_.starts.View())) {
            return OutOfMemory();
        }

        for (usize at = 0; at < groups_.Size(); ++at) {
            if (groups_[at] != NoGroup) {
                out_.children[next[groups_[at]]++] = static_cast<uint32>(at);
            }
        }

        return Result<void>::Success();
    }

    // 다른 묶음과 함께 쓰는 위치를 잠근다.
    Result<void> LockBorders() noexcept {
        const usize vertices = positions_.Size();
        Array<uint32> owners(scratch_);
        Array<uint32> firstGroup(scratch_);
        Array<uint8> shared(scratch_);
        Array<usize> starts(scratch_);
        if (!FillArray(owners, vertices, NoGroup) || !FillArray(firstGroup, vertices, NoGroup) ||
            !FillArray(shared, vertices, uint8{0}) || !out_.locked.TryReserve(vertices) ||
            !out_.lockStarts.TryReserve(usize{groupCount_} + 1) ||
            !starts.TryReserve(clusters_.Size())) {
            return OutOfMemory();
        }

        if (auto found = FindSharedPositions(positions_.View(), owners.View()); !found) {
            return found;
        }

        usize vertex = 0;
        for (usize at = 0; at < clusters_.Size(); ++at) {
            (void)starts.TryPushBack(vertex);
            const uint32 group = groups_[at];
            for (uint32 index = 0; index < clusters_[at].vertexCount; ++index, ++vertex) {
                const uint32 owner = owners[vertex];
                shared[owner] |= firstGroup[owner] != NoGroup && firstGroup[owner] != group ? 1 : 0;
                firstGroup[owner] = group;
            }
        }

        for (uint32 group = 0; group < groupCount_; ++group) {
            (void)out_.lockStarts.TryPushBack(out_.locked.Size());
            for (const uint32 child : out_.Children(group)) {
                for (uint32 index = 0; index < clusters_[child].vertexCount; ++index) {
                    (void)out_.locked.TryPushBack(shared[owners[starts[child] + index]]);
                }
            }
        }

        (void)out_.lockStarts.TryPushBack(out_.locked.Size());
        return Result<void>::Success();
    }

    const PolyteClusterSet& set_;
    Span<const LevelItem> items_;
    LevelGroups& out_;
    Allocator& scratch_;
    Array<Vec3> positions_;
    Array<uint32> indices_;
    Array<MeshCluster> clusters_;
    // 항목마다의 묶음 번호다. 이번 단계에 줄이지 않는 것은 NoGroup이다.
    Array<uint32> groups_;
    uint32 groupCount_ = 0;
};

} // namespace polyte_level_groups

} // namespace

Result<void> GroupPolyteLevel(const PolyteClusterSet& set, Span<const LevelItem> items,
                              bool keepAlone, LevelGroups& out) noexcept {
    return polyte_level_groups::Grouper(set, items, out).Run(keepAlone);
}

} // namespace rocks::polyte_build
