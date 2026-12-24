#include "AbilityGrant.h"
#include "AbilityInstance.h"
#include "AbilityList.h"
#include "AbilitySystemState.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/Ability.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/FindAbilitySystem.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <GameplayTasks/GameplayTask.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks {

namespace {

using Payment = detail::AbilityList::Payment;

// 낸 것이면 참이다. failure가 있으면 까닭을 적는다.
bool Tell(AbilityFailure result, AbilityFailure* failure) noexcept {
    if (failure != nullptr) {
        *failure = result;
    }

    return result == AbilityFailure::None;
}

} // namespace

Ability::Ability(Allocator&) noexcept {
}

Ability::~Ability() noexcept {
}

bool Ability::CanActivate(const AbilityActivationContext& context,
                          AbilityActivationReasons& reasons) const noexcept {
    (void)context;
    (void)reasons;
    return true;
}

Result<void> Ability::PrepareCost(AbilityEffectSpec& cost) const noexcept {
    (void)cost;
    return Result<void>::Success();
}

Result<void> Ability::PrepareCooldown(AbilityEffectSpec& cooldown) const noexcept {
    (void)cooldown;
    return Result<void>::Success();
}

bool Ability::CanPayExtraCost() const noexcept {
    return true;
}

void Ability::PayExtraCost() noexcept {
}

void Ability::OnEnd(bool cancelled) noexcept {
    (void)cancelled;
}

void Ability::OnGranted() noexcept {
}

void Ability::OnRemoved() noexcept {
}

void Ability::OnAvatarSet() noexcept {
}

void Ability::OnInputPressed() noexcept {
}

void Ability::OnInputReleased() noexcept {
}

Result<void> Ability::End() noexcept {
    return instance_ != nullptr ? instance_->list.End(*instance_, false)
                                : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> Ability::Cancel() noexcept {
    return instance_ != nullptr ? instance_->list.End(*instance_, true)
                                : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> Ability::SetCancelable(bool cancelable) noexcept {
    return instance_ != nullptr ? instance_->list.SetCancelable(*instance_, cancelable)
                                : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> Ability::SetBlocking(bool blocking) noexcept {
    return instance_ != nullptr ? instance_->list.SetBlocking(*instance_, blocking)
                                : Result<void>::Failure(ErrorCode::NotReady);
}

bool Ability::Commit(AbilityFailure* failure) noexcept {
    return Tell(instance_ != nullptr ? instance_->list.Commit(*instance_, Payment::CostAndCooldown)
                                     : AbilityFailure::Rejected,
                failure);
}

bool Ability::CommitCost(AbilityFailure* failure) noexcept {
    return Tell(instance_ != nullptr ? instance_->list.Commit(*instance_, Payment::Cost)
                                     : AbilityFailure::Rejected,
                failure);
}

bool Ability::CommitCooldown(AbilityFailure* failure) noexcept {
    return Tell(instance_ != nullptr ? instance_->list.Commit(*instance_, Payment::Cooldown)
                                     : AbilityFailure::Rejected,
                failure);
}

Result<AbilityEffectSpec> Ability::MakeEffectSpec(Name effect) noexcept {
    return instance_ != nullptr ? instance_->list.MakeSpec(*instance_, effect)
                                : Result<AbilityEffectSpec>::Failure(ErrorCode::NotReady);
}

Result<AbilityEffectApplied> Ability::ApplyEffect(Name effect) noexcept {
    const auto spec = MakeEffectSpec(effect);
    return spec ? AbilitySystem()->ApplyEffect(spec.Value())
                : Result<AbilityEffectApplied>::Failure(spec.Error());
}

Result<AbilityEffectApplied> Ability::ApplyEffectTo(ObjectHandle target, Name effect) noexcept {
    using Applied = Result<AbilityEffectApplied>;
    const auto spec = MakeEffectSpec(effect);
    if (!spec) {
        return Applied::Failure(spec.Error());
    }

    AbilitySystemComponent& abilities = *AbilitySystem();
    const ObjectHandle found = FindAbilitySystem(abilities.GetWorld(), target);
    return found.IsNull() ? Applied::Failure(ErrorCode::NotFound)
                          : abilities.ApplyEffectTo(found, spec.Value());
}

Result<ObjectHandle> Ability::SpawnActorThrough(ClassRef<Actor> type, const Transform& at,
                                                void* target, PrepareActor prepare) noexcept {
    using Spawned = Result<ObjectHandle>;
    if (instance_ == nullptr) {
        return Spawned::Failure(ErrorCode::NotReady);
    }

    if (auto usable = instance_->list.CheckSpawn(*instance_); !usable) {
        return Spawned::Failure(usable.Error());
    }

    World& world = AbilitySystem()->GetWorld();
    if (const auto found = type.Resolve(world.Objects().Types()); !found) {
        return Spawned::Failure(found.Error());
    }

    SpawnParams params = SpawnParams::At(at);
    // 떠나는 Actor는 소유자가 되지 못한다. 죽으며 끝나는 능력도 OnEnd에서 만들 수 있어야 한다.
    const auto staying = [&](ObjectHandle linked) noexcept {
        return world.IsPendingDestroy(linked) ? ObjectHandle{} : linked;
    };
    params.owner = staying(OwnerActor());
    params.instigator = staying(AvatarActor());
    auto actor = world.SpawnActorDeferred(type.Id(), params);
    if (!actor) {
        return actor;
    }

    if (prepare != nullptr) {
        if (auto prepared = prepare(target, actor.Value()); !prepared) {
            (void)world.DestroyActor(actor.Value());
            return Spawned::Failure(prepared.Error());
        }
    }

    // 여기부터는 게임 코드가 이 객체를 뺐을 수 있다.
    if (auto finished = world.FinishSpawning(actor.Value()); !finished) {
        return Spawned::Failure(finished.Error());
    }

    return actor;
}

Optional<AbilityCooldownTime> Ability::CooldownRemaining() const noexcept {
    return instance_ != nullptr ? instance_->list.CooldownRemaining(*instance_->grant)
                                : Optional<AbilityCooldownTime>{};
}

bool Ability::IsActive() const noexcept {
    return instance_ != nullptr && instance_->IsActive();
}

bool Ability::IsInputHeld() const noexcept {
    return instance_ != nullptr && instance_->grant->inputPressed;
}

AbilitySystemComponent* Ability::AbilitySystem() const noexcept {
    return instance_ != nullptr ? &instance_->list.Owner().Component() : nullptr;
}

Result<uint32> Ability::EndState(Name state) noexcept {
    return state.IsNone()         ? Result<uint32>::Failure(ErrorCode::InvalidArgument)
           : instance_ != nullptr ? instance_->list.EndStates(*instance_, state)
                                  : Result<uint32>::Failure(ErrorCode::NotReady);
}

Result<uint32> Ability::EndAllStates() noexcept {
    return instance_ != nullptr ? instance_->list.EndStates(*instance_, Name{})
                                : Result<uint32>::Failure(ErrorCode::NotReady);
}

AbilityHandle Ability::GrantHandle() const noexcept {
    return instance_ != nullptr ? AbilityHandle{AbilitySystem()->Handle(), instance_->grant->serial}
                                : AbilityHandle{};
}

ObjectHandle Ability::OwnerActor() const noexcept {
    return instance_ != nullptr ? AbilitySystem()->OwnerActor() : ObjectHandle{};
}

ObjectHandle Ability::AvatarActor() const noexcept {
    return instance_ != nullptr ? AbilitySystem()->AvatarActor() : ObjectHandle{};
}

float Ability::Level() const noexcept {
    return instance_ != nullptr ? instance_->grant->level : 0.0f;
}

ObjectHandle Ability::SourceObject() const noexcept {
    return instance_ != nullptr ? instance_->grant->sourceObject : ObjectHandle{};
}

const AbilityDefinitionTemplate* Ability::Definition() const noexcept {
    return instance_ != nullptr ? &instance_->grant->Definition() : nullptr;
}

ObjectHandle Ability::GameplayTasksComponentFor(const GameplayTask& task) const noexcept {
    return instance_ != nullptr && detail::AbilityList::HasTask(*instance_, task)
               ? AbilitySystem()->Handle()
               : ObjectHandle{};
}

ObjectHandle Ability::GameplayTaskOwnerActor(const GameplayTask* task) const noexcept {
    (void)task;
    return OwnerActor();
}

ObjectHandle Ability::GameplayTaskAvatarActor(const GameplayTask* task) const noexcept {
    (void)task;
    return AvatarActor();
}

void Ability::OnGameplayTaskInitialized(GameplayTask& task) noexcept {
    if (instance_ != nullptr) {
        detail::AbilityList::AddTask(*instance_, task);
    } else {
        Log::Error(LogAbilities, "An ability that was removed can't own {Task}, which ends at once",
                   task.DebugName());
    }
}

void Ability::OnGameplayTaskDeactivated(GameplayTask& task) noexcept {
    // 멈춘 것은 다시 이어질 수 있다.
    if (instance_ != nullptr && task.IsFinished()) {
        detail::AbilityList::RemoveTask(*instance_, task);
    }
}

} // namespace rocks
