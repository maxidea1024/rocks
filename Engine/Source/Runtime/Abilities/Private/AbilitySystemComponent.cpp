#include "AbilitySystemAccess.h"
#include "AbilitySystemState.h"
#include "EffectSpecAccess.h"
#include "EffectSpecState.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilitySystemComponent.generated.h>
#include <Abilities/AttributeSet.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <World/World.h>

namespace rocks {

detail::AbilitySystemState*
detail::AbilitySystemAccess::State(AbilitySystemComponent& component) noexcept {
    return component.state_.Get();
}

AbilitySystemComponent::AbilitySystemComponent(Allocator& allocator) noexcept
    : GameplayTasksComponent(allocator), attributeSets_(allocator), attributeSetObjects_(allocator),
      allocator_(&allocator) {
}

AbilitySystemComponent::~AbilitySystemComponent() noexcept = default;

// --- 수명 ---

Result<void> AbilitySystemComponent::OnRegister() noexcept {
    if (auto registered = GameplayTasksComponent::OnRegister(); !registered) {
        return registered;
    }

    auto state = SharedPtr<detail::AbilitySystemState>::TryMake(*allocator_, *this,
                                                                GetWorld().Tags(), *allocator_);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    state_ = Move(state.Value());
    return Result<void>::Success();
}

Result<void> AbilitySystemComponent::OnAwake() noexcept {
    if (auto awake = GameplayTasksComponent::OnAwake(); !awake) {
        return awake;
    }

    // 묶음 하나가 잘못되어도 나머지는 쓴다. 까닭은 Error로 남긴다.
    for (const AttributeSetEntry& entry : attributeSets_) {
        auto added = state_->Attributes().AddSet(entry.set.Id(), entry.initial.View());
        if (!added) {
            Log::Error(
                LogAbilities,
                "The ability system of actor {Owner} could not create attribute set {Set}: {Error}",
                GetWorld().GetEntityId(GetOwner()), entry.set.Id(), ErrorCodeName(added.Error()));
        }
    }

    return Result<void>::Success();
}

void AbilitySystemComponent::OnUnregister() noexcept {
    // 도는 task가 끝나며 수치와 태그를 볼 수 있으므로 task를 먼저 끝낸다.
    GameplayTasksComponent::OnUnregister();
    if (state_) {
        const SharedPtr<detail::AbilitySystemState> state = Move(state_);
        state->Close();
    }

    ownerActor_ = {};
    avatarActor_ = {};
}

uint32 AbilitySystemComponent::RemapRegenerationHandles(ActorRegenerationRemap remap,
                                                        void* user) noexcept {
    const uint32 changed = RemapRegenerationHandle(ownerActor_, remap, user) +
                           RemapRegenerationHandle(avatarActor_, remap, user);
    return changed + GameplayTasksComponent::RemapRegenerationHandles(remap, user);
}

// --- Actor ---

void AbilitySystemComponent::SetActors(ObjectHandle owner, ObjectHandle avatar) noexcept {
    ownerActor_ = owner;
    avatarActor_ = avatar;
}

ObjectHandle AbilitySystemComponent::LiveActor(ObjectHandle actor) const noexcept {
    if (actor.IsNull()) {
        return GetOwner();
    }

    World& world = GetWorld();
    return world.Resolve<Object>(actor).IsOk() && !world.IsPendingDestroy(actor) ? actor
                                                                                 : ObjectHandle{};
}

ObjectHandle AbilitySystemComponent::OwnerActor() const noexcept {
    return LiveActor(ownerActor_);
}

ObjectHandle AbilitySystemComponent::AvatarActor() const noexcept {
    return LiveActor(avatarActor_);
}

// --- 수치 묶음 ---

Result<ObjectHandle> AbilitySystemComponent::AddAttributeSet(TypeId type) noexcept {
    return state_ ? state_->Attributes().AddSet(type, {})
                  : Result<ObjectHandle>::Failure(ErrorCode::NotReady);
}

Result<void> AbilitySystemComponent::RemoveAttributeSet(TypeId type) noexcept {
    return state_ ? state_->Attributes().RemoveSet(type)
                  : Result<void>::Failure(ErrorCode::NotReady);
}

ObjectHandle AbilitySystemComponent::FindAttributeSet(TypeId type) const noexcept {
    return state_ ? state_->Attributes().FindSet(type) : ObjectHandle{};
}

// --- 수치 ---

Optional<AttributeValue>
AbilitySystemComponent::Attribute(const AttributeKey& attribute) const noexcept {
    const detail::AttributeNode* const node =
        state_ ? state_->Attributes().Find(attribute) : nullptr;
    if (node == nullptr) {
        return {};
    }

    return node->value;
}

Result<void> AbilitySystemComponent::SetAttributeBase(const AttributeKey& attribute,
                                                      float value) noexcept {
    return state_ ? state_->Attributes().SetBase(attribute, value)
                  : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> AbilitySystemComponent::ApplyToAttribute(const AttributeKey& attribute, AttributeOp op,
                                                      float magnitude) noexcept {
    return state_ ? state_->Attributes().Apply(attribute, op, magnitude)
                  : Result<void>::Failure(ErrorCode::NotReady);
}

Result<AbilityWatchHandle>
AbilitySystemComponent::WatchAttribute(const AttributeKey& attribute,
                                       AttributeWatcher&& function) noexcept {
    if (!state_) {
        return Result<AbilityWatchHandle>::Failure(ErrorCode::NotReady);
    }

    if (!attribute.IsValid()) {
        return Result<AbilityWatchHandle>::Failure(ErrorCode::InvalidArgument);
    }

    return state_->AttributeWatches().Add(attribute, Move(function));
}

// --- 태그 ---

Result<void> AbilitySystemComponent::CheckTagUse(tags::TagId tag) const noexcept {
    if (!state_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const detail::TagCountMap* const counts = state_->Tags();
    if (counts == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return counts->Dictionary().Contains(tag) ? Result<void>::Success()
                                              : Result<void>::Failure(ErrorCode::InvalidArgument);
}

const tags::TagIdSet* AbilitySystemComponent::OwnedTags() const noexcept {
    const detail::TagCountMap* const counts = state_ ? state_->Tags() : nullptr;
    return counts != nullptr ? &counts->Owned() : nullptr;
}

Result<void> AbilitySystemComponent::AddLooseTag(tags::TagId tag, uint32 count) noexcept {
    if (auto checked = CheckTagUse(tag); !checked) {
        return checked;
    }

    if (auto added = state_->Tags()->TryAdd(tag, detail::TagGrant::Loose, count); !added) {
        return added;
    }

    state_->Flush();
    return Result<void>::Success();
}

Result<void> AbilitySystemComponent::RemoveLooseTag(tags::TagId tag, uint32 count) noexcept {
    if (auto checked = CheckTagUse(tag); !checked) {
        return checked;
    }

    detail::TagCountMap& counts = *state_->Tags();
    const uint32 removed = counts.Remove(tag, detail::TagGrant::Loose, count);
    if (removed < count) {
        Log::Warning(
            LogAbilities,
            "The ability system of actor {Owner} was asked to remove the loose tag {Tag} {Count} "
            "times, but it was added {Added} times",
            GetWorld().GetEntityId(GetOwner()), counts.Dictionary().Name(tag), count, removed);
    }

    state_->Flush();
    return Result<void>::Success();
}

uint32 AbilitySystemComponent::TagCount(tags::TagId tag) const noexcept {
    return CheckTagUse(tag) ? state_->Tags()->Count(tag) : 0;
}

Result<AbilityWatchHandle> AbilitySystemComponent::WatchTag(tags::TagId tag, TagWatchKind kind,
                                                            TagWatcher&& function) noexcept {
    if (auto checked = CheckTagUse(tag); !checked) {
        return Result<AbilityWatchHandle>::Failure(checked.Error());
    }

    return state_->TagWatches().Add(detail::TagWatchKey{tag, kind}, Move(function));
}

// --- 효과 ---

AbilityEffectContext AbilitySystemComponent::MakeEffectContext() const noexcept {
    AbilityEffectContext context;
    context.instigator = OwnerActor();
    context.causer = AvatarActor();
    context.sourceComponent = Handle();
    return context;
}

Result<AbilityEffectSpec>
AbilitySystemComponent::MakeEffectSpec(const SharedPtr<const AbilityTemplateSet>& effects,
                                       uint32 effect, float level,
                                       AbilityEffectContext&& context) noexcept {
    using Made = Result<AbilityEffectSpec>;
    if (!state_) {
        return Made::Failure(ErrorCode::NotReady);
    }

    if (!effects || effect >= effects->Effects().Size() || !math::IsFinite(level)) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    // 태그의 번호는 사전마다 다르다.
    const detail::TagCountMap* const tags = state_->Tags();
    if (tags != nullptr && &tags->Dictionary() != &effects->Dictionary()) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    auto spec = UniquePtr<detail::EffectSpecState>::TryMake(*allocator_, effects, effect, level,
                                                            Move(context), *allocator_);
    if (!spec) {
        return Made::Failure(spec.Error());
    }

    if (auto captured = spec.Value()->CaptureSource(*state_); !captured) {
        return Made::Failure(captured.Error());
    }

    return Made::Success(detail::EffectSpecAccess::Make(Move(spec.Value()), *allocator_));
}

} // namespace rocks
