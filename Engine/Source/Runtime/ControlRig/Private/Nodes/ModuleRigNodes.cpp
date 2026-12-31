#include "BuiltInRigNodes.h"
#include "RigElementList.h"
#include "RigModuleScopes.h"
#include "RigNodeTable.h"
#include "RigPropertyFields.h"

#include <ControlRig/RigConnectionProperties.generated.h>
#include <ControlRig/RigConnections.h>
#include <ControlRig/RigElementFilter.generated.h>

// 커넥터가 이은 것과 모듈의 이름과 요소를 읽는 노드다(Docs/Design/ControlRig 18.9절).
namespace rocks::rig_nodes {

namespace module_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr uint32 NoElement = RigHierarchy::NoElement;
constexpr uint32 NoModule = RigHierarchy::NoModule;

constexpr RigNodePin ConnectorPin =
    RigInputPin("Connector", Type::Element, {RigElementKind::Connector, StringView()});
constexpr RigNodePin ItemPin = RigInputPin("Item", Type::Element);
constexpr RigNodePin IsInModulePin =
    Labeled(RigOutputPin("IsInModule", Type::Bool), "Is In Module");

constexpr RigNodePin ConnectionPins[] = {
    ConnectorPin,
    RigOutputPin("Item", Type::Element),
    Labeled(RigOutputPin("IsConnected", Type::Bool), "Is Connected"),
};
constexpr RigNodePin ConnectionsPins[] = {ConnectorPin,
                                          RigArrayPin(RigOutputPin("Items", Type::Element))};
constexpr RigNodePin NamePins[] = {RigOutputPin("Name", Type::Name), IsInModulePin};
constexpr RigNodePin ItemModulePins[] = {ItemPin, RigOutputPin("Module", Type::Name),
                                         IsInModulePin};
constexpr RigNodePin ItemsPins[] = {RigInputPin("Module", Type::Name),
                                    RigEnumPin("Kind", RigElementFilter::All),
                                    RigArrayPin(RigOutputPin("Items", Type::Element))};
constexpr RigNodePin IsInPins[] = {ItemPin, RigOutputPin("Result", Type::Bool)};

Result<void> ReadConnection(RigSettingsReader& reader, RigConnectionProperties& out) noexcept {
    return RigPropertyFields(reader.Properties()).Bool("skipsSocket", out.skipsSocket).Finish();
}

// 커넥터가 이은 것을 찾는다. 이은 것이 없으면 out이 비어 있고 알리지 않는다. 커넥터가 아니거나 아직
// 읽을 수 없는 커넥터면 알리고 비어 있다.
Span<const RigElementRef> FindTargets(RigNodeContext& context,
                                      const RigValueView& connector) noexcept {
    const RigElementRef& reference = connector.Get<RigElementRef>();
    const RigElementKey& key = reference.key;
    if (key.kind != RigElementKind::Connector) {
        context.Fail(RigNodeError::WrongElementKind, key);
        return {};
    }

    const RigConnections* const connections = context.ConnectionsOf(reference);
    if (connections == nullptr) {
        return {};
    }

    if (connections->IsWaiting(key.name)) {
        context.Fail(RigNodeError::NotAllowed, key);
        return {};
    }

    return connections->Targets(key.name);
}

// 이은 요소의 번호다. 계층에 없으면 NoElement다.
uint32 FindTarget(const RigHierarchy& hierarchy, const RigElementRef& target,
                  bool skipsSocket) noexcept {
    const uint32 found = hierarchy.IsKnownAs(target.lastFound, NoModule, target.key)
                             ? target.lastFound
                             : hierarchy.Find(target.key);
    if (!skipsSocket || found == NoElement || hierarchy.Kind(found) != RigElementKind::Socket) {
        return found;
    }

    const uint32 parent = hierarchy.FirstParent(found);
    return parent != NoElement ? parent : found;
}

void EvaluateConnection(RigNodeContext& context, const void* settings, Inputs inputs,
                        Outputs outputs) noexcept {
    const Span<const RigElementRef> targets = FindTargets(context, inputs[0]);
    if (targets.Size() > 1) {
        context.Fail(RigNodeError::InvalidValue, inputs[0].Get<RigElementRef>().key);
        return;
    }

    if (targets.IsEmpty()) {
        return;
    }

    const RigHierarchy& hierarchy = context.Hierarchy();
    const uint32 found = FindTarget(
        hierarchy, targets[0], static_cast<const RigConnectionProperties*>(settings)->skipsSocket);
    if (found != NoElement) {
        outputs[0].Get<RigElementRef>() = hierarchy.Reference(found);
        outputs[1].Get<bool>() = true;
    }
}

void EvaluateConnections(RigNodeContext& context, const void* settings, Inputs inputs,
                         Outputs outputs) noexcept {
    const Span<const RigElementRef> targets = FindTargets(context, inputs[0]);
    const uint32 count = static_cast<uint32>(targets.Size());
    if (!context.Spend(count) || !context.Resize(outputs[0], count)) {
        return;
    }

    const RigHierarchy& hierarchy = context.Hierarchy();
    const bool skipsSocket = static_cast<const RigConnectionProperties*>(settings)->skipsSocket;
    const Span<RigElementRef> items = outputs[0].Values<RigElementRef>();
    uint32 written = 0;
    for (const RigElementRef& target : targets) {
        if (const uint32 found = FindTarget(hierarchy, target, skipsSocket); found != NoElement) {
            items[written++] = hierarchy.Reference(found);
        }
    }

    // 줄이는 것은 실패하지 않는다.
    (void)context.Resize(outputs[0], written);
}

void EvaluateName(RigNodeContext& context, const void* settings, Inputs, Outputs outputs) noexcept {
    uint32 module = NoModule;
    if (FindModuleAt(context, static_cast<const RigModuleLevelProperties*>(settings)->module,
                     module) &&
        module != NoModule) {
        outputs[0].Get<Name>() = context.Hierarchy().ModuleName(module);
    }

    outputs[1].Get<bool>() = context.Module() != NoModule;
}

void EvaluateItemModule(RigNodeContext& context, const void*, Inputs inputs,
                        Outputs outputs) noexcept {
    const uint32 element = context.FindElement(inputs[0]);
    const uint32 owner =
        element != NoElement ? context.Hierarchy().ModuleOf(element) : uint32(NoModule);
    if (owner != NoModule) {
        outputs[0].Get<Name>() = context.Hierarchy().ModuleName(owner);
        outputs[1].Get<bool>() = true;
    }
}

void EvaluateItems(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    // 모듈이 아닌 rig에는 모듈의 요소가 없다.
    if (context.Module() == NoModule) {
        return;
    }

    const RigHierarchy& hierarchy = context.Hierarchy();
    const Name name = inputs[0].Get<Name>();
    const uint32 module = name.IsNone() ? context.Module() : hierarchy.FindModule(name);
    if (module == NoModule) {
        context.Fail(RigNodeError::InvalidValue);
        return;
    }

    const uint32 count = hierarchy.ElementCount();
    if (!context.Spend(count)) {
        return;
    }

    const RigElementFilter filter = ReadFilter(inputs[1]);
    RigElementList found(context);
    for (uint32 element = 0; element < count; ++element) {
        if (hierarchy.ModuleOf(element) == module &&
            PassesFilter(hierarchy.Kind(element), filter)) {
            found.Add(element);
        }
    }

    found.WriteTo(outputs[0]);
}

void EvaluateIsIn(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    const uint32 element = context.FindElement(inputs[0]);
    outputs[0].Get<bool>() = element != NoElement && context.Module() != NoModule &&
                             context.Hierarchy().ModuleOf(element) == context.Module();
}

constexpr StringView Category = "Modules";

constexpr RigNodeType ConnectionNode(RigNodeType type) noexcept {
    return WithSettings<RigConnectionProperties, &ReadConnection>(
        WithProperties(type, &GeneratedType<RigConnectionProperties>::Schema, nullptr));
}

constexpr RigNodeType Nodes[] = {
    ConnectionNode(PureNode(
        "Rig.GetConnection", "Get Connection", Category, ConnectionPins, &EvaluateConnection,
        "Resolve Connector Target Socket Attach",
        "Returns the item that a connector of this module is attached to. Is Connected is false "
        "when nothing is attached, so use this node to ask about an optional connector. Reports "
        "an error when the connector has several items. Use Get Connections for those.")),
    ConnectionNode(PureNode(
        "Rig.GetConnections", "Get Connections", Category, ConnectionsPins, &EvaluateConnections,
        "Resolve Array Connector Targets Sockets Attach",
        "Returns every item that a connector of this module is attached to, in the order of the "
        "connection. The list is empty when nothing is attached.")),
    WithSettings<RigModuleLevelProperties, &ReadModuleLevel>(WithProperties(
        PureNode("Rig.GetModuleName", "Get Module Name", Category, NamePins, &EvaluateName,
                 "Namespace Prefix Parent Root",
                 "Returns the name of this module, its parent or its root module. The name is "
                 "empty when a root module has no parent, or when the rig is not a module of "
                 "another rig."),
        &GeneratedType<RigModuleLevelProperties>::Schema, nullptr)),
    PureNode("Rig.GetItemModule", "Get Item Module", Category, ItemModulePins, &EvaluateItemModule,
             "Namespace Owner Element",
             "Returns the name of the module that made an item. Is In Module is false for the "
             "bones of the mesh and the other items that no module made."),
    PureNode("Rig.GetModuleItems", "Get Module Items", Category, ItemsPins, &EvaluateItems,
             "Namespace Elements Collection Find",
             "Returns the items of a kind that a module made. Leave Module empty for this module. "
             "The node looks at every item, so run it in the construction event and keep the "
             "result in a variable."),
    PureNode("Rig.IsInThisModule", "Is In This Module", Category, IsInPins, &EvaluateIsIn,
             "Namespace Current Element Contains",
             "Returns true when this module made the item. The result is always false when the "
             "rig is not a module of another rig."),
};

} // namespace

} // namespace module_rig_nodes_file

Span<const RigNodeType> ModuleNodes() noexcept {
    return module_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
