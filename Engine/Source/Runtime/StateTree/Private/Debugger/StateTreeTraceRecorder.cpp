#include <StateTree/Debugger/StateTreeTraceRecorder.h>

#include "StateTreeTraceTypes.h"

#include <Base/Endian.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Clock.h>
#include <Platform/Memory.h>
#include <StateTree/StateTreeEvent.h>
#include <StateTree/StateTreeInstanceData.h>
#include <StateTree/StateTreeTemplate.h>
#include <TraceCapture/TraceSession.h>
#include <TraceCapture/TraceWrite.h>

// 실행 사건을 trace에 쓰는 관찰자다(Docs/Design/StateTree 14.5절).
namespace rocks {

namespace {

using TraceLayout = StateTreeTraceLayout;

// 고정부 하나다. 자리 표(StateTreeTraceLayout)의 offset에 little-endian으로 쓴다.
template <usize Bytes>
struct TraceFixedPart {
    template <class T>
    void Set(usize offset, T value) noexcept {
        StoreLittleEndian<T>(bytes + offset, value);
    }

    void SetByte(usize offset, uint8 value) noexcept {
        bytes[offset] = value;
    }

    uint8 bytes[Bytes] = {};
};

// 정의와 실행의 기록에 남길 이름이다. 긴 이름은 문자 경계에서 자른다. 정의 기록의 상한을 넘으면
// 뒤의 정의까지 막힌다.
class TraceNameText {
public:
    explicit TraceNameText(StringView name) noexcept : text_(Span<char>(storage_)) {
        static_cast<void>(text_.TryAppend(name));
    }

    TraceVariablePart Part() const noexcept {
        return TraceVariablePart::FromString(text_.View());
    }

private:
    char storage_[TraceLayout::MaxNameBytes + 1];
    FixedStringBuilder text_;
};

} // namespace

StateTreeTraceRecorder::StateTreeTraceRecorder(Allocator& allocator, ObjectRegistry* registry,
                                               const ObjectAccessContext& access,
                                               const tags::TagDictionary* tags) noexcept
    : allocator_(&allocator), text_(allocator, registry, access, tags), defined_(allocator),
      runs_(allocator) {
}

StateTreeTraceRecorder::~StateTreeTraceRecorder() noexcept = default;

bool StateTreeTraceRecorder::IsEnabled() noexcept {
    return state_tree_trace::Channel.IsEnabled();
}

void StateTreeTraceRecorder::OnStateTreeEvent(const StateTreeDebugEvent& event) noexcept {
    if (!IsEnabled()) {
        // 꺼진 동안 상태가 바뀔 수 있다. 다시 켜면 활성 경로부터 쓴다.
        if (!runs_.IsEmpty()) {
            runs_.Clear();
        }

        return;
    }

    SyncSession();
    Introduce(event);
    WriteEvent(event);
    if (event.kind == StateTreeDebugEventKind::Instance &&
        event.type == StateTreeDebugEventType::Pop) {
        static_cast<void>(runs_.Erase(event.instance));
    }
}

void StateTreeTraceRecorder::WriteEvent(const StateTreeDebugEvent& event) noexcept {
    Define(*event.templ);
    const uint64 tick = platform::MonotonicTicks();
    TraceFixedPart<TraceLayout::EventFixedBytes> fixed;
    fixed.Set(TraceLayout::EventTickOffset, tick);
    fixed.Set(TraceLayout::EventInstanceOffset, event.instance);
    fixed.Set(TraceLayout::EventWorldTimeOffset, platform::BitCast<uint64>(event.worldTime));
    fixed.Set(TraceLayout::EventAssetOffset, event.templ->Number());
    fixed.Set(TraceLayout::EventScoreOffset, platform::BitCast<uint32>(event.score));
    fixed.Set(TraceLayout::EventStateOffset, event.state.index);
    fixed.Set(TraceLayout::EventTargetOffset, event.target.index);
    fixed.Set(TraceLayout::EventNodeOffset, event.node.value);
    fixed.Set(TraceLayout::EventTransitionOffset, event.transition.value);
    fixed.SetByte(TraceLayout::EventKindOffset, static_cast<uint8>(event.kind));
    fixed.SetByte(TraceLayout::EventTypeOffset, static_cast<uint8>(event.type));
    fixed.SetByte(TraceLayout::EventPhaseOffset, static_cast<uint8>(event.phase));
    fixed.SetByte(TraceLayout::EventStatusOffset, static_cast<uint8>(event.status));
    fixed.SetByte(TraceLayout::EventPriorityOffset, static_cast<uint8>(event.priority));
    // 사건을 잃었으면 딸린 기록도 쓰지 않는다(읽는 쪽이 붙일 데가 없다).
    if (TraceWrite(state_tree_trace::EventType, fixed) != TraceWriteResult::Recorded) {
        return;
    }

    // 실행의 주인은 정의가 아니다. 실행마다 하나씩이라 trace 전체가 함께 쓰는 정의 저장소를 채운다.
    // 나중에 붙은 출력과 snapshot도 알 수 있게 활성 경로와 함께 되풀이한다.
    if (event.kind == StateTreeDebugEventKind::ActiveStates) {
        WriteRun(event, tick);
        WritePath(event, tick);
    } else if (event.kind == StateTreeDebugEventKind::Instance) {
        if (event.type == StateTreeDebugEventType::Push) {
            WriteRun(event, tick);
        }
    } else if (event.event != nullptr) {
        WriteMessage(event, tick);
    } else if (event.instanceValue != nullptr && state_tree_trace::DataChannel.IsEnabled()) {
        WriteNodeData(event, tick);
    }
}

void StateTreeTraceRecorder::SyncSession() noexcept {
    const uint64 session = TraceCurrentSessionSerial();
    if (session_ == session) {
        return;
    }

    session_ = session;
    defined_.Clear();
    runs_.Clear();
}

void StateTreeTraceRecorder::Define(const StateTreeTemplate& templ) noexcept {
    const uint32 number = templ.Number();
    const uint32 total = static_cast<uint32>(1 + templ.States().Size() + templ.NodeCount() +
                                             templ.Transitions().Size());
    uint32* written = defined_.Find(number);
    if (written == nullptr) {
        // 기억하지 못하면(할당 실패) 다음 사건 때 처음부터 다시 쓴다. 읽는 쪽은 겹친 정의를 덮는다.
        static_cast<void>(defined_.Insert(number, uint32{0}));
        written = defined_.Find(number);
    }

    uint32 item = written != nullptr ? *written : 0;
    while (item < total && DefineItem(templ, item)) {
        ++item;
    }

    if (written != nullptr) {
        *written = item;
    }
}

bool StateTreeTraceRecorder::DefineItem(const StateTreeTemplate& templ, uint32 item) noexcept {
    const uint32 asset = templ.Number();
    const uint32 states = static_cast<uint32>(templ.States().Size());
    const uint32 nodes = static_cast<uint32>(templ.NodeCount());
    if (item == 0) {
        TraceFixedPart<TraceLayout::AssetFixedBytes> fixed;
        fixed.Set(TraceLayout::AssetNumberOffset, asset);
        fixed.Set(TraceLayout::AssetStatesOffset, static_cast<uint16>(states));
        fixed.Set(TraceLayout::AssetNodesOffset, static_cast<uint16>(nodes));
        fixed.Set(TraceLayout::AssetTransitionsOffset,
                  static_cast<uint16>(templ.Transitions().Size()));
        const TraceNameText name(templ.AssetName());
        const TraceVariablePart parts[] = {name.Part()};
        return TraceWrite(state_tree_trace::AssetType, fixed, parts) == TraceWriteResult::Recorded;
    }

    --item;
    if (item < states) {
        const StateTreeStateHandle handle{static_cast<uint16>(item)};
        const Guid id = templ.StateId(handle);
        TraceFixedPart<TraceLayout::StateFixedBytes> fixed;
        fixed.Set(TraceLayout::StateAssetOffset, asset);
        fixed.Set(TraceLayout::StateIndexOffset, handle.index);
        fixed.Set(TraceLayout::StateParentOffset, templ.States()[item].parent.index);
        fixed.Set(TraceLayout::StateIdHighOffset, id.high);
        fixed.Set(TraceLayout::StateIdLowOffset, id.low);
        const TraceNameText name(templ.StateName(handle));
        const TraceVariablePart parts[] = {name.Part()};
        return TraceWrite(state_tree_trace::StateType, fixed, parts) == TraceWriteResult::Recorded;
    }

    item -= states;
    if (item < nodes) {
        const StateTreeRuntimeNode& node = templ.Node(item);
        TraceFixedPart<TraceLayout::NodeFixedBytes> fixed;
        fixed.Set(TraceLayout::NodeAssetOffset, asset);
        fixed.Set(TraceLayout::NodeIndexOffset, static_cast<uint16>(item));
        fixed.Set(TraceLayout::NodeStateOffset, StateTreeDebugText::StateOfNode(templ, item).index);
        fixed.Set(TraceLayout::NodeIdHighOffset, node.NodeId().high);
        fixed.Set(TraceLayout::NodeIdLowOffset, node.NodeId().low);
        fixed.SetByte(TraceLayout::NodeKindOffset, static_cast<uint8>(node.Kind()));
        const TraceNameText name(node.NodeName());
        const TraceNameText type(StateTreeDebugText::InstanceType(templ, item));
        const TraceVariablePart parts[] = {name.Part(), type.Part()};
        return TraceWrite(state_tree_trace::NodeType, fixed, parts) == TraceWriteResult::Recorded;
    }

    item -= nodes;
    const StateTreeCompactTransition& transition = templ.Transitions()[item];
    const StateTreeIndex16 index{static_cast<uint16>(item)};
    const Guid id = templ.TransitionId(index);
    TraceFixedPart<TraceLayout::TransitionFixedBytes> fixed;
    fixed.Set(TraceLayout::TransitionAssetOffset, asset);
    fixed.Set(TraceLayout::TransitionIndexOffset, index.value);
    fixed.Set(TraceLayout::TransitionStateOffset, transition.state.index);
    fixed.Set(TraceLayout::TransitionIdHighOffset, id.high);
    fixed.Set(TraceLayout::TransitionIdLowOffset, id.low);
    fixed.SetByte(TraceLayout::TransitionTriggerOffset, static_cast<uint8>(transition.trigger));
    fixed.SetByte(TraceLayout::TransitionPriorityOffset, static_cast<uint8>(transition.priority));
    return TraceWrite(state_tree_trace::TransitionType, fixed) == TraceWriteResult::Recorded;
}

void StateTreeTraceRecorder::Introduce(const StateTreeDebugEvent& event) noexcept {
    if (runs_.Contains(event.instance)) {
        return;
    }

    // 기억하지 못하면(할당 실패) 다음 사건 때 다시 쓴다. 읽는 쪽은 같은 경로를 두 번 받아도 된다.
    static_cast<void>(runs_.Add(event.instance));
    if (event.kind == StateTreeDebugEventKind::Instance ||
        event.kind == StateTreeDebugEventKind::ActiveStates) {
        return;
    }

    // 시작부터 쓰지 않은 실행이다. 다음 전환까지 활성 상태를 모르지 않게 지금 경로를 먼저 쓴다.
    StateTreeDebugEvent active;
    active.kind = StateTreeDebugEventKind::ActiveStates;
    active.instance = event.instance;
    active.host = event.host;
    active.worldTime = event.worldTime;
    active.owner = event.owner;
    active.templ = event.data->Template();
    active.data = event.data;
    WriteEvent(active);
}

void StateTreeTraceRecorder::WriteRun(const StateTreeDebugEvent& event, uint64 tick) noexcept {
    String ownerName(*allocator_);
    String ownerType(*allocator_);
    // 이름을 담지 못하면 빈 글이다. handle과 에셋은 남긴다.
    static_cast<void>(text_.Owner(event.owner, ownerName, ownerType));
    TraceFixedPart<TraceLayout::InstanceFixedBytes> fixed;
    fixed.Set(TraceLayout::DetailTickOffset, tick);
    fixed.Set(TraceLayout::DetailInstanceOffset, event.instance);
    fixed.Set(TraceLayout::InstanceHostOffset, event.host);
    fixed.Set(TraceLayout::InstanceOwnerRegistryOffset, event.owner.registry);
    fixed.Set(TraceLayout::InstanceOwnerSlotOffset, event.owner.slot);
    fixed.Set(TraceLayout::InstanceOwnerGenerationOffset, event.owner.generation);
    fixed.Set(TraceLayout::InstanceAssetOffset, event.data->Template()->Number());
    const TraceNameText name(ownerName.View());
    const TraceNameText type(ownerType.View());
    const TraceVariablePart parts[] = {name.Part(), type.Part()};
    static_cast<void>(TraceWrite(state_tree_trace::InstanceType, fixed, parts));
}

void StateTreeTraceRecorder::WritePath(const StateTreeDebugEvent& event, uint64 tick) noexcept {
    const StateTreeActiveStates& active = event.data->ExecutionState().activeStates;
    uint32 assets[StateTreeMaxActivePathStates];
    uint16 states[StateTreeMaxActivePathStates];
    const uint32 count = active.Num();
    for (uint32 index = 0; index < count; ++index) {
        const StateTreeTemplate& templ = *event.data->TemplateOf(active.TreeOf(index));
        // 부른 에셋은 아직 사건을 낸 적이 없을 수 있다.
        Define(templ);
        assets[index] = templ.Number();
        states[index] = active[index].state.index;
    }

    TraceFixedPart<TraceLayout::PathFixedBytes> fixed;
    fixed.Set(TraceLayout::DetailTickOffset, tick);
    fixed.Set(TraceLayout::DetailInstanceOffset, event.instance);
    const TraceVariablePart parts[] = {
        TraceVariablePart::FromSpan(Span<const uint32>(assets, count)),
        TraceVariablePart::FromSpan(Span<const uint16>(states, count))};
    static_cast<void>(TraceWrite(state_tree_trace::PathType, fixed, parts));
}

void StateTreeTraceRecorder::WriteMessage(const StateTreeDebugEvent& event, uint64 tick) noexcept {
    const StateTreeEvent& sent = *event.event;
    StringBuilder<> tag(*allocator_);
    // 태그 이름을 담지 못하면 빈 글이다.
    static_cast<void>(text_.EventTag(sent, tag));
    const NameLease origin = text_.EventOrigin(sent);
    TraceFixedPart<TraceLayout::MessageFixedBytes> fixed;
    fixed.Set(TraceLayout::DetailTickOffset, tick);
    fixed.Set(TraceLayout::DetailInstanceOffset, event.instance);
    const TraceVariablePart parts[] = {
        TraceVariablePart::FromString(tag.View()), TraceVariablePart::FromString(origin.View()),
        TraceVariablePart::FromString(sent.payload.IsEmpty() ? StringView()
                                                             : sent.payload.Type().Name())};
    static_cast<void>(TraceWrite(state_tree_trace::MessageType, fixed, parts));
}

void StateTreeTraceRecorder::WriteNodeData(const StateTreeDebugEvent& event, uint64 tick) noexcept {
    StringView value;
    const StateTreeTraceValueResult result = text_.NodeValue(event, value);
    TraceFixedPart<TraceLayout::NodeDataFixedBytes> fixed;
    fixed.Set(TraceLayout::DetailTickOffset, tick);
    fixed.Set(TraceLayout::DetailInstanceOffset, event.instance);
    fixed.SetByte(TraceLayout::NodeDataResultOffset, static_cast<uint8>(result));
    const TraceVariablePart parts[] = {TraceVariablePart::FromString(value)};
    static_cast<void>(TraceWrite(state_tree_trace::NodeDataType, fixed, parts));
}

} // namespace rocks
