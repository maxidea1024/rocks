#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <Gameplay/RpcContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/RpcSend.h>
#include <World/Actor.generated.h>
#include <World/World.h>

namespace rocks {

namespace {

// 거슬러 올라가는 소유자 수의 상한이다. 받는 순서에 따라 사슬이 잠시 고리일 수
// 있다(Docs/Design/GameNetworking 6.22절). NetOwnerTree::MaxChain과 같다.
constexpr uint32 MaxOwnerSteps = 64;

// object가 Actor면 자신, component나 그 안의 객체면 그것을 가진 Actor다.
ObjectHandle ActorHolding(World& world, ObjectHandle object) noexcept {
    ObjectHandle current = object;
    while (!current.IsNull()) {
        if (const ObjectHandle actor = world.GetOwningActor(current); !actor.IsNull()) {
            return actor;
        }

        // Outer 사슬은 유한하다(패키지에서 끝난다).
        auto outer = world.Objects().GetOuter(world.Access(), current);
        current = outer ? outer.Value() : ObjectHandle{};
    }

    return {};
}

} // namespace

Optional<RpcContext> RpcContext::Current() noexcept {
    const detail::RpcCall* call = detail::RpcScope::Current();
    return call != nullptr ? Optional<RpcContext>(RpcContext(*call)) : Optional<RpcContext>();
}

ObjectHandle RpcContext::Caller() const noexcept {
    if (call_->fromNetwork) {
        return call_->caller;
    }

    auto* world = static_cast<World*>(call_->registry->RpcWorld());
    if (call_->target != RpcTarget::Server || world == nullptr) {
        return {};
    }

    ObjectHandle actor = ActorHolding(*world, call_->object);
    for (uint32 step = 0; step <= MaxOwnerSteps && !actor.IsNull(); ++step) {
        auto player = world->With<PlayerController>(
            actor, [](PlayerController& controller) noexcept { return controller.PlayerHandle(); });
        if (player) {
            return player.Value();
        }

        auto owner = world->With<Actor>(actor, [](Actor& value) noexcept { return value.Owner(); });
        actor = owner ? owner.Value() : ObjectHandle{};
    }

    return {};
}

uint32 RpcContext::ConnectionId() const noexcept {
    return call_->connection;
}

bool RpcContext::IsFromNetwork() const noexcept {
    return call_->fromNetwork;
}

uint64 RpcContext::ServerTick() const noexcept {
    return call_->serverTick;
}

RpcTime RpcContext::Time() const noexcept {
    return call_->time;
}

} // namespace rocks
