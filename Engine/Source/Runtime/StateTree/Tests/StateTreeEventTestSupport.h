#pragma once

#include "StateTreePropertyRefTestSupport.h"
#include "StateTreeTagTestSupport.h"

#include <Object/InstancedStruct.h>
#include <StateTree/StateTreeEvent.generated.h>
#include <StateTree/StateTreeEvent.h>
#include <StateTree/StateTreeEventDesc.h>
#include <StateTree/StateTreeEventSource.h>
#include <StateTreeTestFixtures/TestDerivedContextValue.generated.h>
#include <StateTreeTestFixtures/TestDerivedContextValue.h>
#include <StateTreeTestFixtures/TestOtherValue.generated.h>
#include <StateTreeTestFixtures/TestOtherValue.h>

// StateTree event 시험 공용 도움이다(Docs/Design/StateTree 9.9절, SR3a): event 서술과 전환을
// 만들고, payload의 value를 probe 노드에 묶고, event를 보낸다.
namespace rocks::state_tree_event_test {

using namespace state_tree_property_ref_test;
using state_tree_exec_test::CallsAre;
using state_tree_fixture::ProbeCondition;
using state_tree_fixture::ProbeTask;
using state_tree_fixture::TestCallLog;
using state_tree_fixture::TestDerivedContextValue;
using state_tree_fixture::TestOtherValue;
using state_tree_tag_test::TestDictionary;

// ValuesAre 실패 글 버퍼 크기다.
inline constexpr usize ValuesTextBytes = 512;

inline tags::Tag TagOf(const Guid& id) noexcept {
    tags::Tag tag;
    tag.id = id;
    return tag;
}

inline StateTreeEventDesc EventDesc(const Guid& tag, const Guid& payloadType = Guid{},
                                    bool consume = true) noexcept {
    StateTreeEventDesc desc;
    desc.tag = TagOf(tag);
    desc.payloadType = payloadType;
    desc.consumeEventOnSelect = consume;
    return desc;
}

// 태그 사전이 있는 probe 장면이다. payload 형식은 TestContextValue(value 하나)를 쓴다.
struct EventScene : ExecScene {
    explicit EventScene(uint64 treeId = 1) noexcept
        : ExecScene(treeId), game(names.Id("Game")), mode(names.Id("Game.Mode")),
          fight(names.Id("Game.Mode.Fight")), other(names.Id("Other")) {
    }

    bool Ready() const noexcept {
        return scene.registered && names.built;
    }

    TestDictionary names;
    Guid game;
    Guid mode;
    Guid fight;
    Guid other;
};

inline Guid StateId(ExecScene& exec, ObjectHandle state) noexcept {
    return IdOf<StateTreeState>(exec, state);
}

inline Guid TransitionId(ExecScene& exec, ObjectHandle transition) noexcept {
    return IdOf<StateTreeTransition>(exec, transition);
}

// from에서 target으로 가는 OnEvent 전환이다(target이 비면 None 대상).
inline ObjectHandle
OnEvent(ExecScene& exec, ObjectHandle from, ObjectHandle target, const StateTreeEventDesc& desc,
        StateTreeTransitionPriority priority = StateTreeTransitionPriority::Normal) noexcept {
    const StateTreeTransitionType type =
        target.IsNull() ? StateTreeTransitionType::None : StateTreeTransitionType::GotoState;
    const ObjectHandle transition =
        exec.Link(from, StateTreeTransitionTrigger::OnEvent, type, target, priority);
    StateTreeTransition* data = exec.Get<StateTreeTransition>(transition);
    if (data == nullptr) {
        return {};
    }

    data->requiredEvent = desc;
    return transition;
}

inline bool RequireEvent(ExecScene& exec, ObjectHandle state,
                         const StateTreeEventDesc& desc) noexcept {
    StateTreeState* data = exec.Get<StateTreeState>(state);
    if (data == nullptr) {
        return false;
    }

    data->hasRequiredEventToEnter = true;
    data->requiredEventToEnter = desc;
    return true;
}

// event의 payload 멤버 경로다. contentType은 담긴 것으로 볼 struct다.
inline StateTreeBindingSegment PayloadSegment(ExecScene& exec, TypeId contentType) noexcept {
    return state_tree_binding_test::Segment(
        state_tree_binding_test::FieldOf(exec.scene, GeneratedType<StateTreeEvent>::Id(),
                                         "payload"),
        StateTreeBindingNoIndex, contentType);
}

// owner(상태 id나 전환 id)의 event payload value → 대상 멤버다.
inline bool FeedEvent(ExecScene& exec, const Guid& owner, const Guid& target,
                      StateTreeBindingSegment to) noexcept {
    const StateTreeBindingSegment from[] = {
        PayloadSegment(exec, GeneratedType<TestContextValue>::Id()),
        FieldSegment<TestContextValue>(exec, "value")};
    return BindPath(exec, StateTreeEventSourceId(owner), Segments(from), target, Segments(&to, 1));
}

// owner의 event payload value → probe 노드의 value다.
template <class Node>
bool FeedProbe(ExecScene& exec, const Guid& owner, ObjectHandle node) noexcept {
    return !node.IsNull() &&
           FeedEvent(exec, owner, IdOf<Node>(exec, node), ProbeField(exec, "value"));
}

// 전환에 condition을 더한다. value는 그 전환 event의 payload value이고, expected와 같을 때만
// 통과한다.
inline bool RequireValue(ExecScene& exec, ObjectHandle transition, StringView name,
                         int32 expected) noexcept {
    const ObjectHandle condition = exec.TransitionCondition(transition, name, true);
    if (condition.IsNull()) {
        return false;
    }

    exec.Get<ProbeCondition>(condition)->compareValue = true;
    exec.Get<ProbeCondition>(condition)->expectedValue = expected;
    return FeedProbe<ProbeCondition>(exec, TransitionId(exec, transition), condition);
}

// from에 늘 실패하는 가장 높은 우선순위의 OnEvent 전환을 더한다. condition name의 기록이 그때
// 대기열에 남은 event의 value들이다(앞 전환이 무엇을 소비했는지 본다).
inline bool RecordRemaining(ExecScene& exec, ObjectHandle from, StringView name,
                            const Guid& tag) noexcept {
    const ObjectHandle transition =
        OnEvent(exec, from, from, EventDesc(tag, GeneratedType<TestContextValue>::Id(), false),
                StateTreeTransitionPriority::Critical);
    const ObjectHandle condition = exec.TransitionCondition(transition, name, false);
    return FeedProbe<ProbeCondition>(exec, TransitionId(exec, transition), condition);
}

// value 하나를 담은 payload로 event를 보낸다. T는 TestContextValue나 그 파생이다.
template <class T = TestContextValue>
bool Send(ExecScene& exec, StateTreeExecutionContext& context, const Guid& tag,
          int32 value) noexcept {
    InstancedStruct<> payload;
    if (!payload.Emplace<T>(exec.scene.registry.Types(), exec.scene.env.allocator)) {
        return false;
    }

    payload.Get<T>()->value = value;
    return context.SendEvent(TagOf(tag), Move(payload));
}

// TestContextValue와 관계없는 TestOtherValue를 담아 보낸다.
inline bool SendOther(ExecScene& exec, StateTreeExecutionContext& context,
                      const Guid& tag) noexcept {
    InstancedStruct<> payload;
    return payload.Emplace<TestOtherValue>(exec.scene.registry.Types(), exec.scene.env.allocator)
               .IsOk() &&
           context.SendEvent(TagOf(tag), Move(payload));
}

// 빌드해 시작하고, sendEvents(context)를 부른 뒤 한 번 Tick한 활성 경로가 path인지다. 판정이
// 대기열을 비웠는지도 본다. exec.log에는 Tick 동안의 기록만 남는다.
//
// 사용 예:
//   CHECK(TicksTo(exec, "Root.B", [&](StateTreeExecutionContext& context) noexcept {
//       return Send(exec, context, exec.mode, 1);
//   }));
template <class SendEvents>
bool TicksTo(EventScene& exec, StringView path, SendEvents&& sendEvents) noexcept {
    ExecRun run(exec.Build(), exec.scene.env.allocator, &exec.names.dictionary);
    if (!run.ready || run.context.Start() != StateTreeRunStatus::Running) {
        return false;
    }

    exec.log.Clear();
    if (!sendEvents(run.context)) {
        return false;
    }

    const StateTreeRunStatus ticked = run.context.Tick(0.1f);
    const bool reached = ticked == StateTreeRunStatus::Running && run.ActiveIs(path) &&
                         !run.data.Events().HasEvents();
    const uint32 recorded = exec.log.Size();
    static_cast<void>(run.context.Stop());
    exec.log.Truncate(recorded);
    return reached;
}

// node의 call 기록 value들이 expected 순서와 같은지다(다르면 실제 값들을 시험 실패로 남긴다).
//
// 사용 예: CHECK(ValuesAre(exec.log, "X", TestCall::TestCondition, 1, 3));
template <class... Values>
bool ValuesAre(const TestCallLog& log, StringView node, TestCall call,
               Values... expected) noexcept {
    const int32 values[] = {expected..., 0};
    const uint32 count = static_cast<uint32>(sizeof...(expected));
    bool same = log.Count(node, call) == count;
    char message[ValuesTextBytes + 1];
    FixedStringBuilder text{Span<char>(message, ValuesTextBytes)};
    text.Append("values of ").Append(node).Append(":");
    for (uint32 index = 0; index < log.Count(node, call); ++index) {
        const int32 value = log.Find(node, call, index).value;
        text.AppendFormat(" {}", value);
        same = same && value == values[index];
    }

    if (!same) {
        message[text.View().ByteCount()] = 0;
        test::RecordFailure(message, __FILE__, __LINE__);
    }

    return same;
}

} // namespace rocks::state_tree_event_test
