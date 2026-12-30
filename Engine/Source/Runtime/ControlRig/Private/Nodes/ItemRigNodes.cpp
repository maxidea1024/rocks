#include "BuiltInRigNodes.h"
#include "RigElementAccess.h"
#include "RigElementList.h"
#include "RigNameText.h"
#include "RigNodeTable.h"
#include "RigNumbers.h"

#include <ControlRig/RigElementKind.generated.h>
#include <ControlRig/RigTextMatch.generated.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>

// 요소와 요소의 배열을 다루는 노드다(Docs/Design/ControlRig 9.7절).
namespace rocks::rig_nodes {

namespace item_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr uint32 NoElement = RigHierarchy::NoElement;

constexpr RigNodePin ItemsPin = RigArrayPin(RigInputPin("Items", Type::Element));

constexpr RigNodePin ExistsPins[] = {RigInputPin("Item", Type::Element),
                                     RigOutputPin("Exists", Type::Bool)};
constexpr RigNodePin MakePins[] = {RigEnumPin("Kind", RigElementKind::Bone),
                                   RigInputPin("Name", Type::Name),
                                   RigOutputPin("Item", Type::Element)};
constexpr RigNodePin BreakPins[] = {
    RigInputPin("Item", Type::Element),
    RigEnumPin("Kind", RigElementKind::Bone, RigPinDirection::Output),
    RigOutputPin("Name", Type::Name), Labeled(RigOutputPin("ShortName", Type::Name), "Short Name")};
constexpr RigNodePin ClosestPins[] = {ItemsPin,
                                      RigInputPin("Point", Type::Vec3),
                                      RigOutputPin("Item", Type::Element),
                                      RigOutputPin("Index", Type::Int),
                                      RigOutputPin("Distance", Type::Float),
                                      RigOutputPin("Found", Type::Bool)};
constexpr RigNodePin IndexPins[] = {ItemsPin, RigArrayPin(RigOutputPin("Indices", Type::Int))};
constexpr RigNodePin ReplacePins[] = {
    ItemsPin,
    RigInputPin("Old", Type::Name),
    RigInputPin("New", Type::Name),
    RigEnumPin("Match", RigTextMatch::Anywhere),
    Labeled(RigInputPin("RemoveMissing", Type::Bool), "Remove Missing"),
    RigArrayPin(RigOutputPin("Results", Type::Element))};

void EvaluateExists(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    outputs[0].Get<bool>() = context.TryFindElement(inputs[0]) != NoElement;
}

void EvaluateMake(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    const int32 kind = inputs[0].Get<int32>();
    if (kind < 0 || kind >= static_cast<int32>(RigElementKeyKindCount)) {
        context.Fail(RigNodeError::InvalidValue);
        return;
    }

    RigElementRef item;
    item.key = {static_cast<RigElementKind>(kind), inputs[1].Get<Name>()};
    outputs[0].Get<RigElementRef>() = context.Resolve(item);
}

void EvaluateBreak(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    // 보통 rig에서는 적은 이름이 곧 전체 이름이고 짧은 이름이므로 찾지 않는다.
    const uint32 found = context.NeedsResolve() ? context.TryFindElement(inputs[0]) : NoElement;
    const RigElementKey& key =
        found != NoElement ? context.Hierarchy().Key(found) : inputs[0].Get<RigElementRef>().key;
    outputs[0].Get<int32>() = static_cast<int32>(key.kind);
    outputs[1].Get<Name>() = key.name;
    outputs[2].Get<Name>() = found != NoElement ? context.Hierarchy().ShortName(found) : key.name;
}

void EvaluateClosest(RigNodeContext& context, const void*, Inputs inputs,
                     Outputs outputs) noexcept {
    outputs[1].Get<int32>() = -1;
    const Span<const RigElementRef> items = inputs[0].Values<RigElementRef>();
    const Vec3d& point = inputs[1].Get<Vec3d>();
    if (!point.IsFinite()) {
        context.Fail(RigNodeError::NotFinite);
        return;
    }

    if (!context.Spend(items.Size())) {
        return;
    }

    uint32 closest = NoElement;
    uint32 closestItem = 0;
    double shortest = 0.0;
    for (uint32 item = 0; item < items.Size(); ++item) {
        const uint32 element = FindPlacedElement(context, items[item]);
        if (element == NoElement) {
            continue;
        }

        const Vec3d offset =
            context.Hierarchy().Transform(element, RigSpace::Global).translation - point;
        const double distance = LengthOf(RigNumbers{{offset.x, offset.y, offset.z}, 3});
        if (!math::IsFinite(distance)) {
            // 넘친 자리는 무엇과도 견줄 수 없다. 알리고 나머지에서 찾는다.
            context.Fail(RigNodeError::NotFinite, items[item].key);
            continue;
        }

        if (closest == NoElement || distance < shortest) {
            closest = element;
            closestItem = item;
            shortest = distance;
        }
    }

    if (closest != NoElement) {
        outputs[0].Get<RigElementRef>() = context.Hierarchy().Reference(closest);
        outputs[1].Get<int32>() = static_cast<int32>(closestItem);
        WriteNumber(context, shortest, false, outputs[2]);
        outputs[3].Get<bool>() = true;
    }
}

void EvaluateParentIndices(RigNodeContext& context, const void*, Inputs inputs,
                           Outputs outputs) noexcept {
    const Span<const RigElementRef> items = inputs[0].Values<RigElementRef>();
    const RigHierarchy& hierarchy = context.Hierarchy();
    const uint32 count = static_cast<uint32>(items.Size());
    const uint32 elementCount = hierarchy.ElementCount();
    if (count == 0 || !context.Spend(static_cast<uint64>(count) + elementCount) ||
        !context.Resize(outputs[0], count)) {
        return;
    }

    // 앞은 요소마다 배열에서 처음 나온 자리이고, 뒤는 배열의 자리마다 요소의 번호다.
    const usize size = static_cast<usize>(elementCount) + count;
    const Span<uint32> memory = context.Scratch<uint32>(size);
    const Span<int32> indices = outputs[0].Values<int32>();
    for (int32& index : indices) {
        index = -1;
    }

    if (memory.Size() != size) {
        return;
    }

    const Span<uint32> places = memory.Left(elementCount);
    const Span<uint32> elements = memory.Slice(elementCount, count);
    for (uint32& place : places) {
        place = count;
    }

    for (uint32 item = 0; item < count; ++item) {
        elements[item] = context.FindElement(items[item]);
        if (elements[item] != NoElement && places[elements[item]] == count) {
            places[elements[item]] = item;
        }
    }

    for (uint32 item = 0; item < count; ++item) {
        uint32 steps = 0;
        uint32 ancestor =
            elements[item] != NoElement ? hierarchy.FirstParent(elements[item]) : NoElement;
        while (ancestor != NoElement && places[ancestor] == count) {
            ancestor = hierarchy.FirstParent(ancestor);
            ++steps;
        }

        if (ancestor != NoElement) {
            indices[item] = static_cast<int32>(places[ancestor]);
        }

        if (!context.Spend(steps)) {
            return;
        }
    }
}

// Items, Old, New, Match, Remove Missing의 순서다.
void EvaluateReplace(RigNodeContext& context, const void*, Inputs inputs,
                     Outputs outputs) noexcept {
    const Span<const RigElementRef> items = inputs[0].Values<RigElementRef>();
    const uint32 count = static_cast<uint32>(items.Size());
    const auto old = context.NameText(inputs[1].Get<Name>());
    const auto replacement = context.NameText(inputs[2].Get<Name>());
    if (!old || !replacement) {
        context.Fail(RigNodeError::InvalidValue);
        return;
    }

    if (!context.Spend(NameWorkCost * count) || !context.Resize(outputs[0], count)) {
        return;
    }

    const auto match = static_cast<RigTextMatch>(inputs[3].Get<int32>());
    const bool removesMissing = inputs[4].Get<bool>();
    const Span<RigElementRef> results = outputs[0].Values<RigElementRef>();
    uint32 used = 0;
    for (const RigElementRef& item : items) {
        // 모듈의 이름은 바꾸지 않는다. arm_l/hand_l의 _l을 바꾸면 arm_l/hand_r이다.
        RigElementRef result = context.Resolve(item);
        const auto text = context.NameText(result.key.name);
        const StringView whole = text ? text.Value().View() : StringView();
        const uint32 element = context.NeedsResolve() ? context.TryFindElement(result) : NoElement;
        const bool isOwned =
            element != NoElement && context.Hierarchy().ModuleOf(element) != RigHierarchy::NoModule;
        const StringView shown = isOwned ? WithoutModuleName(whole) : whole;
        const usize prefix = whole.ByteCount() - shown.ByteCount();
        RigNameText replaced;
        replaced.Append(whole.SliceBytes(0, prefix));
        if (!text) {
            context.Fail(RigNodeError::InvalidValue, item.key);
            result.key.name = Name();
        } else if (ReplaceNameText(shown, old.Value().View(), replacement.Value().View(), match,
                                   replaced)) {
            // 남은 이름이 비거나 이름이 되지 못하면 모듈의 이름도 붙이지 않는다. 그러면 모듈이
            // 아닌 요소와 결과도 오류도 같다.
            const StringView kept = replaced.View();
            const StringView own = kept.SliceBytes(prefix, kept.ByteCount() - prefix);
            result.key.name = context.MakeName(NameTextEquals(own, "") ? own : kept, item.key);
        }

        result = context.Resolve(result);
        result.lastFound = context.TryFindElement(result);
        if (!removesMissing || result.lastFound != NoElement) {
            results[used++] = result;
        }
    }

    (void)context.Resize(outputs[0], used);
}

constexpr StringView Category = "Hierarchy|Item";

constexpr RigNodeType Nodes[] = {
    PureNode("Rig.ItemExists", "Item Exists", Category, ExistsPins, &EvaluateExists,
             "Valid Has Contains Bone Control Null Curve",
             "Returns true when the rig has the item."),
    PureNode("Rig.MakeItem", "Make Item", Category, MakePins, &EvaluateMake,
             "Name To Element Key Bone Control Null Curve",
             "Returns the item of a kind with a name. The rig does not need to have it."),
    PureNode("Rig.BreakItem", "Break Item", Category, BreakPins, &EvaluateBreak,
             "Element Key To Name Kind Type",
             "Returns the kind and the name of an item. Short Name leaves out the name of the "
             "module that made the item."),
    PureNode("Rig.FindClosestItem", "Find Closest Item", Category, ClosestPins, &EvaluateClosest,
             "Nearest Distance Point",
             "Returns the item whose global position is closest to the point. The first one wins "
             "when several are equally close. Index is -1 and Found is false when the list has no "
             "item to measure."),
    PureNode("Rig.GetParentIndices", "Get Parent Indices", Category, IndexPins,
             &EvaluateParentIndices, "Ancestor Array Collection",
             "Returns, for every item, where its nearest ancestor is in the same list. The index "
             "is -1 when no ancestor is in the list."),
    PureNode("Rig.ReplaceItems", "Replace Items", Category, ReplacePins, &EvaluateReplace,
             "Collection Name Mirror Left Right Rename",
             "Returns the items with the text Old in their names replaced by New. Use it to get "
             "the right side from the left side. Set Match to End to change _l without changing "
             "names such as upper_leg_l in the middle. Items that the rig does not have stay in "
             "the list unless Remove Missing is on. A text that is only _ and a number is an empty "
             "name, so write more of the name, such as finger_1. Run it in the construction event "
             "and keep the "
             "result in a variable. In a module, the name of the module does not change."),
};

} // namespace

} // namespace item_rig_nodes_file

Span<const RigNodeType> ItemNodes() noexcept {
    return item_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
