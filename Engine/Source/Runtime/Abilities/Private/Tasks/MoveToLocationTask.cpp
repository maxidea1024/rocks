#include "../AvatarMovement.h"

#include <Abilities/AbilityEffectIssue.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/Tasks/MoveToLocationTask.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Gameplay/Components/CharacterMovementComponent.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks {

namespace {

// actor의 루트에 call을 부른다. 루트가 없으면 NotFound다.
template <class Call>
auto WithRoot(World& world, ObjectHandle actor, const Call& call) noexcept {
    const auto root =
        world.With<Actor>(actor, [](const Actor& value) noexcept { return value.RootComponent(); });
    return world.With<SceneComponent>(root ? root.Value() : ObjectHandle{}, call);
}

// 회전은 그대로 두고 막는 것도 보지 않는다.
Result<void> Place(World& world, ObjectHandle actor, const Vec3d& location) noexcept {
    return WithRoot(world, actor, [&](SceneComponent& root) noexcept {
        return root.SetWorldLocationAndRotation(location, root.WorldQuaternion());
    });
}

Result<bool> Land(World& world, ObjectHandle actor, const Vec3d& location) noexcept {
    const auto rotation = WithRoot(
        world, actor, [](const SceneComponent& root) noexcept { return root.WorldQuaternion(); });
    if (!rotation) {
        return Result<bool>::Failure(rotation.Error());
    }

    return world.With<Actor>(
        actor, [&](Actor& value) noexcept { return value.TeleportTo(location, rotation.Value()); });
}

} // namespace

MoveToLocationTask::MoveToLocationTask(Allocator& allocator, Callback&& function,
                                       const Options& options) noexcept
    : AbilityTask(allocator), callback_(Move(function)), options_(options), curves_(allocator) {
}

Result<void> MoveToLocationTask::Prepare() noexcept {
    const usize curveCount = options_.curves.Size();
    if (!options_.location.IsFinite() || !math::IsFinite(options_.seconds) ||
        options_.seconds < 0.0 || curveCount == 2 || curveCount > AxisCurveCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    options_.seconds = math::Max(options_.seconds, static_cast<double>(AbilityMinimumSeconds));
    if (auto reserved = curves_.TryReserve(curveCount); !reserved) {
        return reserved;
    }

    for (const TangentCurve& curve : options_.curves) {
        TangentCurve copy(TaskAllocator());
        if (auto copied = copy.TryCopyFrom(curve); !copied) {
            return copied;
        }

        if (auto added = curves_.TryPushBack(Move(copy)); !added) {
            return added;
        }
    }

    options_.curves = {};
    const AbilitySystemComponent& abilities = *AbilitySystem();
    avatar_ = abilities.AvatarActor();
    const auto start =
        WithRoot(abilities.GetWorld(), avatar_,
                 [](const SceneComponent& root) noexcept { return root.WorldLocation(); });
    if (!start) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    start_ = start.Value();
    startTime_ = Now();
    return SetTimer(0.0);
}

void MoveToLocationTask::Activate() noexcept {
    AbilityTask::Activate();
    // 다음 프레임의 이동이 끼어들지 않게 한다.
    holdsMovement_ = true;
    World& world = GetWorld();
    detail::ChangeMovementMode(world, detail::CharacterMovementOf(world, avatar_),
                               MovementMode::Custom);
}

void MoveToLocationTask::OnTimer() noexcept {
    if (AvatarActor() != avatar_) {
        Finish(false);
        return;
    }

    // 게임이 그 사이에 바꿨으면 되돌린다. 들은 쪽이 능력을 끝낼 수 있다.
    World& world = GetWorld();
    detail::ChangeMovementMode(world, detail::CharacterMovementOf(world, avatar_),
                               MovementMode::Custom);
    if (IsFinished()) {
        return;
    }

    const double fraction = (world.Clock().GameTimeSeconds() - startTime_) / options_.seconds;
    if (fraction >= 1.0) {
        const auto landed = Land(world, avatar_, options_.location);
        Finish(landed && landed.Value());
        return;
    }

    if (!Place(world, avatar_, LocationAt(fraction))) {
        Finish(false);
        return;
    }

    // 옮기며 겹친 것을 들은 쪽이 능력을 끝낼 수 있다.
    if (!IsFinished()) {
        (void)SetTimer(0.0);
    }
}

Vec3d MoveToLocationTask::LocationAt(double fraction) const noexcept {
    const auto moved = [&](usize axis) noexcept -> double {
        if (curves_.IsEmpty()) {
            return fraction;
        }

        const TangentCurve& curve = curves_[curves_.Size() == 1 ? 0 : axis];
        const auto time = static_cast<float>(fraction);
        return static_cast<double>(curve.Evaluate(time));
    };
    const Vec3d way = options_.location - start_;
    return start_ + Vec3d(way.x * moved(0), way.y * moved(1), way.z * moved(2));
}

void MoveToLocationTask::Finish(bool arrived) noexcept {
    // 함수가 정한 이동 모드를 건드리지 않게 먼저 돌려놓는다.
    ReleaseMovement(GetWorld());
    (void)Notify([&]() noexcept { callback_(arrived); });
    EndTask();
}

void MoveToLocationTask::OnDestroy(bool ownerFinished) noexcept {
    World& world = GetWorld();
    AbilityTask::OnDestroy(ownerFinished);
    ReleaseMovement(world);
}

void MoveToLocationTask::ReleaseMovement(World& world) noexcept {
    if (holdsMovement_) {
        holdsMovement_ = false;
        // 바닥에 있으면 다음 이동이 걷기로 바꾼다.
        detail::ChangeMovementMode(world, detail::CharacterMovementOf(world, avatar_),
                                   MovementMode::Falling, MovementMode::Custom);
    }
}

} // namespace rocks
