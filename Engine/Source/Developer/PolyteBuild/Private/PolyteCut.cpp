#include <PolyteBuild/PolyteCut.h>

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Platform/FloatingPointEnvironment.h>

#include "PolyteClusterAppend.h"
#include "PolyteWorkMesh.h"

namespace rocks {

namespace {

namespace polyte_cut {

// voxel cluster가 맨 앞이고, 그다음은 오차가 큰 cluster가 앞에 오는 heap이다. 오차가 같으면 번호가
// 큰 것이 먼저다(같은 묶음에서 나온 cluster가 잇달아 나오고 결과가 늘 같다).
class ErrorHeap {
public:
    ErrorHeap(const PolyteDag& dag, Allocator& allocator) noexcept
        : clusters_(dag.set.clusters.View()), items_(allocator) {
    }

    bool IsEmpty() const noexcept {
        return items_.IsEmpty();
    }

    uint32 Top() const noexcept {
        return items_[0];
    }

    Span<const uint32> Items() const noexcept {
        return items_.View();
    }

    Result<void> Push(uint32 cluster) noexcept {
        if (auto pushed = items_.TryPushBack(cluster); !pushed) {
            return pushed;
        }

        usize at = items_.Size() - 1;
        while (at != 0 && Before(items_[at], items_[(at - 1) / 2])) {
            Swap(at, (at - 1) / 2);
            at = (at - 1) / 2;
        }

        return Result<void>::Success();
    }

    void Pop() noexcept {
        items_[0] = items_.Last();
        (void)items_.TryPopBack();
        usize at = 0;
        while (at * 2 + 1 < items_.Size()) {
            usize child = at * 2 + 1;
            child += child + 1 < items_.Size() && Before(items_[child + 1], items_[child]) ? 1 : 0;
            if (!Before(items_[child], items_[at])) {
                break;
            }

            Swap(at, child);
            at = child;
        }
    }

private:
    bool Before(uint32 a, uint32 b) const noexcept {
        if (clusters_[a].IsVoxels() != clusters_[b].IsVoxels()) {
            return clusters_[a].IsVoxels();
        }

        const float errorA = clusters_[a].lodError;
        const float errorB = clusters_[b].lodError;
        return errorA > errorB || (errorA == errorB && a > b);
    }

    void Swap(usize a, usize b) noexcept {
        const uint32 kept = items_[a];
        items_[a] = items_[b];
        items_[b] = kept;
    }

    Span<const PolyteCluster> clusters_;
    Array<uint32> items_;
};

// 절단면을 찾는다. expanded에는 절단면이거나 그 위인 cluster를 자식으로 가진 묶음을 1로 둔다.
Result<void> Find(const PolyteDag& dag, const PolyteCutTarget& target, Array<uint8>& expanded,
                  PolyteCut& out) noexcept {
    out.clusters.Clear();
    out.triangleCount = 0;
    out.error = 0.0f;
    if (auto filled = polyte_build::FillArray(expanded, dag.groups.Size(), uint8{0}); !filled) {
        return filled;
    }

    ErrorHeap heap(dag, expanded.GetAllocator());
    uint64 triangles = 0;
    float cutError = 0.0f;
    const auto open = [&](uint32 number) noexcept -> Result<void> {
        expanded[number] = 1;
        for (const uint32 child : dag.Children(dag.groups[number])) {
            triangles += dag.set.clusters[child].triangleCount;
            if (auto pushed = heap.Push(child); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    };
    for (uint32 number = 0; number < dag.groups.Size(); ++number) {
        if (dag.groups[number].root) {
            if (auto opened = open(number); !opened) {
                return opened;
            }
        }
    }

    const auto refine = [&]() noexcept -> Result<void> {
        const PolyteCluster& cluster = dag.set.clusters[heap.Top()];
        const uint32 group = cluster.generatingGroup;
        triangles -= cluster.triangleCount;
        heap.Pop();
        return expanded[group] == 0 ? open(group) : Result<void>::Success();
    };
    // voxel cluster는 목표와 상관없이 모두 펼친다. 삼각형 cluster의 자식은 늘 삼각형이고 voxel
    // cluster와 같은 묶음에서 나온 것은 모두 voxel이므로, 먼저 펼쳐도 절단면이 어긋나지 않는다.
    while (!heap.IsEmpty() && dag.set.clusters[heap.Top()].IsVoxels()) {
        if (auto refined = refine(); !refined) {
            return refined;
        }
    }

    cutError = heap.IsEmpty() ? 0.0f : dag.set.clusters[heap.Top()].lodError;
    uint64 targetTriangles = target.triangles;
    bool extended = target.extraTriangles == 0;
    while (!heap.IsEmpty()) {
        const PolyteCluster& cluster = dag.set.clusters[heap.Top()];
        if (cluster.generatingGroup == PolyteNoGroup) {
            break;
        }

        bool reached = triangles > targetTriangles || cutError < target.error;
        if (reached && !extended) {
            targetTriangles = triangles + target.extraTriangles;
            reached = false;
            extended = true;
        }

        // 같은 오차인 cluster는 함께 펼친다.
        if (reached && cluster.lodError < cutError) {
            break;
        }

        cutError = cluster.lodError;
        if (auto refined = refine(); !refined) {
            return refined;
        }
    }

    if (auto copied = out.clusters.TryAppend(heap.Items()); !copied) {
        return copied;
    }

    algo::Sort(out.clusters.View());
    out.triangleCount = static_cast<uint32>(triangles);
    out.error = heap.IsEmpty() ? 0.0f : dag.set.clusters[heap.Top()].lodError;
    return Result<void>::Success();
}

// 고른 묶음의 자식만 남긴 계층을 만든다.
Result<void> KeepExpanded(const PolyteDag& dag, Span<const uint8> expanded,
                          PolyteDag& out) noexcept {
    Allocator& allocator = out.groups.GetAllocator();
    Array<uint32> newGroups(allocator);
    Array<uint32> newClusters(allocator);
    if (!polyte_build::FillArray(newGroups, dag.groups.Size(), PolyteNoGroup) ||
        !polyte_build::FillArray(newClusters, dag.set.clusters.Size(), PolyteNoGroup)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    out.set.format = dag.set.format;
    out.set.voxelRoughness = dag.set.voxelRoughness;
    out.set.voxelCoverage = dag.set.voxelCoverage;
    out.boxMin = dag.boxMin;
    out.boxMax = dag.boxMax;
    out.surfaceArea = dag.surfaceArea;
    out.rootClusters = dag.rootClusters;
    out.boneCount = dag.boneCount;
    uint32 groupCount = 0;
    for (usize group = 0; group < dag.groups.Size(); ++group) {
        newGroups[group] = expanded[group] != 0 ? groupCount++ : PolyteNoGroup;
    }

    for (usize index = 0; index < dag.set.clusters.Size(); ++index) {
        const PolyteCluster& cluster = dag.set.clusters[index];
        if (newGroups[cluster.group] == PolyteNoGroup) {
            continue;
        }

        newClusters[index] = static_cast<uint32>(out.set.clusters.Size());
        if (auto appended = polyte_build::AppendCluster(dag.set, cluster, out.set); !appended) {
            return appended;
        }

        PolyteCluster& kept = out.set.clusters.Last();
        kept.group = newGroups[cluster.group];
        kept.generatingGroup = cluster.generatingGroup == PolyteNoGroup
                                   ? PolyteNoGroup
                                   : newGroups[cluster.generatingGroup];
        out.leafTriangles += kept.generatingGroup == PolyteNoGroup ? kept.triangleCount : 0;
    }

    for (usize index = 0; index < dag.groups.Size(); ++index) {
        if (newGroups[index] == PolyteNoGroup) {
            continue;
        }

        PolyteClusterGroup group = dag.groups[index];
        const Span<const uint32> children = dag.Children(group);
        group.firstChild = static_cast<uint32>(out.groupClusters.Size());
        group.firstParent = group.parentCount == 0 ? 0 : newClusters[group.firstParent];
        for (const uint32 child : children) {
            if (!out.groupClusters.TryPushBack(newClusters[child])) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        if (!out.groups.TryPushBack(group)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

} // namespace polyte_cut

} // namespace

Result<void> FindPolyteCut(const PolyteDag& dag, const PolyteCutTarget& target,
                           PolyteCut& out) noexcept {
    Array<uint8> expanded(out.clusters.GetAllocator());
    return polyte_cut::Find(dag, target, expanded, out);
}

double PolytePixelError(const PolyteCutView& view, const PolyteSphere& sphere,
                        float error) noexcept {
    const double distance =
        math::Max((Vec3d(sphere.center) - view.eye).Length() - static_cast<double>(sphere.radius),
                  view.nearDistance);
    return static_cast<double>(error) * view.pixelsPerUnit / distance;
}

Result<void> SelectPolyteCut(const PolyteDag& dag, const PolyteCutView& view,
                             PolyteCut& out) noexcept {
    out.clusters.Clear();
    out.triangleCount = 0;
    out.error = 0.0f;
    for (uint32 index = 0; index < dag.set.clusters.Size(); ++index) {
        const PolyteCluster& cluster = dag.set.clusters[index];
        const PolyteClusterGroup& group = dag.groups[cluster.group];
        // 잎보다 자세한 것은 없으므로 잎은 늘 충분하다.
        const bool fine =
            cluster.generatingGroup == PolyteNoGroup ||
            PolytePixelError(view, cluster.lodSphere, cluster.lodError) <= view.maxPixelError;
        const bool parentFine =
            !group.root &&
            PolytePixelError(view, group.lodSphere, group.parentLodError) <= view.maxPixelError;
        if (!fine || parentFine) {
            continue;
        }

        if (auto pushed = out.clusters.TryPushBack(index); !pushed) {
            return pushed;
        }

        out.triangleCount += cluster.triangleCount;
        out.error = math::Max(out.error, cluster.lodError);
    }

    return Result<void>::Success();
}

Result<void> TrimPolyteDag(PolyteDag& dag, const PolyteCutTarget& target) noexcept {
    Allocator& allocator = dag.groups.GetAllocator();
    Array<uint8> expanded(allocator);
    PolyteCut cut(allocator);
    if (auto found = polyte_cut::Find(dag, target, expanded, cut); !found) {
        return found;
    }

    PolyteDag trimmed(allocator);
    if (auto kept = polyte_cut::KeepExpanded(dag, expanded.View(), trimmed); !kept) {
        return kept;
    }

    dag = Move(trimmed);
    return Result<void>::Success();
}

float PolyteRelativeErrorUnit(const PolyteDag& dag) noexcept {
    const Vec3d extent = Vec3d(dag.boxMax) - Vec3d(dag.boxMin);
    const double boxArea = 2.0 * (extent.x * extent.y + extent.y * extent.z + extent.z * extent.x);
    return static_cast<float>(math::Sqrt(math::Min(2.0 * dag.surfaceArea, boxArea)) * 0.01);
}

} // namespace rocks
