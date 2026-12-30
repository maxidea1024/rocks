#pragma once

#include "GameplayStateTreeTestSupport.h"

#include <GameplayStateTree/StateTreeAiComponent.generated.h>
#include <GameplayStateTree/StateTreeAiComponent.h>
#include <GameplayStateTree/StateTreeComponent.generated.h>
#include <GameplayStateTree/StateTreeComponent.h>
#include <Gameplay/Ai/BrainComponent.generated.h>
#include <StateTreeTestFixtures/PropertyRefCallback.h>
#include <StateTreeTestFixtures/TestCallLog.h>

// StateTreeComponent 시험 공용 도움이다(Docs/Design/StateTree 12.6절, SR6b): 컴포넌트 하나가 Actor
// 위에서 tree를 돌리는 장면(BrainScene)과 노드 콜백 안에서 할 일(ActionAt).
namespace rocks::gameplay_state_tree_test {

using state_tree_fixture::ProbeTask;
using state_tree_fixture::PropertyRefCallback;
using state_tree_fixture::TestCall;
using state_tree_fixture::TestCallLog;
using state_tree_fixture::TestContextValue;

// 노드 콜백 call이 처음 불릴 때 action을 한 번 한다.
template <class Action>
class ActionAt final : public PropertyRefCallback {
public:
    ActionAt(TestCall call, Action action) noexcept : action_(action), call_(call) {
    }

    void Call(StateTreeExecutionContext& context, const StateTreeRuntimeNode&,
              TestCall call) noexcept override {
        if (call == call_ && !done_) {
            done_ = true;
            action_(context);
        }
    }

    bool Done() const noexcept {
        return done_;
    }

private:
    Action action_;
    TestCall call_;
    bool done_ = false;
};

// 알림으로 받은 실행 상태다.
struct StatusLog {
    static constexpr usize MaxStatuses = 16;

    void Add(StateTreeRunStatus status) noexcept {
        if (count < MaxStatuses) {
            values[count] = status;
        }

        ++count;
    }

    // 받은 순서가 expected와 같은지 보고 지운다.
    template <class... Status>
    bool Took(Status... expected) noexcept {
        const StateTreeRunStatus wanted[] = {expected..., StateTreeRunStatus::Unset};
        bool same = count == sizeof...(Status);
        for (usize index = 0; same && index < count; ++index) {
            same = values[index] == wanted[index];
        }

        count = 0;
        return same;
    }

    StateTreeRunStatus values[MaxStatuses]{};
    usize count = 0;
};

// Actor 하나와 거기 붙은 T다. tree는 World보다 오래 산다.
template <class T = StateTreeComponent>
struct BrainScene {
    explicit BrainScene(TypeId schema = GeneratedType<StateTreeComponentSchema>::Id()) noexcept
        : tree(schema) {
    }

    // World를 켜고 owner(비면 새 Actor)에 컴포넌트를 붙인다.
    bool Open(ObjectHandle owner = {}) noexcept {
        if (!tree.ready || (!game.engine && !game.Start())) {
            return false;
        }

        actor = owner.IsNull() ? game.Spawn<Actor>() : owner;
        auto added = game.Current().template AddComponent<T>(actor);
        if (!added) {
            return false;
        }

        brain = added.Value();
        return On([&](T& value) noexcept {
            return value.runStatusChanged
                .TryAddLambda([this](StateTreeRunStatus status) noexcept { statuses.Add(status); })
                .IsOk();
        });
    }

    // tree를 컴파일해 컴포넌트에 둔다.
    bool Set() noexcept {
        const SharedPtr<const StateTreeTemplate> templ = tree.Build();
        return templ.Get() != nullptr &&
               On([&](T& value) noexcept { return value.SetStateTree(templ).IsOk(); });
    }

    // 컴포넌트로 action을 부른다. 거짓이면 action이 거짓이거나 컴포넌트가 없다.
    template <class Action>
    bool On(Action&& action) noexcept {
        auto result = game.Current().template With<T>(brain, action);
        return result && result.Value();
    }

    template <class Action>
    void Do(Action&& action) noexcept {
        CHECK(game.Current().template With<T>(brain, action));
    }

    void Frames(uint32 count) noexcept {
        for (uint32 index = 0; index < count; ++index) {
            CHECK(game.engine->RunFrame());
        }
    }

    bool Running() noexcept {
        return On([](T& value) noexcept { return value.IsRunning(); });
    }

    bool Ticking() noexcept {
        return On([](T& value) noexcept { return value.IsTickEnabled(); });
    }

    StateTreeRunStatus Status() noexcept {
        auto status = game.Current().template With<T>(
            brain, [](T& value) noexcept { return value.RunStatus(); });
        return status ? status.Value() : StateTreeRunStatus::Unset;
    }

    void Start() noexcept {
        Do([](T& value) noexcept { value.StartLogic(); });
    }

    void Stop() noexcept {
        Do([](T& value) noexcept { value.StopLogic("test"); });
    }

    // value가 든 event를 보낸다. payload 타입은 World보다 오래 사는 tree의 등록부에 있다(시험
    // 모듈이라 게임의 등록부에는 없다).
    bool Send(int32 number = 1) noexcept {
        return On([&](T& value) noexcept {
            InstancedStruct<> payload;
            if (!payload.template Emplace<TestContextValue>(tree.scene.registry.Types(),
                                                            game.allocator)) {
                return false;
            }

            payload.template Get<TestContextValue>()->value = number;
            return value.SendStateTreeEvent({}, Move(payload));
        });
    }

    // Root에 Tick을 바라지 않는 probe task를 더한다.
    ProbeTask* Quiet(StringView name, ObjectHandle state = {}) noexcept {
        ProbeTask* const task =
            tree.Get<ProbeTask>(tree.Task(state.IsNull() ? tree.root : state, name));
        if (task != nullptr) {
            task->shouldCallTick = false;
        }

        return task;
    }

    // from에서 payload가 TestContextValue인 event를 받아 to로 가는 전환이다.
    bool OnValue(ObjectHandle from, ObjectHandle to) noexcept {
        const ObjectHandle transition = tree.Link(from, StateTreeTransitionTrigger::OnEvent,
                                                  StateTreeTransitionType::GotoState, to);
        if (transition.IsNull()) {
            return false;
        }

        tree.Get<StateTreeTransition>(transition)->requiredEvent.payloadType =
            GeneratedType<TestContextValue>::Id();
        return true;
    }

    ActorTree tree;
    StatusLog statuses;
    GameWorld game;
    ObjectHandle actor;
    ObjectHandle brain;
};

} // namespace rocks::gameplay_state_tree_test
