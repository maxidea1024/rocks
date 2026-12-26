#pragma once

#include <Base/Types.h>
#include <Core/Result.h>

namespace rocks {

class TraceSession;

// StateTree.NodeData의 결과다. 값은 기록에 남으므로 바꾸지 않고 뒤에만 더한다.
enum class StateTreeTraceValueResult : uint8 {
    // 값의 기록이 없다(읽는 쪽의 기본값 — 기록에는 쓰지 않는다).
    None,
    Written,
    // 글로 쓸 수 없는 값이 들어 있다.
    Unsupported,
    // StateTreeTraceLayout::MaxValueBytes를 넘었다.
    TooLarge,
    // 메모리가 없거나 값을 읽지 못했다.
    Failed
};

// StateTree trace 기록의 배치다(Docs/Design/StateTree 14.5절). 쓰는 쪽(StateTreeTraceRecorder)과
// 읽는 쪽(StateTreeRecording)이 함께 쓰는 단일 출처다. 고정부는 little-endian이다. 번호 칸의 값은
// StateTreeStateHandle::index·StateTreeIndex16::value 그대로다(무효와 완료 값 포함).
struct StateTreeTraceLayout {
    // 사건 전부다. 처음에는 꺼져 있다.
    static constexpr const char* ChannelName = "state_tree";
    // 노드 사건에 instance 값을 더한다. ChannelName도 켜야 남는다.
    static constexpr const char* DataChannelName = "state_tree.data";

    // 값의 글 상한이다.
    static constexpr usize MaxValueBytes = 64 * 1024;
    // 정의에 남기는 이름의 상한이다. 넘으면 잘린다.
    static constexpr usize MaxNameBytes = 1024;

    // StateTree.Asset(정의): u32 에셋(StateTreeTemplate::Number) | u16 상태 수 | u16 노드 수 |
    // u16 전환 수, 가변: 이름(String).
    static constexpr const char* AssetType = "StateTree.Asset";
    static constexpr usize AssetNumberOffset = 0;
    static constexpr usize AssetStatesOffset = 4;
    static constexpr usize AssetNodesOffset = 6;
    static constexpr usize AssetTransitionsOffset = 8;
    static constexpr usize AssetFixedBytes = 10;

    // StateTree.State(정의): u32 에셋 | u16 번호 | u16 부모 | u64 id 위 | u64 id 아래,
    // 가변: 이름(String).
    static constexpr const char* StateType = "StateTree.State";
    static constexpr usize StateAssetOffset = 0;
    static constexpr usize StateIndexOffset = 4;
    static constexpr usize StateParentOffset = 6;
    static constexpr usize StateIdHighOffset = 8;
    static constexpr usize StateIdLowOffset = 16;
    static constexpr usize StateFixedBytes = 24;

    // StateTree.Node(정의): u32 에셋 | u16 번호 | u16 상태(전역 노드와 property function은 무효) |
    // u64 id 위 | u64 id 아래 | u8 StateTreeNodeKind, 가변: 이름(String) | instance 형식
    // 이름(String).
    static constexpr const char* NodeType = "StateTree.Node";
    static constexpr usize NodeAssetOffset = 0;
    static constexpr usize NodeIndexOffset = 4;
    static constexpr usize NodeStateOffset = 6;
    static constexpr usize NodeIdHighOffset = 8;
    static constexpr usize NodeIdLowOffset = 16;
    static constexpr usize NodeKindOffset = 24;
    static constexpr usize NodeFixedBytes = 25;

    // StateTree.Transition(정의): u32 에셋 | u16 번호 | u16 소스 상태 | u64 id 위 | u64 id 아래 |
    // u8 StateTreeTransitionTrigger | u8 StateTreeTransitionPriority.
    static constexpr const char* TransitionType = "StateTree.Transition";
    static constexpr usize TransitionAssetOffset = 0;
    static constexpr usize TransitionIndexOffset = 4;
    static constexpr usize TransitionStateOffset = 6;
    static constexpr usize TransitionIdHighOffset = 8;
    static constexpr usize TransitionIdLowOffset = 16;
    static constexpr usize TransitionTriggerOffset = 24;
    static constexpr usize TransitionPriorityOffset = 25;
    static constexpr usize TransitionFixedBytes = 26;

    // StateTree.Event(StateTreeDebugEvent 하나): u64 tick | u64 instance | f64 World 시각(초) |
    // u32 에셋 | f32 점수 | u16 상태 | u16 대상 | u16 노드 | u16 전환 | u8 kind | u8 type |
    // u8 phase | u8 status | u8 priority.
    static constexpr const char* EventType = "StateTree.Event";
    static constexpr usize EventTickOffset = 0;
    static constexpr usize EventInstanceOffset = 8;
    static constexpr usize EventWorldTimeOffset = 16;
    static constexpr usize EventAssetOffset = 24;
    static constexpr usize EventScoreOffset = 28;
    static constexpr usize EventStateOffset = 32;
    static constexpr usize EventTargetOffset = 34;
    static constexpr usize EventNodeOffset = 36;
    static constexpr usize EventTransitionOffset = 38;
    static constexpr usize EventKindOffset = 40;
    static constexpr usize EventTypeOffset = 41;
    static constexpr usize EventPhaseOffset = 42;
    static constexpr usize EventStatusOffset = 43;
    static constexpr usize EventPriorityOffset = 44;
    static constexpr usize EventFixedBytes = 45;

    // 아래 넷은 바로 앞 StateTree.Event에 딸린다. tick과 instance가 그 사건과 같다.
    static constexpr usize DetailTickOffset = 0;
    static constexpr usize DetailInstanceOffset = 8;

    // StateTree.Instance(실행의 시작과 ActiveStates 뒤): u64 tick | u64 instance | u64 host |
    // u64 주인 registry | u32 주인 slot | u32 주인 generation | u32 에셋,
    // 가변: 주인 이름(String) | 주인 형식(String).
    static constexpr const char* InstanceType = "StateTree.Instance";
    static constexpr usize InstanceHostOffset = 16;
    static constexpr usize InstanceOwnerRegistryOffset = 24;
    static constexpr usize InstanceOwnerSlotOffset = 32;
    static constexpr usize InstanceOwnerGenerationOffset = 36;
    static constexpr usize InstanceAssetOffset = 40;
    static constexpr usize InstanceFixedBytes = 44;

    // StateTree.Path(ActiveStates 뒤): u64 tick | u64 instance, 가변: 에셋(UInt32Array) |
    // 상태(UInt16Array). 바깥 상태부터이고 두 배열의 원소 수가 같다.
    static constexpr const char* PathType = "StateTree.Path";
    static constexpr usize PathFixedBytes = 16;

    // StateTree.Message(EventSent·EventConsumed 뒤): u64 tick | u64 instance, 가변: 태그(String) |
    // origin(String) | payload 형식(String).
    static constexpr const char* MessageType = "StateTree.Message";
    static constexpr usize MessageFixedBytes = 16;

    // StateTree.NodeData(instance가 있는 노드 사건 뒤, 채널 DataChannelName): u64 tick |
    // u64 instance | u8 StateTreeTraceValueResult, 가변: JSON(String — Written이 아니면 빈 글).
    static constexpr const char* NodeDataType = "StateTree.NodeData";
    static constexpr usize NodeDataResultOffset = 16;
    static constexpr usize NodeDataFixedBytes = 17;
};

// 채널과 형을 session에 올린다(StateTree 모듈이 시작할 때 부른다). 오류: 세션의 등록 오류(이미 있음
// AlreadyExists, 실행 중 아님 등). 실패하면 올린 것을 되돌린다.
ROCKS_STATETREE_API Result<void> RegisterStateTreeTraceTypes(TraceSession& session) noexcept;

// 올린 형과 채널을 내린다. 오류: 세션의 해제 오류(없음 NotFound 등).
ROCKS_STATETREE_API Result<void> UnregisterStateTreeTraceTypes(TraceSession& session) noexcept;

} // namespace rocks
