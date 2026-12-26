// Sparks가 부르는 AbilitySystemComponent의 능력과 입력 함수다(Docs/Design/Abilities 9.4절).
#include "../AbilitySystemState.h"
#include "AbilityScriptValues.h"
#include "AbilitySystemScript.h"

#include <Abilities/AbilityDefinition.generated.h>
#include <Abilities/AbilityKit.generated.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Gameplay/Components/InputComponent.generated.h>
#include <Gameplay/Components/InputComponent.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Tags/TagValues.h>

namespace rocks {

namespace {

using AbilityValues = detail::AbilityScriptValues;

constexpr detail::AbilityScriptCall SystemCall(StringView function) noexcept {
    return detail::AbilitySystemScript::Call(function);
}

AbilityActivationOutcome ReadOutcome(StringView function,
                                     const Result<AbilityActivation>& activation) noexcept {
    if (!activation) {
        SystemCall(function).Warn(activation.Error());
        return AbilityActivationOutcome::Refused;
    }

    return activation.Value().outcome;
}

// 비었으면 빈 태그다. 오류는 AbilityScriptValues::ToTag와 같다.
Result<tags::TagId> ReadOptionalTag(const World& world, const tags::Tag& tag) noexcept {
    return tag == tags::Tag{} ? Result<tags::TagId>::Success({}) : AbilityValues::ToTag(world, tag);
}

} // namespace

// --- 주고 빼기 ---

Optional<AbilityHandle>
AbilitySystemComponent::ScriptGiveAbility(const SoftObjectRef<AbilityDefinition>& definition,
                                          float level) noexcept {
    return SystemCall("GiveAbility").Value(GiveAbility(definition, level));
}

Optional<AbilityHandle>
AbilitySystemComponent::ScriptGiveAbilityWith(const SoftObjectRef<AbilityDefinition>& definition,
                                              float level,
                                              const AbilityScriptGrant& grant) noexcept {
    World& world = GetWorld();
    const auto given = [&]() noexcept -> Result<AbilityHandle> {
        using Given = Result<AbilityHandle>;
        const auto dynamicTags = AbilityValues::ToTags(world, grant.dynamicTags);
        if (!dynamicTags) {
            return Given::Failure(dynamicTags.Error());
        }

        const auto inputTag = ReadOptionalTag(world, grant.inputTag);
        if (!inputTag) {
            return Given::Failure(inputTag.Error());
        }

        return GiveAbility(definition, level,
                           {.sourceObject = grant.sourceObject.Handle(),
                            .dynamicTags = dynamicTags.Value().Tags(),
                            .removeAfterActivation = grant.removeAfterActivation,
                            .inputTag = inputTag.Value()});
    }();
    return SystemCall("GiveAbilityWith").Value(given);
}

bool AbilitySystemComponent::ScriptRemoveAbility(const AbilityHandle& ability) noexcept {
    return SystemCall("RemoveAbility").Check(RemoveAbility(ability));
}

bool AbilitySystemComponent::ScriptRemoveAbilityWhenEnded(const AbilityHandle& ability) noexcept {
    return SystemCall("RemoveAbilityWhenEnded")
        .Check(RemoveAbility(ability, AbilityRemoval::WhenEnded));
}

// --- 보기 ---

Array<AbilityHandle> AbilitySystemComponent::ScriptGivenAbilities() const noexcept {
    Array<AbilityHandle> found(*allocator_);
    (void)SystemCall("GivenAbilities").Check(GivenAbilities(found));
    return found;
}

Array<AbilityHandle>
AbilitySystemComponent::ScriptAbilitiesWithTags(const tags::TagSet& tags) const noexcept {
    constexpr StringView Function("AbilitiesWithTags");
    Array<AbilityHandle> found(*allocator_);
    const auto wanted = AbilityValues::ToTags(GetWorld(), tags);
    if (!wanted || !state_) {
        SystemCall(Function).Warn(wanted ? ErrorCode::NotReady : wanted.Error());
        return found;
    }

    if (wanted.Value().IsEmpty()) {
        return found;
    }

    for (const SharedPtr<detail::AbilityGrant>& grant : state_->Abilities().Grants()) {
        if (!grant->knowsTags || !grant->tags.HasAll(wanted.Value())) {
            continue;
        }

        if (!SystemCall(Function).Check(
                found.TryPushBack(AbilityHandle{Handle(), grant->serial}))) {
            break;
        }
    }

    return found;
}

Optional<AbilityHandle> AbilitySystemComponent::ScriptFindAbility(
    const SoftObjectRef<AbilityDefinition>& definition) const noexcept {
    if (state_ && !definition.asset.IsNull() && definition.objectPath.IsEmpty()) {
        for (const SharedPtr<detail::AbilityGrant>& grant : state_->Abilities().Grants()) {
            if (grant->asset == definition.asset && !grant->IsLeaving()) {
                return Optional<AbilityHandle>(AbilityHandle{Handle(), grant->serial});
            }
        }
    }

    return {};
}

SoftObjectRef<AbilityDefinition>
AbilitySystemComponent::ScriptAbilityAsset(const AbilityHandle& ability) const noexcept {
    SoftObjectRef<AbilityDefinition> made(*allocator_);
    if (const detail::AbilityGrant* const grant = FindGrant(ability)) {
        made.asset = grant->asset;
    }

    return made;
}

tags::TagSet
AbilitySystemComponent::ScriptAbilityTags(const AbilityHandle& ability) const noexcept {
    tags::TagSet made(*allocator_);
    if (const detail::AbilityGrant* const grant = FindGrant(ability)) {
        (void)SystemCall("AbilityTags").Check(tags::TryFromTagIdSet(grant->tags, made));
    }

    return made;
}

WeakObjectRef<Ability>
AbilitySystemComponent::ScriptAbilityObject(const AbilityHandle& ability) const noexcept {
    return WeakObjectRef<Ability>(AbilityObject(ability));
}

// --- AbilityKit ---

Optional<AbilityKitHandle>
AbilitySystemComponent::ScriptGiveKit(const SoftObjectRef<AbilityKit>& kit) noexcept {
    return SystemCall("GiveKit").Value(GiveKit(kit));
}

Optional<AbilityKitHandle>
AbilitySystemComponent::ScriptGiveKitFrom(const SoftObjectRef<AbilityKit>& kit,
                                          WeakObjectRef<Object> sourceObject) noexcept {
    return SystemCall("GiveKitFrom").Value(GiveKit(kit, {.sourceObject = sourceObject.Handle()}));
}

bool AbilitySystemComponent::ScriptRemoveKit(const AbilityKitHandle& kit) noexcept {
    return SystemCall("RemoveKit").Check(RemoveKit(kit));
}

bool AbilitySystemComponent::ScriptRemoveKitWhenEnded(const AbilityKitHandle& kit) noexcept {
    return SystemCall("RemoveKitWhenEnded").Check(RemoveKit(kit, AbilityRemoval::WhenEnded));
}

Array<AbilityKitHandle> AbilitySystemComponent::ScriptGivenKits() const noexcept {
    Array<AbilityKitHandle> found(*allocator_);
    (void)SystemCall("GivenKits").Check(GivenKits(found));
    return found;
}

Optional<AbilityKitHandle>
AbilitySystemComponent::ScriptFindKit(const SoftObjectRef<AbilityKit>& kit) const noexcept {
    const AbilityKitHandle found = FindKit(kit);
    return found.IsNull() ? Optional<AbilityKitHandle>{} : Optional<AbilityKitHandle>(found);
}

SoftObjectRef<AbilityKit>
AbilitySystemComponent::ScriptKitAsset(const AbilityKitHandle& kit) const noexcept {
    SoftObjectRef<AbilityKit> made(*allocator_);
    made.asset = KitAsset(kit);
    return made;
}

// --- 시작하기 ---

AbilityActivationOutcome
AbilitySystemComponent::ScriptActivateAbility(const AbilityHandle& ability) noexcept {
    return ReadOutcome("ActivateAbility", TryActivate(ability));
}

AbilityActivationOutcome AbilitySystemComponent::ScriptActivateAbilityFromEvent(
    const AbilityHandle& ability, const AbilityScriptEvent& eventData) noexcept {
    const auto data = AbilityValues::ToEvent(GetWorld(), eventData);
    return ReadOutcome("ActivateAbilityFromEvent",
                       data ? TryActivate(ability, data.Value())
                            : Result<AbilityActivation>::Failure(data.Error()));
}

AbilityActivationOutcome AbilitySystemComponent::ScriptActivateAbilityByDefinition(
    const SoftObjectRef<AbilityDefinition>& definition) noexcept {
    return ReadOutcome("ActivateAbilityByDefinition", TryActivateDefinition(definition));
}

int32 AbilitySystemComponent::ScriptActivateAbilitiesByTags(const tags::TagSet& tags) noexcept {
    const auto wanted = AbilityValues::ToTags(GetWorld(), tags);
    return SystemCall("ActivateAbilitiesByTags")
        .Count(wanted ? TryActivateByTags(wanted.Value())
                      : Result<uint32>::Failure(wanted.Error()));
}

int32 AbilitySystemComponent::ScriptSendEvent(const AbilityScriptEvent& eventData) noexcept {
    const auto data = AbilityValues::ToEvent(GetWorld(), eventData);
    return SystemCall("SendEvent")
        .Count(data ? SendEvent(data.Value()) : Result<uint32>::Failure(data.Error()));
}

AbilityFailure AbilitySystemComponent::ScriptCanActivate(const AbilityHandle& ability) noexcept {
    const auto blocked = CanActivate(ability);
    if (!blocked) {
        SystemCall("CanActivate").Warn(blocked.Error());
        return AbilityFailure::Rejected;
    }

    return blocked.Value();
}

// --- 막고 취소하기 ---

int32 AbilitySystemComponent::ScriptCancelAbility(const AbilityHandle& ability) noexcept {
    return SystemCall("CancelAbility").Count(CancelAbility(ability));
}

int32 AbilitySystemComponent::ScriptCancelAbilities(const tags::TagSet& with,
                                                    const tags::TagSet& without) noexcept {
    const auto chosen = AbilityValues::ToTags(GetWorld(), with);
    const auto kept = AbilityValues::ToTags(GetWorld(), without);
    if (!chosen || !kept) {
        SystemCall("CancelAbilities").Warn(chosen ? kept.Error() : chosen.Error());
        return 0;
    }

    // 빈 집합은 보지 않는다.
    return SystemCall("CancelAbilities")
        .Count(CancelAbilities(chosen.Value().IsEmpty() ? nullptr : &chosen.Value(),
                               kept.Value().IsEmpty() ? nullptr : &kept.Value()));
}

bool AbilitySystemComponent::ScriptBlockAbilities(const tags::TagSet& tags) noexcept {
    const auto chosen = AbilityValues::ToTags(GetWorld(), tags);
    return SystemCall("BlockAbilities")
        .Check(chosen ? BlockAbilities(chosen.Value()) : Result<void>::Failure(chosen.Error()));
}

bool AbilitySystemComponent::ScriptUnblockAbilities(const tags::TagSet& tags) noexcept {
    const auto chosen = AbilityValues::ToTags(GetWorld(), tags);
    return SystemCall("UnblockAbilities")
        .Check(chosen ? UnblockAbilities(chosen.Value()) : Result<void>::Failure(chosen.Error()));
}

bool AbilitySystemComponent::ScriptAreAbilitiesBlocked(const tags::TagSet& tags) const noexcept {
    const auto chosen = AbilityValues::ToTags(GetWorld(), tags);
    if (!chosen) {
        SystemCall("AreAbilitiesBlocked").Warn(chosen.Error());
        return false;
    }

    return AreAbilitiesBlocked(chosen.Value());
}

bool AbilitySystemComponent::ScriptSetActivationInhibited(bool inhibited) noexcept {
    return SystemCall("SetActivationInhibited").Check(SetActivationInhibited(inhibited));
}

// --- 입력과 확인 ---

bool AbilitySystemComponent::ScriptPressInput(const tags::Tag& tag) noexcept {
    const auto id = AbilityValues::ToTag(GetWorld(), tag);
    return SystemCall("PressInput")
        .Check(id ? PressInput(id.Value()) : Result<void>::Failure(id.Error()));
}

bool AbilitySystemComponent::ScriptReleaseInput(const tags::Tag& tag) noexcept {
    const auto id = AbilityValues::ToTag(GetWorld(), tag);
    return SystemCall("ReleaseInput")
        .Check(id ? ReleaseInput(id.Value()) : Result<void>::Failure(id.Error()));
}

bool AbilitySystemComponent::ScriptBlockInput(const tags::Tag& tag) noexcept {
    const auto id = AbilityValues::ToTag(GetWorld(), tag);
    return SystemCall("BlockInput")
        .Check(id ? BlockInput(id.Value()) : Result<void>::Failure(id.Error()));
}

bool AbilitySystemComponent::ScriptUnblockInput(const tags::Tag& tag) noexcept {
    const auto id = AbilityValues::ToTag(GetWorld(), tag);
    return SystemCall("UnblockInput")
        .Check(id ? UnblockInput(id.Value()) : Result<void>::Failure(id.Error()));
}

bool AbilitySystemComponent::ScriptIsInputBlocked(const tags::Tag& tag) const noexcept {
    const auto id = AbilityValues::ToTag(GetWorld(), tag);
    if (!id) {
        SystemCall("IsInputBlocked").Warn(id.Error());
        return false;
    }

    return IsInputBlocked(id.Value());
}

bool AbilitySystemComponent::ScriptSetAbilityInputTag(const AbilityHandle& ability,
                                                      const tags::Tag& tag) noexcept {
    const auto id = ReadOptionalTag(GetWorld(), tag);
    return SystemCall("SetAbilityInputTag")
        .Check(id ? SetAbilityInputTag(ability, id.Value()) : Result<void>::Failure(id.Error()));
}

tags::Tag
AbilitySystemComponent::ScriptAbilityInputTag(const AbilityHandle& ability) const noexcept {
    const tags::TagId tag = AbilityInputTag(ability);
    return tag.IsValid() ? tags::FromTagId(*GetWorld().Tags(), tag) : tags::Tag{};
}

bool AbilitySystemComponent::ScriptBindPlayerInput(WeakObjectRef<Actor> pawn) noexcept {
    World& world = GetWorld();
    const auto input = world.With<Pawn>(
        pawn.Handle(), [](Pawn& target) noexcept { return target.PlayerInputComponent(); });
    if (!input || input.Value().IsNull()) {
        // Pawn이 아니거나, 플레이어가 조종하지 않아 입력을 받는 컴포넌트가 없다.
        SystemCall("BindPlayerInput").Warn(input ? ErrorCode::NotReady : input.Error());
        return false;
    }

    return SystemCall("BindPlayerInput")
        .Check(world.With<InputComponent>(
            input.Value(), [&](InputComponent& target) noexcept { return BindInput(target); }));
}

bool AbilitySystemComponent::ScriptUnbindInput() noexcept {
    return SystemCall("UnbindInput").Check(UnbindInput());
}

int32 AbilitySystemComponent::ScriptConfirm() noexcept {
    return SystemCall("Confirm").Count(Confirm());
}

int32 AbilitySystemComponent::ScriptCancelTargeting() noexcept {
    return SystemCall("CancelTargeting").Count(CancelTargeting());
}

} // namespace rocks
