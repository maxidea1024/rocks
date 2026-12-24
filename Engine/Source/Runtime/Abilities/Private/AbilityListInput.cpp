#include "AbilityList.h"
#include "AbilityListScopes.h"
#include "AbilitySystemState.h"

#include <Abilities/AbilitiesLog.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Tags/TagDictionary.h>

// 능력이 입력을 듣는 일이다(Docs/Design/Abilities 6.7절).
//
// 눌림이 바뀌면 관계된 능력에 할 일을 모두 적은 뒤 받은 순서로 한다. 하는 가운데 게임 코드가 또
// 누르거나 떼면 안쪽이 그때까지 남은 일을 새 상태로 마저 하고, 바깥은 할 일이 없음을 보고 그만둔다.
// 도는 능력은 마지막에 들은 것과 지금이 다를 때만 듣는다. 그래서 누름과 뗌은 언제나 번갈아 온다.
namespace rocks::detail {

Result<void> AbilityList::CheckInputTag(tags::TagId tag) const noexcept {
    if (auto usable = CheckUse(); !usable) {
        return usable;
    }

    return blocks_.Value().Dictionary().Contains(tag)
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

// --- 누름과 뗌 ---

Result<void> AbilityList::PressInput(tags::TagId tag) noexcept {
    if (auto usable = CheckInputTag(tag); !usable) {
        return usable;
    }

    const Lock lock(*this);
    const Nesting nesting(*world_);
    if (auto shallow = CheckDepth(nesting, "inputs"); !shallow) {
        return shallow;
    }

    // 누르고 있는 동안 World의 처리에서 다시 부른다.
    if (auto listed = owner_.ListForInput(); !listed) {
        return listed;
    }

    const auto count = pressedInputs_.Add(tag);
    if (!count) {
        return Result<void>::Failure(count.Error());
    }

    if (count.Value() == 1) {
        ChangeInput(tag, true);
    }

    return Result<void>::Success();
}

Result<void> AbilityList::ReleaseInput(tags::TagId tag) noexcept {
    if (auto usable = CheckInputTag(tag); !usable) {
        return usable;
    }

    const Lock lock(*this);
    const Nesting nesting(*world_);
    if (auto shallow = CheckDepth(nesting, "inputs"); !shallow) {
        return shallow;
    }

    if (pressedInputs_.Remove(tag) == 1) {
        ChangeInput(tag, false);
    }

    return Result<void>::Success();
}

void AbilityList::ChangeInput(tags::TagId tag, bool pressed) noexcept {
    for (const SharedPtr<AbilityGrant>& grant : grants_) {
        // 누를 때 있던 능력만 뗀 것을 듣는다.
        if (grant->inputTag == tag && grant->inputPressed != pressed) {
            grant->inputPressed = pressed;
            grant->inputChanged = true;
        }
    }

    DeliverInput();
}

void AbilityList::DeliverInput() noexcept {
    const Lock lock(*this);
    for (usize index = 0; index < grants_.Size(); ++index) {
        const SharedPtr<AbilityGrant> grant = grants_[index];
        if (!grant->inputChanged) {
            continue;
        }

        grant->inputChanged = false;
        if (grant->IsActive()) {
            SignalInput(grant);
        } else if (grant->inputPressed && !grant->IsLeaving() && StartsOnPress(*grant)) {
            (void)StartAndReport(grant, {AbilityStartCause::Input});
        }
    }
}

bool AbilityList::StartsOnPress(const AbilityGrant& grant) noexcept {
    // 아직 읽고 있으면 정의를 모른다. 시작이 NotReady를 알린다.
    return !grant.prepared || grant.Definition().inputStart != AbilityInputStart::Never;
}

void AbilityList::SignalInput(const SharedPtr<AbilityGrant>& grant) noexcept {
    const auto tell = [&](const SharedPtr<AbilityInstance>& instance) noexcept {
        const bool pressed = grant->inputPressed;
        if (instance->phase != Phase::Running || instance->heardPress == pressed) {
            return;
        }

        instance->heardPress = pressed;
        const uint64 run = instance->run;
        // 능력의 함수 안에서 기다리기 시작한 task는 이번 것을 듣지 않는다(7.2절).
        const uint64 limit = instance->signals.Mark();
        const Using use(instance);
        (void)Call(*instance, [pressed](Ability& ability) noexcept {
            if (pressed) {
                ability.OnInputPressed();
            } else {
                ability.OnInputReleased();
            }
        });
        if (instance->phase != Phase::Running || instance->run != run) {
            return;
        }

        const AbilitySignal signal =
            pressed ? AbilitySignal::InputPressed : AbilitySignal::InputReleased;
        (void)instance->signals.Notify(
            [signal](const AbilitySignalKey& key) noexcept { return key.signal == signal; }, signal,
            limit);
    };
    tell(SharedPtr<AbilityInstance>(grant->primary));
    // 부르는 동안 끝난 것은 목록에서 빠지므로 뒤에서부터 본다.
    for (usize left = grant->executions.Size(); left != 0; --left) {
        if (left <= grant->executions.Size()) {
            tell(SharedPtr<AbilityInstance>(grant->executions[left - 1]));
        }
    }
}

// --- 누르고 있는 동안 ---

bool AbilityList::StartsWhileHeld(const AbilityGrant& grant) noexcept {
    return grant.prepared && grant.Definition().inputStart == AbilityInputStart::WhileHeld;
}

void AbilityList::RetryHeldInputs() noexcept {
    if (pressedInputs_.IsEmpty() || !CheckUse()) {
        return;
    }

    const Lock lock(*this);
    for (usize index = 0; index < grants_.Size(); ++index) {
        const SharedPtr<AbilityGrant> grant = grants_[index];
        const bool waits = grant->inputPressed && StartsWhileHeld(*grant) && !grant->IsLeaving() &&
                           !grant->IsActive() && !grant->startWaiting;
        if (!waits || CheckState(*grant) != AbilityFailure::None) {
            continue;
        }

        {
            // 막힌 까닭은 누를 때 알렸다. 프레임마다 또 알리지 않는다.
            const Using use(grant->primary);
            AbilityActivationReasons reasons(*allocator_);
            const auto checked =
                CheckConditions(*grant, {AbilityStartCause::Input}, reasons, false);
            // 오류는 아래의 시작이 한 번 남긴다.
            if (checked ? checked.Value() != AbilityFailure::None : grant->startFailed) {
                continue;
            }
        }

        // 묻는 동안 부른 게임 코드가 뗐거나 뺐을 수 있다.
        if (grant->inputPressed && !grant->gone && !grant->IsLeaving() && !grant->IsActive() &&
            !grant->startWaiting) {
            (void)StartAndReport(grant, {AbilityStartCause::Input});
        }
    }
}

// --- 막기 ---

Result<void> AbilityList::BlockInput(tags::TagId tag) noexcept {
    if (auto usable = CheckInputTag(tag); !usable) {
        return usable;
    }

    const auto count = blockedInputs_.Add(tag);
    return count ? Result<void>::Success() : Result<void>::Failure(count.Error());
}

Result<bool> AbilityList::UnblockInput(tags::TagId tag) noexcept {
    if (auto usable = CheckInputTag(tag); !usable) {
        return Result<bool>::Failure(usable.Error());
    }

    return Result<bool>::Success(blockedInputs_.Remove(tag) != 0);
}

bool AbilityList::IsInputBlocked(tags::TagId tag) const noexcept {
    return tag.IsValid() && blocks_.HasValue() &&
           blockedInputs_.Covers(blocks_.Value().Dictionary(), tag);
}

// --- 능력의 입력 태그 ---

Result<void> AbilityList::SetInputTag(uint64 serial, tags::TagId tag) noexcept {
    auto usable = tag.IsValid() ? CheckInputTag(tag) : CheckUse();
    if (!usable) {
        return usable;
    }

    const SharedPtr<AbilityGrant> grant = FindShared(serial, true);
    if (!grant) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (grant->inputTag == tag) {
        return Result<void>::Success();
    }

    grant->inputTag = tag;
    if (grant->inputPressed) {
        grant->inputPressed = false;
        grant->inputChanged = true;
        DeliverInput();
    }

    return Result<void>::Success();
}

} // namespace rocks::detail
