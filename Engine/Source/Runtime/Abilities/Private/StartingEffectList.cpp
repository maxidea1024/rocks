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
                          ErrorCode error) noexcept {
    Log::Error(LogAbilities,
               "The ability system of actor {Owner} starts without Ability Effect {Asset}: {Error}",
               component.GetWorld().GetEntityId(component.GetOwner()), asset, ErrorCodeName(error));
}

} // namespace

StartingEffectList::StartingEffectList(Allocator& allocator) noexcept : items_(allocator) {
}

void StartingEffectList::Load(const AbilitySystemComponent& component,
                              AbilityWorldSubsystem& abilities,
                              const Array<StartingEffect>& effects) noexcept {
    for (const StartingEffect& effect : effects) {
        const AssetId asset = effect.effect.asset;
        auto lease = abilities.Preload(asset);
        if (!lease) {
            ReportStartingEffect(component, asset, lease.Error());
            continue;
        }

        if (auto added = items_.TryPushBack(Item{asset, effect.level, Move(lease.Value())});
            !added) {
            ReportStartingEffect(component, asset, added.Error());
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

void StartingEffectList::Apply(AbilitySystemComponent& component) noexcept {
    // 효과가 부른 게임 코드가 이 목록을 가진 상태를 없앨 수 있다.
    const Array<Item> items = Move(items_);
    for (const Item& item : items) {
        if (item.lease.Error() != ErrorCode::None) {
            ReportStartingEffect(component, item.asset, item.lease.Error());
            continue;
        }

        if (!component.IsRegistered()) {
            return;
        }

        const auto spec =
            component.MakeEffectSpec(item.lease.Templates(), AbilityTemplateSet::Root, item.level);
        const auto applied = spec ? component.ApplyEffect(spec.Value())
                                  : Result<AbilityEffectApplied>::Failure(spec.Error());
        if (!applied) {
            ReportStartingEffect(component, item.asset, applied.Error());
        }
    }
}

} // namespace rocks::detail
