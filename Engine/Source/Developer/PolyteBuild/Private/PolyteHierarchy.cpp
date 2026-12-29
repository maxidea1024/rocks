#include "PolyteHierarchy.h"

#include <Platform/Memory.h>
#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Shared/PolyteLayout.h>

#include "PolyteSphereMath.h"

namespace rocks::polyte_build {

using namespace polyte_layout;

namespace {

namespace polyte_hierarchy {

constexpr uint32 Fanout = PolyteNodeChildren;
constexpr uint32 MaxNodes = 65536;
constexpr uint32 NoItem = NumericLimits<uint32>::Max();

// 노드의 칸 하나다. part가 있으면 잎이다.
struct Item {
    uint32 part = NoItem;
    uint32 node = NoItem;
    Vec3 boxMin{};
    Vec3 boxMax{};
    PolyteSphere lodSphere;
    // half로 올린 오차의 bit다. 음수가 없으므로 정수로 견줘도 된다.
    uint32 minError = 0;
    uint32 maxParentError = 0;
    // 아래 cluster가 쓰는 본이다.
    BoneSet bones;
};

struct Node {
    Item children[Fanout];
    uint32 count = 0;
};

void Grow(Vec3& boxMin, Vec3& boxMax, const Vec3& low, const Vec3& high) noexcept {
    boxMin =
        Vec3(math::Min(boxMin.x, low.x), math::Min(boxMin.y, low.y), math::Min(boxMin.z, low.z));
    boxMax =
        Vec3(math::Max(boxMax.x, high.x), math::Max(boxMax.y, high.y), math::Max(boxMax.z, high.z));
}

float BoxArea(Span<const Item> items) noexcept {
    if (items.IsEmpty()) {
        return 0.0f;
    }

    Vec3 low = items[0].boxMin;
    Vec3 high = items[0].boxMax;
    for (const Item& item : items) {
        Grow(low, high, item.boxMin, item.boxMax);
    }

    const Vec3 size = high - low;
    return 2.0f * (size.x * size.y + size.y * size.z + size.z * size.x);
}

float DoubledCenter(const Item& item, uint32 axis) noexcept {
    const float centers[] = {item.boxMin.x + item.boxMax.x, item.boxMin.y + item.boxMax.y,
                             item.boxMin.z + item.boxMax.z};
    return centers[axis];
}

void SortAlong(Span<Item> items, uint32 axis) noexcept {
    algo::Sort(items, [axis](const Item& a, const Item& b) noexcept {
        const float left = DoubledCenter(a, axis);
        const float right = DoubledCenter(b, axis);
        if (left != right) {
            return left < right;
        }

        return a.part != b.part ? a.part < b.part : a.node < b.node;
    });
}

// 앞의 first개와 나머지의 상자가 가장 작아지는 축으로 줄세운다.
void SplitItems(Span<Item> items, usize first) noexcept {
    uint32 best = 0;
    float bestArea = 0.0f;
    for (uint32 axis = 0; axis < 3; ++axis) {
        SortAlong(items, axis);
        const float area =
            BoxArea(items.Slice(0, first)) + BoxArea(items.Slice(first, items.Size() - first));
        if (axis == 0 || area < bestArea) {
            bestArea = area;
            best = axis;
        }
    }

    if (best != 2) {
        SortAlong(items, best);
    }
}

class TreeBuilder {
public:
    explicit TreeBuilder(Allocator& allocator) noexcept : nodes_(allocator) {
    }

    const Array<Node>& Nodes() const noexcept {
        return nodes_;
    }

    // items를 잎으로 하는 트리의 뿌리 칸이다. 하나뿐이면 그것을 그대로 돌려준다. 깊이가 고르고, 다
    // 차지 않은 단계는 하나뿐이다.
    Result<Item> Build(Span<Item> items, bool sort) noexcept {
        if (items.Size() == 1) {
            return Result<Item>::Success(items[0]);
        }

        usize sizes[Fanout] = {};
        ChildSizes(items.Size(), sizes);
        if (sort && items.Size() > Fanout) {
            const usize half = sizes[0] + sizes[1];
            SplitItems(items, half);
            SplitItems(items.Slice(0, half), sizes[0]);
            if (sizes[3] != 0) {
                SplitItems(items.Slice(half, items.Size() - half), sizes[2]);
            }
        }

        Node node;
        usize begin = 0;
        for (const usize size : sizes) {
            if (size == 0) {
                continue;
            }

            auto child = Build(items.Slice(begin, size), sort);
            if (!child) {
                return child;
            }

            node.children[node.count++] = child.Value();
            begin += size;
        }

        return Close(node);
    }

    // 노드를 더하고 그것을 가리키는 칸을 돌려준다.
    Result<Item> Close(const Node& node) noexcept {
        if (nodes_.Size() == MaxNodes) {
            return Result<Item>::Failure(ErrorCode::CapacityExceeded);
        }

        Item item = node.children[0];
        item.part = NoItem;
        item.node = static_cast<uint32>(nodes_.Size());
        PolyteSphere spheres[Fanout];
        for (uint32 index = 0; index < node.count; ++index) {
            const Item& child = node.children[index];
            Grow(item.boxMin, item.boxMax, child.boxMin, child.boxMax);
            item.bones.Merge(child.bones);
            item.minError = math::Min(item.minError, child.minError);
            item.maxParentError = math::Max(item.maxParentError, child.maxParentError);
            spheres[index] = child.lodSphere;
        }

        item.lodSphere = EncloseSpheres(Span<const PolyteSphere>(spheres, node.count));
        if (auto added = nodes_.TryPushBack(node); !added) {
            return Result<Item>::Failure(added.Error());
        }

        return Result<Item>::Success(item);
    }

private:
    static void ChildSizes(usize count, usize (&sizes)[Fanout]) noexcept {
        if (count <= Fanout) {
            for (usize index = 0; index < count; ++index) {
                sizes[index] = 1;
            }

            return;
        }

        // 칸마다 적어도 smallest개를 두고 남은 것을 앞 칸부터 smallest × Fanout개까지 채운다.
        usize smallest = 1;
        while (smallest * Fanout * Fanout < count) {
            smallest *= Fanout;
        }

        usize left = count - smallest * Fanout;
        for (usize& size : sizes) {
            const usize added = math::Min(left, smallest * (Fanout - 1));
            size = smallest + added;
            left -= added;
        }
    }

    Array<Node> nodes_;
};

uint32 FloatBits(float value) noexcept {
    return platform::BitCast<uint32>(value);
}

// 목록을 이어 적고 그 자리(word)를 돌려준다.
Result<uint32> AppendBones(const BoneSet& bones, Array<uint32>& out) noexcept {
    const usize first = out.Size();
    const uint32 words = BoneWords(bones);
    if (first + words > PolyteNodeBonePlaceMask) {
        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    for (uint32 index = 0; index < words; ++index) {
        if (auto added = out.TryPushBack(0u); !added) {
            return Result<uint32>::Failure(added.Error());
        }
    }

    WriteBones(bones, out.View().Slice(first, words));
    return Result<uint32>::Success(static_cast<uint32>(first));
}

void WriteItem(const Item& item, uint32 childNode, const PolyteEncodedMesh& mesh, uint32 slot,
               Span<uint32> words) noexcept {
    Vec3 center;
    Vec3 extent;
    BoxToCenter(item.boxMin, item.boxMax, center, extent);
    uint32* sphere = words.Data() + PolyteNodeLodSphere + slot * 4;
    sphere[0] = FloatBits(item.lodSphere.center.x);
    sphere[1] = FloatBits(item.lodSphere.center.y);
    sphere[2] = FloatBits(item.lodSphere.center.z);
    sphere[3] = FloatBits(item.lodSphere.radius);
    uint32* box = words.Data() + PolyteNodeBoxCenter + slot * 4;
    box[0] = FloatBits(center.x);
    box[1] = FloatBits(center.y);
    box[2] = FloatBits(center.z);
    box[3] = item.minError | (item.maxParentError << 16);
    uint32* reach = words.Data() + PolyteNodeBoxExtent + slot * 4;
    reach[0] = FloatBits(extent.x);
    reach[1] = FloatBits(extent.y);
    reach[2] = FloatBits(extent.z);
    reach[3] = item.part == NoItem ? childNode : PolyteNodeNotLoaded;
    uint32* info = words.Data() + PolyteNodeChildInfo + slot * PolyteNodeChildInfoWords;
    if (item.part == NoItem) {
        info[1] = PolyteNodeInterior;
        return;
    }

    const PolytePartRecord& part = mesh.parts[item.part];
    const PolyteGroupRecord& group = mesh.groups[part.group];
    info[0] = mesh.parts[group.firstPart].page | (group.partCount << PolyteNodePageCountShift);
    info[1] = PolyteNodeLeaf | part.clusterCount;
}

} // namespace polyte_hierarchy

} // namespace

Result<void> BuildHierarchy(const PolyteDag& dag, Span<const ClusterCode> codes,
                            const PagePlan& plan, PolyteEncodedMesh& out) noexcept {
    using namespace polyte_hierarchy;

    Allocator& scratch = plan.pieces.GetAllocator();
    TreeBuilder builder(scratch);
    Array<Item> items(scratch);
    Array<Item> roots(scratch);
    // 조각은 뿌리 묶음, 그다음 단계가 거친 것부터 놓여 있다. 뿌리 묶음의 단계가 여럿이면 그만큼
    // 트리가 는다.
    for (uint32 begin = 0; begin < out.parts.Size();) {
        const uint32 level = dag.groups[out.parts[begin].group].level;
        items.Clear();
        uint32 end = begin;
        for (; end < out.parts.Size() && dag.groups[out.parts[end].group].level == level; ++end) {
            const PolytePartRecord& part = out.parts[end];
            const PolyteClusterGroup& group = dag.groups[part.group];
            const uint32 first = plan.pageStarts[part.page] + part.firstCluster;
            Item item;
            item.part = end;
            item.lodSphere = group.lodSphere;
            item.maxParentError = RoundedError(group.root ? PolyteRootError : group.parentLodError);
            item.minError = PolyteInfiniteError;
            item.boxMin = codes[plan.pieces[first]].boxMin;
            item.boxMax = codes[plan.pieces[first]].boxMax;
            for (uint32 index = 0; index < part.clusterCount; ++index) {
                const uint32 piece = plan.pieces[first + index];
                const PolyteCluster& cluster = dag.set.clusters[codes[piece].source];
                Grow(item.boxMin, item.boxMax, codes[piece].boxMin, codes[piece].boxMax);
                item.bones.Merge(codes[piece].bones);
                // 더 자세한 것이 없으면 자기 오차와 관계없이 그린다. 0으로 적어야 이 값으로 거르는
                // 쪽이 가장 자세한 cluster를 버리지 않는다.
                const uint32 error =
                    cluster.generatingGroup == PolyteNoGroup ? 0u : RoundedError(cluster.lodError);
                item.minError = math::Min(item.minError, error);
            }

            if (auto added = items.TryPushBack(item); !added) {
                return added;
            }
        }

        auto root = builder.Build(items.View(), true);
        if (!root) {
            return Result<void>::Failure(root.Error());
        }

        if (auto added = roots.TryPushBack(root.Value()); !added) {
            return added;
        }

        begin = end;
    }

    auto top = builder.Build(roots.View(), false);
    if (top && top.Value().part != NoItem) {
        // 조각이 하나뿐인 메시도 노드는 있어야 한다.
        Node single;
        single.children[0] = top.Value();
        single.count = 1;
        top = builder.Close(single);
    }

    if (!top) {
        return Result<void>::Failure(top.Error());
    }

    // 뿌리부터 넓이 우선으로 번호를 다시 매긴다.
    Array<uint32> order(scratch);
    if (auto added = order.TryPushBack(top.Value().node); !added) {
        return added;
    }

    usize levelEnd = 1;
    out.hierarchyDepth = 1;
    for (usize index = 0; index < order.Size(); ++index) {
        if (index == levelEnd) {
            ++out.hierarchyDepth;
            levelEnd = order.Size();
        }

        const Node node = builder.Nodes()[order[index]];
        auto grown = out.hierarchyWords.TryResize((index + 1) * PolyteNodeWords);
        if (!grown) {
            return grown;
        }

        const Span<uint32> words =
            out.hierarchyWords.View().Slice(index * PolyteNodeWords, PolyteNodeWords);
        for (uint32 slot = 0; slot < node.count; ++slot) {
            const Item& item = node.children[slot];
            uint32 child = 0;
            if (item.part == NoItem) {
                child = static_cast<uint32>(order.Size());
                if (auto added = order.TryPushBack(item.node); !added) {
                    return added;
                }
            } else {
                out.parts[item.part].hierarchySlot =
                    static_cast<uint32>(index) * PolyteNodeChildren + slot;
            }

            WriteItem(item, child, out, slot, words);
            if (item.bones.Count() == 0) {
                continue;
            }

            auto place = AppendBones(item.bones, out.nodeBones);
            if (!place) {
                return Result<void>::Failure(place.Error());
            }

            words[PolyteNodeChildInfo + slot * PolyteNodeChildInfoWords + 2] =
                place.Value() | (item.bones.Count() << PolyteNodeBoneCountShift);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::polyte_build
