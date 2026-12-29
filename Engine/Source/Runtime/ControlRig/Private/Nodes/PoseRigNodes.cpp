#include "BuiltInRigNodes.h"
#include "RigArrayOperation.h"
#include "RigElementAccess.h"
#include "RigElementList.h"
#include "RigElementWriter.h"
#include "RigModuleScopes.h"
#include "RigNodeTable.h"
#include "RigScratch.h"
#include "RigTransformWrite.h"

#include <ControlRig/RigElementFilter.generated.h>
#include <ControlRig/RigPoseItem.h>
#include <ControlRig/RigSpace.generated.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>

// 여러 요소의 자세를 담고 섞고 되돌리는 노드다(Docs/Design/ControlRig 9.10절).
namespace rocks::rig_nodes {

namespace pose_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr uint32 NoElement = RigHierarchy::NoElement;

constexpr RigNodePin PosePin = RigArrayPin(RigInputPin("Pose", Type::PoseItem));
constexpr RigNodePin PoseResultPin = RigArrayPin(RigOutputPin("Pose", Type::PoseItem));
constexpr RigNodePin AllItemsPin = Labeled(RigInputPin("AllItems", Type::Bool, true), "All Items");
constexpr RigNodePin ItemsPin = RigArrayPin(RigInputPin("Items", Type::Element));
constexpr RigNodePin FilterPin = RigEnumPin("Kind", RigElementFilter::All);

constexpr RigNodePin GetPins[] = {AllItemsPin, ItemsPin, FilterPin,
                                  RigInputPin("Initial", Type::Bool), PoseResultPin};
constexpr RigNodePin SetPins[] = {
    RigExecuteInputPin(),
    PosePin,
    AllItemsPin,
    ItemsPin,
    FilterPin,
    RigEnumPin("Space", RigSpace::Global),
    RigInputPin("Weight", Type::Float, 1.0),
    Labeled(RigInputPin("MoveChildren", Type::Bool, true), "Move Children"),
    RigExecuteOutputPin(),
};
constexpr RigNodePin MakePins[] = {
    RigInputPin("Item", Type::Element),
    RigInputPin("Local", Type::Transform),
    RigInputPin("Global", Type::Transform),
    RigInputPin("Angles", Type::Rotator),
    Labeled(RigInputPin("CurveValue", Type::Float), "Curve Value"),
    Labeled(RigInputPin("HasCurveValue", Type::Bool), "Has Curve Value"),
    Labeled(RigOutputPin("PoseItem", Type::PoseItem), "Pose Item"),
};
constexpr RigNodePin BreakPins[] = {
    Labeled(RigInputPin("PoseItem", Type::PoseItem), "Pose Item"),
    RigOutputPin("Item", Type::Element),
    RigOutputPin("Local", Type::Transform),
    RigOutputPin("Global", Type::Transform),
    RigOutputPin("Angles", Type::Rotator),
    Labeled(RigOutputPin("CurveValue", Type::Float), "Curve Value"),
    Labeled(RigOutputPin("HasCurveValue", Type::Bool), "Has Curve Value"),
};
constexpr RigNodePin FindPins[] = {
    PosePin,
    RigInputPin("Item", Type::Element),
    Labeled(RigOutputPin("PoseItem", Type::PoseItem), "Pose Item"),
    RigOutputPin("Index", Type::Int),
    RigOutputPin("Found", Type::Bool),
};
constexpr RigNodePin BlendPins[] = {
    RigArrayPin(RigInputPin("A", Type::PoseItem)),
    RigArrayPin(RigInputPin("B", Type::PoseItem)),
    RigInputPin("Weight", Type::Float, 0.5),
    PoseResultPin,
};

Rotator<double> BlendAngles(const Rotator<double>& from, const Rotator<double>& to,
                            double weight) noexcept {
    return weight >= 1.0 ? to
                         : Rotator<double>(math::Lerp(from.pitch, to.pitch, weight),
                                           math::Lerp(from.yaw, to.yaw, weight),
                                           math::Lerp(from.roll, to.roll, weight));
}

// pose에 담을 요소 하나다.
struct PoseEntry {
    uint32 element = NoElement;
    // 담을 차례다. 담지 않으면 NoElement다.
    uint32 order = NoElement;
    uint32 rank = 0;
};

// 담을 요소를 entries의 앞에 부모부터 모으고 그 수를 돌려준다. entries의 크기는 요소의 수다.
uint32 GatherEntries(RigNodeContext& context, const RigItemScopeProperties& scope, Inputs inputs,
                     RigPoseKind pose, Span<PoseEntry> entries) noexcept {
    const RigHierarchy& hierarchy = context.Hierarchy();
    const bool isAll = inputs[0].Get<bool>();
    for (uint32 element = 0; element < entries.Size(); ++element) {
        entries[element] = PoseEntry{
            element, isAll && IsInScope(context, scope, element) ? element : NoElement, 0};
    }

    if (!isAll) {
        const Span<const RigElementRef> items = inputs[1].Values<RigElementRef>();
        for (uint32 item = 0; item < items.Size(); ++item) {
            const uint32 element = context.FindElement(items[item]);
            if (element != NoElement && entries[element].order == NoElement) {
                entries[element].order = item;
            }
        }
    }

    const RigElementFilter filter = ReadFilter(inputs[2]);
    uint32 count = 0;
    for (const PoseEntry& each : entries) {
        const PoseEntry entry = each;
        const RigElementKind kind = hierarchy.Kind(entry.element);
        if (entry.order != NoElement && PassesFilter(kind, filter)) {
            // 커브는 맨 뒤에 모은다.
            const uint32 rank =
                HasRigTransform(kind) ? hierarchy.ParentRank(entry.element, pose) : NoElement;
            entries[count++] = PoseEntry{entry.element, entry.order, rank};
        }
    }

    algo::Sort(entries.Left(count), [](const PoseEntry& left, const PoseEntry& right) noexcept {
        return left.rank != right.rank ? left.rank < right.rank : left.order < right.order;
    });
    return count;
}

// 거짓이면 넘친 변환이고 NotFinite를 알렸다.
bool ReadPoseItem(RigNodeContext& context, uint32 element, RigPoseKind pose,
                  RigPoseItem& out) noexcept {
    const RigHierarchy& hierarchy = context.Hierarchy();
    out = RigPoseItem();
    out.element = RigElementRef{hierarchy.Key(element), element};
    if (!HasRigTransform(hierarchy.Kind(element))) {
        // 커브는 Initial이 없다.
        const bool hasValue = pose == RigPoseKind::Current && hierarchy.HasCurveValue(element);
        out.hasCurveValue = hasValue;
        out.curveValue = hasValue ? hierarchy.CurveValue(element) : 0.0;
        return true;
    }

    // Set Pose가 그대로 쓰므로 컨트롤의 오프셋을 섞지 않는다.
    out.local = hierarchy.Transform(element, RigSpace::Local, pose);
    out.global = hierarchy.Transform(element, RigSpace::Global, pose);
    out.angles = ReadControlAngles(hierarchy, element, pose);
    return NormalizeTarget(context, element, out.local) &&
           NormalizeTarget(context, element, out.global);
}

// All Items, Items, Kind, Initial의 순서다.
void EvaluateGet(RigNodeContext& context, const void* settings, Inputs inputs,
                 Outputs outputs) noexcept {
    const uint32 elementCount = context.Hierarchy().ElementCount();
    const usize itemCount = inputs[0].Get<bool>() ? 0 : inputs[1].AsArray().Count();
    if (!context.Spend(elementCount + itemCount)) {
        return;
    }

    const Span<PoseEntry> entries = context.Scratch<PoseEntry>(elementCount);
    if (entries.Size() != elementCount) {
        return;
    }

    const RigPoseKind pose = ReadPose(inputs[3]);
    const uint32 count = GatherEntries(
        context, *static_cast<const RigItemScopeProperties*>(settings), inputs, pose, entries);
    if (!SpendItems(context, Type::PoseItem, count) || !context.Resize(outputs[0], count)) {
        return;
    }

    const Span<RigPoseItem> results = outputs[0].Values<RigPoseItem>();
    uint32 used = 0;
    for (uint32 index = 0; index < count; ++index) {
        // 넘친 것을 담으면 나중에 되돌릴 때도 쓰지 못한다.
        used += ReadPoseItem(context, entries[index].element, pose, results[used]) ? 1 : 0;
    }

    (void)context.Resize(outputs[0], used);
}

void WriteCurve(RigExecutionContext& context, uint32 curve, const RigPoseItem& item,
                double weight) noexcept {
    RigHierarchy& hierarchy = context.Hierarchy();
    if (!item.hasCurveValue) {
        // 조금만 지울 수는 없다.
        if (weight >= 1.0) {
            hierarchy.ClearCurveValue(curve);
        }

        return;
    }

    const double value = weight >= 1.0
                             ? item.curveValue
                             : math::Lerp(hierarchy.CurveValue(curve), item.curveValue, weight);
    if (!hierarchy.SetCurveValue(curve, value)) {
        context.Fail(RigNodeError::NotFinite, hierarchy.Key(curve));
    }
}

// Set Pose가 쓰는 두 공간이다. 채널은 자리가 아니라 값이므로 고른 공간이 무엇이든 local로 쓴다.
// global로 섞거나 되구하면 부모가 돈 만큼 값이 달라진다.
struct PoseWriters {
    const RigElementWriter& For(const RigHierarchy& hierarchy, uint32 element) const noexcept {
        return hierarchy.IsChannel(element) ? channels : others;
    }

    RigElementWriter others;
    RigElementWriter channels;
    RigSpace space = RigSpace::Global;
};

// 자세 하나가 쓸 목표를 정한다. 거짓이면 쓸 수 없는 값이고 NotFinite를 알렸다.
bool PrepareWrite(RigExecutionContext& context, const PoseWriters& writers, const RigPoseItem& item,
                  double weight, RigTransformWrite& write) noexcept {
    const RigHierarchy& hierarchy = context.Hierarchy();
    if (!HasRigTransform(hierarchy.Kind(write.element))) {
        return true;
    }

    const bool usesLocal = writers.space == RigSpace::Local || hierarchy.IsChannel(write.element);
    write.target = usesLocal ? item.local : item.global;
    write.angles = item.angles;
    if (!NormalizeTarget(context, write.element, write.target)) {
        return false;
    }

    if (!item.angles.IsFinite()) {
        context.Fail(RigNodeError::NotFinite, hierarchy.Key(write.element));
        return false;
    }

    if (weight < 1.0) {
        write.target = BlendTransforms(writers.For(hierarchy, write.element).Read(write.element),
                                       write.target, weight);
        write.angles = BlendAngles(
            ReadControlAngles(hierarchy, write.element, RigPoseKind::Current), item.angles, weight);
    }

    return true;
}

// Pose, All Items, Items, Kind, Space, Weight, Move Children의 순서다.
void ExecuteSet(RigExecutionContext& context, const void* settings, Inputs inputs,
                Outputs) noexcept {
    const auto& scope = *static_cast<const RigItemScopeProperties*>(settings);
    double weight = 0.0;
    if (!ReadWeight(context, inputs[5], weight)) {
        return;
    }

    RigHierarchy& hierarchy = context.Hierarchy();
    const Span<const RigPoseItem> pose = inputs[0].Values<RigPoseItem>();
    const bool isAll = inputs[1].Get<bool>();
    const Span<const RigElementRef> items =
        isAll ? Span<const RigElementRef>() : inputs[2].Values<RigElementRef>();
    const uint32 count = static_cast<uint32>(pose.Size());
    const uint32 markCount = isAll ? 0 : hierarchy.ElementCount();
    Span<RigTransformWrite> memory;
    // 요소마다 Items에 있는지다. All Items면 비어 있다.
    Span<bool> isWanted;
    if ((count == 0 && items.IsEmpty()) || !context.Spend(count + items.Size() + markCount) ||
        !SpendItems(context, Type::PoseItem, count) ||
        !SplitScratch(context, RigScratchPart{memory, count},
                      RigScratchPart{isWanted, markCount})) {
        return;
    }

    for (bool& mark : isWanted) {
        mark = false;
    }

    for (const RigElementRef& item : items) {
        const uint32 element = context.FindElement(item);
        if (element != NoElement) {
            isWanted[element] = true;
        }
    }

    const RigElementFilter filter = ReadFilter(inputs[3]);
    const RigSpace space = ReadSpace(inputs[4]);
    const RigChildMotion children = ReadChildMotion(inputs[6]);
    const PoseWriters writers{
        RigElementWriter(context, space, RigPoseKind::Current, children),
        RigElementWriter(context, RigSpace::Local, RigPoseKind::Current, children), space};
    uint32 used = 0;
    for (uint32 index = 0; index < count; ++index) {
        const RigPoseItem& item = pose[index];
        if (!PassesFilter(item.element.key.kind, filter)) {
            continue;
        }

        // 고른 요소가 없으면 위에서 이미 알렸다.
        RigTransformWrite write;
        write.element =
            isAll ? context.FindElement(item.element) : context.TryFindElement(item.element);
        write.item = index;
        if (write.element != NoElement &&
            (isAll ? IsInScope(context, scope, write.element) : isWanted[write.element]) &&
            PrepareWrite(context, writers, item, weight, write)) {
            memory[used++] = write;
        }
    }

    const Span<RigTransformWrite> writes = memory.Left(KeepLastWrites(memory.Left(used)));
    SortWrites(hierarchy, RigPoseKind::Current, writes);
    for (const RigTransformWrite& write : writes) {
        if (HasRigTransform(hierarchy.Kind(write.element))) {
            writers.For(hierarchy, write.element)
                .WriteCurrent(write.element, write.target, write.angles);
        } else {
            WriteCurve(context, write.element, pose[write.item], weight);
        }
    }
}

// Item, Local, Global, Angles, Curve Value, Has Curve Value의 순서다.
void EvaluateMake(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    RigPoseItem item;
    item.element = context.Resolve(inputs[0].Get<RigElementRef>());
    item.local = inputs[1].Get<Transform3d>();
    item.global = inputs[2].Get<Transform3d>();
    item.angles = inputs[3].Get<Rotator<double>>();
    item.hasCurveValue = inputs[5].Get<bool>();
    item.curveValue = item.hasCurveValue ? inputs[4].Get<double>() : 0.0;
    const RigElementKey& key = item.element.key;
    if (!NormalizeTarget(context, key, item.local) || !NormalizeTarget(context, key, item.global)) {
        return;
    }

    if (!item.angles.IsFinite() || !math::IsFinite(item.curveValue)) {
        context.Fail(RigNodeError::NotFinite, key);
        return;
    }

    outputs[0].Get<RigPoseItem>() = item;
}

void EvaluateBreak(RigNodeContext&, const void*, Inputs inputs, Outputs outputs) noexcept {
    const RigPoseItem& item = inputs[0].Get<RigPoseItem>();
    outputs[0].Get<RigElementRef>() = item.element;
    outputs[1].Get<Transform3d>() = item.local;
    outputs[2].Get<Transform3d>() = item.global;
    outputs[3].Get<Rotator<double>>() = item.angles;
    outputs[4].Get<double>() = item.curveValue;
    outputs[5].Get<bool>() = item.hasCurveValue;
}

void EvaluateFind(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    const Span<const RigPoseItem> pose = inputs[0].Values<RigPoseItem>();
    const RigElementRef wanted = context.Resolve(inputs[1].Get<RigElementRef>());
    outputs[1].Get<int32>() = -1;
    // 같은 요소가 여럿이면 뒤의 것이 이긴다. 빈 이름은 없는 요소이므로 빈 항목과도 맞지 않는다.
    usize left = wanted.key.name.IsNone() ? 0 : pose.Size();
    while (left != 0 && !(context.Resolve(pose[left - 1].element) == wanted)) {
        --left;
    }

    if (left != 0) {
        outputs[0].Get<RigPoseItem>() = pose[left - 1];
        outputs[1].Get<int32>() = static_cast<int32>(left - 1);
        outputs[2].Get<bool>() = true;
    }

    (void)context.Spend(pose.Size() - left);
}

// from에서 to로 weight만큼 간 것을 item에 둔다. 넘치면 NotFinite를 알리고 item은 그대로다.
void BlendInto(RigNodeContext& context, const RigPoseItem& to, double weight,
               RigPoseItem& item) noexcept {
    RigPoseItem mixed = item;
    if (!HasRigTransform(item.element.key.kind)) {
        // 값이 없는 쪽은 0이다.
        mixed.hasCurveValue = item.hasCurveValue || to.hasCurveValue;
        mixed.curveValue = math::Lerp(item.curveValue, to.curveValue, weight);
        if (!math::IsFinite(mixed.curveValue)) {
            context.Fail(RigNodeError::NotFinite, item.element.key);
            return;
        }

        item = mixed;
        return;
    }

    mixed.local = BlendTransforms(item.local, to.local, weight);
    mixed.global = BlendTransforms(item.global, to.global, weight);
    mixed.angles = BlendAngles(item.angles, to.angles, weight);
    if (NormalizeTarget(context, item.element.key, mixed.local) &&
        NormalizeTarget(context, item.element.key, mixed.global)) {
        item = mixed;
    }
}

void EvaluateBlend(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    const double weight = inputs[2].Get<double>();
    if (!math::IsFinite(weight)) {
        context.Fail(RigNodeError::NotFinite);
        return;
    }

    const Span<const RigPoseItem> to = inputs[1].Values<RigPoseItem>();
    const uint32 count = inputs[0].AsArray().Count();
    const uint32 elementCount = context.Hierarchy().ElementCount();
    if (!context.Spend(static_cast<uint64>(count) + to.Size() + elementCount) ||
        !SpendItems(context, Type::PoseItem, count) ||
        !context.Copy(inputs[0].AsArray(), outputs[0])) {
        return;
    }

    double ratio = 0.0;
    // 요소마다 B에서의 번호다.
    const Span<uint32> places = context.Scratch<uint32>(elementCount);
    if (!ReadWeight(context, inputs[2], ratio) || places.Size() != elementCount) {
        return;
    }

    for (uint32& place : places) {
        place = NoElement;
    }

    for (uint32 index = 0; index < to.Size(); ++index) {
        const uint32 element = context.TryFindElement(to[index].element);
        if (element != NoElement) {
            places[element] = index;
        }
    }

    for (RigPoseItem& item : outputs[0].Values<RigPoseItem>()) {
        const uint32 element = context.TryFindElement(item.element);
        const uint32 place = element != NoElement ? places[element] : NoElement;
        if (place == NoElement) {
            continue;
        }

        if (ratio >= 1.0) {
            item = to[place];
        } else {
            BlendInto(context, to[place], ratio, item);
        }
    }
}

constexpr StringView Category = "Hierarchy|Pose";

constexpr RigNodeType Nodes[] = {
    WithItemScope(PureNode(
        "Rig.GetPose", "Get Pose", Category, GetPins, &EvaluateGet,
        "Cache Store Save Snapshot Collection Bones Controls Curves",
        "Stores the transforms of many items and the values of the curves. Turn off All Items "
        "to store only the listed items. Parents come before their children. The local "
        "transform of a control does not include its offset. A pose is an array: use For Each "
        "to go through it. It takes about 250 bytes for each item, so keep it in one variable "
        "and do not copy it often. In a module, All Items leaves out the items of other modules "
        "unless Whole Rig is on.")),
    WithItemScope(ExecutionNode(
        "Rig.SetPose", "Set Pose", Category, SetPins, &ExecuteSet,
        "Cache Restore Apply Snapshot Collection Bones Controls Curves",
        "Moves the items to a stored pose. Turn off All Items to move only the listed "
        "items. The node does not restore the parents that the items followed: if they "
        "changed since the pose was stored, use the global space. A curve without a value "
        "in the pose is unset only when the weight is 1. In a module, All Items leaves out the "
        "items of other modules unless Whole Rig is on.")),
    PureNode("Rig.MakePoseItem", "Make Pose Item", Category, MakePins, &EvaluateMake,
             "Create Construct Struct",
             "Makes one item of a pose. Angles is for controls that turn more than once: Set Pose "
             "remembers the angles nearest to it."),
    PureNode("Rig.BreakPoseItem", "Break Pose Item", Category, BreakPins, &EvaluateBreak,
             "Split Struct Transform Curve", "Returns the parts of one item of a pose."),
    PureNode("Rig.FindPoseItem", "Find Pose Item", Category, FindPins, &EvaluateFind,
             "Search Contains Get Element Transform Curve",
             "Finds an item in a pose. When the pose has the item more than once, returns the last "
             "one. Index is -1 when the pose does not have it."),
    PureNode("Rig.BlendPoses", "Blend Poses", Category, BlendPins, &EvaluateBlend,
             "Mix Lerp Interpolate Cache",
             "Mixes two poses. The result has the items of A. An item that B does not have stays "
             "as it is in A. A weight of 0 returns A and 1 returns the items of B."),
};

} // namespace

} // namespace pose_rig_nodes_file

Span<const RigNodeType> PoseNodes() noexcept {
    return pose_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
