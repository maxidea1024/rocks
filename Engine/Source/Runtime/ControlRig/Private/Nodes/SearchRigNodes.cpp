#include "BuiltInRigNodes.h"
#include "RigElementList.h"
#include "RigModuleScopes.h"
#include "RigNameText.h"
#include "RigNodeTable.h"

#include <ControlRig/RigElementFilter.generated.h>

// 계층에서 요소를 찾는 노드다(Docs/Design/ControlRig 9.7절).
namespace rocks::rig_nodes {

namespace search_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr uint32 NoElement = RigHierarchy::NoElement;

constexpr RigNodePin ItemPin = RigInputPin("Item", Type::Element);
constexpr RigNodePin FilterPin = RigEnumPin("Kind", RigElementFilter::All);
constexpr RigNodePin ReversePin = RigInputPin("Reverse", Type::Bool);
constexpr RigNodePin ResultsPin = RigArrayPin(RigOutputPin("Items", Type::Element));

constexpr RigNodePin GetPins[] = {Labeled(RigInputPin("NameContains", Type::Name), "Name Contains"),
                                  FilterPin, ResultsPin};
constexpr RigNodePin ChildrenPins[] = {
    RigInputPin("Parent", Type::Element),
    Labeled(RigInputPin("IncludeParent", Type::Bool), "Include Parent"),
    RigInputPin("Recursive", Type::Bool), FilterPin, ResultsPin};
constexpr RigNodePin ParentsPins[] = {
    RigInputPin("Child", Type::Element),
    Labeled(RigInputPin("IncludeChild", Type::Bool), "Include Child"), ReversePin, ResultsPin};
constexpr RigNodePin ParentPins[] = {RigInputPin("Child", Type::Element),
                                     RigOutputPin("Parent", Type::Element),
                                     RigOutputPin("Found", Type::Bool)};
constexpr RigNodePin SiblingsPins[] = {
    ItemPin, Labeled(RigInputPin("IncludeItem", Type::Bool), "Include Item"), ResultsPin};
constexpr RigNodePin ChainPins[] = {
    RigInputPin("Start", Type::Element),
    RigInputPin("End", Type::Element),
    Labeled(RigInputPin("IncludeStart", Type::Bool, true), "Include Start"),
    Labeled(RigInputPin("IncludeEnd", Type::Bool, true), "Include End"),
    ReversePin,
    ResultsPin};
constexpr RigNodePin FirstChildrenPins[] = {RigInputPin("Start", Type::Element), ResultsPin};

// 와일드카드는 글을 되짚으므로 이만큼의 글자마다 하나를 더 센다.
constexpr uint64 WildcardBytesPerInstruction = 8;

void EvaluateGet(RigNodeContext& context, const void* settings, Inputs inputs,
                 Outputs outputs) noexcept {
    const auto wanted = context.NameText(inputs[0].Get<Name>());
    if (!wanted) {
        context.Fail(RigNodeError::InvalidValue);
        return;
    }

    const auto& scope = *static_cast<const RigItemScopeProperties*>(settings);
    const RigHierarchy& hierarchy = context.Hierarchy();
    const StringView pattern = wanted.Value().View();
    const uint32 count = hierarchy.ElementCount();
    const uint64 cost =
        IsNameWildcard(pattern) ? 1 + pattern.ByteCount() / WildcardBytesPerInstruction : 1;
    if (!context.Spend(count * cost)) {
        return;
    }

    const RigElementFilter filter = ReadFilter(inputs[1]);
    RigElementList found(context);
    for (uint32 element = 0; element < count; ++element) {
        // 이름을 견주는 것이 더 비싸다.
        if (PassesFilter(hierarchy.Kind(element), filter) && IsInScope(context, scope, element) &&
            (pattern.IsEmpty() ||
             MatchesNamePattern(ShortElementText(context, element), pattern))) {
            found.Add(element);
        }
    }

    found.WriteTo(outputs[0]);
}

void EvaluateChildren(RigNodeContext& context, const void*, Inputs inputs,
                      Outputs outputs) noexcept {
    const uint32 parent = context.FindElement(inputs[0]);
    if (parent == NoElement || !context.Spend(context.Hierarchy().ElementCount())) {
        return;
    }

    RigElementList found(context);
    if (inputs[1].Get<bool>()) {
        found.Add(parent);
    }

    found.AddFollowers(parent, inputs[2].Get<bool>());
    found.WriteTo(outputs[0], ReadFilter(inputs[3]));
}

void EvaluateParents(RigNodeContext& context, const void*, Inputs inputs,
                     Outputs outputs) noexcept {
    const uint32 child = context.FindElement(inputs[0]);
    if (child == NoElement || !context.Spend(context.Hierarchy().ElementCount())) {
        return;
    }

    RigElementList found(context);
    if (inputs[1].Get<bool>()) {
        found.Add(child);
    }

    const RigHierarchy& hierarchy = context.Hierarchy();
    for (uint32 parent = hierarchy.FirstParent(child); parent != NoElement;
         parent = hierarchy.FirstParent(parent)) {
        found.Add(parent);
    }

    if (!inputs[2].Get<bool>()) {
        found.Reverse();
    }

    found.WriteTo(outputs[0]);
}

void EvaluateParent(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    const uint32 child = context.FindElement(inputs[0]);
    const uint32 parent = child != NoElement ? context.Hierarchy().FirstParent(child) : NoElement;
    if (parent != NoElement) {
        outputs[0].Get<RigElementRef>() = context.Hierarchy().Reference(parent);
        outputs[1].Get<bool>() = true;
    }
}

void EvaluateSiblings(RigNodeContext& context, const void* settings, Inputs inputs,
                      Outputs outputs) noexcept {
    const auto& scope = *static_cast<const RigItemScopeProperties*>(settings);
    const RigHierarchy& hierarchy = context.Hierarchy();
    const uint32 item = context.FindElement(inputs[0]);
    if (item == NoElement || !HasRigTransform(hierarchy.Kind(item)) ||
        !context.Spend(hierarchy.ElementCount())) {
        return;
    }

    RigElementList found(context);
    const uint32 parent = hierarchy.FirstParent(item);
    if (parent != NoElement) {
        found.AddFollowers(parent, false);
    } else {
        for (uint32 element = 0; element < hierarchy.ElementCount(); ++element) {
            if (HasRigTransform(hierarchy.Kind(element)) &&
                hierarchy.FirstParent(element) == NoElement &&
                (element == item || IsInScope(context, scope, element))) {
                found.Add(element);
            }
        }
    }

    if (!inputs[1].Get<bool>()) {
        found.Remove(item);
    }

    found.WriteTo(outputs[0]);
}

// Start, End, Include Start, Include End, Reverse의 순서다.
void EvaluateChain(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    const RigHierarchy& hierarchy = context.Hierarchy();
    const uint32 start = context.FindElement(inputs[0]);
    const uint32 end = context.FindElement(inputs[1]);
    if (start == NoElement || end == NoElement || !context.Spend(hierarchy.ElementCount())) {
        return;
    }

    RigElementList found(context);
    uint32 current = end;
    for (; current != NoElement && current != start; current = hierarchy.FirstParent(current)) {
        found.Add(current);
    }

    if (current == NoElement) {
        context.Fail(RigNodeError::InvalidValue, hierarchy.Key(end));
        return;
    }

    found.Add(start);
    if (!inputs[2].Get<bool>()) {
        found.Remove(start);
    }

    if (!inputs[3].Get<bool>()) {
        found.Remove(end);
    }

    if (!inputs[4].Get<bool>()) {
        found.Reverse();
    }

    found.WriteTo(outputs[0]);
}

// 번호가 가장 작은 것이 첫 자식이다. 없으면 NoElement다.
uint32 FindFirstChild(const RigHierarchy& hierarchy, uint32 parent) noexcept {
    for (uint32 element = 0; element < hierarchy.ElementCount(); ++element) {
        if (hierarchy.FirstParent(element) == parent) {
            return element;
        }
    }

    return NoElement;
}

void EvaluateFirstChildren(RigNodeContext& context, const void*, Inputs inputs,
                           Outputs outputs) noexcept {
    const RigHierarchy& hierarchy = context.Hierarchy();
    RigElementList found(context);
    for (uint32 current = context.FindElement(inputs[0]); current != NoElement;
         current = FindFirstChild(hierarchy, current)) {
        if (!context.Spend(hierarchy.ElementCount())) {
            return;
        }

        found.Add(current);
    }

    found.WriteTo(outputs[0]);
}

constexpr StringView Category = "Hierarchy|Search";

constexpr RigNodeType Nodes[] = {
    WithItemScope(PureNode(
        "Rig.GetItems", "Get Items", Category, GetPins, &EvaluateGet,
        "All Find Search Collection Name Bones Controls Nulls Curves Wildcard",
        "Returns the items of a kind whose names contain the text. An empty text returns "
        "every item. With * or ? the whole name must match: * is any text and ? is one "
        "character. Upper and lower case letters are the same. A text that is only _ and a "
        "number is an empty name: write *_2 instead of _2. The node looks at every item, "
        "so run it in the construction event and keep the result in a variable. In a module, "
        "the text is compared with the names without the module, and the items of other "
        "modules are left out unless Whole Rig is on.")),
    PureNode("Rig.GetChildren", "Get Children", Category, ChildrenPins, &EvaluateChildren,
             "Collection Descendants Recursive Hierarchy",
             "Returns the items that follow the parent, the nearest ones first. Recursive adds the "
             "children of the children. Items of another kind are left out, but their children are "
             "still searched. Run it in the construction event and keep the result in a variable."),
    PureNode("Rig.GetParents", "Get Parents", Category, ParentsPins, &EvaluateParents,
             "Collection Ancestors Hierarchy Root",
             "Returns the parents of an item from the root down. Reverse starts with the nearest "
             "one. When an item follows several parents, the first one that it follows is used."),
    PureNode("Rig.GetParent", "Get Parent", Category, ParentPins, &EvaluateParent,
             "Hierarchy Default",
             "Returns the first parent that the item follows now. Found is false when it follows "
             "none."),
    WithItemScope(PureNode(
        "Rig.GetSiblings", "Get Siblings", Category, SiblingsPins, &EvaluateSiblings,
        "Hierarchy Collection Brothers",
        "Returns the items that follow the same parent. For an item without a parent, returns "
        "the other items without a parent. In a module, those of other modules are left out "
        "unless Whole Rig is on.")),
    PureNode("Rig.GetChain", "Get Chain", Category, ChainPins, &EvaluateChain,
             "Collection Bones Between Limb Spine",
             "Returns the items from Start to End. End must be below Start in the hierarchy."),
    PureNode("Rig.GetFirstChildChain", "Get First Child Chain", Category, FirstChildrenPins,
             &EvaluateFirstChildren, "Collection Bones Below Tail Rope Tip Descendants",
             "Returns Start, its first child, the first child of that child, and so on to the end. "
             "Use it for a tail or a rope when only its first bone is known."),
};

} // namespace

} // namespace search_rig_nodes_file

Span<const RigNodeType> SearchNodes() noexcept {
    return search_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
