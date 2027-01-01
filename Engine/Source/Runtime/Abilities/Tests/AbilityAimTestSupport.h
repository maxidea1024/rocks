#pragma once

#include "AbilityTargetingTestSupport.h"

#include <Abilities/TargetRadiusActor.generated.h>
#include <Abilities/TargetRadiusActor.h>
#include <Abilities/TargetTraceActor.generated.h>
#include <Abilities/TargetTraceActor.h>
#include <Base/InitializerList.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

// 엔진이 주는 조준 Actor의 시험 환경이다(Docs/Design/Abilities 7.4절).
namespace rocks::ability_test {

constexpr double Range = 1000.0;
constexpr double Tolerance = 0.1; // cm
constexpr Vec3d Ahead(500.0, 0.0, 0.0);
// 카메라가 보는 높이에만 있는 얇은 것과, 총구 높이만 막는 낮은 것이다.
constexpr double EyeHeight = 64.0;
constexpr Vec3d Thin(10.0, 100.0, 20.0);
// 바닥의 윗면 높이다.
constexpr double FloorTop = -100.0;

struct TargetScene : AbilityTargetingScene {
    // 원점의 Character를 몸으로 삼는다. 조종하는 Controller는 앞(+X)을 본다.
    void Control(const Rotator<double>& view = {}) noexcept {
        avatar = EmbodyCharacter();
        // 떨어지지 않게 한다.
        Movement(avatar).SetMovementMode(MovementMode::Flying);
        const auto made = TheWorld().SpawnActor<Controller>();
        if (!made) {
            platform::Fatal("Test controller could not be spawned");
        }

        controller = made.Value();
        Controller& driver = world.Get<Controller>(controller);
        if (!driver.Possess(avatar)) {
            platform::Fatal("Test controller could not possess");
        }

        driver.SetControlRotation(view);
    }

    // 막는 상자의 Actor다.
    ObjectHandle Blocker(const Vec3d& location, const Vec3d& halfExtent) noexcept {
        return OwnerOf(Box(location, CollisionResponse::Block, halfExtent));
    }

    // 윗면이 FloorTop인 넓은 바닥이다.
    ObjectHandle Floor() noexcept {
        constexpr double Thickness = 10.0;
        return Blocker(Vec3d(0.0, 0.0, FloorTop - Thickness), Vec3d(5000.0, 5000.0, Thickness));
    }

    // actor를 그 자리에서 rotation으로 돌린다.
    void Turn(ObjectHandle actor, const Rotator<double>& rotation) noexcept {
        SceneComponent& root = world.Get<SceneComponent>(world.Get<Actor>(actor).RootComponent());
        if (!root.SetWorldLocationAndRotation(root.WorldLocation(), rotation.ToQuaternion())) {
            platform::Fatal("Test actor could not be turned");
        }
    }

    // location에서 at을 보는, 조준의 시작점으로 쓸 Actor다. 아무것도 막지 않는다.
    ObjectHandle Lookout(const Vec3d& location, const Vec3d& at) noexcept {
        const ObjectHandle actor = OwnerOf(Box(location, CollisionResponse::Ignore));
        Turn(actor, Rotator<double>::FromDirection(at - location));
        return actor;
    }

    // Range까지 겨누는 추적 Actor T로 조준한다.
    template <class T, class Edit>
    ErrorCode TraceWith(const Edit& edit, TargetConfirm confirm = TargetConfirm::Instant) noexcept {
        return Target<T>({.confirm = confirm}, [&](T& actor) noexcept {
            actor.maxRange = Range;
            edit(actor);
        });
    }

    template <class Edit>
    ErrorCode Trace(const Edit& edit, TargetConfirm confirm = TargetConfirm::Instant) noexcept {
        return TraceWith<TargetTraceActor>(edit, confirm);
    }

    ErrorCode Trace() noexcept {
        return Trace([](TargetTraceActor&) noexcept {});
    }

    template <class Edit>
    ErrorCode Around(double radius, const Edit& edit) noexcept {
        return Target<TargetRadiusActor>({.confirm = TargetConfirm::Instant},
                                         [&](TargetRadiusActor& actor) noexcept {
                                             actor.radius = radius;
                                             edit(actor);
                                         });
    }

    // 고른 맞은 자리가 expected에 가까운지다.
    bool HitNear(const Vec3d& expected) const noexcept {
        const HitResult* const hit = ChosenHit();
        return hit != nullptr && (hit->location - expected).Length() <= Tolerance;
    }

    // 다른 것과 겹쳐도 그 자리에 둔다.
    ObjectHandle SpawnPawn(const Vec3d& location) noexcept {
        SpawnParams params = SpawnParams::At(Transform(Quatd::Identity(), location, Vec3d::One()));
        params.spawnCollision = SpawnCollisionMethod::AlwaysSpawn;
        const auto actor = TheWorld().SpawnActor<Character>(params);
        if (!actor) {
            platform::Fatal("Test pawn could not be spawned");
        }

        Movement(actor.Value()).SetMovementMode(MovementMode::Flying);
        return actor.Value();
    }

    ObjectHandle avatar{};
    ObjectHandle controller{};
};

} // namespace rocks::ability_test
