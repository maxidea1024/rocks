#include <StateTreeDebug/StateTreeRecorder.h>

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Clock.h>
#include <StateTree/StateTreeEvent.h>
#include <StateTree/StateTreeInstanceData.h>
#include <StateTree/StateTreeTemplate.h>

// 실행 사건을 기억에 기록하고 중단점을 보는 관찰자다(Docs/Design/StateTree 14.7절).
namespace rocks {

namespace {

// 상한을 넘으면 상한의 이 분의 1을 한꺼번에 버린다. 사건마다 배열을 당기지 않는다.
constexpr uint32 DroppedShare = 4;
// 글의 자리는 uint32다(StateTreeRecordedText). 상한은 넉넉히 그 안에 둔다.
constexpr usize MaxTextBytesPerRun = usize{1} << 30;

// 사건이 맞을 수 있는 중단점이다. 없으면 거짓이다.
bool MatchingBreakpoint(const StateTreeDebugEvent& event, StateTreeBreakpoint& out) noexcept {
    if (event.kind == StateTreeDebugEventKind::Transition) {
        if (event.type != StateTreeDebugEventType::Applying || !event.transition.IsValid()) {
            return false;
        }

        out.type = StateTreeBreakpointType::OnTransition;
        out.id = event.templ->TransitionId(event.transition);
        return true;
    }

    const bool entered = event.type == StateTreeDebugEventType::Entered;
    if (!entered && event.type != StateTreeDebugEventType::Exited) {
        return false;
    }

    out.type = entered ? StateTreeBreakpointType::OnEnter : StateTreeBreakpointType::OnExit;
    if (event.kind == StateTreeDebugEventKind::State) {
        out.id = event.templ->StateId(event.state);
        return true;
    }

    if (event.kind == StateTreeDebugEventKind::Task) {
        out.id = event.templ->Node(event.node.value).NodeId();
        return true;
    }

    return false;
}

} // namespace

StateTreeRecorder::StateTreeRecorder(Allocator& allocator, ObjectRegistry* registry,
                                     const ObjectAccessContext& access,
                                     const tags::TagDictionary* tags,
                                     const StateTreeRecorderOptions& options) noexcept
    : allocator_(&allocator), text_(allocator, registry, access, tags), options_(options),
      recording_(allocator), breakpoints_(allocator) {
}

StateTreeRecorder::~StateTreeRecorder() noexcept = default;

void StateTreeRecorder::Clear() noexcept {
    recording_.Clear();
    droppedRuns_ = 0;
}

// --- 기록 ---

void StateTreeRecorder::OnStateTreeEvent(const StateTreeDebugEvent& event) noexcept {
    if (!Record(event)) {
        ++recording_.lostRecords_;
    }

    CheckBreakpoints(event);
}

Result<void> StateTreeRecorder::Record(const StateTreeDebugEvent& event) noexcept {
    if (!recording_.TakesTime(event.instance, event.worldTime)) {
        return Result<void>::Success();
    }

    if (auto defined = Define(*event.templ); !defined) {
        return defined;
    }

    auto found = Introduce(event);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    StateTreeTimeline& timeline = *found.Value();
    StateTreeRecordedEvent recorded;
    recorded.kind = event.kind;
    recorded.type = event.type;
    recorded.phase = event.phase;
    recorded.status = event.status;
    recorded.priority = event.priority;
    recorded.state = event.state;
    recorded.target = event.target;
    recorded.node = event.node;
    recorded.transition = event.transition;
    recorded.score = event.score;
    recorded.asset = event.templ->Number();
    recorded.tick = platform::MonotonicTicks();
    recorded.worldTime = event.worldTime;
    Result<void> detailed = Result<void>::Success();
    if (event.kind == StateTreeDebugEventKind::ActiveStates) {
        detailed = AddPath(*event.data, timeline, recorded);
    } else if (event.event != nullptr) {
        detailed = AddMessage(*event.event, timeline, recorded);
    } else if (event.instanceValue != nullptr && options_.recordValues) {
        detailed = AddValue(event, timeline, recorded);
    }

    if (!detailed) {
        return detailed;
    }

    if (auto added = recording_.AddEvent(timeline, recorded); !added) {
        return added;
    }

    if (event.kind == StateTreeDebugEventKind::ActiveStates) {
        timeline.AddPathChange();
    }

    TrimEvents(timeline);
    return Result<void>::Success();
}

Result<void> StateTreeRecorder::Define(const StateTreeTemplate& templ) noexcept {
    const uint32 number = templ.Number();
    if (recording_.FindAsset(number) != nullptr) {
        return Result<void>::Success();
    }

    // 끝까지 채운 뒤에 넣는다. 실패하면 다음 사건 때 다시 한다.
    StateTreeRecordedAsset asset(*allocator_);
    if (auto named = asset.name.TryAssign(templ.AssetName()); !named) {
        return named;
    }

    const Span<const StateTreeCompactState> states = templ.States();
    for (usize index = 0; index < states.Size(); ++index) {
        const StateTreeStateHandle handle{static_cast<uint16>(index)};
        StateTreeRecordedAsset::State state(*allocator_);
        state.id = templ.StateId(handle);
        state.parent = states[index].parent;
        state.defined = true;
        if (auto named = state.name.TryAssign(templ.StateName(handle)); !named) {
            return named;
        }

        if (auto added = asset.states.TryPushBack(Move(state)); !added) {
            return added;
        }
    }

    for (uint32 index = 0; index < templ.NodeCount(); ++index) {
        const StateTreeRuntimeNode& source = templ.Node(index);
        StateTreeRecordedAsset::Node node(*allocator_);
        node.id = source.NodeId();
        node.kind = source.Kind();
        node.state = StateTreeDebugText::StateOfNode(templ, index);
        node.defined = true;
        if (auto named = node.name.TryAssign(source.NodeName()); !named) {
            return named;
        }

        if (auto named =
                node.instanceType.TryAssign(StateTreeDebugText::InstanceType(templ, index));
            !named) {
            return named;
        }

        if (auto added = asset.nodes.TryPushBack(Move(node)); !added) {
            return added;
        }
    }

    const Span<const StateTreeCompactTransition> transitions = templ.Transitions();
    for (usize index = 0; index < transitions.Size(); ++index) {
        StateTreeRecordedAsset::Transition transition;
        transition.id = templ.TransitionId(StateTreeIndex16{static_cast<uint16>(index)});
        transition.state = transitions[index].state;
        transition.trigger = transitions[index].trigger;
        transition.priority = transitions[index].priority;
        transition.defined = true;
        if (auto added = asset.transitions.TryPushBack(transition); !added) {
            return added;
        }
    }

    auto added = recording_.AssetOf(number);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    asset.number = number;
    asset.stateCount = static_cast<uint32>(asset.states.Size());
    asset.nodeCount = static_cast<uint32>(asset.nodes.Size());
    asset.transitionCount = static_cast<uint32>(asset.transitions.Size());
    asset.defined = true;
    *added.Value() = Move(asset);
    return Result<void>::Success();
}

Result<StateTreeTimeline*> StateTreeRecorder::Introduce(const StateTreeDebugEvent& event) noexcept {
    using Found = Result<StateTreeTimeline*>;
    if (const uint32* const index = recording_.instanceIndex_.Find(event.instance)) {
        return Found::Success(&recording_.instances_[*index]);
    }

    if (recording_.instances_.Size() >= options_.runs) {
        DropFinishedRuns();
    }

    StateTreeTimeline timeline(event.instance, *allocator_);
    timeline.host_ = event.host;
    timeline.owner_ = event.owner;
    timeline.asset_ = event.data->Template()->Number();
    if (auto named = text_.Owner(event.owner, timeline.ownerName_, timeline.ownerType_); !named) {
        return Found::Failure(named.Error());
    }

    // 시작부터 받지 않았으면(Clear 뒤) 지금 경로에서 잇는다. ActiveStates면 앞의 경로를 모른다.
    if (event.kind != StateTreeDebugEventKind::Instance &&
        event.kind != StateTreeDebugEventKind::ActiveStates) {
        const StateTreeActiveStates& active = event.data->ExecutionState().activeStates;
        for (uint32 index = 0; index < active.Num(); ++index) {
            const StateTreeTemplate& templ = *event.data->TemplateOf(active.TreeOf(index));
            if (auto defined = Define(templ); !defined) {
                return Found::Failure(defined.Error());
            }

            timeline.keptPath_[index] = {templ.Number(), active[index].state};
        }

        timeline.keptPathCount_ = active.Num();
    }

    auto added = recording_.TimelineOf(event.instance);
    if (!added) {
        return added;
    }

    *added.Value() = Move(timeline);
    // 실행이 늘어 몫이 줄었다. 새 실행까지 센 몫으로 앞의 실행을 줄인다.
    for (StateTreeTimeline& other : recording_.instances_) {
        TrimEvents(other);
    }

    return added;
}

Result<void> StateTreeRecorder::AddPath(const StateTreeInstanceData& data,
                                        StateTreeTimeline& timeline,
                                        StateTreeRecordedEvent& event) noexcept {
    const StateTreeActiveStates& active = data.ExecutionState().activeStates;
    event.pathBegin = static_cast<uint32>(timeline.paths_.Size());
    for (uint32 index = 0; index < active.Num(); ++index) {
        // 부른 에셋은 아직 사건을 낸 적이 없을 수 있다.
        const StateTreeTemplate& templ = *data.TemplateOf(active.TreeOf(index));
        if (auto defined = Define(templ); !defined) {
            return defined;
        }

        if (auto added = timeline.paths_.TryPushBack({templ.Number(), active[index].state});
            !added) {
            return added;
        }
    }

    event.pathCount = active.Num();
    return Result<void>::Success();
}

Result<void> StateTreeRecorder::AddMessage(const StateTreeEvent& sent, StateTreeTimeline& timeline,
                                           StateTreeRecordedEvent& event) noexcept {
    StringBuilder<> tag(*allocator_);
    if (auto named = text_.EventTag(sent, tag); !named) {
        return named;
    }

    const NameLease origin = text_.EventOrigin(sent);
    const StringView payload = sent.payload.IsEmpty() ? StringView() : sent.payload.Type().Name();
    struct Part {
        StringView text;
        StateTreeRecordedText* out;
    };

    const Part parts[] = {
        {tag.View(), &event.text}, {origin.View(), &event.origin}, {payload, &event.payloadType}};
    for (const Part& part : parts) {
        auto added = timeline.AddText(part.text);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        *part.out = added.Value();
    }

    return Result<void>::Success();
}

Result<void> StateTreeRecorder::AddValue(const StateTreeDebugEvent& source,
                                         StateTreeTimeline& timeline,
                                         StateTreeRecordedEvent& event) noexcept {
    StringView value;
    event.value = text_.NodeValue(source, value);
    auto added = timeline.AddText(value);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    event.text = added.Value();
    return Result<void>::Success();
}

// --- 상한 ---

uint32 StateTreeRecorder::EventLimit() const noexcept {
    const uint32 runs = math::Max(static_cast<uint32>(recording_.instances_.Size()), 1u);
    const uint32 share =
        math::Max(options_.totalEvents / runs, StateTreeRecorderOptions::MinEventsPerRun);
    return math::Max(math::Min(options_.eventsPerRun, share), 1u);
}

usize StateTreeRecorder::TextLimit() const noexcept {
    const usize runs = math::Max(recording_.instances_.Size(), usize{1});
    const usize limit = math::Min(options_.textBytesPerRun, options_.totalTextBytes / runs);
    return math::Min(math::Max(limit, StateTreeRecorderOptions::MinTextBytesPerRun),
                     MaxTextBytesPerRun);
}

void StateTreeRecorder::TrimEvents(StateTreeTimeline& timeline) noexcept {
    const uint32 count = static_cast<uint32>(timeline.events_.Size());
    const uint32 limit = EventLimit();
    const usize textLimit = TextLimit();
    uint32 dropped = count > limit ? count - limit + limit / DroppedShare : 0;
    if (timeline.TextBytes() > textLimit) {
        dropped =
            math::Max(dropped, timeline.CountBeforeText(textLimit - textLimit / DroppedShare));
    }

    if (dropped == 0) {
        return;
    }

    // 프레임의 앞이 잘리지 않게 다음 프레임까지 버린다. 긴 프레임이면 너무 많이 버리므로 자른다.
    if (const StateTreeRecordedFrame* const frame = timeline.FrameOf(dropped);
        frame->firstEvent != dropped && frame->firstEvent + frame->eventCount <= count / 2) {
        dropped = frame->firstEvent + frame->eventCount;
    }

    timeline.DropEvents(dropped);
}

void StateTreeRecorder::DropFinishedRuns() noexcept {
    Array<StateTreeTimeline>& runs = recording_.instances_;
    uint32 left = math::Max(options_.runs / DroppedShare, 1u);
    usize kept = 0;
    for (usize index = 0; index < runs.Size(); ++index) {
        if (left != 0 && !runs[index].IsRunning()) {
            static_cast<void>(recording_.instanceIndex_.Erase(runs[index].Instance()));
            ++droppedRuns_;
            --left;
            continue;
        }

        if (kept != index) {
            runs[kept] = Move(runs[index]);
            *recording_.instanceIndex_.Find(runs[kept].Instance()) = static_cast<uint32>(kept);
        }

        ++kept;
    }

    static_cast<void>(runs.TryRemoveAt(kept, runs.Size() - kept));
}

// --- 중단점 ---

Result<void> StateTreeRecorder::AddBreakpoint(const StateTreeBreakpoint& breakpoint) noexcept {
    for (const StateTreeBreakpoint& existing : breakpoints_) {
        if (existing == breakpoint) {
            return Result<void>::Success();
        }
    }

    return breakpoints_.TryPushBack(breakpoint);
}

bool StateTreeRecorder::RemoveBreakpoint(const StateTreeBreakpoint& breakpoint) noexcept {
    for (usize index = 0; index < breakpoints_.Size(); ++index) {
        if (breakpoints_[index] == breakpoint) {
            return breakpoints_.TryRemoveAt(index).IsOk();
        }
    }

    return false;
}

void StateTreeRecorder::ClearBreakpoints() noexcept {
    breakpoints_.Clear();
}

void StateTreeRecorder::CheckBreakpoints(const StateTreeDebugEvent& event) noexcept {
    if (breakpoints_.IsEmpty() || hit_.HasValue() ||
        (breakpointInstance_ != 0 && breakpointInstance_ != event.instance)) {
        return;
    }

    StateTreeBreakpoint reached;
    if (!MatchingBreakpoint(event, reached)) {
        return;
    }

    for (const StateTreeBreakpoint& breakpoint : breakpoints_) {
        if (breakpoint == reached) {
            const StateTreeBreakpointHit hit{reached, event.instance, event.worldTime};
            hit_ = hit;
            static_cast<void>(onBreakpoint.ExecuteIfBound(hit));
            return;
        }
    }
}

} // namespace rocks
