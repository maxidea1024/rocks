#pragma once

#include "AbilityTaskTestSupport.h"

#include <Base/InitializerList.h>
#include <Gameplay/Character.generated.h>
#include <Gameplay/Character.h>
#include <Gameplay/Components/CharacterMovementComponent.generated.h>
#include <Gameplay/Components/CharacterMovementComponent.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>

// 몸이 있는 능력 시험의 환경이다(Docs/Design/Abilities 7.2절).
namespace rocks::ability_test {

// 능력 장면에 충돌하는 몸을 놓는 도우미다. used는 충돌과 겹침이 있는 World를 써야 한다.
class AbilityBodies {
public:
    static constexpr double BoxHalf = 10.0;
    static constexpr double PlaceTolerance = 1.0e-3; // cm

    explicit AbilityBodies(AbilityListScene& used) noexcept : scene_(used) {
    }

    World& TheWorld() noexcept {
        return *scene_.world.world;
    }

    // 모든 것과 response로 만나는 상자를 가진 Actor다. 상자를 돌려준다.
    ObjectHandle Box(const Vec3d& location, CollisionResponse response = CollisionResponse::Overlap,
                     const Vec3d& halfExtent = Vec3d(BoxHalf, BoxHalf, BoxHalf)) noexcept {
        World& target = TheWorld();
        const auto actor = target.SpawnActorDeferred<Actor>();
        const auto box = actor ? target.AddComponent<BoxComponent>(actor.Value())
                               : Result<ObjectHandle>::Failure(actor.Error());
        if (!box) {
            platform::Fatal("Test box could not be added");
        }

        BoxComponent& shape = scene_.world.Get<BoxComponent>(box.Value());
        if (!shape.SetBoxExtent(halfExtent) || !shape.SetRelativeLocation(location) ||
            !shape.SetCollisionResponseToAllChannels(response) ||
            !scene_.world.Get<Actor>(actor.Value()).SetRootComponent(box.Value()) ||
            !target.FinishSpawning(actor.Value())) {
            platform::Fatal("Test box could not be placed");
        }

        return box.Value();
    }

    ObjectHandle OwnerOf(ObjectHandle component) noexcept {
        return scene_.world.Get<Component>(component).GetOwner();
    }

    // actor가 능력의 몸이다.
    void Embody(ObjectHandle actor) noexcept {
        if (!scene_.Abilities().SetActors({}, actor)) {
            platform::Fatal("Test avatar could not be set");
        }
    }

    // 원점에 놓은 상자를 몸으로 삼고 그 상자를 돌려준다.
    ObjectHandle EmbodyBox(CollisionResponse response = CollisionResponse::Overlap) noexcept {
        const ObjectHandle box = Box(Vec3d(), response);
        Embody(OwnerOf(box));
        return box;
    }

    // location에 놓은 Character를 몸으로 삼는다.
    ObjectHandle EmbodyCharacter(const Vec3d& location = {}) noexcept {
        const auto actor = TheWorld().SpawnActor<Character>(
            SpawnParams::At(Transform(Quatd::Identity(), location, Vec3d::One())));
        if (!actor) {
            platform::Fatal("Test character could not be spawned");
        }

        Embody(actor.Value());
        return actor.Value();
    }

    CharacterMovementComponent& Movement(ObjectHandle character) noexcept {
        return scene_.world.Get<CharacterMovementComponent>(
            scene_.world.Get<Character>(character).CharacterMovementHandle());
    }

    // component를 delta만큼 옮긴다. sweep이면 막는 것에 부딪쳐 멈춘다.
    void Shift(ObjectHandle component, const Vec3d& delta, bool sweep = false) noexcept {
        PrimitiveComponent& shape = scene_.world.Get<PrimitiveComponent>(component);
        if (!shape.MoveComponent(delta, shape.WorldQuaternion(), sweep, nullptr, {})) {
            platform::Fatal("Test shape could not be moved");
        }
    }

    bool IsAt(ObjectHandle actor, const Vec3d& expected) noexcept {
        const Vec3d offset = scene_.world.Get<Actor>(actor).ActorLocation() - expected;
        return offset.Length() <= PlaceTolerance;
    }

private:
    AbilityListScene& scene_;
};

// 충돌과 겹침이 있는 World에서 몸을 정할 수 있는 능력이다.
struct AbilityBodyScene : AbilityTaskScene, AbilityBodies {
    AbilityBodyScene() noexcept
        : AbilityTaskScene(true), AbilityBodies(static_cast<AbilityListScene&>(*this)) {
    }
};

} // namespace rocks::ability_test
