#include "BuiltInRigNodes.h"
#include "RigElementList.h"
#include "RigModuleScopes.h"
#include "RigNodeTable.h"

#include <ControlRig/RigElementFilter.generated.h>
#include <ControlRig/RigExecutionContext.h>

// 요소에 이름표를 달고 찾는 노드다(Docs/Design/ControlRig 9.8절).
namespace rocks::rig_nodes {

namespace tag_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr uint32 NoElement = RigHierarchy::NoElement;

constexpr RigNodePin ItemPin = RigInputPin("Item", Type::Element);
constexpr RigNodePin TagsPin = RigArrayPin(RigInputPin("Tags", Type::Name));

constexpr RigNodePin ChangePins[] = {RigExecuteInputPin(), ItemPin, TagsPin, RigExecuteOutputPin()};
constexpr RigNodePin RemovePins[] = {RigExecuteInputPin(), ItemPin, TagsPin, RigExecuteOutputPin(),
                                     RigOutputPin("Removed", Type::Bool)};
constexpr RigNodePin HasPins[] = {ItemPin, TagsPin, RigOutputPin("Found", Type::Bool)};
constexpr RigNodePin GetPins[] = {ItemPin, RigArrayPin(RigOutputPin("Tags", Type::Name))};
constexpr RigNodePin FindPins[] = {TagsPin, RigEnumPin("Kind", RigElementFilter::All),
                                   RigArrayPin(RigOutputPin("Items", Type::Element))};
constexpr RigNodePin FilterPins[] = {RigArrayPin(RigInputPin("Items", Type::Element)), TagsPin,
                                     RigInputPin("Keep", Type::Bool, true),
                                     RigArrayPin(RigOutputPin("Results", Type::Element))};

// 요소가 가진 태그의 수를 센다. 목록에 같은 것이 여럿이면 여럿으로 센다.
uint32 CountTags(const RigHierarchy& hierarchy, uint32 element, Span<const Name> tags,
                 uint32 module) noexcept {
    uint32 count = 0;
    for (const Name tag : tags) {
        count += hierarchy.HasTag(element, tag, module) ? 1 : 0;
    }

    return count;
}

void ExecuteAdd(RigExecutionContext& context, const void* settings, Inputs inputs,
                Outputs) noexcept {
    uint32 module = RigHierarchy::NoModule;
    if (!ReadMetadataModule(context, *static_cast<const RigMetadataScopeProperties*>(settings),
                            inputs, module)) {
        return;
    }

    const uint32 element = context.FindElement(inputs[0]);
    const Span<const Name> tags = inputs[1].Values<Name>();
    if (element == NoElement || !context.Spend(tags.Size())) {
        return;
    }

    RigHierarchy& hierarchy = context.Hierarchy();
    for (const Name tag : tags) {
        if (const auto added = hierarchy.AddTag(element, tag, module); !added) {
            context.Fail(added.Error() == ErrorCode::OutOfMemory ? RigNodeError::OutOfMemory
                                                                 : RigNodeError::InvalidValue,
                         hierarchy.Key(element));
        }
    }
}

void ExecuteRemove(RigExecutionContext& context, const void* settings, Inputs inputs,
                   Outputs outputs) noexcept {
    uint32 module = RigHierarchy::NoModule;
    if (!ReadMetadataModule(context, *static_cast<const RigMetadataScopeProperties*>(settings),
                            inputs, module)) {
        return;
    }

    const uint32 element = context.FindElement(inputs[0]);
    const Span<const Name> tags = inputs[1].Values<Name>();
    if (element == NoElement || !context.Spend(tags.Size())) {
        return;
    }

    for (const Name tag : tags) {
        outputs[0].Get<bool>() =
            context.Hierarchy().RemoveTag(element, tag, module) || outputs[0].Get<bool>();
    }
}

void EvaluateHas(RigNodeContext& context, const void* settings, Inputs inputs,
                 Outputs outputs) noexcept {
    uint32 module = RigHierarchy::NoModule;
    if (!ReadMetadataModule(context, *static_cast<const RigMetadataScopeProperties*>(settings),
                            inputs, module)) {
        return;
    }

    const uint32 element = context.FindElement(inputs[0]);
    const Span<const Name> tags = inputs[1].Values<Name>();
    if (element != NoElement && context.Spend(tags.Size())) {
        outputs[0].Get<bool>() =
            CountTags(context.Hierarchy(), element, tags, module) == tags.Size();
    }
}

void EvaluateGet(RigNodeContext& context, const void* settings, Inputs inputs,
                 Outputs outputs) noexcept {
    uint32 module = RigHierarchy::NoModule;
    if (!ReadMetadataModule(context, *static_cast<const RigMetadataScopeProperties*>(settings),
                            inputs, module)) {
        return;
    }

    const uint32 element = context.FindElement(inputs[0]);
    if (element == NoElement) {
        return;
    }

    const uint32 count = context.Hierarchy().TagCount(element, module);
    if (context.Spend(count) && context.Resize(outputs[0], count)) {
        context.Hierarchy().CopyTags(element, outputs[0].Values<Name>(), module);
    }
}

// 태그가 없으면 단 모듈로 가릴 것이 없다. 다른 모듈의 요소까지 고르지 않게 요소의 모듈을 본다.
bool IsSeenFrom(const RigHierarchy& hierarchy, uint32 element, uint32 module) noexcept {
    const uint32 owner = hierarchy.ModuleOf(element);
    return module == RigHierarchy::NoModule || owner == RigHierarchy::NoModule || owner == module;
}

void EvaluateFind(RigNodeContext& context, const void* settings, Inputs inputs,
                  Outputs outputs) noexcept {
    uint32 module = RigHierarchy::NoModule;
    if (!ReadMetadataModule(context, *static_cast<const RigMetadataScopeProperties*>(settings),
                            inputs, module)) {
        return;
    }

    const RigHierarchy& hierarchy = context.Hierarchy();
    const Span<const Name> tags = inputs[0].Values<Name>();
    const uint32 count = hierarchy.ElementCount();
    if (!context.Spend(count * (1 + static_cast<uint64>(tags.Size())))) {
        return;
    }

    const RigElementFilter filter = ReadFilter(inputs[1]);
    RigElementList found(context);
    for (uint32 element = 0; element < count; ++element) {
        if (PassesFilter(hierarchy.Kind(element), filter) &&
            (!tags.IsEmpty() || IsSeenFrom(hierarchy, element, module)) &&
            CountTags(hierarchy, element, tags, module) == tags.Size()) {
            found.Add(element);
        }
    }

    found.WriteTo(outputs[0]);
}

// Items, Tags, Keep의 순서다.
void EvaluateFilter(RigNodeContext& context, const void* settings, Inputs inputs,
                    Outputs outputs) noexcept {
    uint32 module = RigHierarchy::NoModule;
    if (!ReadMetadataModule(context, *static_cast<const RigMetadataScopeProperties*>(settings),
                            inputs, module)) {
        return;
    }

    const Span<const RigElementRef> items = inputs[0].Values<RigElementRef>();
    const Span<const Name> tags = inputs[1].Values<Name>();
    const uint32 count = static_cast<uint32>(items.Size());
    if (!context.Spend(count * (1 + static_cast<uint64>(tags.Size()))) ||
        !context.Resize(outputs[0], count)) {
        return;
    }

    const usize wanted = inputs[2].Get<bool>() ? tags.Size() : 0;
    const Span<RigElementRef> results = outputs[0].Values<RigElementRef>();
    uint32 used = 0;
    for (const RigElementRef& item : items) {
        const uint32 element = context.FindElement(item);
        if (element != NoElement &&
            CountTags(context.Hierarchy(), element, tags, module) == wanted) {
            results[used++] = context.Hierarchy().Reference(element);
        }
    }

    (void)context.Resize(outputs[0], used);
}

constexpr StringView Category = "Hierarchy|Tags";

constexpr RigNodeType Nodes[] = {
    WithMetadataScope(ExecutionNode("Rig.AddTags", "Add Tags", Category, ChangePins, &ExecuteAdd,
                                    "Label Mark Group Metadata Set",
                                    "Adds tags to an item. Tags that the item already has stay.")),
    WithMetadataScope(
        ExecutionNode("Rig.RemoveTags", "Remove Tags", Category, RemovePins, &ExecuteRemove,
                      "Label Mark Group Metadata Delete Clear",
                      "Removes tags from an item. Tags that the item does not have are ignored. "
                      "Removed is true when the item had one of them.")),
    WithMetadataScope(PureNode(
        "Rig.HasTags", "Has Tags", Category, HasPins, &EvaluateHas, "Label Mark Group Contains",
        "Returns true when the item has all of the tags. An empty list returns true.")),
    WithMetadataScope(PureNode(
        "Rig.GetTags", "Get Tags", Category, GetPins, &EvaluateGet, "Label Mark Group List",
        "Returns the tags of an item in the order in which they were added.")),
    WithMetadataScope(PureNode(
        "Rig.GetItemsWithTags", "Get Items With Tags", Category, FindPins, &EvaluateFind,
        "Label Mark Group Search Find Collection",
        "Returns the items of a kind that have all of the tags. An empty list returns every "
        "item of the kind, without the items of other modules unless Scope is Rig. The node "
        "looks at every item, so run it in the construction event and keep the result in a "
        "variable.")),
    WithMetadataScope(PureNode(
        "Rig.FilterItemsByTags", "Filter Items By Tags", Category, FilterPins, &EvaluateFilter,
        "Label Mark Group Collection Exclude",
        "Keeps the items that have all of the tags. When Keep is off, keeps the items that "
        "have none of the tags.")),
};

} // namespace

} // namespace tag_rig_nodes_file

Span<const RigNodeType> TagNodes() noexcept {
    return tag_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
