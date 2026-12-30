#include <Core/Diagnostics/Log.h>
#include <Gameplay/Ai/AiMessage.h>
#include <Gameplay/Ai/BrainComponent.generated.h>
#include <Gameplay/Ai/BrainComponent.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/GameplayTypes.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>

namespace rocks {

namespace {

// 메시지를 받을 brain이다(UE FAIMessage::Send의 Controller·Pawn·BrainComponent 판). Controller는 그
// Actor의 BrainComponent(UE FindComponentByClass), Pawn은 그 Controller의 것이다.
ObjectHandle AiMessageBrainOf(World& world, ObjectHandle target) noexcept {
    if (target.IsNull()) {
        return ObjectHandle{};
    }

    if (world.Resolve<BrainComponent>(target)) {
        return target;
    }

    ObjectHandle controller;
    if (world.Resolve<Controller>(target)) {
        controller = target;
    } else {
        auto owned =
            world.With<Pawn>(target, [](Pawn& pawn) noexcept { return pawn.ControllerHandle(); });
        if (owned) {
            controller = owned.Value();
        }
    }

    if (controller.IsNull()) {
        return ObjectHandle{};
    }

    return world.FindComponent<BrainComponent>(controller);
}

} // namespace

void SendAiMessage(World& world, ObjectHandle target, const AiMessage& message) noexcept {
    const ObjectHandle brain = AiMessageBrainOf(world, target);
    if (brain.IsNull()) {
        return;
    }

    auto handled = world.With<BrainComponent>(
        brain, [&message](BrainComponent& value) noexcept { value.HandleMessage(message); });
    if (!handled) {
        Log::Warning(LogGameplay, "AI message can't reach the brain: {Error}",
                     ErrorCodeName(handled.Error()));
    }
}

void BroadcastAiMessage(World& world, const AiMessage& message) noexcept {
    // UE FAIMessage::Broadcast: World의 모든 Controller에 보낸다.
    world.ForEachActor([&world, &message](ObjectHandle actor) noexcept {
        if (world.Resolve<Controller>(actor)) {
            SendAiMessage(world, actor, message);
        }
    });
}

} // namespace rocks
