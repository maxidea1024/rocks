#include "PolyteHierarchy.h"

#include <Platform/Memory.h>
#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Shared/PolyteLayout.h>

#include "PolyteAttachedRoots.h"
#include "PolyteInfluenceCode.h"
#include "PolyteSphereMath.h"

namespace rocks::polyte_build {

using namespace polyte_layout;

namespace {

namespace polyte_hierarchy {

constexpr uint32 Fanout = PolyteNodeChildren;
constexpr uint32 MaxNodes = 65536;
constexpr uint32 NoItem = NumericLimits<uint32>::Max();

// 노드의 칸 하나다. part가 있으면 잎, gate가 있으면 문, attachment가 있으면 붙임이고 셋 다 없으면
// 안쪽 칸이다.
struct Item {
    uint32 part = NoItem;
    // 붙임을 가진 묶음의 번호다. node는 그 붙임들의 트리다.
    uint32 gate = NoItem;
    // PolyteDag::attachments의 번호다. 가리키는 노드는 부품 트리의 뿌리다.
    uint32 attachment = NoItem;
    uint32 node = NoItem;
    Vec3 boxMin{};
    Vec3 boxMax{};
    PolyteSphere lodSphere;
    // half로 올린 오차의 bit다. 음수가 없으므로 정수로 견줘도 된다.
    uint32 minError = 0;
    uint32 maxParentError = 0;
    // 아래 cluster가 쓰는 본이다.
    BoneSet bones;

    bool IsInterior() const noexcept {
        return part == NoItem && gate == NoItem && attachment == NoItem;
    }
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

        return a.part != b.part               ? a.part < b.part
               : a.attachment != b.attachment ? a.attachment < b.attachment
                                              : a.node < b.node;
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

    // 트리의 뿌리가 늘 노드가 되게 한다. 칸이 하나뿐인 트리도 노드는 있어야 한다.
    Result<Item> BuildTree(Span<Item> items, bool sort) noexcept {
        auto root = Build(items, sort);
        if (!root || root.Value().IsInterior()) {
            return root;
        }

        Node single;
        single.children[0] = root.Value();
        single.count = 1;
        return Close(single);
    }

    // 노드를 더하고 그것을 가리키는 칸을 돌려준다.
    Result<Item> Close(const Node& node) noexcept {
        if (nodes_.Size() == MaxNodes) {
            return Result<Item>::Failure(ErrorCode::CapacityExceeded);
        }

        Item item = node.children[0];
        item.part = NoItem;
        item.gate = NoItem;
        item.attachment = NoItem;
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

uint32 PageRangeOf(const PolyteEncodedMesh& mesh, uint32 number) noexcept {
    const PolyteGroupRecord& group = mesh.groups[number];
    return mesh.parts[group.firstPart].page | (group.partCount << PolyteNodePageCountShift);
}

// child는 가리키는 노드의 번호다. 아직 모르는 칸(잎, 문, 붙임)은 PolyteNodeNotLoaded다.
void WriteItem(const Item& item, uint32 child, const PolyteEncodedMesh& mesh, uint32 slot,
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
    reach[3] = child;
    uint32* info = words.Data() + PolyteNodeChildInfo + slot * PolyteNodeChildInfoWords;
    if (item.part != NoItem) {
        const PolytePartRecord& part = mesh.parts[item.part];
        info[0] = PageRangeOf(mesh, part.group);
        info[1] = PolyteNodeLeaf | part.clusterCount;
        return;
    }

    info[1] = PolyteNodeInterior;
    if (item.gate != NoItem) {
        info[0] = PageRangeOf(mesh, item.gate);
        info[1] |= PolyteNodeGate;
    }
}

// 부품의 상자를 붙임이 놓은 자리로 옮긴다. float로 줄이며 안쪽으로 들어오지 않게 조금 넓힌다.
void PlaceBox(const Placement& placement, const Item& part, Item& out) noexcept {
    placement.Box(part.boxMin, part.boxMax, out.boxMin, out.boxMax);
    const auto slack = [](float low, float high) noexcept {
        return math::Max(math::Abs(low), math::Abs(high)) * (1.0f / 4194304.0f);
    };
    const Vec3 wider(slack(out.boxMin.x, out.boxMax.x), slack(out.boxMin.y, out.boxMax.y),
                     slack(out.boxMin.z, out.boxMax.z));
    out.boxMin = out.boxMin - wider;
    out.boxMax = out.boxMax + wider;
}

// 메시의 트리, 문마다의 트리, 부품마다의 트리를 만들고 번호를 매긴다.
class HierarchyWriter {
public:
    HierarchyWriter(const PolyteDag& dag, Span<const ClusterCode> codes, const PagePlan& plan,
                    PolyteEncodedMesh& out) noexcept
        : dag_(dag), codes_(codes), plan_(plan), out_(out), scratch_(plan.pieces.GetAllocator()),
          builder_(scratch_), partsOf_(scratch_), partStarts_(scratch_), subtrees_(scratch_),
          gates_(scratch_), order_(scratch_), depths_(scratch_), attachedSlots_(scratch_),
          reach_(scratch_) {
    }

    Result<void> Run() noexcept {
        const auto parts = static_cast<uint32>(dag_.parts.Size());
        if (auto split = SplitParts(); !split) {
            return split;
        }

        // 붙임의 상자가 부품의 상자에서 나오므로 부품의 트리를 먼저 짓는다.
        if (!subtrees_.TryReserve(parts) || !gates_.TryResize(dag_.groups.Size()) ||
            !reach_.TryResize(parts)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (uint32 part = 0; part < parts; ++part) {
            auto root = BuildOwner(part);
            if (!root) {
                return Result<void>::Failure(root.Error());
            }

            (void)subtrees_.TryPushBack(root.Value());
        }

        auto top = BuildOwner(parts);
        if (!top) {
            return Result<void>::Failure(top.Error());
        }

        return Number(top.Value());
    }

private:
    // 조각을 부품마다, 끝에는 메시의 것을 원래 차례로 모은다.
    Result<void> SplitParts() noexcept {
        const auto owners = static_cast<uint32>(dag_.parts.Size()) + 1;
        if (!partStarts_.TryResize(owners + 1) || !partsOf_.TryResize(out_.parts.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (const PolytePartRecord& part : out_.parts) {
            ++partStarts_[dag_.PartOfGroup(part.group) + 1];
        }

        for (uint32 owner = 0; owner < owners; ++owner) {
            partStarts_[owner + 1] += partStarts_[owner];
        }

        Array<uint32> next(scratch_);
        if (auto copied = next.TryAppend(partStarts_.View()); !copied) {
            return copied;
        }

        for (uint32 number = 0; number < out_.parts.Size(); ++number) {
            partsOf_[next[dag_.PartOfGroup(out_.parts[number].group)]++] = number;
        }

        return Result<void>::Success();
    }

    Item LeafOf(uint32 number) const noexcept {
        const PolytePartRecord& part = out_.parts[number];
        const PolyteClusterGroup& group = dag_.groups[part.group];
        const uint32 first = plan_.pageStarts[part.page] + part.firstCluster;
        Item item;
        item.part = number;
        item.lodSphere = group.lodSphere;
        item.maxParentError = RoundedError(group.root ? PolyteRootError : group.parentLodError);
        item.minError = PolyteInfiniteError;
        item.boxMin = codes_[plan_.pieces[first]].boxMin;
        item.boxMax = codes_[plan_.pieces[first]].boxMax;
        for (uint32 index = 0; index < part.clusterCount; ++index) {
            const uint32 piece = plan_.pieces[first + index];
            const PolyteCluster& cluster = dag_.set.clusters[codes_[piece].source];
            Grow(item.boxMin, item.boxMax, codes_[piece].boxMin, codes_[piece].boxMax);
            item.bones.Merge(codes_[piece].bones);
            // 더 자세한 것이 없으면 자기 오차와 관계없이 그린다. 0으로 적어야 이 값으로 거르는
            // 쪽이 가장 자세한 cluster를 버리지 않는다.
            const uint32 error =
                cluster.generatingGroup == PolyteNoGroup ? 0u : RoundedError(cluster.lodError);
            item.minError = math::Min(item.minError, error);
        }

        return item;
    }

    // 묶음의 붙임들로 트리를 짓고 그것을 가리키는 문 칸을 돌려준다. 구와 부모 오차는 묶음의 것
    // 그대로다: 부모 cluster와 같은 값을 봐야 판정이 정확히 반대가 된다.
    Result<Item> BuildGate(uint32 number) noexcept {
        const PolyteClusterGroup& group = dag_.groups[number];
        Item gate;
        gate.lodSphere = group.lodSphere;
        gate.maxParentError = RoundedError(group.root ? PolyteRootError : group.parentLodError);
        // 부품에는 늘 잎이 있고 잎의 오차는 0으로 친다.
        gate.minError = 0;
        Array<Item> items(scratch_);
        for (const uint32 attachment : dag_.Attachments(group)) {
            const PolyteAttachment& placed = dag_.attachments[attachment];
            Item item = gate;
            item.attachment = attachment;
            PlaceBox(Placement(placed.transform), subtrees_[placed.part], item);
            for (uint32 index = 0; index < placed.influenceCount; ++index) {
                if (placed.weights[index] != 0) {
                    item.bones.Add(placed.bones[index]);
                }
            }

            if (auto added = items.TryPushBack(item); !added) {
                return Result<Item>::Failure(added.Error());
            }
        }

        auto root = builder_.BuildTree(items.View(), true);
        if (!root) {
            return root;
        }

        gate.gate = number;
        gate.node = root.Value().node;
        gate.boxMin = root.Value().boxMin;
        gate.boxMax = root.Value().boxMax;
        gate.bones = root.Value().bones;
        gates_[number] = gate.node + 1;
        return Result<Item>::Success(gate);
    }

    // 부품 하나나 메시(owner가 부품 수)의 트리다. 조각은 뿌리 묶음, 그다음 단계가 거친 것부터 놓여
    // 있다. 단계마다 따로 지은 트리를 한 뿌리 아래에 묶는다. 뿌리 묶음의 단계가 여럿이면 그만큼
    // 트리가 는다.
    Result<Item> BuildOwner(uint32 owner) noexcept {
        Array<Item> items(scratch_);
        Array<Item> roots(scratch_);
        const uint32 last = partStarts_[owner + 1];
        for (uint32 begin = partStarts_[owner]; begin < last;) {
            const uint32 level = dag_.groups[out_.parts[partsOf_[begin]].group].level;
            items.Clear();
            for (; begin < last; ++begin) {
                const PolytePartRecord& part = out_.parts[partsOf_[begin]];
                if (dag_.groups[part.group].level != level) {
                    break;
                }

                if (part.clusterCount != 0 && !items.TryPushBack(LeafOf(partsOf_[begin]))) {
                    return Result<Item>::Failure(ErrorCode::OutOfMemory);
                }

                // 묶음의 첫 조각에서 문을 한 번 만든다.
                if (dag_.groups[part.group].attachmentCount == 0 ||
                    out_.groups[part.group].firstPart != partsOf_[begin]) {
                    continue;
                }

                auto gate = BuildGate(part.group);
                if (!gate) {
                    return gate;
                }

                if (auto added = items.TryPushBack(gate.Value()); !added) {
                    return Result<Item>::Failure(added.Error());
                }
            }

            auto root = builder_.Build(items.View(), true);
            if (!root) {
                return root;
            }

            if (auto added = roots.TryPushBack(root.Value()); !added) {
                return Result<Item>::Failure(added.Error());
            }
        }

        return builder_.BuildTree(roots.View(), false);
    }

    // 메시의 트리, 문마다의 트리, 부품마다의 트리 차례로 번호를 매긴다.
    Result<void> Number(const Item& top) noexcept {
        auto depth = NumberTree(top.node, 0);
        if (!depth) {
            return Result<void>::Failure(depth.Error());
        }

        out_.hierarchyDepth = depth.Value();
        for (uint32 number = 0; number < gates_.Size(); ++number) {
            if (gates_[number] == 0) {
                continue;
            }

            PolyteGroupRecord& group = out_.groups[number];
            const uint32 above = depths_[group.gateSlot / PolyteNodeChildren];
            group.gateChild = static_cast<uint32>(order_.Size());
            auto below = NumberTree(gates_[number] - 1, above);
            if (!below) {
                return Result<void>::Failure(below.Error());
            }

            out_.hierarchyDepth = math::Max(out_.hierarchyDepth, above + below.Value());
        }

        for (uint32 part = 0; part < subtrees_.Size(); ++part) {
            PolyteSubtreeRecord record;
            record.firstNode = static_cast<uint32>(order_.Size());
            auto below = NumberTree(subtrees_[part].node, 0);
            if (!below) {
                return Result<void>::Failure(below.Error());
            }

            record.depth = below.Value();
            out_.hierarchyDepth = math::Max(out_.hierarchyDepth, reach_[part] + record.depth);
            if (auto added = out_.subtrees.TryPushBack(record); !added) {
                return added;
            }
        }

        for (uint32 number = 0; number < attachedSlots_.Size(); ++number) {
            const uint32 part = dag_.attachments[out_.attachments[number]].part;
            out_.hierarchyWords[attachedSlots_[number]] = out_.subtrees[part].firstNode;
        }

        return out_.hierarchyDepth <= PolyteMaxHierarchyDepth
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 뿌리부터 넓이 우선으로 번호를 매겨 적고 트리의 깊이를 돌려준다. above는 이 트리에 이르기까지
    // 지나는 노드 수다.
    Result<uint32> NumberTree(uint32 root, uint32 above) noexcept {
        using Out = Result<uint32>;
        const usize first = order_.Size();
        if (auto added = order_.TryPushBack(root); !added) {
            return Out::Failure(added.Error());
        }

        usize levelEnd = first + 1;
        uint32 depth = 1;
        for (usize index = first; index < order_.Size(); ++index) {
            if (index == levelEnd) {
                ++depth;
                levelEnd = order_.Size();
            }

            const Node node = builder_.Nodes()[order_[index]];
            if (!out_.hierarchyWords.TryResize((index + 1) * PolyteNodeWords) ||
                !depths_.TryPushBack(above + depth)) {
                return Out::Failure(ErrorCode::OutOfMemory);
            }

            for (uint32 slot = 0; slot < node.count; ++slot) {
                if (auto written = WriteSlot(node.children[slot], static_cast<uint32>(index), slot);
                    !written) {
                    return Out::Failure(written.Error());
                }
            }
        }

        return Out::Success(depth);
    }

    Result<void> WriteSlot(const Item& item, uint32 node, uint32 slot) noexcept {
        const usize firstWord = usize{node} * PolyteNodeWords;
        const uint32 place = node * PolyteNodeChildren + slot;
        uint32 child = PolyteNodeNotLoaded;
        uint32 number = 0;
        if (item.part != NoItem) {
            out_.parts[item.part].hierarchySlot = place;
        } else if (item.gate != NoItem) {
            PolyteGroupRecord& group = out_.groups[item.gate];
            group.gateSlot = place;
            // 붙임만 가진 묶음의 빈 조각은 잎 칸이 없어 문을 가리킨다.
            PolytePartRecord& part = out_.parts[group.firstPart];
            part.hierarchySlot = part.clusterCount == 0 ? place : part.hierarchySlot;
        } else if (item.attachment != NoItem) {
            const uint32 owner = dag_.attachments[item.attachment].part;
            reach_[owner] = math::Max(reach_[owner], depths_[node]);
            if (!out_.attachments.TryPushBack(item.attachment) ||
                !attachedSlots_.TryPushBack(firstWord + PolyteNodeBoxExtent + slot * 4 + 3)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            // 만난 차례가 표의 차례다. 이웃한 붙임이 표에서도 가깝고, 읽는 쪽이 번호가 저마다 한
            // 번 나오는지 쉽게 본다.
            number = static_cast<uint32>(out_.attachments.Size());
        } else {
            child = static_cast<uint32>(order_.Size());
            if (auto added = order_.TryPushBack(item.node); !added) {
                return added;
            }
        }

        const Span<uint32> words = out_.hierarchyWords.View().Slice(firstWord, PolyteNodeWords);
        WriteItem(item, child, out_, slot, words);
        uint32* const info = &words[PolyteNodeChildInfo + slot * PolyteNodeChildInfoWords];
        info[3] = number;
        if (item.bones.Count() == 0) {
            return Result<void>::Success();
        }

        auto bones = AppendBones(item.bones, out_.nodeBones);
        if (!bones) {
            return Result<void>::Failure(bones.Error());
        }

        info[2] = bones.Value() | (item.bones.Count() << PolyteNodeBoneCountShift);
        return Result<void>::Success();
    }

    const PolyteDag& dag_;
    Span<const ClusterCode> codes_;
    const PagePlan& plan_;
    PolyteEncodedMesh& out_;
    Allocator& scratch_;
    TreeBuilder builder_;
    // 부품마다, 끝에는 메시의 조각 번호와 그 시작이다.
    Array<uint32> partsOf_;
    Array<uint32> partStarts_;
    // 부품마다의 트리다.
    Array<Item> subtrees_;
    // 묶음마다 문 아래 트리의 뿌리 노드 + 1이다. 문이 없으면 0이다.
    Array<uint32> gates_;
    // 매긴 번호 차례의 노드와, 메시의 뿌리에서 거기까지의 노드 수다(부품의 트리는 부품의 뿌리부터).
    Array<uint32> order_;
    Array<uint32> depths_;
    // 붙임 칸마다 부품 트리의 뿌리를 적을 word다.
    Array<usize> attachedSlots_;
    // 부품마다 그 부품을 가리키는 가장 깊은 노드까지의 노드 수다.
    Array<uint32> reach_;
};

} // namespace polyte_hierarchy

} // namespace

Result<void> BuildHierarchy(const PolyteDag& dag, Span<const ClusterCode> codes,
                            const PagePlan& plan, PolyteEncodedMesh& out) noexcept {
    return polyte_hierarchy::HierarchyWriter(dag, codes, plan, out).Run();
}

} // namespace rocks::polyte_build
