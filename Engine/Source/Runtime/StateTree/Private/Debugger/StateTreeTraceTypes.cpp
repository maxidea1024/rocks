#include "StateTreeTraceTypes.h"

#include <StateTree/Debugger/StateTreeTraceLayout.h>
#include <TraceCapture/TraceSession.h>

// StateTree trace의 채널·형과 그 등록이다(Docs/Design/StateTree 14.5절).
namespace rocks {

namespace state_tree_trace {

namespace {

using Layout = StateTreeTraceLayout;
using Field = TraceFieldType;

constexpr TraceField AssetFields[] = {
    {"asset", Field::UInt32, Layout::AssetNumberOffset},
    {"states", Field::UInt16, Layout::AssetStatesOffset},
    {"nodes", Field::UInt16, Layout::AssetNodesOffset},
    {"transitions", Field::UInt16, Layout::AssetTransitionsOffset},
    {"name", Field::String, TraceField::Variable},
};

constexpr TraceField StateFields[] = {
    {"asset", Field::UInt32, Layout::StateAssetOffset},
    {"state", Field::UInt16, Layout::StateIndexOffset},
    {"parent", Field::UInt16, Layout::StateParentOffset},
    {"idHigh", Field::UInt64, Layout::StateIdHighOffset},
    {"idLow", Field::UInt64, Layout::StateIdLowOffset},
    {"name", Field::String, TraceField::Variable},
};

constexpr TraceField NodeFields[] = {
    {"asset", Field::UInt32, Layout::NodeAssetOffset},
    {"node", Field::UInt16, Layout::NodeIndexOffset},
    {"state", Field::UInt16, Layout::NodeStateOffset},
    {"idHigh", Field::UInt64, Layout::NodeIdHighOffset},
    {"idLow", Field::UInt64, Layout::NodeIdLowOffset},
    {"kind", Field::UInt8, Layout::NodeKindOffset},
    {"name", Field::String, TraceField::Variable},
    {"instanceType", Field::String, TraceField::Variable},
};

constexpr TraceField TransitionFields[] = {
    {"asset", Field::UInt32, Layout::TransitionAssetOffset},
    {"transition", Field::UInt16, Layout::TransitionIndexOffset},
    {"state", Field::UInt16, Layout::TransitionStateOffset},
    {"idHigh", Field::UInt64, Layout::TransitionIdHighOffset},
    {"idLow", Field::UInt64, Layout::TransitionIdLowOffset},
    {"trigger", Field::UInt8, Layout::TransitionTriggerOffset},
    {"priority", Field::UInt8, Layout::TransitionPriorityOffset},
};

constexpr TraceField InstanceFields[] = {
    {"tick", Field::UInt64, Layout::DetailTickOffset},
    {"instance", Field::UInt64, Layout::DetailInstanceOffset},
    {"host", Field::UInt64, Layout::InstanceHostOffset},
    {"ownerRegistry", Field::UInt64, Layout::InstanceOwnerRegistryOffset},
    {"ownerSlot", Field::UInt32, Layout::InstanceOwnerSlotOffset},
    {"ownerGeneration", Field::UInt32, Layout::InstanceOwnerGenerationOffset},
    {"asset", Field::UInt32, Layout::InstanceAssetOffset},
    {"ownerName", Field::String, TraceField::Variable},
    {"ownerType", Field::String, TraceField::Variable},
};

constexpr TraceField EventFields[] = {
    {"tick", Field::UInt64, Layout::EventTickOffset},
    {"instance", Field::UInt64, Layout::EventInstanceOffset},
    {"worldTime", Field::Float64, Layout::EventWorldTimeOffset},
    {"asset", Field::UInt32, Layout::EventAssetOffset},
    {"score", Field::Float32, Layout::EventScoreOffset},
    {"state", Field::UInt16, Layout::EventStateOffset},
    {"target", Field::UInt16, Layout::EventTargetOffset},
    {"node", Field::UInt16, Layout::EventNodeOffset},
    {"transition", Field::UInt16, Layout::EventTransitionOffset},
    {"kind", Field::UInt8, Layout::EventKindOffset},
    {"type", Field::UInt8, Layout::EventTypeOffset},
    {"phase", Field::UInt8, Layout::EventPhaseOffset},
    {"status", Field::UInt8, Layout::EventStatusOffset},
    {"priority", Field::UInt8, Layout::EventPriorityOffset},
};

constexpr TraceField PathFields[] = {
    {"tick", Field::UInt64, Layout::DetailTickOffset},
    {"instance", Field::UInt64, Layout::DetailInstanceOffset},
    {"assets", Field::UInt32Array, TraceField::Variable},
    {"states", Field::UInt16Array, TraceField::Variable},
};

constexpr TraceField MessageFields[] = {
    {"tick", Field::UInt64, Layout::DetailTickOffset},
    {"instance", Field::UInt64, Layout::DetailInstanceOffset},
    {"tag", Field::String, TraceField::Variable},
    {"origin", Field::String, TraceField::Variable},
    {"payloadType", Field::String, TraceField::Variable},
};

constexpr TraceField NodeDataFields[] = {
    {"tick", Field::UInt64, Layout::DetailTickOffset},
    {"instance", Field::UInt64, Layout::DetailInstanceOffset},
    {"result", Field::UInt8, Layout::NodeDataResultOffset},
    {"value", Field::String, TraceField::Variable},
};

} // namespace

TraceChannel Channel{Layout::ChannelName, "State Tree execution events"};
TraceChannel DataChannel{Layout::DataChannelName, "State Tree node instance values"};
TraceEventType AssetType{Layout::AssetType, Channel, Layout::AssetFixedBytes, AssetFields,
                         TraceEventFlags::Definition};
TraceEventType StateType{Layout::StateType, Channel, Layout::StateFixedBytes, StateFields,
                         TraceEventFlags::Definition};
TraceEventType NodeType{Layout::NodeType, Channel, Layout::NodeFixedBytes, NodeFields,
                        TraceEventFlags::Definition};
TraceEventType TransitionType{Layout::TransitionType, Channel, Layout::TransitionFixedBytes,
                              TransitionFields, TraceEventFlags::Definition};
TraceEventType InstanceType{Layout::InstanceType, Channel, Layout::InstanceFixedBytes,
                            InstanceFields};
TraceEventType EventType{Layout::EventType, Channel, Layout::EventFixedBytes, EventFields};
TraceEventType PathType{Layout::PathType, Channel, Layout::PathFixedBytes, PathFields};
TraceEventType MessageType{Layout::MessageType, Channel, Layout::MessageFixedBytes, MessageFields};
TraceEventType NodeDataType{Layout::NodeDataType, DataChannel, Layout::NodeDataFixedBytes,
                            NodeDataFields};

namespace {

// 등록 순서다(해제는 역순).
TraceChannel* const Channels[] = {&Channel, &DataChannel};
TraceEventType* const Types[] = {&AssetType,      &StateType,    &NodeType,
                                 &TransitionType, &InstanceType, &EventType,
                                 &PathType,       &MessageType,  &NodeDataType};
constexpr usize ChannelCount = sizeof(Channels) / sizeof(Channels[0]);
constexpr usize TypeCount = sizeof(Types) / sizeof(Types[0]);

// 앞에서부터 types·channels개를 내린다. 첫 오류를 돌려주지만 나머지도 내린다.
Result<void> Unregister(TraceSession& session, usize types, usize channels) noexcept {
    ErrorCode error = ErrorCode::None;
    while (types != 0) {
        --types;
        if (auto removed = session.UnregisterEventType(*Types[types]);
            !removed && error == ErrorCode::None) {
            error = removed.Error();
        }
    }

    while (channels != 0) {
        --channels;
        if (auto removed = session.UnregisterChannel(*Channels[channels]);
            !removed && error == ErrorCode::None) {
            error = removed.Error();
        }
    }

    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

} // namespace

} // namespace state_tree_trace

Result<void> RegisterStateTreeTraceTypes(TraceSession& session) noexcept {
    using namespace state_tree_trace;
    for (usize index = 0; index < ChannelCount; ++index) {
        if (auto added = session.RegisterChannel(*Channels[index], false); !added) {
            static_cast<void>(Unregister(session, 0, index));
            return added;
        }
    }

    for (usize index = 0; index < TypeCount; ++index) {
        if (auto added = session.RegisterEventType(*Types[index]); !added) {
            static_cast<void>(Unregister(session, index, ChannelCount));
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> UnregisterStateTreeTraceTypes(TraceSession& session) noexcept {
    using namespace state_tree_trace;
    return Unregister(session, TypeCount, ChannelCount);
}

} // namespace rocks
