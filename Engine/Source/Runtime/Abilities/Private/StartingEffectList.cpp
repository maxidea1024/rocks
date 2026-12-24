#include "StartingEffectList.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/AbilityTemplateSet.h>
#include <Abilities/AbilityWorldSubsystem.h>
#include <Abilities/StartingEffect.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

void ReportStartingEffect(const AbilitySystemComponent& component, AssetId asset,
                          const char* reason) noexcept {
    Log::Error(
        LogAbilities,
        "The ability system of actor {Owner} starts without Ability Effect {Asset}: {Reason}",
        component.GetWorld().GetEntityId(component.GetOwner()), asset, reason);
}

// 없어지는 중이면 참이다. 파괴는 프레임 끝에 끝나므로 등록은 그때까지 남아 있다.
bool IsLeaving(const AbilitySystemComponent& component) noexcept {
    const World& world = component.GetWorld();
    return !component.IsRegistered() || world.IsDestroyRequested(component.Handle()) ||
           world.IsDestroyRequested(component.GetOwner());
}

} // namespace

StartingEffectList::StartingEffectList(Allocator& allocator) noexcept : items_(allocator) {
}

void StartingEffectList::Load(const AbilitySystemComponent& component,
                              AbilityWorldSubsystem& abilities,
                              const Array<StartingEffect>& effects) noexcept {
    for (const StartingEffect& effect : effects) {
        const AssetId asset = effect.effect.asset;
        auto lease = abilities.Preload(effect.effect);
        if (!lease) {
            ReportStartingEffect(component, asset, ErrorCodeName(lease.Error()));
            continue;
        }

        if (auto added = items_.TryPushBack(Item{asset, effect.level, Move(lease.Value())});
            !added) {
            ReportStartingEffect(component, asset, ErrorCodeName(added.Error()));
        }
    }
}

bool StartingEffectList::IsFinished() const noexcept {
    for (const Item& item : items_) {
        if (!item.lease.IsFinished()) {
            return false;
        }
    }

    return true;
}

bool StartingEffectList::Apply(AbilitySystemComponent& component) noexcept {
    // 효과가 부른 게임 코드가 이 목록을 가진 상태를 없앨 수 있다.
    const Array<Item> items = Move(items_);
    for (const Item& item : items) {
        if (IsLeaving(component)) {
            return false;
        }

        if (item.lease.Error() != ErrorCode::None) {
            ReportStartingEffect(component, item.asset, ErrorCodeName(item.lease.Error()));
            continue;
        }

        const auto spec =
            component.MakeEffectSpec(item.lease.Templates(), AbilityTemplateSet::Root, item.level);
        const auto applied = spec ? component.ApplyEffect(spec.Value())
                                  : Result<AbilityEffectApplied>::Failure(spec.Error());
        if (!applied) {
            ReportStartingEffect(component, item.asset, ErrorCodeName(applied.Error()));
        } else if (applied.Value().outcome == AbilityEffectOutcome::Refused) {
            ReportStartingEffect(component, item.asset,
                                 AbilityEffectRefusalName(applied.Value().refusal));
        }
    }

    return !IsLeaving(component);
}

} // namespace rocks::detail
