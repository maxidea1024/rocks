#include "../AbilityKitList.h"
#include "AbilitySavedValues.h"
#include "AbilityStateRestorer.h"

#include <Abilities/AbilityKit.generated.h>
#include <Abilities/AbilityKitTemplate.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

// 저장한 AbilityKit을 되돌리는 일이다(Docs/Design/Abilities 10.3절).
namespace rocks::detail {

// --- 준비 ---

Result<void> AbilityStateRestorer::PrepareKits() noexcept {
    if (auto sized = kits_.TryResize(saved_.kits.Size()); !sized) {
        return sized;
    }

    if (auto sized = lostAbilities_.TryResize(saved_.abilities.Size()); !sized) {
        return sized;
    }

    const usize current = state_.Kits().Kits().Size();
    if (auto reserved = nextKits_.TryReserve(current + saved_.kits.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = keptKits_.TryReserve(current); !reserved) {
        return reserved;
    }

    KeepUnsavable();
    for (usize index = 0; index < saved_.kits.Size(); ++index) {
        const AbilitySavedKit& saved = saved_.kits[index];
        const AssetId asset = saved.kit.asset;
        const AbilityStateLease::Entry* const entry = lease_.Find(asset, TypeIdOf<AbilityKit>());
        const SharedPtr<const AbilityTemplateSet> templates =
            entry != nullptr ? entry->lease.Templates() : SharedPtr<const AbilityTemplateSet>{};
        if (templates) {
            if (auto prepared = PrepareKit(saved, templates, kits_[index]); !prepared) {
                return prepared;
            }
        } else {
            ++report_.skippedKits;
        }

        if (LosesItems(index)) {
            for (const uint32 ability : saved.abilities) {
                if (ability < lostAbilities_.Size()) {
                    lostAbilities_[ability] = true;
                }
            }
        }

        if (!kits_[index]) {
            continue;
        }

        // 자리는 위에서 잡았다.
        (void)nextKits_.TryPushBack(kits_[index]);
        if (auto attached = AttachKitSets(*kits_[index]); !attached) {
            return attached;
        }
    }

    return Result<void>::Success();
}

void AbilityStateRestorer::KeepUnsavable() noexcept {
    for (const SharedPtr<GivenKit>& kit : state_.Kits().Kits()) {
        if (!kit->savable) {
            (void)nextKits_.TryPushBack(kit);
            (void)keptKits_.TryPushBack(kit);
        }
    }
}

Result<void> AbilityStateRestorer::OrderKits() noexcept {
    Array<SharedPtr<GivenKit>> ordered(*allocator_);
    if (auto reserved = ordered.TryReserve(nextKits_.Size()); !reserved) {
        return reserved;
    }

    usize next = 0;
    const auto takeKept = [&]() noexcept {
        (void)ordered.TryPushBack(keptKits_[next]);
        ++next;
    };
    for (const SharedPtr<GivenKit>& kit : kits_) {
        // 저장한 것이 이어 쓴 번호가 앞의 목록에서 받은 순서를 말한다.
        while (kit && next < keptKits_.Size() && keptKits_[next]->serial < kit->serial) {
            takeKept();
        }

        if (kit) {
            (void)ordered.TryPushBack(kit);
        }
    }

    while (next < keptKits_.Size()) {
        takeKept();
    }

    nextKits_ = Move(ordered);
    return Result<void>::Success();
}

bool AbilityStateRestorer::LosesItems(usize index) const noexcept {
    return !kits_[index] || !saved_.kits[index].given;
}

Result<void> AbilityStateRestorer::PrepareKit(const AbilitySavedKit& saved,
                                              const SharedPtr<const AbilityTemplateSet>& templates,
                                              SharedPtr<GivenKit>& out) noexcept {
    const auto sourceObject =
        AbilitySavedValues::FindObject(state_.Component(), saved.sourceObject);
    if (!sourceObject) {
        return Result<void>::Failure(sourceObject.Error());
    }

    auto made = SharedPtr<GivenKit>::TryMake(*allocator_, *allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    GivenKit& kit = *made.Value();
    kit.asset = saved.kit.asset;
    kit.serial = KitSerial(kit.asset);
    kit.sourceObject = sourceObject.Value();
    kit.templates = templates;
    if (saved.given) {
        // 게임 코드가 도는 동안 빼면 다 되돌린 뒤에 거둔다.
        kit.state = GivenKit::State::Giving;
        if (auto reserved = kit.sets.TryReserve(kit.Data().sets.Size()); !reserved) {
            return reserved;
        }

        if (auto reserved = kit.effects.TryReserve(saved.effects.Size()); !reserved) {
            return reserved;
        }

        if (auto sized = kit.abilities.TryResize(saved.abilities.Size()); !sized) {
            return sized;
        }
    }

    out = Move(made.Value());
    return Result<void>::Success();
}

uint64 AbilityStateRestorer::KitSerial(AssetId asset) noexcept {
    AbilityKitList& current = state_.Kits();
    for (const SharedPtr<GivenKit>& kit : current.Kits()) {
        bool taken = false;
        for (const SharedPtr<GivenKit>& restored : nextKits_) {
            taken = taken || restored->serial == kit->serial;
        }

        if (!taken && kit->asset == asset) {
            return kit->serial;
        }
    }

    return current.TakeSerial();
}

Result<void> AbilityStateRestorer::ParkConflicts(TypeId type) noexcept {
    if (state_.Attributes().HasExactSet(type)) {
        // 같은 클래스면 객체를 그대로 쓴다. 다른 것과 겹칠 수도 없다.
        return Result<void>::Success();
    }

    Array<ObjectHandle> conflicts(*allocator_);
    if (auto found = state_.Attributes().FindConflicts(type, conflicts); !found) {
        return found;
    }

    for (const ObjectHandle set : conflicts) {
        // 컴포넌트가 스스로 가진 묶음과 함께 복구한 것의 묶음은 남는다. 그것과 겹치면 이 묶음을
        // 붙이지 못하고 까닭을 알린다.
        bool stays = state_.Kits().FindHolder(set) == nullptr;
        for (const SharedPtr<GivenKit>& restored : nextKits_) {
            stays = stays || restored->Holds(set);
        }

        if (stays) {
            return Result<void>::Success();
        }
    }

    for (const ObjectHandle set : conflicts) {
        if (auto parked = state_.Attributes().Park(set); !parked) {
            return parked;
        }
    }

    return Result<void>::Success();
}

Result<void> AbilityStateRestorer::AttachKitSets(GivenKit& kit) noexcept {
    if (kit.state != GivenKit::State::Giving) {
        return Result<void>::Success();
    }

    for (const AbilityKitTemplate::Set& set : kit.Data().sets) {
        if (auto parked = ParkConflicts(set.type); !parked) {
            return parked;
        }

        const ObjectHandle present = state_.Attributes().FindSet(set.type);
        if (!present.IsNull()) {
            bool shared = state_.Kits().FindHolder(present) != nullptr;
            for (const SharedPtr<GivenKit>& other : nextKits_) {
                shared = shared || other->Holds(present);
            }

            // 컴포넌트가 스스로 가진 묶음이면 그대로 쓴다.
            if (shared) {
                (void)kit.sets.TryPushBack({.type = set.type, .object = present});
            }

            continue;
        }

        if (auto reserved = attachedSets_.TryReserve(attachedSets_.Size() + 1); !reserved) {
            return reserved;
        }

        const auto added = state_.Attributes().AddSet(set.type, set.initial.View());
        if (added) {
            (void)attachedSets_.TryPushBack({.type = set.type, .object = added.Value()});
            (void)kit.sets.TryPushBack({.type = set.type, .object = added.Value()});
        }

        // 다른 컴포넌트의 감시자가 이 컴포넌트를 World에서 뺐다.
        if (state_.IsClosed()) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        if (!added) {
            if (added.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(added.Error());
            }

            state_.Kits().ReportSet(kit, set.type, added.Error());
        }
    }

    return Result<void>::Success();
}

void AbilityStateRestorer::UndoKitSets() noexcept {
    for (usize left = attachedSets_.Size(); left != 0 && !state_.IsClosed(); --left) {
        const GivenKit::Set& set = attachedSets_[left - 1];
        if (state_.Attributes().FindSet(set.type) == set.object) {
            (void)state_.Attributes().RemoveSet(set.type);
        }
    }

    attachedSets_.Clear();
    state_.Attributes().UnparkAll();
}

void AbilityStateRestorer::LeaveOutKits(Array<usize>& leaving) noexcept {
    for (usize index = 0; index < kits_.Size(); ++index) {
        if (!LosesItems(index)) {
            continue;
        }

        for (const AbilitySavedKitEffect& share : saved_.kits[index].effects) {
            LoseShare(share.effect, share.stacks, leaving);
        }
    }
}

void AbilityStateRestorer::PrepareKitEffects() noexcept {
    for (usize index = 0; index < kits_.Size(); ++index) {
        if (!kits_[index] || kits_[index]->state != GivenKit::State::Giving) {
            continue;
        }

        for (const AbilitySavedKitEffect& share : saved_.kits[index].effects) {
            if (share.stacks == 0 || share.effect >= items_.Size() ||
                !items_[share.effect].prepared) {
                continue;
            }

            const ActiveEffect& effect = *items_[share.effect].prepared;
            // 자리는 PrepareKit이 잡았다.
            (void)kits_[index]->effects.TryPushBack(
                {.serial = effect.serial,
                 .stacks = math::Min(share.stacks, effect.Spec().stackCount)});
        }
    }

    for (const Item& item : items_) {
        if (item.prepared) {
            CutShares(item.prepared->serial, item.prepared->Spec().stackCount, item.overLimit);
        }
    }
}

void AbilityStateRestorer::CutShares(uint64 serial, uint32 left, uint32 lost) noexcept {
    if (lost == 0) {
        return;
    }

    const uint64 shares = TakeShares(serial, 0);
    if (shares > left) {
        (void)TakeShares(serial, math::Min<uint64>(shares - left, lost));
    }
}

uint64 AbilityStateRestorer::TakeShares(uint64 serial, uint64 most) noexcept {
    uint64 shares = 0;
    const auto take = [&](uint32& stacks) noexcept {
        shares += stacks;
        const uint32 cut = static_cast<uint32>(math::Min<uint64>(stacks, most));
        stacks -= cut;
        most -= cut;
    };
    for (usize left = kits_.Size(); left != 0; --left) {
        if (!kits_[left - 1]) {
            continue;
        }

        for (GivenKit::Effect& share : kits_[left - 1]->effects) {
            if (share.serial == serial) {
                take(share.stacks);
            }
        }
    }

    // 모두 떼는 짝은 나누어 가진 것이 아니다.
    const auto takeLinks = [&](Array<ActiveEffect::LinkedEffect>& linked) noexcept {
        for (usize left = linked.Size(); left != 0; --left) {
            ActiveEffect::LinkedEffect& entry = linked[left - 1];
            if (entry.serial != serial || entry.stacksToRemove == EffectLinkTemplate::AllStacks) {
                continue;
            }

            take(entry.stacksToRemove);
            if (entry.stacksToRemove == 0) {
                (void)linked.TryRemoveAt(left - 1, 1);
            }
        }
    };
    for (const Item& item : items_) {
        if (item.prepared) {
            takeLinks(item.prepared->linked);
        }
    }

    for (const UniquePtr<ActiveEffect>& effect : list_.effects_) {
        takeLinks(effect->linked);
    }

    return shares;
}

// --- 바꾸기 ---

void AbilityStateRestorer::NoteKitAbility(usize ability, uint64 serial) noexcept {
    for (usize index = 0; index < kits_.Size(); ++index) {
        // 준 것이 없다고 저장한 것이면 적을 자리도 없다. 그 능력은 되돌리지 않는다.
        if (LosesItems(index)) {
            continue;
        }

        const Array<uint32>& abilities = saved_.kits[index].abilities;
        for (usize position = 0; position < abilities.Size(); ++position) {
            if (abilities[position] == ability) {
                kits_[index]->abilities[position] = serial;
            }
        }
    }
}

void AbilityStateRestorer::FinishKits() noexcept {
    for (const SharedPtr<GivenKit>& kit : kits_) {
        if (state_.IsClosed()) {
            return;
        }

        if (kit && !state_.Kits().FinishRestored(kit)) {
            ++report_.skippedKits;
        }
    }

    // 저장한 것이 아니므로 세지 않는다. 주지 못한 까닭은 로그에 있다. 그사이 게임이 뺐으면 그때 다
    // 거두었다.
    for (const SharedPtr<GivenKit>& kit : keptKits_) {
        if (state_.IsClosed()) {
            return;
        }

        if (kit->state == GivenKit::State::Reading) {
            (void)state_.Kits().FinishRestored(kit);
        }
    }
}

} // namespace rocks::detail
