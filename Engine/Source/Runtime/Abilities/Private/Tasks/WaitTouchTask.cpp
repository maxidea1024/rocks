#include "../AbilityTargetSieve.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/Tasks/WaitTouchTask.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/World.h>

namespace rocks {

namespace {

// actor에서 닿음을 들을 컴포넌트다. 없으면 null이다.
ObjectHandle FindTouchComponent(World& world, ObjectHandle actor) noexcept {
    const auto root =
        world.With<Actor>(actor, [](const Actor& value) noexcept { return value.RootComponent(); });
    if (!root) {
        return {};
    }

    const bool usable =
        !root.Value().IsNull() &&
        world.With<PrimitiveComponent>(root.Value(), [](PrimitiveComponent&) noexcept {}).IsOk();
    return usable ? root.Value() : world.FindComponent<PrimitiveComponent>(actor);
}

// 상대가 sweep해 온 hit를 이쪽에서 본 것으로 바꾼다. 법선은 물리가 이미 뒤집었다. 상대의 body와
// 어느 삼각형인지, 물리 재질은 모른다.
void TurnAround(HitResult& hit) noexcept {
    const int32 item = hit.item;
    const Name boneName = hit.boneName;
    hit.item = hit.myItem;
    hit.boneName = hit.myBoneName;
    hit.myItem = item;
    hit.myBoneName = boneName;
    hit.faceIndex = NoHitFaceIndex;
    hit.body = {};
    hit.triangleWeights = Vec3::Zero();
    hit.elementIndex = 0;
    hit.physicalMaterial = {};
    hit.surfaceType = 0;
    hit.friction = 0.0;
    hit.restitution = 0.0;
}

} // namespace

WaitTouchTask::WaitTouchTask(Allocator& allocator, Callback&& function,
                             const Options& options) noexcept
    : AbilityTask(allocator), callback_(Move(function)), options_(options) {
}

WaitTouchTask::~WaitTouchTask() noexcept = default;

Result<void> WaitTouchTask::Prepare() noexcept {
    const AbilitySystemComponent& abilities = *AbilitySystem();
    World& world = abilities.GetWorld();
    const ObjectHandle avatar = abilities.AvatarActor();
    const ObjectHandle component =
        options_.component.IsNull() ? FindTouchComponent(world, avatar) : options_.component;
    if (component.IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto sieve = SharedPtr<detail::AbilityTargetSieve>::TryMake(
        TaskAllocator(), world, options_.filter, avatar, TaskAllocator());
    if (!sieve) {
        return Result<void>::Failure(sieve.Error());
    }

    sieve_ = Move(sieve.Value());
    if (auto usable = sieve_->Check(); !usable) {
        return usable;
    }

    const auto subscription = world.With<PrimitiveComponent>(
        component, [this](PrimitiveComponent& value) noexcept { return Subscribe(value); });
    if (!subscription) {
        return Result<void>::Failure(subscription.Error());
    }

    component_ = component;
    subscription_ = subscription.Value();
    return Result<void>::Success();
}

Result<DelegateHandle> WaitTouchTask::Subscribe(PrimitiveComponent& component) noexcept {
    using Self = WeakObjectRef<PrimitiveComponent>;
    using Other = WeakObjectRef<Actor>;

    // 시작하지 못한 task의 등록은 컴포넌트가 사라질 때까지 남는다.
    const WeakPtr<GameplayTask> weak(SharedFromThis());
    switch (options_.when) {
    case When::OverlapBegan:
        return component.componentOverlapBegan.TryAddLambda(
            [this, weak](Self, Other actor, Self other, bool swept, const HitResult& hit) noexcept {
                if (const SharedPtr<GameplayTask> hold = weak.Lock()) {
                    OnTouch(actor.Handle(), other.Handle(), swept ? &hit : nullptr);
                }
            });
    case When::OverlapEnded:
        return component.componentOverlapEnded.TryAddLambda(
            [this, weak](Self, Other actor, Self other) noexcept {
                if (const SharedPtr<GameplayTask> hold = weak.Lock()) {
                    OnTouch(actor.Handle(), other.Handle(), nullptr);
                }
            });
    case When::Hit:
        break;
    }

    return component.componentHit.TryAddLambda(
        [this, weak](Self, Other actor, Self other, Vec3d, const HitResult& hit) noexcept {
            if (const SharedPtr<GameplayTask> hold = weak.Lock()) {
                OnTouch(actor.Handle(), other.Handle(), &hit);
            }
        });
}

Vec3d WaitTouchTask::LocationOf(World& world, ObjectHandle other) const noexcept {
    const auto read = [](const PrimitiveComponent& value) noexcept {
        return value.WorldLocation();
    };
    if (const auto place = world.With<PrimitiveComponent>(other, read)) {
        return place.Value();
    }

    const auto own = world.With<PrimitiveComponent>(component_, read);
    return own ? own.Value() : Vec3d::Zero();
}

void WaitTouchTask::OnTouch(ObjectHandle actor, ObjectHandle component,
                            const HitResult* hit) noexcept {
    if (IsFinished() || closed_) {
        return;
    }

    // 몸이 사라지며 끝난 겹침은 상대가 나간 것이 아니다.
    World& world = GetWorld();
    if (world.IsPendingDestroy(component_)) {
        return;
    }

    const auto keeps = sieve_->Keeps(actor, options_.when == When::OverlapEnded);
    if (!keeps) {
        // 기억하지 못해 다음에 또 알릴 수 있다. 닿은 것을 놓치지는 않는다.
        Log::Error(LogAbilities, "{Task} could not remember an actor it was touched by: {Error}",
                   DebugName(), ErrorCodeName(keeps.Error()));
    } else if (!keeps.Value()) {
        return;
    }

    HitResult seen;
    if (hit == nullptr) {
        seen.location = LocationOf(world, component);
        seen.impactPoint = seen.location;
    } else {
        seen = *hit;
        if (seen.component == component_) {
            TurnAround(seen);
        }
    }

    seen.actor = actor;
    seen.component = component;
    closed_ = options_.once;
    const bool told = Notify([&]() noexcept { callback_(seen); });
    closed_ = closed_ && told;
    if (closed_) {
        EndTask();
    }
}

void WaitTouchTask::OnDestroy(bool ownerFinished) noexcept {
    World& world = GetWorld();
    AbilityTask::OnDestroy(ownerFinished);
    // 컴포넌트가 이미 사라졌으면 등록도 없다.
    (void)world.With<PrimitiveComponent>(
        component_, [this](PrimitiveComponent& value) noexcept { Unsubscribe(value); });
}

void WaitTouchTask::Unsubscribe(PrimitiveComponent& component) noexcept {
    // 등록의 번호는 이벤트마다 따로다.
    switch (options_.when) {
    case When::OverlapBegan:
        (void)component.componentOverlapBegan.Remove(subscription_);
        return;
    case When::OverlapEnded:
        (void)component.componentOverlapEnded.Remove(subscription_);
        return;
    case When::Hit:
        break;
    }

    (void)component.componentHit.Remove(subscription_);
}

} // namespace rocks
