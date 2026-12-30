#include <StateTreeDebug/StateTreeEventText.h>

#include <StateTreeDebug/StateTreeRecording.h>

namespace rocks {

namespace {

constexpr StringView UnknownWord = "Unknown";

// 이름이 비면 번호로 쓴다.
void AppendNamed(StringBuilderBase& out, StringView name, uint16 index) noexcept {
    if (name.IsEmpty()) {
        out.AppendFormat("#{}", index);
        return;
    }

    out.Append("'").Append(name).Append("'");
}

void AppendState(const StateTreeRecording& recording, uint32 asset, StateTreeStateHandle state,
                 StringBuilderBase& out) noexcept {
    if (!state.IsValid()) {
        out.Append("(none)");
    } else if (state == StateTreeStateHandle::Succeeded()) {
        out.Append("Succeeded");
    } else if (state == StateTreeStateHandle::Failed()) {
        out.Append("Failed");
    } else if (state == StateTreeStateHandle::Stopped()) {
        out.Append("Stopped");
    } else {
        AppendNamed(out, recording.StateName(asset, state), state.index);
    }
}

void AppendNode(const StateTreeRecording& recording, const StateTreeRecordedEvent& event,
                StringView word, StringBuilderBase& out) noexcept {
    out.Append(word).Append(" ");
    AppendNamed(out, recording.NodeName(event.asset, event.node), event.node.value);
}

void AppendMessage(const StateTreeTimeline& timeline, const StateTreeRecordedEvent& event,
                   StringBuilderBase& out) noexcept {
    const StringView tag = timeline.TextOf(event.text);
    out.Append("Event ").Append(tag.IsEmpty() ? StringView("(no tag)") : tag);
    out.Append(event.kind == StateTreeDebugEventKind::EventSent ? " sent" : " consumed");
    if (!event.payloadType.IsEmpty()) {
        out.Append(", payload ").Append(timeline.TextOf(event.payloadType));
    }

    if (!event.origin.IsEmpty()) {
        out.Append(", from ").Append(timeline.TextOf(event.origin));
    }
}

void AppendPath(const StateTreeRecording& recording, const StateTreeTimeline& timeline,
                const StateTreeRecordedEvent& event, StringBuilderBase& out) noexcept {
    const Span<const StateTreeRecordedState> path = timeline.PathOf(event);
    out.Append("Active states: ");
    if (path.IsEmpty()) {
        out.Append("(none)");
        return;
    }

    for (usize index = 0; index < path.Size(); ++index) {
        const StringView name = recording.StateName(path[index].asset, path[index].state);
        out.Append(index != 0 ? "." : "");
        if (name.IsEmpty()) {
            out.AppendFormat("#{}", path[index].state.index);
        } else {
            out.Append(name);
        }
    }
}

} // namespace

Result<void> DescribeStateTreeEvent(const StateTreeRecording& recording,
                                    const StateTreeTimeline& timeline,
                                    const StateTreeRecordedEvent& event,
                                    StringBuilderBase& out) noexcept {
    const StringView type = StateTreeDebugName(event.type);
    switch (event.kind) {
    case StateTreeDebugEventKind::Instance:
        if (event.type == StateTreeDebugEventType::Push) {
            out.Append("Run started");
        } else {
            out.Append("Run ended: ").Append(StateTreeDebugName(event.status));
        }

        break;
    case StateTreeDebugEventKind::Phase:
        out.Append(event.type == StateTreeDebugEventType::Push ? "Begin " : "End ");
        out.Append(StateTreeDebugName(event.phase));
        if (event.state.IsValid()) {
            out.Append(" ");
            AppendState(recording, event.asset, event.state, out);
        }

        break;
    case StateTreeDebugEventKind::State:
        out.Append("State ");
        AppendState(recording, event.asset, event.state, out);
        out.Append(" ").Append(type);
        break;
    case StateTreeDebugEventKind::Task:
        AppendNode(recording, event, "Task", out);
        out.Append(" ").Append(type);
        if (event.status != StateTreeRunStatus::Unset) {
            out.Append(": ").Append(StateTreeDebugName(event.status));
        }

        break;
    case StateTreeDebugEventKind::Evaluator:
        AppendNode(recording, event, "Evaluator", out);
        out.Append(" ").Append(type);
        break;
    case StateTreeDebugEventKind::Condition:
        AppendNode(recording, event, "Condition", out);
        out.Append(" ").Append(type);
        break;
    case StateTreeDebugEventKind::ConditionChange:
        AppendNode(recording, event, "Condition", out);
        out.Append(" notified: ").Append(type);
        break;
    case StateTreeDebugEventKind::Transition:
        out.Append("Transition ");
        AppendState(recording, event.asset, event.state, out);
        out.Append(" -> ");
        AppendState(recording, event.asset, event.target, out);
        out.Append(" ").Append(type);
        out.Append(" (").Append(StateTreeDebugName(event.priority)).Append(")");
        break;
    case StateTreeDebugEventKind::Utility:
        out.Append("State ");
        AppendState(recording, event.asset, event.state, out);
        out.AppendFormat(" score {}", event.score);
        break;
    case StateTreeDebugEventKind::EventSent:
    case StateTreeDebugEventKind::EventConsumed:
        AppendMessage(timeline, event, out);
        break;
    case StateTreeDebugEventKind::ActiveStates:
        AppendPath(recording, timeline, event, out);
        break;
    default:
        // 더 새 엔진의 기록이다.
        out.AppendFormat("Unknown event {}", static_cast<uint32>(event.kind));
        break;
    }

    return out.Status();
}

StringView StateTreeDebugName(StateTreeDebugEventType type) noexcept {
    switch (type) {
    case StateTreeDebugEventType::Unset:
        return "Unset";
    case StateTreeDebugEventType::Entering:
        return "Entering";
    case StateTreeDebugEventType::Entered:
        return "Entered";
    case StateTreeDebugEventType::Exiting:
        return "Exiting";
    case StateTreeDebugEventType::Exited:
        return "Exited";
    case StateTreeDebugEventType::Push:
        return "Push";
    case StateTreeDebugEventType::Pop:
        return "Pop";
    case StateTreeDebugEventType::Selected:
        return "Selected";
    case StateTreeDebugEventType::Completed:
        return "Completed";
    case StateTreeDebugEventType::Ticked:
        return "Ticked";
    case StateTreeDebugEventType::Passed:
        return "Passed";
    case StateTreeDebugEventType::Failed:
        return "Failed";
    case StateTreeDebugEventType::ForcedSuccess:
        return "ForcedSuccess";
    case StateTreeDebugEventType::ForcedFailure:
        return "ForcedFailure";
    case StateTreeDebugEventType::InternalForcedFailure:
        return "InternalForcedFailure";
    case StateTreeDebugEventType::Requesting:
        return "Requesting";
    case StateTreeDebugEventType::Evaluating:
        return "Evaluating";
    case StateTreeDebugEventType::Applying:
        return "Applying";
    case StateTreeDebugEventType::TreeStarted:
        return "TreeStarted";
    case StateTreeDebugEventType::TreeStopped:
        return "TreeStopped";
    }

    return UnknownWord;
}

StringView StateTreeDebugName(StateTreeDebugPhase phase) noexcept {
    switch (phase) {
    case StateTreeDebugPhase::Unset:
        return "Unset";
    case StateTreeDebugPhase::StartTree:
        return "StartTree";
    case StateTreeDebugPhase::StopTree:
        return "StopTree";
    case StateTreeDebugPhase::StartGlobalTasks:
        return "StartGlobalTasks";
    case StateTreeDebugPhase::StopGlobalTasks:
        return "StopGlobalTasks";
    case StateTreeDebugPhase::TickStateTree:
        return "TickStateTree";
    case StateTreeDebugPhase::TickTransitions:
        return "TickTransitions";
    case StateTreeDebugPhase::TriggerTransitions:
        return "TriggerTransitions";
    case StateTreeDebugPhase::ApplyTransitions:
        return "ApplyTransitions";
    case StateTreeDebugPhase::TickingGlobalTasks:
        return "TickingGlobalTasks";
    case StateTreeDebugPhase::TickingTasks:
        return "TickingTasks";
    case StateTreeDebugPhase::EnterStates:
        return "EnterStates";
    case StateTreeDebugPhase::ExitStates:
        return "ExitStates";
    case StateTreeDebugPhase::StateCompleted:
        return "StateCompleted";
    case StateTreeDebugPhase::StateSelection:
        return "StateSelection";
    case StateTreeDebugPhase::TrySelectBehavior:
        return "TrySelectBehavior";
    case StateTreeDebugPhase::EnterConditions:
        return "EnterConditions";
    case StateTreeDebugPhase::TransitionConditions:
        return "TransitionConditions";
    case StateTreeDebugPhase::EvaluateUtility:
        return "EvaluateUtility";
    }

    return UnknownWord;
}

StringView StateTreeDebugName(StateTreeRunStatus status) noexcept {
    switch (status) {
    case StateTreeRunStatus::Running:
        return "Running";
    case StateTreeRunStatus::Stopped:
        return "Stopped";
    case StateTreeRunStatus::Succeeded:
        return "Succeeded";
    case StateTreeRunStatus::Failed:
        return "Failed";
    case StateTreeRunStatus::Unset:
        return "Unset";
    }

    return UnknownWord;
}

StringView StateTreeDebugName(StateTreeTransitionPriority priority) noexcept {
    switch (priority) {
    case StateTreeTransitionPriority::None:
        return "None";
    case StateTreeTransitionPriority::Low:
        return "Low";
    case StateTreeTransitionPriority::Normal:
        return "Normal";
    case StateTreeTransitionPriority::Medium:
        return "Medium";
    case StateTreeTransitionPriority::High:
        return "High";
    case StateTreeTransitionPriority::Critical:
        return "Critical";
    }

    return UnknownWord;
}

} // namespace rocks
