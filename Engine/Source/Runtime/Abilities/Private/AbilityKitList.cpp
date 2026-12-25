#include "AbilityKitList.h"

#include "AbilitySystemAccess.h"
#include "AbilitySystemState.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilityEffectApplied.h>
#include <Abilities/AbilityEffectSpec.h>
#include <Abilities/AbilityKitTemplate.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <World/World.h>

namespace rocks::detail {

AbilityKitList::AbilityKitList(AbilitySystemState& owner, Allocator& allocator) noexcept
    : owner_(owner), allocator_(&allocator), kits_(allocator) {
}

Result<void> AbilityKitList::CheckUse() const noexcept {
    if (closed_ || !owner_.WorldState()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (owner_.Tags() == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return owner_.Attributes().IsInHook() || owner_.IsReplacing()
               ? Result<void>::Failure(ErrorCode::Busy)
               : Result<void>::Success();
}

const GivenKit* AbilityKitList::Find(uint64 serial) const noexcept {
    for (const SharedPtr<GivenKit>& kit : kits_) {
        if (kit->serial == serial) {
            return kit.Get();
        }
    }

    return nullptr;
}

bool AbilityKitList::Holds(const GivenKit& kit, ObjectHandle object) const noexcept {
    return kit.Holds(object) ||
           (!(kit.adding == TypeId{}) && owner_.Attributes().FindSet(kit.adding) == object);
}

const GivenKit* AbilityKitList::FindHolder(ObjectHandle object) const noexcept {
    for (const SharedPtr<GivenKit>& kit : kits_) {
        if (Holds(*kit, object)) {
            return kit.Get();
        }
    }

    return nullptr;
}

bool AbilityKitList::IsFromKit(ObjectHandle object) const noexcept {
    for (const GivenKit* kit = leaving_.Get(); kit != nullptr; kit = kit->nextLeaving.Get()) {
        if (Holds(*kit, object)) {
            return true;
        }
    }

    return FindHolder(object) != nullptr;
}

void AbilityKitList::Drop(const GivenKit& kit) noexcept {
    for (usize index = 0; index < kits_.Size(); ++index) {
        if (kits_[index].Get() == &kit) {
            (void)kits_.TryRemoveAt(index);
            return;
        }
    }
}

void AbilityKitList::Report(const GivenKit& kit, ErrorCode error) const noexcept {
    const AbilitySystemComponent& component = owner_.Component();
    Log::Error(
        LogAbilities, "The ability system of actor {Owner} can't use Ability Kit {Asset}: {Error}",
        component.GetWorld().GetEntityId(component.GetOwner()), kit.asset, ErrorCodeName(error));
}

void AbilityKitList::ReportSet(const GivenKit& kit, TypeId set, ErrorCode error) const noexcept {
    const AbilitySystemComponent& component = owner_.Component();
    Log::Error(LogAbilities,
               "Ability Kit ({Asset}) could not create attribute set {Set} for actor {Owner}: "
               "{Error}",
               kit.Data().name, set, component.GetWorld().GetEntityId(component.GetOwner()),
               ErrorCodeName(error));
}

// --- 주기 ---

Result<uint64> AbilityKitList::Give(AssetId asset, AbilityTemplateLease&& lease,
                                    const SharedPtr<const AbilityTemplateSet>& templates,
                                    const AbilityKitOptions& options) noexcept {
    using Given = Result<uint64>;
    if (auto usable = CheckUse(); !usable) {
        return Given::Failure(usable.Error());
    }

    auto made = SharedPtr<GivenKit>::TryMake(*allocator_, *allocator_);
    if (!made) {
        return Given::Failure(made.Error());
    }

    // 주는 동안 부른 게임 코드가 컴포넌트를 World에서 뺄 수 있다.
    const SharedPtr<AbilitySystemState> hold = owner_.SharedFromThis();
    const SharedPtr<GivenKit> kit = Move(made.Value());
    kit->serial = lastSerial_ + 1;
    kit->asset = asset;
    kit->sourceObject = options.sourceObject;
    kit->savable = options.savable;
    kit->lease = Move(lease);
    kit->templates = templates;
    if (auto added = kits_.TryPushBack(kit); !added) {
        return Given::Failure(added.Error());
    }

    ++lastSerial_;
    if (templates) {
        if (awake_) {
            (void)GiveItems(kit);
        }

        return Given::Success(kit->serial);
    }

    auto waiter = AbilityTemplateLease::Finished::TryCreate(
        *allocator_, [weakState = WeakPtr<AbilitySystemState>(hold),
                      weakKit = WeakPtr<GivenKit>(kit)](ErrorCode error) noexcept {
            const SharedPtr<AbilitySystemState> state = weakState.Lock();
            const SharedPtr<GivenKit> live = weakKit.Lock();
            if (state && live) {
                state->Kits().OnRead(live, error);
            }
        });
    // 이미 다 읽은 사본이면 여기서 바로 준다.
    const Result<void> waiting = waiter ? kit->lease.OnFinished(Move(waiter.Value()))
                                        : Result<void>::Failure(waiter.Error());
    if (!waiting) {
        Drop(*kit);
        return Given::Failure(waiting.Error());
    }

    return Given::Success(kit->serial);
}

void AbilityKitList::OnRead(const SharedPtr<GivenKit>& kit, ErrorCode error) noexcept {
    // 읽는 동안 뺐으면 lease도 놓았으므로 보통은 오지 않는다.
    if (closed_ || kit->state != GivenKit::State::Reading) {
        return;
    }

    if (error != ErrorCode::None) {
        Report(*kit, error);
        Drop(*kit);
        return;
    }

    kit->templates = kit->lease.Templates();
    if (awake_) {
        (void)GiveItems(kit);
    }
}

void AbilityKitList::GiveWaiting() noexcept {
    const SharedPtr<AbilitySystemState> hold = owner_.SharedFromThis();
    awake_ = true;
    const auto findNext = [this]() noexcept {
        for (const SharedPtr<GivenKit>& kit : kits_) {
            if (kit->state == GivenKit::State::Reading && kit->templates) {
                return kit;
            }
        }

        return SharedPtr<GivenKit>{};
    };
    // 준 것이 부른 게임 코드가 목록을 바꿀 수 있어 매번 처음부터 찾는다.
    for (SharedPtr<GivenKit> kit = findNext(); kit; kit = findNext()) {
        (void)GiveItems(kit);
    }
}

bool AbilityKitList::IsStopped(const GivenKit& kit) const noexcept {
    return closed_ || kit.state == GivenKit::State::Removed ||
           AbilitySystemAccess::IsLeaving(owner_.Component());
}

bool AbilityKitList::GiveItems(const SharedPtr<GivenKit>& kit) noexcept {
    if (auto reserved = kit->Reserve(); !reserved) {
        Report(*kit, reserved.Error());
        Drop(*kit);
        return false;
    }

    const SharedPtr<AbilitySystemState> hold = owner_.SharedFromThis();
    const Changing changing(*this);
    kit->state = GivenKit::State::Giving;
    GiveSets(*kit);
    GiveEffects(*kit);
    if (!IsStopped(*kit)) {
        owner_.Abilities().GiveKit(kit->templates, kit->sourceObject, kit->abilities);
    }

    if (closed_) {
        return true;
    }

    if (kit->state == GivenKit::State::Removed) {
        TakeBack(*kit);
    } else {
        kit->state = GivenKit::State::Given;
    }

    return true;
}

void AbilityKitList::GiveSets(GivenKit& kit) noexcept {
    for (const AbilityKitTemplate::Set& set : kit.Data().sets) {
        if (IsStopped(kit)) {
            return;
        }

        GiveSet(kit, set);
    }
}

void AbilityKitList::GiveSet(GivenKit& kit, const AbilityKitTemplate::Set& set) noexcept {
    // 자리는 Reserve가 잡았다.
    if (const ObjectHandle present = owner_.Attributes().FindSet(set.type); !present.IsNull()) {
        // 상태를 복구하는 동안 남은 묶음이다.
        if (kit.Holds(present)) {
            return;
        }

        // 컴포넌트가 스스로 가진 묶음이면 그대로 쓰고, 뺄 때도 건드리지 않는다.
        if (IsFromKit(present)) {
            (void)kit.sets.TryPushBack({.type = set.type, .object = present});
        }

        return;
    }

    // 복구하는 동안 남았던 것을 게임이 뗐으면 그 기록이 있다.
    for (usize index = 0; index < kit.sets.Size(); ++index) {
        if (kit.sets[index].type == set.type) {
            (void)kit.sets.TryRemoveAt(index);
            break;
        }
    }

    kit.adding = set.type;
    const auto added = owner_.Attributes().AddSet(set.type, set.initial.View());
    kit.adding = {};
    if (added) {
        (void)kit.sets.TryPushBack({.type = set.type, .object = added.Value()});
        return;
    }

    // 붙이며 부른 감시자가 컴포넌트를 World에서 뺐다.
    if (closed_) {
        return;
    }

    ReportSet(kit, set.type, added.Error());
}

void AbilityKitList::GiveEffects(GivenKit& kit) noexcept {
    const Array<AbilityKitTemplate::Effect>& effects = kit.Data().effects;
    for (usize index = 0; index < effects.Size(); ++index) {
        if (IsStopped(kit)) {
            return;
        }

        if (kit.isAgain && kit.templates->Effect(effects[index].effect).IsInstant()) {
            continue;
        }

        AbilitySystemComponent& component = owner_.Component();
        AbilityEffectContext context = component.MakeEffectContext();
        context.sourceObject = kit.sourceObject;
        const auto spec = component.MakeEffectSpec(kit.templates, effects[index].effect,
                                                   effects[index].level, Move(context));
        const auto applied = spec ? component.ApplyEffect(spec.Value())
                                  : Result<AbilityEffectApplied>::Failure(spec.Error());
        // 감시자가 컴포넌트를 World에서 뺐으면 component를 더 쓰지 못한다.
        if (closed_) {
            return;
        }

        const StringView name = kit.templates->Effect(effects[index].effect).name.View();
        const auto owner = component.GetWorld().GetEntityId(component.GetOwner());
        if (!applied) {
            Log::Error(LogAbilities,
                       "Ability Kit ({Asset}) could not apply Ability Effect ({Effect}) to actor "
                       "{Owner}: {Error}",
                       kit.Data().name, name, owner, ErrorCodeName(applied.Error()));
        } else if (applied.Value().outcome == AbilityEffectOutcome::Refused) {
            // 면역이나 확률은 게임의 사정이다.
            Log::Warning(LogAbilities,
                         "Actor {Owner} refused Ability Effect ({Effect}) of Ability Kit "
                         "({Asset}): {Reason}",
                         owner, name, kit.Data().name,
                         AbilityEffectRefusalName(applied.Value().refusal));
        } else if (applied.Value().addedStacks != 0) {
            kit.effects[index] = {.serial = applied.Value().effect.serial,
                                  .stacks = applied.Value().addedStacks};
        }
    }
}

// --- 빼기 ---

Result<void> AbilityKitList::Remove(uint64 serial, AbilityRemoval how) noexcept {
    if (auto usable = CheckUse(); !usable) {
        return usable;
    }

    SharedPtr<GivenKit> kit;
    for (const SharedPtr<GivenKit>& candidate : kits_) {
        if (candidate->serial == serial) {
            kit = candidate;
        }
    }

    if (!kit) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const bool isGiving = kit->state == GivenKit::State::Giving;
    kit->state = GivenKit::State::Removed;
    kit->removal = how;
    Drop(*kit);
    // 거두는 동안 받은 AbilityKit이 이것의 수치 묶음을 이어 가질 수 있게 한다.
    kit->nextLeaving = Move(leaving_);
    leaving_ = kit;
    // 주는 가운데면 주던 쪽이 멈추고 거둔다.
    if (!isGiving) {
        TakeBack(*kit);
    }

    return Result<void>::Success();
}

void AbilityKitList::TakeBack(GivenKit& kit) noexcept {
    // 끝나는 능력과 떨어지는 효과가 부른 게임 코드가 컴포넌트를 World에서 뺄 수 있다.
    const SharedPtr<AbilitySystemState> hold = owner_.SharedFromThis();
    const Changing changing(*this);
    owner_.Abilities().TakeKit(kit.abilities, kit.removal);
    for (const GivenKit::Effect& effect : kit.effects) {
        if (closed_) {
            return;
        }

        // 이미 사라졌으면 할 일이 없다. 너무 깊어서 떼지 못한 것은 그쪽이 Error를 남긴다.
        if (effect.stacks != 0) {
            (void)owner_.Effects().Remove(effect.serial, effect.stacks);
        }
    }

    ReleaseSets(kit);
    ForgetLeaving(kit);
}

void AbilityKitList::ForgetLeaving(const GivenKit& kit) noexcept {
    for (SharedPtr<GivenKit>* next = &leaving_; *next; next = &(*next)->nextLeaving) {
        if (next->Get() == &kit) {
            // kit의 주인은 부르는 쪽이다.
            SharedPtr<GivenKit> rest = Move((*next)->nextLeaving);
            *next = Move(rest);
            return;
        }
    }
}

void AbilityKitList::ReleaseSets(const GivenKit& kit) noexcept {
    for (usize left = kit.sets.Size(); left != 0 && !closed_; --left) {
        const GivenKit::Set set = kit.sets[left - 1];
        // 게임이 뗐다가 다시 붙인 묶음은 이것이 준 것이 아니다.
        if (!(owner_.Attributes().FindSet(set.type) == set.object) ||
            FindHolder(set.object) != nullptr) {
            continue;
        }

        if (const auto removed = owner_.Attributes().RemoveSet(set.type); !removed) {
            Report(kit, removed.Error());
        }
    }
}

// --- 복구 ---

void AbilityKitList::Replace(Array<SharedPtr<GivenKit>>&& kits) noexcept {
    const Array<SharedPtr<GivenKit>> old = Move(kits_);
    kits_ = Move(kits);
    for (const SharedPtr<GivenKit>& kit : old) {
        if (Find(kit->serial) == kit.Get()) {
            kit->WaitAgain();
            continue;
        }

        kit->state = GivenKit::State::Removed;
        ReleaseSets(*kit);
    }
}

bool AbilityKitList::FinishRestored(const SharedPtr<GivenKit>& kit) noexcept {
    switch (kit->state) {
    case GivenKit::State::Reading:
        return !kit->templates || GiveItems(kit);
    case GivenKit::State::Giving:
        kit->state = GivenKit::State::Given;
        break;
    case GivenKit::State::Given:
        break;
    case GivenKit::State::Removed:
        TakeBack(*kit);
        break;
    }

    return true;
}

uint32 AbilityKitList::RemapHandles(ActorRegenerationRemap remap, void* user) noexcept {
    uint32 changed = 0;
    for (const SharedPtr<GivenKit>& kit : kits_) {
        changed += RemapRegenerationHandle(kit->sourceObject, remap, user);
    }

    return changed;
}

void AbilityKitList::Close() noexcept {
    closed_ = true;
    leaving_ = {};
    const Array<SharedPtr<GivenKit>> kits = Move(kits_);
    kits_.Clear();
}

} // namespace rocks::detail
