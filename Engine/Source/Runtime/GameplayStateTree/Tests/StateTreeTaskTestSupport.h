#pragma once

#include "GameplayStateTreeTestSupport.h"

#include <GameplayStateTree/StateTreeAiComponent.generated.h>
#include <GameplayStateTree/StateTreeAiComponent.h>
#include <GameplayStateTree/StateTreeComponent.generated.h>
#include <GameplayStateTree/StateTreeComponent.h>
#include <Gameplay/Ai/BrainComponent.generated.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <Object/InstancedStruct.h>
#include <Object/PropertyBag.h>
#include <StateTree/StateTreeTransition.generated.h>
#include <StateTree/StateTreeTransition.h>
#include <StateTreeTestFixtures/PropertyRefCallback.h>

// World에서 도는 task 하나의 시험 공용 도움이다(Docs/Design/StateTree 12.8절, SR6d): 결과에 따라
// 갈라지는 tree(TaskTree), 실행 중에 전역 매개변수를 바꾸는 콜백(ParameterWriter).
namespace rocks::gameplay_state_tree_test {

using state_tree_fixture::ProbeTask;
using state_tree_fixture::PropertyRefCallback;
using state_tree_fixture::TestCall;

// 시험할 task T가 든 Root{Act[T], Done, Failed}다. T가 성공하면 Done, 실패하면 Failed로 간다.
template <class T>
struct TaskTree : ActorTree {
    explicit TaskTree(TypeId schemaType) noexcept : ActorTree(schemaType) {
        act = Child(root, "Act");
        const ObjectHandle done = Child(root, "Done");
        const ObjectHandle failed = Child(root, "Failed");
        subject = scene.Node<T>(tree, "Subject");
        task = Get<T>(subject);
        ready = ready && task != nullptr && scene.AddTask(act, subject) &&
                !Task(done, "D").IsNull() && !Task(failed, "F").IsNull() &&
                Go(act, StateTreeTransitionTrigger::OnStateSucceeded, done) &&
                Go(act, StateTreeTransitionTrigger::OnStateFailed, failed);
    }

    bool Go(ObjectHandle from, StateTreeTransitionTrigger trigger, ObjectHandle to) noexcept {
        return !ExecScene::Link(from, trigger, StateTreeTransitionType::GotoState, to).IsNull();
    }

    // SendReenter가 보내는 event를 받으면 Act에 유지 전환으로 다시 들어가게 한다.
    bool ReenterOnEvent() noexcept {
        auto* const transition = Get<StateTreeTransition>(ExecScene::Link(
            act, StateTreeTransitionTrigger::OnEvent, StateTreeTransitionType::GotoState, act));
        if (transition == nullptr) {
            return false;
        }

        transition->requiredEvent.payloadType = GeneratedType<Vec3d>::Id();
        transition->reactivateTargetState = StateTreeTransitionChangeTypeRules::ForceSustained;
        return true;
    }

    ObjectHandle act;
    ObjectHandle subject;
    T* task = nullptr;
};

// 놓인 노드의 콜백에서 전역 매개변수를 next로 한 번 바꾼다.
class ParameterWriter final : public PropertyRefCallback {
public:
    void Call(StateTreeExecutionContext& context, const StateTreeRuntimeNode&,
              TestCall call) noexcept override {
        if (next != nullptr && (call == TestCall::EnterState || call == TestCall::Tick)) {
            CHECK(context.SetGlobalParameters(*next));
            next = nullptr;
        }
    }

    const PropertyBag* next = nullptr;
};

// Actor를 가리키는 매개변수 Value 하나의 묶음이다.
inline bool MakeActorBag(ExecScene& exec, ObjectHandle actor, PropertyBag& out) noexcept {
    const BagMember members[] = {
        {"Value", PropertyBagPropertyType::Object, GeneratedType<Actor>::Id()}};
    FieldValue value(exec.scene.env.allocator);
    value.kind = ValueKind::WeakObjectReference;
    value.reference = actor;
    return MakeBag(exec.scene.registry.Types(), exec.scene.env.allocator, members, out) &&
           out.SetValue(state_tree_parameter_test::ValueName, value).IsOk();
}

// ReenterOnEvent를 부른 tree의 Act를 다음 Tick에 다시 들어가게 한다.
inline bool SendReenter(World& world, Allocator& allocator, ObjectHandle brain) noexcept {
    auto sent = world.With<StateTreeComponent>(brain, [&](StateTreeComponent& component) noexcept {
        InstancedStruct<> payload;
        return payload.Emplace<Vec3d>(world.Objects().Types(), allocator) &&
               component.SendStateTreeEvent({}, Move(payload));
    });
    return sent && sent.Value();
}

// actor에 컴포넌트 T를 붙여 templ을 두고 그 handle을 준다(실패하면 null). automatic이면 다음
// frame에 시작한다.
template <class T>
ObjectHandle AttachTree(World& world, ObjectHandle actor, SharedPtr<const StateTreeTemplate> templ,
                        bool automatic = true) noexcept {
    auto added = world.AddComponent<T>(actor);
    if (!added || templ.Get() == nullptr) {
        return {};
    }

    auto set =
        world.With<StateTreeComponent>(added.Value(), [&](StateTreeComponent& component) noexcept {
            component.SetStartLogicAutomatically(automatic);
            return component.SetStateTree(Move(templ)).IsOk();
        });
    return set && set.Value() ? added.Value() : ObjectHandle{};
}

// 가장 안쪽 활성 상태의 이름이 name인지다.
inline bool StateIs(World& world, ObjectHandle brain, StringView name) noexcept {
    auto same = world.With<StateTreeComponent>(brain, [&](StateTreeComponent& component) noexcept {
        const StateTreeInstanceData& data = component.InstanceData();
        const StateTreeActiveStates& active = data.ExecutionState().activeStates;
        if (active.Num() == 0) {
            return false;
        }

        const uint32 last = active.Num() - 1;
        return data.TemplateOf(active.TreeOf(last))->StateName(active[last].state) == name;
    });
    return same && same.Value();
}

} // namespace rocks::gameplay_state_tree_test
