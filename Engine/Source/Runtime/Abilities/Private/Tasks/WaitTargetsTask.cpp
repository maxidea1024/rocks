#include "../AbilitySystemAccess.h"
#include "../AbilitySystemState.h"
#include "../AttributeSolver.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/AbilityTargetActor.generated.h>
#include <Abilities/Tasks/WaitTargetsTask.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <World/Actor.generated.h>
#include <World/World.h>

namespace rocks {

WaitTargetsTask::WaitTargetsTask(Allocator& allocator, Callback&& function, const Options& options,
                                 const Preparation& preparation) noexcept
    : AbilityTask(allocator), callback_(Move(function)), options_(options),
      preparation_(preparation) {
}

WaitTargetsTask::~WaitTargetsTask() noexcept {
    // 시작하지 못하면 OnDestroy가 오지 않는다.
    if (spawnWorld_ != nullptr) {
        DropActor(*spawnWorld_);
    }
}

Result<void> WaitTargetsTask::Prepare() noexcept {
    const Preparation preparation = preparation_;
    preparation_ = {};
    if (options_.type.IsNull() == options_.actor.IsNull() || !math::IsFinite(options_.seconds) ||
        options_.seconds < 0.0 || (options_.confirm == TargetConfirm::Instant && !options_.once)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const AbilitySystemComponent& abilities = *AbilitySystem();
    World& world = abilities.GetWorld();
    avatar_ = abilities.AvatarActor();
    system_ = abilities.Handle();
    if (!world.GetActorState(avatar_) || world.IsPendingDestroy(avatar_)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 정하지 않았어도 때를 얻어 둔다. 조준 Actor가 사라졌을 때 쓴다.
    if (auto timed = SetTimer(options_.seconds); !timed) {
        return timed;
    }

    if (options_.seconds == 0.0) {
        ClearTimer();
    }

    if (auto watched = WatchAnswers(); !watched) {
        return watched;
    }

    // Actor의 게임 코드를 부르므로 마지막이다.
    return options_.type.IsNull() ? TakeActor(world) : SpawnActor(world, preparation);
}

Result<void> WaitTargetsTask::WatchAnswers() noexcept {
    auto function = Function<void(const ConfirmAnswer&)>::TryCreate(
        TaskAllocator(), [this](const ConfirmAnswer& answer) noexcept {
            if (answer == ConfirmAnswer::Confirmed) {
                Submit();
            } else {
                Cancel();
            }
        });
    if (!function) {
        return Result<void>::Failure(function.Error());
    }

    // 도는 능력의 컴포넌트는 World에 있다.
    auto watch = detail::AbilitySystemAccess::State(*AbilitySystem())
                     ->ConfirmWatches()
                     .Add(options_.confirm != TargetConfirm::Ask, Move(function.Value()));
    if (!watch) {
        return Result<void>::Failure(watch.Error());
    }

    watch_ = Move(watch.Value());
    return Result<void>::Success();
}

Result<void> WaitTargetsTask::TakeActor(World& world) noexcept {
    const auto state = world.GetActorState(options_.actor);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    if (state.Value() == ActorState::Constructed) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (state.Value() == ActorState::PendingDestroy) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    actor_ = options_.actor;
    return world.With<AbilityTargetActor>(
        actor_, [](const AbilityTargetActor& actor) noexcept -> Result<void> {
            return actor.IsTargeting() ? Result<void>::Failure(ErrorCode::Busy)
                                       : actor.CheckSettings();
        });
}

Result<void> WaitTargetsTask::SpawnActor(World& world, const Preparation& preparation) noexcept {
    if (const auto found = options_.type.Resolve(world.Objects().Types()); !found) {
        return Result<void>::Failure(found.Error());
    }

    const auto place = world.With<Actor>(
        avatar_, [](const Actor& avatar) noexcept { return avatar.ActorLocation(); });
    SpawnParams params = SpawnParams::At(
        Transform(Quatd::Identity(), place ? place.Value() : Vec3d::Zero(), Vec3d::One()));
    // 떠나는 Actor는 소유자가 되지 못한다.
    const ObjectHandle owner = AbilitySystem()->OwnerActor();
    params.owner = world.IsPendingDestroy(owner) ? ObjectHandle{} : owner;
    params.instigator = avatar_;
    const auto actor = world.SpawnActorDeferred(options_.type.Id(), params);
    if (!actor) {
        return Result<void>::Failure(actor.Error());
    }

    // 여기부터 실패하면 소멸자가 없앤다.
    actor_ = actor.Value();
    spawnWorld_ = &world;
    if (preparation.call != nullptr) {
        if (auto prepared = preparation.call(preparation.target, actor_); !prepared) {
            return prepared;
        }
    }

    if (auto finished = world.FinishSpawning(actor_); !finished) {
        return finished;
    }

    return world.With<AbilityTargetActor>(
        actor_, [](const AbilityTargetActor& actor) noexcept { return actor.CheckSettings(); });
}

void WaitTargetsTask::Activate() noexcept {
    AbilityTask::Activate();
    World& world = GetWorld();
    // 만드는 동안 스스로 다른 조준을 시작했을 수 있다.
    const auto taken = world.With<AbilityTargetActor>(
        actor_, [](const AbilityTargetActor& actor) noexcept { return actor.IsTargeting(); });
    if (taken && taken.Value()) {
        Log::Error(LogAbilities,
                   "The target actor of actor {Avatar} already targets for another task",
                   world.GetEntityId(avatar_));
        Finish(TargetAnswer::Cancelled);
        return;
    }

    targeting_ = true;
    const auto started = world.With<AbilityTargetActor>(
        actor_, [&](AbilityTargetActor& actor) noexcept { actor.StartTargeting(*this); });
    if (!started) {
        // 만드는 동안 스스로 사라졌다.
        LoseActor();
        return;
    }

    if (options_.confirm == TargetConfirm::Instant && targeting_) {
        Submit();
        if (!answered_) {
            Finish(TargetAnswer::Cancelled);
        }
    }
}

void WaitTargetsTask::OnTimer() noexcept {
    Finish(actor_.IsNull() ? TargetAnswer::Cancelled : TargetAnswer::TimedOut);
}

void WaitTargetsTask::OnDestroy(bool ownerFinished) noexcept {
    World& world = GetWorld();
    AbilityTask::OnDestroy(ownerFinished);
    answered_ = true;
    watch_.Reset();
    StopTargeting(world);
    DropActor(world);
}

// --- AbilityTargetActor가 부르는 함수 ---

bool WaitTargetsTask::KeepAiming() noexcept {
    const SharedPtr<GameplayTask> hold = SharedFromThis();
    if (AvatarActor() != avatar_) {
        Finish(TargetAnswer::Cancelled);
    }

    return targeting_;
}

void WaitTargetsTask::Submit() noexcept {
    // 계산 안에서는 답을 들을 함수를 부르지 못한다.
    if (!targeting_ || choosing_ || detail::AttributeSolver::IsSolving()) {
        return;
    }

    const SharedPtr<GameplayTask> hold = SharedFromThis();
    if (!KeepAiming()) {
        return;
    }

    choosing_ = true;
    World& world = GetWorld();
    AbilityTargetData targets(world);
    const auto chosen = world.With<AbilityTargetActor>(
        actor_, [&](AbilityTargetActor& actor) noexcept { return actor.Choose(targets); });
    // 고르는 재정의가 조준이나 능력을 끝낼 수 있다.
    if (targeting_ && !chosen) {
        Log::Error(LogAbilities, "Targets for actor {Avatar} could not be chosen: {Error}",
                   world.GetEntityId(avatar_), ErrorCodeName(chosen.Error()));
        Finish(TargetAnswer::Cancelled);
    } else if (targeting_ && chosen.Value()) {
        if (options_.once) {
            Finish(TargetAnswer::Chosen, &targets);
        } else {
            (void)Notify([&]() noexcept { callback_(TargetAnswer::Chosen, targets); });
        }
    }

    choosing_ = false;
}

void WaitTargetsTask::Cancel() noexcept {
    if (targeting_ && !detail::AttributeSolver::IsSolving()) {
        Finish(TargetAnswer::Cancelled);
    }
}

void WaitTargetsTask::LoseActor() noexcept {
    actor_ = {};
    spawnWorld_ = nullptr;
    targeting_ = false;
    // Prepare가 때를 얻어 두어 실패하지 않는다.
    if (!answered_) {
        (void)SetTimer(0.0);
    }
}

void WaitTargetsTask::Finish(TargetAnswer answer, const AbilityTargetData* targets) noexcept {
    if (answered_) {
        return;
    }

    const SharedPtr<GameplayTask> hold = SharedFromThis();
    answered_ = true;
    watch_.Reset();
    ClearTimer();
    World& world = GetWorld();
    StopTargeting(world);
    (void)Notify([&]() noexcept {
        const AbilityTargetData none(world);
        callback_(answer, targets != nullptr ? *targets : none);
    });
    EndTask();
}

void WaitTargetsTask::StopTargeting(World& world) noexcept {
    if (targeting_) {
        targeting_ = false;
        (void)world.With<AbilityTargetActor>(
            actor_, [](AbilityTargetActor& actor) noexcept { actor.StopTargeting(); });
    }
}

void WaitTargetsTask::DropActor(World& world) noexcept {
    if (spawnWorld_ != nullptr) {
        spawnWorld_ = nullptr;
        (void)world.DestroyActor(actor_);
    }

    actor_ = {};
}

} // namespace rocks
