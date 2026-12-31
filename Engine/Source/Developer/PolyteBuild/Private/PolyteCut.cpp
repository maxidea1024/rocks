#include <PolyteBuild/PolyteCut.h>

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>

#include "PolyteClusterAppend.h"
#include "PolytePlacement.h"
#include "PolyteWorkMesh.h"

namespace rocks {

namespace {

namespace polyte_cut {

// 절단면에 든 cluster 하나다. order는 붙임이 없으면 0이고 있으면 붙임 번호 + 1이다.
struct CutItem {
    uint32 cluster = 0;
    uint32 order = 0;
    // 메시 공간의 오차다.
    float lodError = 0.0f;
    bool voxels = false;
};

CutItem ItemOf(const PolyteDag& dag, uint32 cluster, uint32 order) noexcept {
    const PolyteCluster& source = dag.set.clusters[cluster];
    CutItem item;
    item.cluster = cluster;
    item.order = order;
    item.lodError =
        order == 0 ? source.lodError : source.lodError * dag.attachments[order - 1].stretch;
    item.voxels = source.IsVoxels();
    return item;
}

// voxel cluster가 맨 앞이고, 그다음은 오차가 큰 cluster가 앞에 오는 heap이다. 오차가 같으면 번호가
// 큰 것이 먼저다(결과가 늘 같다).
class ErrorHeap {
public:
    explicit ErrorHeap(Allocator& allocator) noexcept : items_(allocator) {
    }

    bool IsEmpty() const noexcept {
        return items_.IsEmpty();
    }

    const CutItem& Top() const noexcept {
        return items_[0];
    }

    Span<const CutItem> Items() const noexcept {
        return items_.View();
    }

    Result<void> Push(const CutItem& item) noexcept {
        if (auto pushed = items_.TryPushBack(item); !pushed) {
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
    static bool Before(const CutItem& a, const CutItem& b) noexcept {
        if (a.voxels != b.voxels) {
            return a.voxels;
        }

        if (a.lodError != b.lodError) {
            return a.lodError > b.lodError;
        }

        return a.order != b.order ? a.order > b.order : a.cluster > b.cluster;
    }

    void Swap(usize a, usize b) noexcept {
        const CutItem kept = items_[a];
        items_[a] = items_[b];
        items_[b] = kept;
    }

    Array<CutItem> items_;
};

// 펼친 묶음이다: 절단면이거나 그 위인 cluster를 자식으로 가진 것이다. 부품의 묶음은 붙임마다 따로
// 적는다.
class ExpandedGroups {
public:
    explicit ExpandedGroups(Allocator& allocator) noexcept : starts_(allocator), words_(allocator) {
    }

    Result<void> Reset(const PolyteDag& dag) noexcept {
        starts_.Clear();
        uint64 count = dag.groups.Size();
        for (const PolyteAttachment& attachment : dag.attachments) {
            const PolyteAssemblyPart& part = dag.parts[attachment.part];
            // 묶음 번호를 바로 더할 수 있게 부품의 첫 번호를 뺀 자리를 적는다.
            if (auto pushed = starts_.TryPushBack(count - part.firstGroup); !pushed) {
                return pushed;
            }

            count += part.groupCount;
        }

        return polyte_build::FillArray(words_, static_cast<usize>((count + 63) / 64), uint64{0});
    }

    bool Has(uint32 group, uint32 order) const noexcept {
        const uint64 at = PlaceOf(group, order);
        return (words_[static_cast<usize>(at / 64)] >> (at % 64) & 1) != 0;
    }

    void Add(uint32 group, uint32 order) noexcept {
        const uint64 at = PlaceOf(group, order);
        words_[static_cast<usize>(at / 64)] |= uint64{1} << (at % 64);
    }

private:
    uint64 PlaceOf(uint32 group, uint32 order) const noexcept {
        return order == 0 ? group : starts_[order - 1] + group;
    }

    // 붙임마다의 자리다.
    Array<uint64> starts_;
    Array<uint64> words_;
};

class CutFinder {
public:
    CutFinder(const PolyteDag& dag, const PolyteCutTarget& target, ExpandedGroups& expanded,
              PolyteCut& out) noexcept
        : dag_(dag), target_(target), expanded_(expanded), out_(out),
          heap_(out.clusters.GetAllocator()), leaves_(out.clusters.GetAllocator()) {
    }

    Result<void> Run() noexcept {
        if (auto reset = expanded_.Reset(dag_); !reset) {
            return reset;
        }

        for (uint32 number = dag_.FirstMeshGroup(); number < dag_.groups.Size(); ++number) {
            if (dag_.groups[number].root) {
                if (auto opened = Open(number, 0); !opened) {
                    return opened;
                }
            }
        }

        // voxel cluster는 목표와 상관없이 모두 펼친다. 삼각형 cluster의 자식은 늘 삼각형이고 voxel
        // cluster와 같은 묶음에서 나온 것은 모두 voxel이므로, 먼저 펼쳐도 절단면이 어긋나지 않는다.
        while (!heap_.IsEmpty() && heap_.Top().voxels) {
            if (auto refined = Refine(); !refined) {
                return refined;
            }
        }

        if (auto reached = RefineToTarget(); !reached) {
            return reached;
        }

        return Write();
    }

private:
    // 묶음의 자식을 절단면에 넣는다. 묶음이 가진 붙임은 부품의 루트 묶음을 펼친 것이다.
    Result<void> Open(uint32 number, uint32 order) noexcept {
        expanded_.Add(number, order);
        const PolyteClusterGroup& group = dag_.groups[number];
        for (const uint32 child : dag_.Children(group)) {
            if (auto pushed = Push(child, order); !pushed) {
                return pushed;
            }
        }

        for (const uint32 attachment : dag_.Attachments(group)) {
            const PolyteAssemblyPart& part = dag_.parts[dag_.attachments[attachment].part];
            // 루트 묶음은 부품의 끝에 모여 있다.
            for (uint32 root = part.firstGroup + part.groupCount;
                 root != part.firstGroup && dag_.groups[root - 1].root; --root) {
                expanded_.Add(root - 1, attachment + 1);
                for (const uint32 child : dag_.Children(dag_.groups[root - 1])) {
                    if (auto pushed = Push(child, attachment + 1); !pushed) {
                        return pushed;
                    }
                }
            }
        }

        return Result<void>::Success();
    }

    Result<void> Push(uint32 cluster, uint32 order) noexcept {
        triangles_ += dag_.set.clusters[cluster].triangleCount;
        const CutItem item = ItemOf(dag_, cluster, order);
        return dag_.set.clusters[cluster].generatingGroup == PolyteNoGroup
                   ? leaves_.TryPushBack(item)
                   : heap_.Push(item);
    }

    Result<void> Refine() noexcept {
        const CutItem item = heap_.Top();
        const PolyteCluster& cluster = dag_.set.clusters[item.cluster];
        triangles_ -= cluster.triangleCount;
        heap_.Pop();
        return expanded_.Has(cluster.generatingGroup, item.order)
                   ? Result<void>::Success()
                   : Open(cluster.generatingGroup, item.order);
    }

    Result<void> RefineToTarget() noexcept {
        float cutError = heap_.IsEmpty() ? 0.0f : heap_.Top().lodError;
        uint64 targetTriangles = target_.triangles;
        bool extended = target_.extraTriangles == 0;
        while (!heap_.IsEmpty()) {
            const CutItem& top = heap_.Top();
            bool reached = triangles_ > targetTriangles || cutError < target_.error;
            if (reached && !extended) {
                targetTriangles = triangles_ + target_.extraTriangles;
                reached = false;
                extended = true;
            }

            // 같은 오차인 cluster는 함께 펼친다.
            if (reached && top.lodError < cutError) {
                break;
            }

            cutError = top.lodError;
            if (auto refined = Refine(); !refined) {
                return refined;
            }
        }

        return Result<void>::Success();
    }

    Result<void> Write() noexcept {
        Array<uint64> keys(out_.clusters.GetAllocator());
        out_.clusters.Clear();
        out_.attachments.Clear();
        out_.error = 0.0f;
        const auto add = [&](const CutItem& item) noexcept {
            out_.error = math::Max(out_.error, item.lodError);
            return keys.TryPushBack(static_cast<uint64>(item.order) << 32 | item.cluster);
        };
        for (const CutItem& item : heap_.Items()) {
            if (auto added = add(item); !added) {
                return added;
            }
        }

        for (const CutItem& item : leaves_) {
            if (auto added = add(item); !added) {
                return added;
            }
        }

        algo::Sort(keys.View());
        if (!out_.clusters.TryReserve(keys.Size()) || !out_.attachments.TryReserve(keys.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (const uint64 key : keys) {
            const auto order = static_cast<uint32>(key >> 32);
            (void)out_.clusters.TryPushBack(static_cast<uint32>(key));
            (void)out_.attachments.TryPushBack(order == 0 ? PolyteNoAttachment : order - 1);
        }

        out_.triangleCount = triangles_;
        return Result<void>::Success();
    }

    const PolyteDag& dag_;
    const PolyteCutTarget& target_;
    ExpandedGroups& expanded_;
    PolyteCut& out_;
    ErrorHeap heap_;
    // 절단면에 든 잎이다. 더 펼칠 수 없으므로 heap에 넣지 않는다.
    Array<CutItem> leaves_;
    uint64 triangles_ = 0;
};

Result<void> Find(const PolyteDag& dag, const PolyteCutTarget& target, ExpandedGroups& expanded,
                  PolyteCut& out) noexcept {
    return CutFinder(dag, target, expanded, out).Run();
}

// 고른 묶음의 자식만 남긴 계층을 만든다.
class DagTrimmer {
public:
    DagTrimmer(const PolyteDag& dag, const ExpandedGroups& expanded, PolyteDag& out) noexcept
        : dag_(dag), expanded_(expanded), out_(out), allocator_(out.groups.GetAllocator()),
          newGroups_(allocator_), newClusters_(allocator_), newParts_(allocator_),
          newAttachments_(allocator_) {
    }

    Result<void> Run() noexcept {
        if (!polyte_build::FillArray(newGroups_, dag_.groups.Size(), PolyteNoGroup) ||
            !polyte_build::FillArray(newClusters_, dag_.set.clusters.Size(), PolyteNoGroup) ||
            !polyte_build::FillArray(newParts_, dag_.parts.Size(), PolyteNoGroup) ||
            !polyte_build::FillArray(newAttachments_, dag_.attachments.Size(), PolyteNoGroup)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        out_.set.format = dag_.set.format;
        out_.set.voxelRoughness = dag_.set.voxelRoughness;
        out_.set.voxelCoverage = dag_.set.voxelCoverage;
        out_.boxMin = dag_.boxMin;
        out_.boxMax = dag_.boxMax;
        out_.surfaceArea = dag_.surfaceArea;
        out_.rootClusters = dag_.rootClusters;
        out_.boneCount = dag_.boneCount;
        NumberGroups();
        if (auto kept = KeepClusters(); !kept) {
            return kept;
        }

        if (auto kept = KeepParts(); !kept) {
            return kept;
        }

        return KeepGroups();
    }

private:
    // 부품의 묶음은 남는 붙임 가운데 하나라도 펼쳤으면 남긴다. 붙임은 자기 묶음을 펼쳤으면 남는다.
    void NumberGroups() noexcept {
        for (uint32 attachment = 0; attachment < dag_.attachments.Size(); ++attachment) {
            const PolyteAttachment& source = dag_.attachments[attachment];
            if (!expanded_.Has(source.group, 0)) {
                continue;
            }

            const PolyteAssemblyPart& part = dag_.parts[source.part];
            newParts_[source.part] = 0;
            newAttachments_[attachment] = 0;
            for (uint32 index = 0; index < part.groupCount; ++index) {
                const uint32 group = part.firstGroup + index;
                if (expanded_.Has(group, attachment + 1)) {
                    newGroups_[group] = 0;
                }
            }
        }

        for (uint32 group = dag_.FirstMeshGroup(); group < dag_.groups.Size(); ++group) {
            if (expanded_.Has(group, 0)) {
                newGroups_[group] = 0;
            }
        }

        Number(newGroups_.View());
        Number(newParts_.View());
        Number(newAttachments_.View());
    }

    static void Number(Span<uint32> kept) noexcept {
        uint32 count = 0;
        for (uint32& number : kept) {
            number = number != PolyteNoGroup ? count++ : PolyteNoGroup;
        }
    }

    Result<void> KeepClusters() noexcept {
        for (usize index = 0; index < dag_.set.clusters.Size(); ++index) {
            const PolyteCluster& cluster = dag_.set.clusters[index];
            if (newGroups_[cluster.group] == PolyteNoGroup) {
                continue;
            }

            newClusters_[index] = static_cast<uint32>(out_.set.clusters.Size());
            if (auto appended = polyte_build::AppendCluster(dag_.set, cluster, out_.set);
                !appended) {
                return appended;
            }

            PolyteCluster& kept = out_.set.clusters.Last();
            kept.group = newGroups_[cluster.group];
            kept.generatingGroup = cluster.generatingGroup == PolyteNoGroup
                                       ? PolyteNoGroup
                                       : newGroups_[cluster.generatingGroup];
        }

        return Result<void>::Success();
    }

    Result<void> KeepParts() noexcept {
        uint32 firstCluster = 0;
        uint32 firstGroup = 0;
        for (usize index = 0; index < dag_.parts.Size(); ++index) {
            const PolyteAssemblyPart& source = dag_.parts[index];
            if (newParts_[index] == PolyteNoGroup) {
                continue;
            }

            PolyteAssemblyPart part = source;
            part.firstCluster = firstCluster;
            part.firstGroup = firstGroup;
            part.clusterCount =
                CountKept(newClusters_.View(), source.firstCluster, source.clusterCount);
            part.groupCount = CountKept(newGroups_.View(), source.firstGroup, source.groupCount);
            part.unmergedAttachments = 0;
            part.leafTriangles = 0;
            firstCluster += part.clusterCount;
            firstGroup += part.groupCount;
            for (uint32 cluster = part.firstCluster; cluster < firstCluster; ++cluster) {
                part.leafTriangles += LeafTriangles(cluster);
            }

            if (auto pushed = out_.parts.TryPushBack(part); !pushed) {
                return pushed;
            }
        }

        for (uint32 cluster = firstCluster; cluster < out_.set.clusters.Size(); ++cluster) {
            out_.leafTriangles += LeafTriangles(cluster);
        }

        for (usize index = 0; index < dag_.attachments.Size(); ++index) {
            if (newAttachments_[index] == PolyteNoGroup) {
                continue;
            }

            PolyteAttachment attachment = dag_.attachments[index];
            const bool unmerged = dag_.groups[attachment.group].root;
            attachment.part = newParts_[attachment.part];
            attachment.group = newGroups_[attachment.group];
            PolyteAssemblyPart& part = out_.parts[attachment.part];
            part.unmergedAttachments += unmerged ? 1 : 0;
            out_.leafTriangles += part.leafTriangles;
            if (auto pushed = out_.attachments.TryPushBack(attachment); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    static uint32 CountKept(Span<const uint32> numbers, uint32 first, uint32 count) noexcept {
        uint32 kept = 0;
        for (const uint32 number : numbers.Slice(first, count)) {
            kept += number != PolyteNoGroup ? 1 : 0;
        }

        return kept;
    }

    uint32 LeafTriangles(uint32 cluster) const noexcept {
        const PolyteCluster& kept = out_.set.clusters[cluster];
        return kept.generatingGroup == PolyteNoGroup ? kept.triangleCount : 0;
    }

    Result<void> KeepGroups() noexcept {
        for (usize index = 0; index < dag_.groups.Size(); ++index) {
            if (newGroups_[index] == PolyteNoGroup) {
                continue;
            }

            PolyteClusterGroup group = dag_.groups[index];
            const Span<const uint32> children = dag_.Children(group);
            const Span<const uint32> attachments = dag_.Attachments(group);
            group.firstChild = static_cast<uint32>(out_.groupClusters.Size());
            group.firstAttachment = static_cast<uint32>(out_.groupAttachments.Size());
            group.firstParent = group.parentCount == 0 ? 0 : newClusters_[group.firstParent];
            for (const uint32 child : children) {
                if (!out_.groupClusters.TryPushBack(newClusters_[child])) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }

            for (const uint32 attachment : attachments) {
                if (!out_.groupAttachments.TryPushBack(newAttachments_[attachment])) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }

            if (!out_.groups.TryPushBack(group)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return Result<void>::Success();
    }

    const PolyteDag& dag_;
    const ExpandedGroups& expanded_;
    PolyteDag& out_;
    Allocator& allocator_;
    // 옛 번호마다의 새 번호다. 버린 것은 PolyteNoGroup이다.
    Array<uint32> newGroups_;
    Array<uint32> newClusters_;
    Array<uint32> newParts_;
    Array<uint32> newAttachments_;
};

// 화면에서 볼 때 한 묶음의 자식 가운데 그릴 것을 고른다. placement는 부품의 묶음일 때만 있다.
Result<void> SelectChildren(const PolyteDag& dag, const PolyteClusterGroup& group,
                            const PolyteCutView& view, uint32 attachment,
                            const polyte_build::Placement* placement, PolyteCut& out) noexcept {
    const auto fine = [&](const PolyteSphere& sphere, float error) noexcept {
        return (placement != nullptr
                    ? PolytePixelError(view, placement->Sphere(sphere), placement->Length(error))
                    : PolytePixelError(view, sphere, error)) <= view.maxPixelError;
    };
    if (!group.root && fine(group.lodSphere, group.parentLodError)) {
        return Result<void>::Success();
    }

    for (const uint32 index : dag.Children(group)) {
        const PolyteCluster& cluster = dag.set.clusters[index];
        // 잎보다 자세한 것은 없으므로 잎은 늘 충분하다.
        if (cluster.generatingGroup != PolyteNoGroup &&
            !fine(cluster.lodSphere, cluster.lodError)) {
            continue;
        }

        if (!out.clusters.TryPushBack(index) || !out.attachments.TryPushBack(attachment)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        out.triangleCount += cluster.triangleCount;
        out.error = math::Max(out.error, placement != nullptr ? placement->Length(cluster.lodError)
                                                              : cluster.lodError);
    }

    return Result<void>::Success();
}

// clusters의 first부터 끝까지를 번호 차례로 놓는다. 붙임 번호는 그 구간에서 모두 같다.
void SortClusters(PolyteCut& cut, usize first) noexcept {
    algo::Sort(cut.clusters.View().Slice(first, cut.clusters.Size() - first));
}

} // namespace polyte_cut

} // namespace

Result<void> FindPolyteCut(const PolyteDag& dag, const PolyteCutTarget& target,
                           PolyteCut& out) noexcept {
    polyte_cut::ExpandedGroups expanded(out.clusters.GetAllocator());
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
    using namespace polyte_cut;
    out.clusters.Clear();
    out.attachments.Clear();
    out.triangleCount = 0;
    out.error = 0.0f;
    for (uint32 number = dag.FirstMeshGroup(); number < dag.groups.Size(); ++number) {
        if (auto selected =
                SelectChildren(dag, dag.groups[number], view, PolyteNoAttachment, nullptr, out);
            !selected) {
            return selected;
        }
    }

    SortClusters(out, 0);
    for (uint32 number = 0; number < dag.attachments.Size(); ++number) {
        const PolyteAttachment& attachment = dag.attachments[number];
        const PolyteClusterGroup& owner = dag.groups[attachment.group];
        // 위 단계가 충분하면 붙임 전체를 그리지 않는다.
        if (!owner.root &&
            PolytePixelError(view, owner.lodSphere, owner.parentLodError) <= view.maxPixelError) {
            continue;
        }

        const polyte_build::Placement placement(attachment.transform);
        const PolyteAssemblyPart& part = dag.parts[attachment.part];
        const usize first = out.clusters.Size();
        for (uint32 index = 0; index < part.groupCount; ++index) {
            if (auto selected = SelectChildren(dag, dag.groups[part.firstGroup + index], view,
                                               number, &placement, out);
                !selected) {
                return selected;
            }
        }

        SortClusters(out, first);
    }

    return Result<void>::Success();
}

Result<void> TrimPolyteDag(PolyteDag& dag, const PolyteCutTarget& target) noexcept {
    Allocator& allocator = dag.groups.GetAllocator();
    polyte_cut::ExpandedGroups expanded(allocator);
    PolyteCut cut(allocator);
    if (auto found = polyte_cut::Find(dag, target, expanded, cut); !found) {
        return found;
    }

    PolyteDag trimmed(allocator);
    if (auto kept = polyte_cut::DagTrimmer(dag, expanded, trimmed).Run(); !kept) {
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
