#include "AbilityGrant.h"
#include "AbilityInstance.h"
#include "AbilityList.h"
#include "AbilitySystemState.h"

#include <Abilities/Ability.h>
#include <Abilities/AbilitySystemComponent.h>

namespace rocks {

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

void Ability::OnEnd(bool cancelled) noexcept {
    (void)cancelled;
}

void Ability::OnGranted() noexcept {
}

void Ability::OnRemoved() noexcept {
}

void Ability::OnAvatarSet() noexcept {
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

bool Ability::IsActive() const noexcept {
    return instance_ != nullptr && instance_->IsActive();
}

AbilitySystemComponent* Ability::AbilitySystem() const noexcept {
    return instance_ != nullptr ? &instance_->list.Owner().Component() : nullptr;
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

} // namespace rocks
