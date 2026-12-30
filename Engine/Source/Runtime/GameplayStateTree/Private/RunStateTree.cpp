#include "GameplayStateTreeLog.h"

#include <GameplayStateTree/RunStateTree.h>
#include <GameplayStateTree/StateTreeComponent.generated.h>
#include <GameplayStateTree/StateTreeComponent.h>
#include <GameplayStateTree/StateTreeSoftReference.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>
#include <World/WorldTypes.h>

namespace rocks {

namespace {

// actor가 쓸 컴포넌트다. 없으면 더한다. AI Controller면 brain으로 지정한다.
Result<ObjectHandle> FindOrAddTreeComponent(World& world, ObjectHandle actor) noexcept {
    const auto brain = world.With<AiController>(
        actor, [](const AiController& value) noexcept { return value.Brain(); });
    if (brain && world.Resolve<StateTreeComponent>(brain.Value())) {
        return Result<ObjectHandle>::Success(brain.Value());
    }

    if (!brain) {
        const ObjectHandle found = world.FindComponent(actor, TypeIdOf<StateTreeComponent>());
        if (!found.IsNull()) {
            return Result<ObjectHandle>::Success(found);
        }
    }

    auto added = world.AddComponent<StateTreeComponent>(actor);
    if (!added || !brain) {
        return added;
    }

    const auto assigned = world.With<AiController>(
        actor, [&](AiController& value) noexcept { return value.SetBrain(added.Value()); });
    if (!assigned) {
        // 실패한 호출이 컴포넌트를 남기지 않게 한다.
        static_cast<void>(world.DestroyComponent(added.Value()));
        return Result<ObjectHandle>::Failure(assigned.Error());
    }

    return Result<ObjectHandle>::Success(added.Value());
}

} // namespace

Result<ObjectHandle> RunStateTree(World& world, ObjectHandle actor,
                                  const StateTreeSoftReference& reference) noexcept {
    if (!world.Resolve<Actor>(actor)) {
        Log::Warning(LogGameplayStateTree, "RunStateTree: the actor is null or is not an actor");
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    if (reference.asset.IsNull()) {
        Log::Warning(LogGameplayStateTree, "RunStateTree: actor {Actor} was given no state tree",
                     world.GetEntityId(actor));
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    auto component = FindOrAddTreeComponent(world, actor);
    if (!component) {
        return component;
    }

    const auto started = world.With<StateTreeComponent>(
        component.Value(), [&](StateTreeComponent& tree) noexcept -> Result<void> {
            // 여기서 멈추면 멈춤만 미뤄지고 새 tree는 돌지 못한다.
            if (tree.IsUpdating()) {
                Log::Warning(LogGameplayStateTree,
                             "RunStateTree: actor {Actor} is updating its state tree",
                             world.GetEntityId(actor));
                return Result<void>::Failure(ErrorCode::Busy);
            }

            if (tree.IsRunning()) {
                tree.StopLogic("Starting logic with new asset");
            }

            if (auto set = tree.SetStateTreeReference(reference); !set) {
                return set;
            }

            tree.SetStartLogicAutomatically(true);
            if (tree.GetState() == ComponentState::Playing) {
                tree.StartLogic();
            }

            return Result<void>::Success();
        });
    return started ? Result<ObjectHandle>::Success(component.Value())
                   : Result<ObjectHandle>::Failure(started.Error());
}

} // namespace rocks
