#pragma once

#include "StateTreeRunParallelTestSupport.h"

#include <StateTree/Debugger/StateTreeDebugEvent.h>
#include <StateTree/Debugger/StateTreeDebugObserver.h>

// 실행 사건 시험 공용 도움이다(Docs/Design/StateTree 14.9절, SR8a): 받은 사건을 낱말로 이어 적는
// 관찰자다.
namespace rocks::state_tree_debug_test {

using Event = StateTreeDebugEvent;
using Kind = StateTreeDebugEventKind;
using Phase = StateTreeDebugPhase;
using Type = StateTreeDebugEventType;

// 사건 글 버퍼 크기다.
inline constexpr usize EventTextBytes = 4096;
// 겹치는 단계의 상한이다(시험 tree에 넉넉하다).
inline constexpr uint32 MaxOpenPhases = 64;
// 점수를 정수로 적을 때 곱한다.
inline constexpr float ScoreScale = 100.0f;
inline constexpr uint32 AllKinds = NumericLimits<uint32>::Max();

// 종류 묶음이다(DebugText의 인자 — 예: Kinds(Kind::State, Kind::Task)).
template <class... Values>
constexpr uint32 Kinds(Values... values) noexcept {
    return ((1u << static_cast<uint32>(values)) | ... | 0u);
}

inline StringView PhaseWord(Phase phase) noexcept {
    switch (phase) {
    case Phase::StartTree:
        return "StartTree";
    case Phase::StopTree:
        return "StopTree";
    case Phase::StartGlobalTasks:
        return "StartGlobals";
    case Phase::StopGlobalTasks:
        return "StopGlobals";
    case Phase::TickStateTree:
        return "Tick";
    case Phase::TickTransitions:
        return "TickTransitions";
    case Phase::TriggerTransitions:
        return "Trigger";
    case Phase::ApplyTransitions:
        return "Apply";
    case Phase::TickingGlobalTasks:
        return "TickGlobals";
    case Phase::TickingTasks:
        return "TickTasks";
    case Phase::EnterStates:
        return "Enter";
    case Phase::ExitStates:
        return "Exit";
    case Phase::StateCompleted:
        return "StateCompleted";
    case Phase::StateSelection:
        return "Select";
    case Phase::TrySelectBehavior:
        return "Behavior";
    case Phase::EnterConditions:
        return "EnterConditions";
    case Phase::TransitionConditions:
        return "TransitionConditions";
    case Phase::EvaluateUtility:
        return "Utility";
    case Phase::Unset:
        break;
    }

    return "UnknownPhase";
}

inline StringView TypeWord(Type type) noexcept {
    switch (type) {
    case Type::Entering:
        return "Entering";
    case Type::Entered:
        return "Entered";
    case Type::Exiting:
        return "Exiting";
    case Type::Exited:
        return "Exited";
    case Type::Selected:
        return "Selected";
    case Type::Completed:
        return "Completed";
    case Type::Ticked:
        return "Ticked";
    case Type::Passed:
        return "Passed";
    case Type::Failed:
        return "Failed";
    case Type::ForcedSuccess:
        return "ForcedSuccess";
    case Type::ForcedFailure:
        return "ForcedFailure";
    case Type::InternalForcedFailure:
        return "InternalForcedFailure";
    case Type::Requesting:
        return "Requesting";
    case Type::Evaluating:
        return "Evaluating";
    case Type::Applying:
        return "Applying";
    case Type::TreeStarted:
        return "TreeStarted";
    case Type::TreeStopped:
        return "TreeStopped";
    case Type::Unset:
    case Type::Push:
    case Type::Pop:
        break;
    }

    return "UnknownType";
}

inline StringView ResultWord(StateTreeRunStatus status) noexcept {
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
        break;
    }

    return "Unset";
}

// 받은 사건 가운데 kinds에 든 것을 낱말로 적는다. 단계의 짝과 모든 사건이 갖춰야 하는 칸은 kinds와
// 상관없이 늘 본다.
//
//   Instance      +Run, -Run(결과)
//   Phase         >단계(상태), <단계
//   State·노드    이름.일. condition의 상태 변화 콜백은 이름:일
//   Transition    소스>대상.일. 에셋의 전환이 아니면 뒤에 *
//   Utility       상태=점수의 100배
//   Event         sent(값), consumed(값). 값은 payload TestContextValue의 것이다
//   ActiveStates  [Root.A]
class DebugText final : public StateTreeDebugObserver {
public:
    explicit DebugText(uint32 kinds = AllKinds) noexcept : kinds_(kinds) {
    }

    void OnStateTreeEvent(const Event& event) noexcept override {
        CHECK(event.instance != 0 && event.templ != nullptr && event.data != nullptr);
        CHECK(event.instance == event.data->DebugId());
        CheckPhase(event);
        ++count;
        last = event.instance;
        lastHost = event.host;
        lastTime = event.worldTime;
        lastOwner = event.owner;
        if (event.instanceValue != nullptr) {
            ++instances;
        }

        if ((kinds_ & (1u << static_cast<uint32>(event.kind))) != 0) {
            Write(event);
        }
    }

    // 적은 글이 expected인지다. 다르면 실제 글을 시험 실패로 남긴다. 적은 글은 비운다.
    bool Takes(StringView expected) noexcept {
        const StringView actual(storage_, length_);
        const bool same = actual == expected && open_ == 0;
        if (!same) {
            storage_[length_] = 0;
            test::RecordFailure(storage_, __FILE__, __LINE__);
        }

        length_ = 0;
        return same;
    }

    uint32 count = 0;
    // instance 값이 있던 사건 수다.
    uint32 instances = 0;
    uint64 last = 0;
    uint64 lastHost = 0;
    double lastTime = 0.0;
    ObjectHandle lastOwner;

private:
    struct OpenPhase {
        uint64 instance = 0;
        Phase phase = Phase::Unset;
        StateTreeStateHandle state;
    };

    void CheckPhase(const Event& event) noexcept {
        if (event.kind != Kind::Phase) {
            return;
        }

        if (event.type == Type::Push) {
            REQUIRE(open_ < MaxOpenPhases);
            phases_[open_++] = OpenPhase{event.instance, event.phase, event.state};
            return;
        }

        REQUIRE(event.type == Type::Pop && open_ != 0);
        const OpenPhase& opened = phases_[--open_];
        CHECK(opened.instance == event.instance && opened.phase == event.phase &&
              opened.state == event.state);
    }

    void Write(const Event& event) noexcept {
        FixedStringBuilder text{Span<char>(storage_ + length_, EventTextBytes - length_)};
        if (length_ != 0) {
            text.Append(" ");
        }

        const StringView state = StateWord(event, event.state);
        switch (event.kind) {
        case Kind::Instance:
            if (event.type == Type::Push) {
                text.Append("+Run");
            } else {
                text.Append("-Run(").Append(ResultWord(event.status)).Append(")");
            }

            break;
        case Kind::Phase:
            text.Append(event.type == Type::Push ? ">" : "<").Append(PhaseWord(event.phase));
            if (event.type == Type::Push && event.state.IsValid()) {
                text.Append("(").Append(state).Append(")");
            }

            break;
        case Kind::State:
            text.Append(state).Append(".").Append(TypeWord(event.type));
            break;
        case Kind::Task:
        case Kind::Evaluator:
        case Kind::Condition:
        case Kind::ConditionChange:
            text.Append(event.templ->Node(event.node.value).NodeName())
                .Append(event.kind == Kind::ConditionChange ? ":" : ".")
                .Append(TypeWord(event.type));
            break;
        case Kind::Transition:
            text.Append(state).Append(">");
            text.Append(StateWord(event, event.target)).Append(".").Append(TypeWord(event.type));
            if (!event.transition.IsValid()) {
                text.Append("*");
            }

            break;
        case Kind::Utility:
            text.Append(state).AppendFormat("={}", static_cast<int32>(event.score * ScoreScale));
            break;
        case Kind::EventSent:
        case Kind::EventConsumed:
            REQUIRE(event.event != nullptr);
            text.AppendFormat(event.kind == Kind::EventSent ? "sent({})" : "consumed({})",
                              ValueOf(*event.event));
            break;
        case Kind::ActiveStates:
            WriteActive(event, text);
            break;
        }

        CHECK(!text.Truncated() && !text.HasFailed());
        length_ += text.View().ByteCount();
    }

    static StringView StateWord(const Event& event, StateTreeStateHandle state) noexcept {
        if (state.IsCompletionState()) {
            return state == StateTreeStateHandle::Succeeded() ? "Succeeded" : "Failed";
        }

        return state.IsValid() ? event.templ->StateName(state) : StringView();
    }

    static int32 ValueOf(const StateTreeEvent& event) noexcept {
        const auto* const value = event.payload.Get<state_tree_event_test::TestContextValue>();
        return value != nullptr ? value->value : 0;
    }

    static void WriteActive(const Event& event, FixedStringBuilder& text) noexcept {
        text.Append("[");
        const StateTreeActiveStates& active = event.data->ExecutionState().activeStates;
        for (uint32 index = 0; index < active.Num(); ++index) {
            const StateTreeTemplate* const templ = event.data->TemplateOf(active.TreeOf(index));
            REQUIRE(templ != nullptr);
            text.Append(index != 0 ? "." : "").Append(templ->StateName(active[index].state));
        }

        text.Append("]");
    }

    uint32 kinds_;
    char storage_[EventTextBytes + 1]{};
    usize length_ = 0;
    OpenPhase phases_[MaxOpenPhases];
    uint32 open_ = 0;
};

} // namespace rocks::state_tree_debug_test
