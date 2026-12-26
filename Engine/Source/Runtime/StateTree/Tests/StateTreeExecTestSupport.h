#pragma once

#include "StateTreeTestSupport.h"

#include <Base/NumericLimits.h>
#include <Core/Text/StringBuilder.h>
#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/StateTreeInstanceData.h>
#include <StateTreeTestFixtures/ProbeCondition.generated.h>
#include <StateTreeTestFixtures/ProbeCondition.h>
#include <StateTreeTestFixtures/ProbeConsideration.generated.h>
#include <StateTreeTestFixtures/ProbeConsideration.h>
#include <StateTreeTestFixtures/ProbeEvaluator.generated.h>
#include <StateTreeTestFixtures/ProbeEvaluator.h>
#include <StateTreeTestFixtures/ProbeTask.generated.h>
#include <StateTreeTestFixtures/ProbeTask.h>
#include <StateTreeTestFixtures/TestCallLog.h>

// StateTree 실행 시험 공용 환경이다(Docs/Design/StateTree 4.14절): probe 노드로 트리를 짓고 실행
// 문맥을 돌린다. 노드 콜백은 ExecScene::log에 기록된다.
namespace rocks::state_tree_exec_test {

using state_tree_fixture::ProbeCondition;
using state_tree_fixture::ProbeConsideration;
using state_tree_fixture::ProbeEvaluator;
using state_tree_fixture::ProbeStopPoint;
using state_tree_fixture::ProbeTask;
using state_tree_fixture::TestCall;
using state_tree_fixture::TestCallLog;

// 활성 경로 글 버퍼 크기다.
inline constexpr usize ActivePathBytes = 128;
// CallsAre 글 버퍼 크기다.
inline constexpr usize CallTextBytes = 4096;
// 할당하는 condition instance의 payload 원소 수다.
inline constexpr int32 AllocatingPayloadCount = 4;
// CallsAre가 모든 호출 종류를 본다.
inline constexpr uint32 AllCalls = NumericLimits<uint32>::Max();

// 호출 종류 묶음이다(CallsAre only 인자 — 예: Calls(TestCall::EnterState, TestCall::ExitState)).
template <class... Kinds>
constexpr uint32 Calls(Kinds... kinds) noexcept {
    return ((1u << static_cast<uint32>(kinds)) | ... | 0u);
}

// CallsAre 글의 호출 낱말이다.
inline StringView CallWord(TestCall call) noexcept {
    switch (call) {
    case TestCall::EnterState:
        return "Enter";
    case TestCall::ExitState:
        return "Exit";
    case TestCall::StateCompleted:
        return "Completed";
    case TestCall::Tick:
        return "Tick";
    case TestCall::TriggerTransitions:
        return "Trigger";
    case TestCall::TreeStart:
        return "TreeStart";
    case TestCall::TreeStop:
        return "TreeStop";
    case TestCall::TestCondition:
        return "Test";
    case TestCall::ReentrantStart:
        return "ReStart";
    case TestCall::ReentrantTick:
        return "ReTick";
    case TestCall::Score:
        return "Score";
    case TestCall::Execute:
        return "Execute";
    }

    return "Unknown";
}

// log 기록 중 only에 든 호출을 "노드.호출" 낱말로 공백을 두고 이은 글이 expected인지다. 들어가기·
// 나가기 낱말은 changeType이 Changed면 뒤에 "+", Sustained면 "="를 붙인다. 다르면 실제 글을 시험
// 실패로 남긴다(부른 CHECK도 자기 줄을 남긴다).
//
// 사용 예: CHECK(CallsAre(scene.log, "GT.Enter+ RT.Enter+ RT.Tick"));
inline bool CallsAre(const TestCallLog& log, StringView expected, uint32 only = AllCalls) noexcept {
    char storage[CallTextBytes];
    FixedStringBuilder text{Span<char>(storage)};
    text.Append("calls: ");
    const usize prefix = text.View().ByteCount();
    for (uint32 index = 0; index < log.Size(); ++index) {
        const state_tree_fixture::TestCallRecord& record = log[index];
        if ((only & (1u << static_cast<uint32>(record.call))) == 0) {
            continue;
        }

        if (text.View().ByteCount() != prefix) {
            text.Append(" ");
        }

        text.Append(StringView(record.node)).Append(".").Append(CallWord(record.call));
        if (record.changeType == StateTreeStateChangeType::Changed) {
            text.Append("+");
        } else if (record.changeType == StateTreeStateChangeType::Sustained) {
            text.Append("=");
        }
    }

    const StringView actual = text.View().SliceBytes(prefix, text.View().ByteCount() - prefix);
    if (!log.Overflowed() && actual == expected) {
        return true;
    }

    char message[CallTextBytes + 1];
    const usize bytes = text.View().ByteCount();
    for (usize index = 0; index < bytes; ++index) {
        message[index] = text.View().Data()[index];
    }

    message[bytes] = 0;
    test::RecordFailure(message, __FILE__, __LINE__);
    return false;
}

// probe 트리 하나의 환경이다.
struct ExecScene {
    explicit ExecScene(uint64 treeId, PackageKind kind = PackageKind::Editor) noexcept
        : scene(kind), tree(scene.Tree(treeId)) {
    }

    // 맨 위 뿌리 상태를 만든다(처음 것이 Root).
    ObjectHandle Root(StringView name) noexcept {
        const ObjectHandle state = scene.State(tree, name);
        return scene.AddRoot(tree, state) ? state : ObjectHandle{};
    }

    ObjectHandle Child(ObjectHandle parent, StringView name) noexcept {
        const ObjectHandle state = scene.State(tree, name);
        return scene.AddChild(parent, state) ? state : ObjectHandle{};
    }

    // Subtree 상태를 만든다(parent가 비면 맨 위 상태).
    ObjectHandle Subtree(ObjectHandle parent, StringView name) noexcept {
        const ObjectHandle state = scene.State(tree, name, StateTreeStateType::Subtree);
        const bool added =
            parent.IsNull() ? scene.AddRoot(tree, state) : scene.AddChild(parent, state);
        return added ? state : ObjectHandle{};
    }

    // subtree를 부르는 연결 상태를 만든다(10.9절).
    ObjectHandle Linked(ObjectHandle parent, StringView name, ObjectHandle subtree) noexcept {
        const ObjectHandle state = scene.State(tree, name, StateTreeStateType::Linked);
        StateTreeState* data = scene.Get<StateTreeState>(state);
        const StateTreeState* target = scene.Get<StateTreeState>(subtree);
        if (data == nullptr || target == nullptr) {
            return {};
        }

        data->linkedSubtree = target->id;
        return scene.AddChild(parent, state) ? state : ObjectHandle{};
    }

    // state에 probe task를 더한다(state가 비면 전역 task).
    ObjectHandle Task(ObjectHandle state, StringView name) noexcept {
        const ObjectHandle task = scene.Node<ProbeTask>(tree, name);
        ProbeTask* data = scene.Get<ProbeTask>(task);
        if (data == nullptr) {
            return {};
        }

        data->log = &log;
        const bool added = state.IsNull() ? scene.Add(tree, &StateTree::globalTasks, task)
                                          : scene.AddTask(state, task);
        return added ? task : ObjectHandle{};
    }

    ObjectHandle Evaluator(StringView name) noexcept {
        const ObjectHandle evaluator = scene.Node<ProbeEvaluator>(tree, name);
        ProbeEvaluator* data = scene.Get<ProbeEvaluator>(evaluator);
        if (data == nullptr) {
            return {};
        }

        data->log = &log;
        return scene.Add(tree, &StateTree::evaluators, evaluator) ? evaluator : ObjectHandle{};
    }

    // probe condition을 만든다(붙이기는 EnterCondition·TransitionCondition).
    ObjectHandle Condition(StringView name, bool result) noexcept {
        const ObjectHandle condition = scene.Node<ProbeCondition>(tree, name);
        ProbeCondition* data = scene.Get<ProbeCondition>(condition);
        if (data == nullptr) {
            return {};
        }

        data->log = &log;
        data->result = result;
        return condition;
    }

    ObjectHandle EnterCondition(ObjectHandle state, StringView name, bool result) noexcept {
        const ObjectHandle condition = Condition(name, result);
        return !condition.IsNull() && scene.AddEnterCondition(state, condition) ? condition
                                                                                : ObjectHandle{};
    }

    // state에 점수가 score인 probe consideration을 더한다.
    ObjectHandle Consideration(ObjectHandle state, StringView name, float score) noexcept {
        const ObjectHandle consideration = scene.Node<ProbeConsideration>(tree, name);
        ProbeConsideration* data = scene.Get<ProbeConsideration>(consideration);
        if (data == nullptr) {
            return {};
        }

        data->log = &log;
        data->score = score;
        return scene.Add(state, &StateTreeState::considerations, consideration) ? consideration
                                                                                : ObjectHandle{};
    }

    // from에 target 상태로 가는 전환을 더한다.
    ObjectHandle
    Goto(ObjectHandle from, StateTreeTransitionTrigger trigger, ObjectHandle target,
         StateTreeTransitionPriority priority = StateTreeTransitionPriority::Normal) noexcept {
        return Link(from, trigger, StateTreeTransitionType::GotoState, target, priority);
    }

    // from에 대상 종류 type(Succeeded·Failed·None·NextState 등)의 전환을 더한다.
    ObjectHandle
    Link(ObjectHandle from, StateTreeTransitionTrigger trigger, StateTreeTransitionType type,
         ObjectHandle target = ObjectHandle{},
         StateTreeTransitionPriority priority = StateTreeTransitionPriority::Normal) noexcept {
        const ObjectHandle transition = scene.Transition(tree, trigger, type, target);
        StateTreeTransition* data = scene.Get<StateTreeTransition>(transition);
        if (data == nullptr) {
            return {};
        }

        data->priority = priority;
        return scene.AddTransition(from, transition) ? transition : ObjectHandle{};
    }

    ObjectHandle TransitionCondition(ObjectHandle transition, StringView name,
                                     bool result) noexcept {
        const ObjectHandle condition = Condition(name, result);
        return !condition.IsNull() && scene.AddCondition(transition, condition) ? condition
                                                                                : ObjectHandle{};
    }

    template <class T>
    T* Get(ObjectHandle handle) noexcept {
        return scene.Get<T>(handle);
    }

    // 빌드한다(실패면 빈 포인터).
    SharedPtr<const StateTreeTemplate> Build() noexcept {
        auto built = scene.Build(tree);
        return built ? built.Value() : SharedPtr<const StateTreeTemplate>();
    }

    state_tree_test::TreeScene scene;
    TestCallLog log;
    ObjectHandle tree;
};

// templ에서 이름이 name인 첫 상태 handle이다(없으면 무효).
inline StateTreeStateHandle StateNamed(const StateTreeTemplate& templ, StringView name) noexcept {
    const usize count = templ.States().Size();
    for (usize index = 0; index < count; ++index) {
        const StateTreeStateHandle state{static_cast<uint16>(index)};
        if (templ.StateName(state) == name) {
            return state;
        }
    }

    return StateTreeStateHandle{};
}

// template 하나의 실행 묶음이다(instance data + 문맥). tags는 문맥의 태그 사전이다.
struct ExecRun {
    ExecRun(SharedPtr<const StateTreeTemplate> templ, Allocator& allocator,
            const tags::TagDictionary* tags = nullptr) noexcept
        : data(allocator), context(data, tags) {
        ready = templ.Get() != nullptr && data.Initialize(Move(templ)).IsOk();
    }

    // 활성 경로가 path("Root.A.B" — 빈 글은 없음)인지다.
    bool ActiveIs(StringView path) const noexcept {
        char storage[ActivePathBytes];
        FixedStringBuilder text{Span<char>(storage)};
        const StateTreeActiveStates& active = context.ActiveStates();
        for (uint32 index = 0; index < active.Num(); ++index) {
            if (index != 0) {
                text.Append(".");
            }

            text.Append(data.Template()->StateName(active[index].state));
        }

        return text.View() == path;
    }

    StateTreeInstanceData data;
    StateTreeExecutionContext context;
    bool ready = false;
};

// condition·consideration instance를 복사가 할당하는 형식으로 바꾼다(평가 범위 instance 만들기
// 실패를 낸다 — payload가 비어 있지 않아 복사가 allocator를 거친다).
template <class Node>
bool MakeAllocating(Node* node) noexcept {
    if (node == nullptr) {
        return false;
    }

    node->allocatingInstance = true;
    for (int32 value = 1; value <= AllocatingPayloadCount; ++value) {
        if (!node->allocating.payload.TryPushBack(value)) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::state_tree_exec_test
