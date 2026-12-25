#include "AbilitySystemAccess.h"
#include "AbilitySystemState.h"
#include "AbilityWorldState.h"
#include "AttributeSolver.h"
#include "EffectSpecAccess.h"
#include "EffectSpecState.h"
#include "Save/AbilityStateRestorer.h"
#include "Save/AbilityStateSaver.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilityEffectIssue.h>
#include <Abilities/Ability.generated.h>
#include <Abilities/AbilityDefinition.generated.h>
#include <Abilities/AbilityInputMap.generated.h>
#include <Abilities/AbilitySystemComponent.generated.h>
#include <Abilities/AbilityWorldSubsystem.h>
#include <Abilities/AttributeSet.generated.h>
#include <Abilities/TagEffectTable.generated.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Gameplay/Components/InputComponent.generated.h>
#include <Gameplay/Components/InputComponent.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <World/World.h>

namespace rocks {

detail::AbilitySystemState*
detail::AbilitySystemAccess::State(AbilitySystemComponent& component) noexcept {
    return component.state_.Get();
}

SharedPtr<detail::AbilitySystemState>
detail::AbilitySystemAccess::StateOf(World& world, ObjectHandle component) noexcept {
    // 곧 파괴될 컴포넌트도 떠나기 전까지는 받는다.
    auto found = world.With<AbilitySystemComponent>(
        component, [](AbilitySystemComponent& abilities) noexcept { return abilities.state_; });
    return found ? Move(found.Value()) : SharedPtr<AbilitySystemState>{};
}

bool detail::AbilitySystemAccess::IsLeaving(const AbilitySystemComponent& component) noexcept {
    const World& world = component.GetWorld();
    return !component.IsRegistered() || world.IsDestroyRequested(component.Handle()) ||
           world.IsDestroyRequested(component.GetOwner());
}

AbilitySystemComponent::AbilitySystemComponent(Allocator& allocator) noexcept
    : GameplayTasksComponent(allocator), abilityGranted(allocator), abilityRemoved(allocator),
      abilityActivated(allocator), abilityCommitted(allocator), abilityEnded(allocator),
      abilityFailed(allocator), effectApplied(allocator), effectAppliedToTarget(allocator),
      effectUpdated(allocator), effectRemoved(allocator), attributeSets_(allocator),
      startingEffects_(allocator), tagEffects_(allocator), startingAbilities_(allocator),
      inputMap_(allocator), savedState_(allocator), attributeSetObjects_(allocator),
      abilityObjects_(allocator), allocator_(&allocator) {
}

AbilitySystemComponent::~AbilitySystemComponent() noexcept = default;

// --- 수명 ---

Result<void> AbilitySystemComponent::OnRegister() noexcept {
    if (auto registered = GameplayTasksComponent::OnRegister(); !registered) {
        return registered;
    }

    if (hasSavedState_ && !savesWithWorld_) {
        // 레벨을 고쳐 저장을 껐다. 받은 상태로 시작하면 끈 뜻과 다르다.
        DropSavedState();
    }

    // 편집 World처럼 Subsystem이 없으면 수치와 태그만 쓴다.
    auto* const subsystem = GetWorld().GetSubsystem<AbilityWorldSubsystem>();
    auto state = SharedPtr<detail::AbilitySystemState>::TryMake(
        *allocator_, *this, GetWorld().Tags(),
        subsystem != nullptr ? subsystem->State() : SharedPtr<detail::AbilityWorldState>{},
        *allocator_);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    // 다른 쪽이 정한 효과는 복제로 온다.
    const auto* const gameplay = GetWorld().GetSubsystem<GameplayWorldSubsystem>();
    if (subsystem != nullptr && (gameplay == nullptr || gameplay->HasAuthority())) {
        if (hasSavedState_) {
            auto lease = AbilityStateLease::Load(*subsystem, savedState_, *allocator_);
            if (!lease) {
                return Result<void>::Failure(lease.Error());
            }

            state.Value()->ReceivedLease().Emplace(Move(lease.Value()));
        } else {
            state.Value()->StartingAssets().Load(*this, *subsystem, startingEffects_,
                                                 startingAbilities_);
        }

        state.Value()->TagEffects().Load(*this, *subsystem, tagEffects_);
    }

    state_ = Move(state.Value());
    return Result<void>::Success();
}

bool AbilitySystemComponent::IsReadyToStart() const noexcept {
    return GameplayTasksComponent::IsReadyToStart() && (!state_ || state_->IsReadyToStart());
}

void AbilitySystemComponent::OnStart() noexcept {
    GameplayTasksComponent::OnStart();
    if (state_) {
        const SharedPtr<detail::AbilitySystemState> state = state_;
        // 처음 효과나 능력, 복구가 부른 게임 코드가 컴포넌트를 없앴으면 더 하지 않는다.
        if (state->ReceivedLease().HasValue() ? RestoreReceivedState(*state)
                                              : state->StartingAssets().Apply(*this)) {
            // 받은 능력이 모두 있는 뒤에 스스로 시작하는 능력을 시작한다.
            state->Abilities().Begin();
            state->TagEffects().Start(*this);
        }

        state->Flush();
    }
}

bool AbilitySystemComponent::RestoreReceivedState(detail::AbilitySystemState& state) noexcept {
    // 복구하는 가운데 게임 코드가 World를 저장하면 받은 상태를 그대로 다시 담는다. 그래서 끝난 뒤에
    // 비운다.
    const AbilityStateLease lease = Move(state.ReceivedLease().Value());
    state.ReceivedLease().Reset();
    const auto report = RestoreState(savedState_, lease);
    if (state.IsClosed()) {
        return false;
    }

    if (!report) {
        Log::Error(LogAbilities,
                   "The saved state of the ability system of actor {Owner} could not be restored: "
                   "{Error}. It starts without effects and abilities",
                   GetWorld().GetEntityId(GetOwner()), ErrorCodeName(report.Error()));
        DropSavedState();
    }

    return !detail::AbilitySystemAccess::IsLeaving(*this);
}

void AbilitySystemComponent::DropSavedState() noexcept {
    hasSavedState_ = false;
    savedState_ = AbilitySaveState(*allocator_);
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

    // Actor의 OnAwake가 먼저 불린다. 거기서 받은 AbilityKit은 자기 묶음이 붙기를 기다렸다.
    state_->Kits().GiveWaiting();
    return Result<void>::Success();
}

void AbilitySystemComponent::OnUnregister() noexcept {
    // 끝나는 능력이 수치와 태그, 자기 task를 볼 수 있으므로 능력을 먼저 끝낸다. 그다음이 남은
    // task다.
    if (state_) {
        const SharedPtr<detail::AbilitySystemState> state = state_;
        state->Input().Close();
        state->Kits().Close();
        state->Abilities().Close();
    }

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
                           RemapRegenerationHandle(avatarActor_, remap, user) +
                           (state_ ? state_->Effects().RemapHandles(remap, user) +
                                         state_->Cues().RemapHandles(remap, user) +
                                         state_->Abilities().RemapHandles(remap, user) +
                                         state_->Input().RemapHandles(remap, user) +
                                         state_->Kits().RemapHandles(remap, user)
                                   : 0);
    return changed + GameplayTasksComponent::RemapRegenerationHandles(remap, user);
}

// --- Actor ---

Result<void> AbilitySystemComponent::SetActors(ObjectHandle owner, ObjectHandle avatar) noexcept {
    if (detail::AttributeSolver::IsSolving()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const ObjectHandle before = AvatarActor();
    ownerActor_ = owner;
    avatarActor_ = avatar;
    if (state_ && !(AvatarActor() == before)) {
        const SharedPtr<detail::AbilitySystemState> state = state_;
        state->Abilities().OnAvatarSet();
    }

    return Result<void>::Success();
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

Optional<float>
AbilitySystemComponent::AttributeWithTags(const AttributeKey& attribute,
                                          const tags::TagIdSet& sourceTags,
                                          const tags::TagIdSet& targetTags) const noexcept {
    const detail::AttributeNode* const node =
        state_ ? state_->Attributes().Find(attribute) : nullptr;
    // 태그의 번호는 사전마다 다르다. 사전이 없는 World에는 태그 조건이 있는 변경도 없다.
    const detail::TagCountMap* const counts = state_ ? state_->Tags() : nullptr;
    if (node == nullptr ||
        (counts != nullptr && (&counts->Dictionary() != &sourceTags.Dictionary() ||
                               &counts->Dictionary() != &targetTags.Dictionary()))) {
        return {};
    }

    const float value =
        node->aggregate
            .Evaluate(node->value.baseValue, node->rule,
                      detail::AttributeQuery{.sourceTags = sourceTags, .targetTags = targetTags})
            .value;
    return math::IsFinite(value) ? Optional<float>(value) : Optional<float>{};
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

// --- 효과 에셋 ---

Result<AbilityTemplateLease>
AbilitySystemComponent::Preload(const SoftObjectRef<AbilityEffect>& effect) noexcept {
    auto* const subsystem = state_ ? GetWorld().GetSubsystem<AbilityWorldSubsystem>() : nullptr;
    return subsystem != nullptr ? subsystem->Preload(effect)
                                : Result<AbilityTemplateLease>::Failure(ErrorCode::NotReady);
}

Result<AbilityEffectSpec>
AbilitySystemComponent::MakeEffectSpec(const SoftObjectRef<AbilityEffect>& effect, float level,
                                       AbilityEffectContext&& context) noexcept {
    using Made = Result<AbilityEffectSpec>;
    if (effect.asset.IsNull() || !effect.objectPath.IsEmpty()) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    const auto* const subsystem =
        state_ ? GetWorld().GetSubsystem<AbilityWorldSubsystem>() : nullptr;
    if (subsystem == nullptr) {
        return Made::Failure(ErrorCode::NotReady);
    }

    const SharedPtr<const AbilityTemplateSet> templates = subsystem->FindTemplates(effect.asset);
    if (!templates) {
        Log::Warning(LogAbilities,
                     "Ability Effect {Asset} is not loaded. Call Preload and keep the lease before "
                     "the ability system of actor {Owner} uses it",
                     effect.asset, GetWorld().GetEntityId(GetOwner()));
        return Made::Failure(ErrorCode::NotReady);
    }

    return MakeEffectSpec(templates, AbilityTemplateSet::Root, level, Move(context));
}

Result<AbilityEffectApplied>
AbilitySystemComponent::ApplyEffect(const SoftObjectRef<AbilityEffect>& effect,
                                    float level) noexcept {
    const auto spec = MakeEffectSpec(effect, level);
    return spec ? ApplyEffect(spec.Value()) : Result<AbilityEffectApplied>::Failure(spec.Error());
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

    auto spec = SharedPtr<detail::EffectSpecState>::TryMake(*allocator_, effects, effect, level,
                                                            Move(context), *allocator_);
    if (!spec) {
        return Made::Failure(spec.Error());
    }

    if (auto captured = spec.Value()->CaptureSource(*state_); !captured) {
        return Made::Failure(captured.Error());
    }

    return Made::Success(detail::EffectSpecAccess::Make(Move(spec.Value()), *allocator_));
}

Result<AbilityEffectApplied>
AbilitySystemComponent::ApplyEffect(const AbilityEffectSpec& spec) noexcept {
    return state_ ? state_->Effects().Apply(detail::EffectSpecAccess::State(spec))
                  : Result<AbilityEffectApplied>::Failure(ErrorCode::NotReady);
}

Result<AbilityEffectApplied>
AbilitySystemComponent::ApplyEffectTo(ObjectHandle target, const AbilityEffectSpec& spec) noexcept {
    using Applied = Result<AbilityEffectApplied>;
    if (!GetWorld().Resolve<AbilitySystemComponent>(target)) {
        return Applied::Failure(ErrorCode::NotFound);
    }

    const SharedPtr<detail::AbilitySystemState> state =
        detail::AbilitySystemAccess::StateOf(GetWorld(), target);
    return state ? state->Effects().Apply(detail::EffectSpecAccess::State(spec))
                 : Applied::Failure(ErrorCode::NotReady);
}

Result<uint64>
AbilitySystemComponent::EffectSerial(const AbilityEffectHandle& effect) const noexcept {
    if (!state_) {
        return Result<uint64>::Failure(ErrorCode::NotReady);
    }

    return HasEffect(effect) ? Result<uint64>::Success(effect.serial)
                             : Result<uint64>::Failure(ErrorCode::NotFound);
}

const detail::ActiveEffect*
AbilitySystemComponent::FindEffect(const AbilityEffectHandle& effect) const noexcept {
    return state_ && effect.Component() == Handle() ? state_->Effects().Find(effect.serial)
                                                    : nullptr;
}

Result<void> AbilitySystemComponent::RemoveEffect(const AbilityEffectHandle& effect,
                                                  uint32 stacks) noexcept {
    const auto serial = EffectSerial(effect);
    return serial ? state_->Effects().Remove(serial.Value(), stacks)
                  : Result<void>::Failure(serial.Error());
}

Result<uint32> AbilitySystemComponent::RemoveEffects(const AbilityEffectQuery& query,
                                                     uint32 stacks) noexcept {
    return state_ ? state_->Effects().RemoveMatching(query, stacks)
                  : Result<uint32>::Failure(ErrorCode::NotReady);
}

Result<uint32> AbilitySystemComponent::RemoveEffectsWithTags(const tags::TagIdSet& tags) noexcept {
    using Removed = Result<uint32>;
    if (!state_) {
        return Removed::Failure(ErrorCode::NotReady);
    }

    const detail::TagCountMap* const counts = state_->Tags();
    if (counts == nullptr) {
        return Removed::Failure(ErrorCode::Unsupported);
    }

    // 태그의 번호는 사전마다 다르다.
    return &counts->Dictionary() == &tags.Dictionary()
               ? state_->Effects().RemoveWithTags(tags)
               : Removed::Failure(ErrorCode::InvalidArgument);
}

Result<AbilityEffectQuery> AbilitySystemComponent::MakeEffectQuery() const noexcept {
    using Made = Result<AbilityEffectQuery>;
    if (!state_) {
        return Made::Failure(ErrorCode::NotReady);
    }

    const detail::TagCountMap* const counts = state_->Tags();
    return counts != nullptr ? Made::Success(AbilityEffectQuery(counts->Dictionary(), *allocator_))
                             : Made::Failure(ErrorCode::Unsupported);
}

bool AbilitySystemComponent::HasEffect(const AbilityEffectHandle& effect) const noexcept {
    return FindEffect(effect) != nullptr;
}

uint32 AbilitySystemComponent::EffectStackCount(const AbilityEffectHandle& effect) const noexcept {
    const detail::ActiveEffect* const found = FindEffect(effect);
    return found != nullptr ? found->Spec().stackCount : 0;
}

const AbilityEffectTemplate*
AbilitySystemComponent::EffectData(const AbilityEffectHandle& effect) const noexcept {
    const detail::ActiveEffect* const found = FindEffect(effect);
    return found != nullptr ? &found->Spec().Effect() : nullptr;
}

const AbilityEffectContext*
AbilitySystemComponent::EffectContext(const AbilityEffectHandle& effect) const noexcept {
    const detail::ActiveEffect* const found = FindEffect(effect);
    return found != nullptr ? &found->Spec().context : nullptr;
}

Optional<float>
AbilitySystemComponent::EffectLevel(const AbilityEffectHandle& effect) const noexcept {
    const detail::ActiveEffect* const found = FindEffect(effect);
    return found != nullptr ? Optional<float>(found->Spec().level) : Optional<float>{};
}

bool AbilitySystemComponent::IsEffectInhibited(const AbilityEffectHandle& effect) const noexcept {
    const detail::ActiveEffect* const found = FindEffect(effect);
    return found != nullptr && found->IsInhibited();
}

Optional<float>
AbilitySystemComponent::EffectRemaining(const AbilityEffectHandle& effect) const noexcept {
    const detail::ActiveEffect* const found = FindEffect(effect);
    if (found == nullptr || !found->HasDuration()) {
        return {};
    }

    return static_cast<float>(math::Max(found->EndTime() - state_->Effects().Now(), 0.0));
}

Optional<float>
AbilitySystemComponent::EffectDuration(const AbilityEffectHandle& effect) const noexcept {
    const detail::ActiveEffect* const found = FindEffect(effect);
    return found != nullptr && found->HasDuration()
               ? Optional<float>(static_cast<float>(found->duration))
               : Optional<float>{};
}

Optional<float>
AbilitySystemComponent::EffectMagnitude(const AbilityEffectHandle& effect,
                                        const AttributeKey& attribute) const noexcept {
    const detail::ActiveEffect* const found = FindEffect(effect);
    if (found == nullptr) {
        return {};
    }

    const Array<EffectModifierTemplate>& modifiers = found->Spec().Effect().modifiers;
    const Span<const detail::EffectSpecState::ModifierValue> values = found->Spec().Modifiers();
    for (usize index = 0; index < values.Size(); ++index) {
        if (values[index].known && modifiers[index].attribute == attribute) {
            return Optional<float>(values[index].stacked);
        }
    }

    return {};
}

Optional<double>
AbilitySystemComponent::EffectStart(const AbilityEffectHandle& effect) const noexcept {
    const detail::ActiveEffect* const found = FindEffect(effect);
    return found != nullptr ? Optional<double>(found->start) : Optional<double>{};
}

Result<void> AbilitySystemComponent::ActiveEffects(Array<AbilityEffectHandle>& out) const noexcept {
    if (!state_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return state_->Effects().ForEach([&](const detail::ActiveEffect& effect) noexcept {
        return out.TryPushBack(state_->Effects().HandleOf(effect));
    });
}

Result<void> AbilitySystemComponent::ActiveEffects(const AbilityEffectQuery& query,
                                                   Array<AbilityEffectHandle>& out) const noexcept {
    if (!state_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Array<uint64> serials(*allocator_);
    if (auto selected = state_->Effects().Select(query, serials); !selected) {
        return selected;
    }

    if (auto reserved = out.TryReserve(out.Size() + serials.Size()); !reserved) {
        return reserved;
    }

    for (const uint64 serial : serials) {
        (void)out.TryPushBack(AbilityEffectHandle{Handle(), serial});
    }

    return Result<void>::Success();
}

Result<void> AbilitySystemComponent::SetEffectDuration(const AbilityEffectHandle& effect,
                                                       float seconds) noexcept {
    // NaN도 여기서 걸린다.
    if (!(seconds >= AbilityMinimumSeconds) || !math::IsFinite(seconds)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const auto serial = EffectSerial(effect);
    return serial ? state_->Effects().SetDuration(serial.Value(), seconds)
                  : Result<void>::Failure(serial.Error());
}

Result<void> AbilitySystemComponent::AddEffectDuration(const AbilityEffectHandle& effect,
                                                       float seconds) noexcept {
    if (!math::IsFinite(seconds)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const auto serial = EffectSerial(effect);
    return serial ? state_->Effects().SetDuration(serial.Value(), FindEffect(effect)->duration +
                                                                      static_cast<double>(seconds))
                  : Result<void>::Failure(serial.Error());
}

Result<void> AbilitySystemComponent::SetEffectLevel(const AbilityEffectHandle& effect,
                                                    float level) noexcept {
    if (!math::IsFinite(level)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const auto serial = EffectSerial(effect);
    return serial ? state_->Effects().SetLevel(serial.Value(), level)
                  : Result<void>::Failure(serial.Error());
}

Result<void> AbilitySystemComponent::SetEffectCallerValue(const AbilityEffectHandle& effect,
                                                          tags::TagId tag, float value) noexcept {
    const auto serial = EffectSerial(effect);
    if (!serial) {
        return Result<void>::Failure(serial.Error());
    }

    const tags::TagDictionary& dictionary = FindEffect(effect)->Spec().Effects()->Dictionary();
    if (!tag.IsValid() || !dictionary.Contains(tag) || !math::IsFinite(value)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return state_->Effects().SetCallerValue(serial.Value(), tag, {}, value);
}

Result<void> AbilitySystemComponent::SetEffectCallerValue(const AbilityEffectHandle& effect,
                                                          Name name, float value) noexcept {
    if (name.IsNone() || !math::IsFinite(value)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const auto serial = EffectSerial(effect);
    return serial ? state_->Effects().SetCallerValue(serial.Value(), {}, name, value)
                  : Result<void>::Failure(serial.Error());
}

Result<AbilityWatchHandle> AbilitySystemComponent::WatchEffect(const AbilityEffectHandle& effect,
                                                               EffectWatcher&& function) noexcept {
    const auto serial = EffectSerial(effect);
    return serial ? state_->EffectWatches().Add(serial.Value(), Move(function))
                  : Result<AbilityWatchHandle>::Failure(serial.Error());
}

Result<AbilityWatchHandle> AbilitySystemComponent::WatchEffects(EffectWatcher&& function) noexcept {
    return state_
               ? state_->EffectWatches().Add(detail::AbilitySystemState::AnyEffect, Move(function))
               : Result<AbilityWatchHandle>::Failure(ErrorCode::NotReady);
}

// --- 능력 ---

const detail::AbilityGrant*
AbilitySystemComponent::FindGrant(const AbilityHandle& ability) const noexcept {
    return state_ && ability.Component() == Handle() ? state_->Abilities().Find(ability.serial)
                                                     : nullptr;
}

Result<void> AbilitySystemComponent::CheckDictionary(const tags::TagIdSet& tags) const noexcept {
    if (!state_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const detail::TagCountMap* const counts = state_->Tags();
    if (counts == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 태그의 번호는 사전마다 다르다.
    return &counts->Dictionary() == &tags.Dictionary()
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> AbilitySystemComponent::CheckGive(float level) const noexcept {
    if (!state_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!state_->Abilities().HasAuthority()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return math::IsFinite(level) ? Result<void>::Success()
                                 : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<AbilityHandle>
AbilitySystemComponent::GiveAbility(const SoftObjectRef<AbilityDefinition>& definition, float level,
                                    const AbilityGrantOptions& options) noexcept {
    using Given = Result<AbilityHandle>;
    if (auto checked = CheckGive(level); !checked) {
        return Given::Failure(checked.Error());
    }

    auto* const subsystem = GetWorld().GetSubsystem<AbilityWorldSubsystem>();
    if (subsystem == nullptr) {
        return Given::Failure(ErrorCode::NotReady);
    }

    auto lease = subsystem->Preload(definition);
    if (!lease) {
        return Given::Failure(lease.Error());
    }

    const ObjectHandle component = Handle();
    const auto serial =
        state_->Abilities().Give(definition.asset, Move(lease.Value()), {}, level, options);
    return serial ? Given::Success(AbilityHandle{component, serial.Value()})
                  : Given::Failure(serial.Error());
}

Result<AbilityHandle>
AbilitySystemComponent::GiveAbility(const SharedPtr<const AbilityTemplateSet>& definition,
                                    float level, const AbilityGrantOptions& options) noexcept {
    using Given = Result<AbilityHandle>;
    if (auto checked = CheckGive(level); !checked) {
        return Given::Failure(checked.Error());
    }

    if (!definition || definition->Ability() == nullptr) {
        return Given::Failure(ErrorCode::InvalidArgument);
    }

    if (auto checked = CheckDictionary(definition->Ability()->abilityTags); !checked) {
        return Given::Failure(checked.Error());
    }

    const ObjectHandle component = Handle();
    const auto serial =
        state_->Abilities().Give(definition->Ability()->asset, {}, definition, level, options);
    return serial ? Given::Success(AbilityHandle{component, serial.Value()})
                  : Given::Failure(serial.Error());
}

Result<void> AbilitySystemComponent::RemoveAbility(const AbilityHandle& ability,
                                                   AbilityRemoval how) noexcept {
    if (!state_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return ability.Component() == Handle() ? state_->Abilities().Remove(ability.serial, how)
                                           : Result<void>::Failure(ErrorCode::NotFound);
}

bool AbilitySystemComponent::HasAbility(const AbilityHandle& ability) const noexcept {
    return FindGrant(ability) != nullptr;
}

bool AbilitySystemComponent::IsAbilityActive(const AbilityHandle& ability) const noexcept {
    const detail::AbilityGrant* const grant = FindGrant(ability);
    return grant != nullptr && grant->IsActive();
}

Optional<float> AbilitySystemComponent::AbilityLevel(const AbilityHandle& ability) const noexcept {
    const detail::AbilityGrant* const grant = FindGrant(ability);
    return grant != nullptr ? Optional<float>(grant->level) : Optional<float>{};
}

AbilityEffectHandle
AbilitySystemComponent::AbilityGrantingEffect(const AbilityHandle& ability) const noexcept {
    const detail::AbilityGrant* const grant = FindGrant(ability);
    return grant != nullptr && grant->effectSerial != 0
               ? AbilityEffectHandle{Handle(), grant->effectSerial}
               : AbilityEffectHandle{};
}

const AbilityDefinitionTemplate*
AbilitySystemComponent::AbilityData(const AbilityHandle& ability) const noexcept {
    const detail::AbilityGrant* const grant = FindGrant(ability);
    return grant != nullptr && grant->templates ? &grant->Definition() : nullptr;
}

ObjectHandle AbilitySystemComponent::AbilityObject(const AbilityHandle& ability) const noexcept {
    const detail::AbilityGrant* const grant = FindGrant(ability);
    return grant != nullptr && grant->primary ? grant->primary->object : ObjectHandle{};
}

Result<void> AbilitySystemComponent::GivenAbilities(Array<AbilityHandle>& out) const noexcept {
    if (!state_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const Span<const SharedPtr<detail::AbilityGrant>> grants = state_->Abilities().Grants();
    if (auto reserved = out.TryReserve(out.Size() + grants.Size()); !reserved) {
        return reserved;
    }

    for (const SharedPtr<detail::AbilityGrant>& grant : grants) {
        (void)out.TryPushBack(AbilityHandle{Handle(), grant->serial});
    }

    return Result<void>::Success();
}

Result<AbilityActivation>
AbilitySystemComponent::TryActivate(const AbilityHandle& ability) noexcept {
    using Activated = Result<AbilityActivation>;
    if (!state_) {
        return Activated::Failure(ErrorCode::NotReady);
    }

    return ability.Component() == Handle() ? state_->Abilities().Activate(ability.serial)
                                           : Activated::Failure(ErrorCode::NotFound);
}

Result<AbilityActivation>
AbilitySystemComponent::TryActivate(const AbilityHandle& ability,
                                    const AbilityEventData& event) noexcept {
    using Activated = Result<AbilityActivation>;
    if (!state_) {
        return Activated::Failure(ErrorCode::NotReady);
    }

    return ability.Component() == Handle() ? state_->Abilities().Activate(ability.serial, event)
                                           : Activated::Failure(ErrorCode::NotFound);
}

Result<uint32> AbilitySystemComponent::SendEvent(const AbilityEventData& event) noexcept {
    return state_ ? state_->Abilities().SendEvent(event)
                  : Result<uint32>::Failure(ErrorCode::NotReady);
}

Result<AbilityFailure> AbilitySystemComponent::CanActivate(const AbilityHandle& ability) noexcept {
    using Checked = Result<AbilityFailure>;
    if (!state_) {
        return Checked::Failure(ErrorCode::NotReady);
    }

    return ability.Component() == Handle() ? state_->Abilities().CanActivate(ability.serial)
                                           : Checked::Failure(ErrorCode::NotFound);
}

Result<AbilityFailure> AbilitySystemComponent::ExplainActivation(const AbilityHandle& ability,
                                                                 StringBuilderBase& out) noexcept {
    using Explained = Result<AbilityFailure>;
    if (!state_) {
        return Explained::Failure(ErrorCode::NotReady);
    }

    return ability.Component() == Handle() ? state_->Abilities().Explain(ability.serial, out)
                                           : Explained::Failure(ErrorCode::NotFound);
}

Optional<AbilityCooldownTime>
AbilitySystemComponent::CooldownRemaining(const AbilityHandle& ability) const noexcept {
    const detail::AbilityGrant* const grant = FindGrant(ability);
    return grant != nullptr ? state_->Abilities().CooldownRemaining(*grant)
                            : Optional<AbilityCooldownTime>{};
}

Result<AbilityActivation> AbilitySystemComponent::TryActivateDefinition(
    const SoftObjectRef<AbilityDefinition>& definition) noexcept {
    // 에셋 없이 받은 능력의 정의도 비었다.
    if (definition.asset.IsNull() || !definition.objectPath.IsEmpty()) {
        return Result<AbilityActivation>::Failure(ErrorCode::InvalidArgument);
    }

    return state_ ? state_->Abilities().ActivateDefinition(definition.asset)
                  : Result<AbilityActivation>::Failure(ErrorCode::NotReady);
}

Result<uint32> AbilitySystemComponent::TryActivateByTags(const tags::TagIdSet& tags) noexcept {
    auto checked = CheckDictionary(tags);
    return checked ? state_->Abilities().ActivateByTags(tags)
                   : Result<uint32>::Failure(checked.Error());
}

Result<uint32> AbilitySystemComponent::CancelAbility(const AbilityHandle& ability) noexcept {
    if (!state_) {
        return Result<uint32>::Failure(ErrorCode::NotReady);
    }

    return ability.Component() == Handle() ? state_->Abilities().Cancel(ability.serial)
                                           : Result<uint32>::Failure(ErrorCode::NotFound);
}

Result<uint32> AbilitySystemComponent::CancelAbilities(const tags::TagIdSet* with,
                                                       const tags::TagIdSet* without,
                                                       const AbilityHandle& ignored) noexcept {
    if (!state_) {
        return Result<uint32>::Failure(ErrorCode::NotReady);
    }

    for (const tags::TagIdSet* const tags : {with, without}) {
        if (tags != nullptr) {
            if (auto checked = CheckDictionary(*tags); !checked) {
                return Result<uint32>::Failure(checked.Error());
            }
        }
    }

    const uint64 kept = ignored.Component() == Handle() ? ignored.serial : 0;
    return state_->Abilities().CancelMatching(with, without, kept);
}

Result<void> AbilitySystemComponent::BlockAbilities(const tags::TagIdSet& tags) noexcept {
    auto checked = CheckDictionary(tags);
    return checked ? state_->Abilities().Block(tags) : Move(checked);
}

Result<void> AbilitySystemComponent::UnblockAbilities(const tags::TagIdSet& tags) noexcept {
    if (auto checked = CheckDictionary(tags); !checked) {
        return checked;
    }

    const auto missing = state_->Abilities().Unblock(tags);
    if (!missing) {
        return Result<void>::Failure(missing.Error());
    }

    if (missing.Value() != 0) {
        Log::Warning(LogAbilities,
                     "The ability system of actor {Owner} was asked to unblock {Count} ability "
                     "tags that it did not block",
                     GetWorld().GetEntityId(GetOwner()), missing.Value());
    }

    return Result<void>::Success();
}

bool AbilitySystemComponent::AreAbilitiesBlocked(const tags::TagIdSet& tags) const noexcept {
    return CheckDictionary(tags) && state_->Abilities().IsBlocked(tags);
}

Result<void> AbilitySystemComponent::SetActivationInhibited(bool inhibited) noexcept {
    if (!state_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return state_->Abilities().SetInhibited(inhibited);
}

bool AbilitySystemComponent::IsActivationInhibited() const noexcept {
    return state_ && state_->Abilities().IsInhibited();
}

Result<AbilityWatchHandle>
AbilitySystemComponent::WatchAbilities(AbilityWatcher&& function) noexcept {
    return state_ ? state_->AbilityWatches().Add(detail::AbilitySystemState::AnyAbility,
                                                 Move(function))
                  : Result<AbilityWatchHandle>::Failure(ErrorCode::NotReady);
}

Result<AbilityWatchHandle>
AbilitySystemComponent::WatchEvents(tags::TagId tag, EventWatcher&& function, bool exact) noexcept {
    if (auto checked = CheckTagUse(tag); !checked) {
        return Result<AbilityWatchHandle>::Failure(checked.Error());
    }

    return state_->EventWatches().Add(detail::EventWatchKey{tag, exact}, Move(function));
}

// --- 입력 ---

Result<uint32> AbilitySystemComponent::Confirm() noexcept {
    return state_ ? state_->Abilities().Answer(ConfirmAnswer::Confirmed)
                  : Result<uint32>::Failure(ErrorCode::NotReady);
}

Result<uint32> AbilitySystemComponent::CancelTargeting() noexcept {
    return state_ ? state_->Abilities().Answer(ConfirmAnswer::Cancelled)
                  : Result<uint32>::Failure(ErrorCode::NotReady);
}

Result<void> AbilitySystemComponent::PressInput(tags::TagId tag) noexcept {
    return state_ ? state_->Abilities().PressInput(tag)
                  : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> AbilitySystemComponent::ReleaseInput(tags::TagId tag) noexcept {
    return state_ ? state_->Abilities().ReleaseInput(tag)
                  : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> AbilitySystemComponent::BlockInput(tags::TagId tag) noexcept {
    return state_ ? state_->Abilities().BlockInput(tag)
                  : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> AbilitySystemComponent::UnblockInput(tags::TagId tag) noexcept {
    if (!state_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const auto unblocked = state_->Abilities().UnblockInput(tag);
    if (!unblocked) {
        return Result<void>::Failure(unblocked.Error());
    }

    if (!unblocked.Value()) {
        Log::Warning(LogAbilities,
                     "The ability system of actor {Owner} was asked to unblock the input {Tag} "
                     "that it did not block",
                     GetWorld().GetEntityId(GetOwner()), state_->Tags()->Dictionary().Name(tag));
    }

    return Result<void>::Success();
}

bool AbilitySystemComponent::IsInputBlocked(tags::TagId tag) const noexcept {
    return state_ && state_->Abilities().IsInputBlocked(tag);
}

Result<void> AbilitySystemComponent::SetAbilityInputTag(const AbilityHandle& ability,
                                                        tags::TagId tag) noexcept {
    if (!state_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return ability.Component() == Handle() ? state_->Abilities().SetInputTag(ability.serial, tag)
                                           : Result<void>::Failure(ErrorCode::NotFound);
}

tags::TagId AbilitySystemComponent::AbilityInputTag(const AbilityHandle& ability) const noexcept {
    const detail::AbilityGrant* const grant = FindGrant(ability);
    return grant != nullptr ? grant->inputTag : tags::TagId{};
}

Result<void> AbilitySystemComponent::BindInput(InputComponent& input) noexcept {
    auto* const subsystem = state_ ? GetWorld().GetSubsystem<AbilityWorldSubsystem>() : nullptr;
    if (subsystem == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (detail::AttributeSolver::IsSolving()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (inputMap_.IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!input.HasWorld() || &input.GetWorld() != &GetWorld()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto lease = subsystem->Preload(inputMap_);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    // 앞의 이음을 풀며 부른 게임 코드가 컴포넌트를 World에서 뺄 수 있다.
    const SharedPtr<detail::AbilitySystemState> state = state_;
    return state->Input().Bind(input.Handle(), inputMap_.asset, Move(lease.Value()));
}

Result<void> AbilitySystemComponent::UnbindInput() noexcept {
    if (!state_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (detail::AttributeSolver::IsSolving()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const SharedPtr<detail::AbilitySystemState> state = state_;
    state->Input().Unbind();
    return Result<void>::Success();
}

// --- 연출 신호 ---

Result<void> AbilitySystemComponent::CheckCueUse(tags::TagId tag) const noexcept {
    return state_ && GetWorld().GetSubsystem<AbilityWorldSubsystem>() == nullptr
               ? Result<void>::Failure(ErrorCode::NotReady)
               : CheckTagUse(tag);
}

AbilityCueParameters AbilitySystemComponent::MakeCueParameters() const noexcept {
    AbilityCueParameters parameters;
    parameters.instigator = OwnerActor();
    parameters.causer = AvatarActor();
    return parameters;
}

Result<void> AbilitySystemComponent::ExecuteCue(tags::TagId tag,
                                                const AbilityCueParameters& parameters) noexcept {
    if (auto checked = CheckCueUse(tag); !checked) {
        return checked;
    }

    state_->Cues().Execute(tag, parameters);
    return Result<void>::Success();
}

Result<AbilityCueHandle>
AbilitySystemComponent::AddCue(tags::TagId tag, const AbilityCueParameters& parameters) noexcept {
    using Added = Result<AbilityCueHandle>;
    if (auto checked = CheckCueUse(tag); !checked) {
        return Added::Failure(checked.Error());
    }

    const auto serial = state_->Cues().Add(tag, parameters);
    if (!serial) {
        return Added::Failure(serial.Error());
    }

    // 태그가 바뀌었다고 알리는 동안 컴포넌트가 떠날 수 있다.
    const AbilityCueHandle handle{Handle(), serial.Value()};
    state_->Flush();
    return Added::Success(handle);
}

Result<void> AbilitySystemComponent::RemoveCue(const AbilityCueHandle& cue) noexcept {
    if (!state_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!(cue.Component() == Handle())) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto removed = state_->Cues().Remove(cue.serial); !removed) {
        return removed;
    }

    state_->Flush();
    return Result<void>::Success();
}

// --- 저장 ---

Result<AbilitySaveState>
AbilitySystemComponent::SaveState(const AbilitySaveOptions& options) const noexcept {
    return state_ ? detail::AbilityStateSaver(*this, *state_, options, *allocator_).Run()
                  : Result<AbilitySaveState>::Failure(ErrorCode::NotReady);
}

Result<AbilityStateLease>
AbilitySystemComponent::PreloadState(const AbilitySaveState& state) noexcept {
    auto* const subsystem = state_ ? GetWorld().GetSubsystem<AbilityWorldSubsystem>() : nullptr;
    return subsystem != nullptr ? AbilityStateLease::Load(*subsystem, state, *allocator_)
                                : Result<AbilityStateLease>::Failure(ErrorCode::NotReady);
}

Result<AbilityRestoreReport>
AbilitySystemComponent::RestoreState(const AbilitySaveState& state,
                                     const AbilityStateLease& lease) noexcept {
    if (!state_) {
        return Result<AbilityRestoreReport>::Failure(ErrorCode::NotReady);
    }

    // 바꾸는 동안 부른 게임 코드가 컴포넌트를 World에서 뺄 수 있다.
    const SharedPtr<detail::AbilitySystemState> hold = state_;
    auto report = detail::AbilityStateRestorer(*hold, state, lease, *allocator_).Run();
    if (report && !hold->IsClosed()) {
        // World 상태에서 받은 것은 이제 옛 상태다.
        hold->ReceivedLease().Reset();
        DropSavedState();
    }

    return report;
}

bool AbilitySystemComponent::SavesField(const Guid& field) const noexcept {
    using Type = GeneratedType<AbilitySystemComponent>;
    const bool isOwn = field == Type::NotifyId<&AbilitySystemComponent::savesWithWorld_>() ||
                       field == Type::NotifyId<&AbilitySystemComponent::hasSavedState_>() ||
                       field == Type::NotifyId<&AbilitySystemComponent::savedState_>();
    return isOwn ? savesWithWorld_ : GameplayTasksComponent::SavesField(field);
}

Result<void> AbilitySystemComponent::OnSavingWorldState() noexcept {
    if (auto saving = GameplayTasksComponent::OnSavingWorldState(); !saving) {
        return saving;
    }

    // 받은 상태를 아직 복구하지 않았으면 그것을 다시 담는다. 시작하지도 복구하지도 않았으면 담을
    // 상태가 없다.
    if (!savesWithWorld_ || hasSavedState_ || !state_ || !state_->HasStateToSave()) {
        return Result<void>::Success();
    }

    auto saved = SaveState();
    if (!saved) {
        return Result<void>::Failure(saved.Error());
    }

    savedState_ = Move(saved.Value());
    hasSavedState_ = true;
    filledSavedState_ = true;
    return Result<void>::Success();
}

void AbilitySystemComponent::OnWorldStateSaved() noexcept {
    if (filledSavedState_) {
        filledSavedState_ = false;
        DropSavedState();
    }

    GameplayTasksComponent::OnWorldStateSaved();
}

} // namespace rocks
