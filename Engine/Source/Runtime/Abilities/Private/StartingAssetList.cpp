#include "StartingAssetList.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/AbilityTemplateSet.h>
#include <Abilities/AbilityWorldSubsystem.h>
#include <Abilities/StartingAbility.h>
#include <Abilities/StartingEffect.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Tags/TagValues.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

constexpr const char* EffectKind = "Ability Effect";
constexpr const char* AbilityKind = "Ability Definition";

void ReportStartingAsset(const AbilitySystemComponent& component, const char* kind, AssetId asset,
                         const char* reason) noexcept {
    Log::Error(LogAbilities,
               "The ability system of actor {Owner} starts without {Kind} {Asset}: {Reason}",
               component.GetWorld().GetEntityId(component.GetOwner()), kind, asset, reason);
}

// 없어지는 중이면 참이다. 파괴는 프레임 끝에 끝나므로 등록은 그때까지 남아 있다.
bool IsLeaving(const AbilitySystemComponent& component) noexcept {
    const World& world = component.GetWorld();
    return !component.IsRegistered() || world.IsDestroyRequested(component.Handle()) ||
           world.IsDestroyRequested(component.GetOwner());
}

} // namespace

StartingAssetList::StartingAssetList(Allocator& allocator) noexcept
    : effects_(allocator), abilities_(allocator) {
}

void StartingAssetList::Load(const AbilitySystemComponent& component,
                             AbilityWorldSubsystem& subsystem, const Array<StartingEffect>& effects,
                             const Array<StartingAbility>& abilities) noexcept {
    for (const StartingEffect& effect : effects) {
        Add(component, EffectKind, effect.effect.asset, effect.level, {},
            subsystem.Preload(effect.effect), effects_);
    }

    for (const StartingAbility& ability : abilities) {
        Add(component, AbilityKind, ability.ability.asset, ability.level, ability.inputTag,
            subsystem.Preload(ability.ability), abilities_);
    }
}

void StartingAssetList::Add(const AbilitySystemComponent& component, const char* kind,
                            AssetId asset, float level, const tags::Tag& inputTag,
                            Result<AbilityTemplateLease> lease, Array<Item>& out) noexcept {
    if (!lease) {
        ReportStartingAsset(component, kind, asset, ErrorCodeName(lease.Error()));
        return;
    }

    if (auto added = out.TryPushBack(Item{asset, level, Move(lease.Value()), inputTag}); !added) {
        ReportStartingAsset(component, kind, asset, ErrorCodeName(added.Error()));
    }
}

tags::TagId StartingAssetList::ResolveInput(const AbilitySystemComponent& component,
                                            const Item& item) noexcept {
    // 사본이 있으면 World에 태그 사전도 있다.
    const tags::TagId tag = tags::Resolve(item.lease.Templates()->Dictionary(), item.inputTag);
    if (!tag.IsValid() && !(item.inputTag == tags::Tag{})) {
        Log::Error(LogAbilities,
                   "The ability system of actor {Owner} starts with Ability Definition {Asset} but "
                   "without its input: the tag dictionary has no such tag",
                   component.GetWorld().GetEntityId(component.GetOwner()), item.asset);
    }

    return tag;
}

bool StartingAssetList::IsFinished() const noexcept {
    for (const Array<Item>* const items : {&effects_, &abilities_}) {
        for (const Item& item : *items) {
            if (!item.lease.IsFinished()) {
                return false;
            }
        }
    }

    return true;
}

void StartingAssetList::Clear() noexcept {
    effects_.Clear();
    abilities_.Clear();
}

bool StartingAssetList::Apply(AbilitySystemComponent& component) noexcept {
    // 효과와 능력이 부른 게임 코드가 이 목록을 가진 상태를 없앨 수 있다.
    const Array<Item> effects = Move(effects_);
    const Array<Item> abilities = Move(abilities_);
    for (const Item& item : effects) {
        if (IsLeaving(component)) {
            return false;
        }

        if (item.lease.Error() != ErrorCode::None) {
            ReportStartingAsset(component, EffectKind, item.asset,
                                ErrorCodeName(item.lease.Error()));
            continue;
        }

        const auto spec =
            component.MakeEffectSpec(item.lease.Templates(), AbilityTemplateSet::Root, item.level);
        const auto applied = spec ? component.ApplyEffect(spec.Value())
                                  : Result<AbilityEffectApplied>::Failure(spec.Error());
        if (!applied) {
            ReportStartingAsset(component, EffectKind, item.asset, ErrorCodeName(applied.Error()));
        } else if (applied.Value().outcome == AbilityEffectOutcome::Refused) {
            ReportStartingAsset(component, EffectKind, item.asset,
                                AbilityEffectRefusalName(applied.Value().refusal));
        }
    }

    for (const Item& item : abilities) {
        if (IsLeaving(component)) {
            return false;
        }

        const ErrorCode error = item.lease.Error();
        const auto given = error == ErrorCode::None
                               ? component.GiveAbility(item.lease.Templates(), item.level,
                                                       {.inputTag = ResolveInput(component, item)})
                               : Result<AbilityHandle>::Failure(error);
        if (!given) {
            ReportStartingAsset(component, AbilityKind, item.asset, ErrorCodeName(given.Error()));
        }
    }

    return !IsLeaving(component);
}

} // namespace rocks::detail
