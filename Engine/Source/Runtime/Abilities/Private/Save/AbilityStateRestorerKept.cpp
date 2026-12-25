#include "../ActiveEffectList.h"
#include "AbilityStateRestorer.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

// 저장하지 않는 AbilityKit이 건 효과를 복구하는 동안 남겨 두는
// 일이다(Docs/Design/Abilities 10.3절). 떼었다가 복구한 뒤에 다시 걸면, 그 효과가 올린 최대
// 체력까지 찬 체력이 먼저 잘린다.
namespace rocks::detail {

namespace {

// effect에 stacks만큼 더 남긴다. 모두 빼라는 뜻으로 적은 큰 수일 수 있어 남은 만큼에서 자른다.
void KeepStacks(ActiveEffect& effect, uint32 stacks) noexcept {
    effect.keptStacks += math::Min(effect.Spec().stackCount - effect.keptStacks, stacks);
}

} // namespace

void AbilityStateRestorer::MarkKeptEffects() noexcept {
    for (const UniquePtr<ActiveEffect>& effect : list_.effects_) {
        effect->keptStacks = 0;
        effect->keptLinked = false;
        effect->absorbed = false;
    }

    for (const SharedPtr<GivenKit>& kit : keptKits_) {
        for (const GivenKit::Effect& share : kit->effects) {
            ActiveEffect* const effect =
                share.stacks != 0 ? list_.FindMutable(share.serial) : nullptr;
            if (effect != nullptr) {
                KeepStacks(*effect, share.stacks);
            }
        }
    }

    // 함께 떨어질 효과가 목록에서 앞에 있을 수 있어 더 옮길 것이 없을 때까지 본다.
    for (bool progressed = true; progressed;) {
        progressed = false;
        for (const UniquePtr<ActiveEffect>& effect : list_.effects_) {
            if (effect->keptStacks != 0 && !effect->keptLinked) {
                effect->keptLinked = true;
                progressed = true;
                MarkKeptLinks(*effect);
            }
        }
    }
}

void AbilityStateRestorer::MarkKeptLinks(ActiveEffect& owner) noexcept {
    // 저장한 효과를 받아들일 것이면 함께 떨어질 효과도 저장한 것에서 돌아온다.
    for (const Item& item : items_) {
        if (item.prepared && ActiveEffectList::StacksOn(item.prepared->Spec(), owner)) {
            return;
        }
    }

    for (const ActiveEffect::LinkedEffect& linked : owner.linked) {
        if (ActiveEffect* const child = list_.FindMutable(linked.serial)) {
            KeepStacks(*child, linked.stacksToRemove);
        }
    }
}

void AbilityStateRestorer::MergeKeptEffects() noexcept {
    // 다른 효과를 떼는 동안 부른 게임 코드가 쌓인 수를 줄였을 수 있다.
    for (const UniquePtr<ActiveEffect>& effect : list_.effects_) {
        effect->keptStacks = math::Min(effect->keptStacks, effect->Spec().stackCount);
    }

    for (Item& item : items_) {
        if (!item.prepared) {
            continue;
        }

        for (const UniquePtr<ActiveEffect>& effect : list_.effects_) {
            // 두 번 받아들이면 앞에서 받은 함께 떨어질 효과를 잊는다. 그런 저장은 잘못된 것이다.
            if (effect->keptStacks != 0 && !effect->absorbed &&
                ActiveEffectList::StacksOn(item.prepared->Spec(), *effect)) {
                Absorb(*effect, item);
                break;
            }
        }
    }

    for (const UniquePtr<ActiveEffect>& effect : list_.effects_) {
        if (!effect->removed && effect->keptStacks != 0 && !effect->absorbed) {
            SetKeptStacks(*effect, effect->keptStacks);
        }
    }
}

void AbilityStateRestorer::Absorb(ActiveEffect& kept, Item& item) noexcept {
    ActiveEffect& saved = *item.prepared;
    // 에셋을 다시 읽었으면 한도는 새것을 따른다.
    const uint32 limit = saved.Spec().Effect().stackLimit;
    const uint32 most = limit != 0 ? limit : NumericLimits<uint32>::Max();
    const uint32 added = saved.Spec().stackCount;
    const uint32 taken = math::Min(added, most - math::Min(most, kept.keptStacks));
    kept.absorbed = true;
    kept.linked = Move(saved.linked);
    Retarget(saved.serial, kept.serial);
    list_.ReleaseSlots(saved);
    item.prepared.Reset();
    item.kept = &kept;
    // 목록에 넣지 않으므로 여기서 센다.
    report_.reducedStacks += item.reduced || taken != added ? 1u : 0u;
    SetKeptStacks(kept, kept.keptStacks + taken);
}

void AbilityStateRestorer::LoseAbsorbed(uint64 serial, uint32 stacks) noexcept {
    ActiveEffect* const effect = list_.FindMutable(serial);
    if (effect == nullptr) {
        return;
    }

    const uint32 count = effect->Spec().stackCount;
    const uint32 lost = math::Min(count - math::Min(count, effect->keptStacks), stacks);
    if (lost != 0) {
        ++report_.reducedStacks;
        SetKeptStacks(*effect, count - lost);
    }
}

void AbilityStateRestorer::Retarget(uint64 from, uint64 to) noexcept {
    const auto retarget = [from, to](Array<ActiveEffect::LinkedEffect>& linked) noexcept {
        for (ActiveEffect::LinkedEffect& entry : linked) {
            entry.serial = entry.serial == from ? to : entry.serial;
        }
    };
    for (Item& item : items_) {
        if (item.prepared) {
            retarget(item.prepared->linked);
        }
    }

    for (const UniquePtr<ActiveEffect>& effect : list_.effects_) {
        retarget(effect->linked);
    }

    for (const SharedPtr<GivenKit>& kit : kits_) {
        if (!kit) {
            continue;
        }

        for (GivenKit::Effect& share : kit->effects) {
            share.serial = share.serial == from ? to : share.serial;
        }
    }
}

void AbilityStateRestorer::SetKeptStacks(ActiveEffect& effect, uint32 stacks) noexcept {
    if (effect.Spec().stackCount == stacks) {
        return;
    }

    effect.Spec().stackCount = stacks;
    ++list_.stackRevision_;
    // 다시 셈하지 못하면 앞의 크기가 남고 까닭은 로그에 있다.
    if (effect.attachment->Recalculate() && !effect.IsInhibited()) {
        effect.attachment->Push();
    }
}

} // namespace rocks::detail
