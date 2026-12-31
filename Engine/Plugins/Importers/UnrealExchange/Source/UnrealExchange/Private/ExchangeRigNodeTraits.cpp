#include "ExchangeRigNodeTraits.h"

#include <ControlRigTools/ControlRigNodeKeys.h>

namespace rocks::exchange_detail {

namespace exchange_rig_node_traits {

struct EventName {
    StringView type;
    StringView key;
};

constexpr EventName Events[] = {
    {"RigUnit_BeginExecution", ControlRigForwardNodeKey},
    {"RigUnit_PreBeginExecution", ControlRigPreForwardNodeKey},
    {"RigUnit_PostBeginExecution", ControlRigPostForwardNodeKey},
    {"RigUnit_InteractionExecution", ControlRigInteractionNodeKey},
    {"RigUnit_InverseExecution", ControlRigBackwardNodeKey},
    {"RigUnit_PrepareForExecution", ControlRigConstructionNodeKey},
    {"RigUnit_PostPrepareForExecution", ControlRigPostConstructionNodeKey},
    {"RigUnit_ConnectorExecution", ControlRigConnectNodeKey},
};

} // namespace exchange_rig_node_traits

StringView ExchangeRigTypeName(const ExchangeRigSourceNode& node) noexcept {
    StringView package;
    StringView name;
    return node.type.Split(".", package, name) ? name : node.type;
}

StringView FindExchangeRigEvent(StringView typeName) noexcept {
    for (const exchange_rig_node_traits::EventName& event : exchange_rig_node_traits::Events) {
        if (event.type == typeName) {
            return event.key;
        }
    }

    return StringView();
}

bool IsExchangeRigEvent(const ExchangeRigSourceNode& node) noexcept {
    const StringView name = ExchangeRigTypeName(node);
    return node.kind == ExchangeRigNodeKind::Unit &&
           (name == "RigVMFunction_UserDefinedEvent" || !FindExchangeRigEvent(name).IsEmpty());
}

bool IsExchangeRigLoop(const ExchangeRigSourceNode& node) noexcept {
    const StringView name = ExchangeRigTypeName(node);
    return name == "RigVMFunction_ForLoopCount" || name == "RigVMDispatch_ArrayIterator" ||
           name == "RigUnit_PoseLoop";
}

} // namespace rocks::exchange_detail
