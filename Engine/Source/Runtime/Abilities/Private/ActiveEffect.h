#pragma once

#include "AttachedAbilities.h"
#include "AttachedRules.h"
#include "EffectAttachment.h"
#include "EffectSchedule.h"

#include <Abilities/AbilityEffectRemoval.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>

namespace rocks::detail {

// 컴포넌트에 붙어 있는 시간 효과 하나다(UE FActiveGameplayEffect — Docs/Design/Abilities 4.3절).
// ActiveEffectList가 갖고 고친다. 지운 뒤에도 목록을 도는 동안에는 남아 있다.
struct ActiveEffect {
    // 다음 주기가 끝남과 이만큼(초) 안이면 같은 시각으로 본다. float인 주기를 여러 번 더한 시각이
    // 끝남을 아주 조금 넘는 일이 있다.
    static constexpr double SameTimeSeconds = 1.0e-4;

    // 억제하는 까닭이다. 하나라도 있으면 억제다(5.1절).
    enum class Inhibition : uint8 {
        // 대상의 태그가 ongoing 조건에 맞지 않는다.
        Conditions = 1,
        // 게임 규칙이 억제했다.
        Rule = 2,
        // 붙는 가운데다. 규칙의 OnAttached를 모두 부르면 풀린다.
        Attaching = 4,
    };

    // 이 효과와 함께 떨어질 효과다(5.8절).
    struct LinkedEffect {
        // 거는 가운데면 0이다.
        uint64 serial = 0;
        // 건 항목의 번호다(EffectLinkTemplate::number).
        uint32 link = 0;
        uint32 stacksToRemove = 0;
    };

    explicit ActiveEffect(Allocator& allocator) noexcept : linked(allocator) {
    }

    bool IsInhibited() const noexcept {
        return inhibitedBy != 0;
    }

    bool IsInhibitedBy(Inhibition cause) const noexcept {
        return (inhibitedBy & static_cast<uint8>(cause)) != 0;
    }

    // 까닭을 더하거나 뺀 뒤의 inhibitedBy다.
    uint8 InhibitedByWith(Inhibition cause, bool on) const noexcept {
        const uint8 bit = static_cast<uint8>(cause);
        return static_cast<uint8>(on ? inhibitedBy | bit : inhibitedBy & ~bit);
    }

    const EffectSpecState& Spec() const noexcept {
        return *attachment->Spec();
    }

    EffectSpecState& Spec() noexcept {
        return *attachment->Spec();
    }

    bool HasDuration() const noexcept {
        return expirySlot != EffectSchedule::NoSlot;
    }

    bool HasPeriod() const noexcept {
        return periodSlot != EffectSchedule::NoSlot;
    }

    double EndTime() const noexcept {
        return start + duration;
    }

    // 다음 주기의 시각이다. 앞의 시각에 더해 가지 않고 처음부터 센다. 그래서 오래 돌아도 밀리지
    // 않는다.
    double NextPeriodTime() const noexcept {
        return periodStart + static_cast<double>(periodCount) * period;
    }

    uint64 serial = 0;
    // 마지막으로 알린 쌓인 수다. 알림을 받는 쪽이 또 쌓아도 알림의 수가 뒤로 가지 않는다.
    uint32 reportedStacks = 0;
    // 늘 있다.
    UniquePtr<EffectAttachment> attachment;

    // 아래 시각은 World의 게임 시간(초)이다.
    double start = 0.0;
    // 이번에 정한 기간이다. 끝이 없으면 0이다.
    double duration = 0.0;
    // 다시 셀 때 쓰는 기간이다. 늘리거나 고친 몫은 들지 않는다.
    double fullDuration = 0.0;
    double period = 0.0;
    double periodStart = 0.0;
    uint64 periodCount = 0;
    uint32 expirySlot = EffectSchedule::NoSlot;
    uint32 periodSlot = EffectSchedule::NoSlot;

    // 게임 규칙 없이 붙었으면 null이다.
    SharedPtr<AttachedRules> rules;
    // 능력을 주지 않는 효과면 null이다.
    UniquePtr<AttachedAbilities> abilities;
    // 항목과 효과의 짝마다 하나다.
    Array<LinkedEffect> linked;

    // Inhibition을 모은 것이다. 0이 아니면 준 것을 거두어 두었다. 기간은 흐른다.
    uint8 inhibitedBy = 0;
    // 이번 태그 조건 보기에서 억제가 바뀐 횟수다(5.3절).
    uint32 flips = 0;
    // 억제된 채 붙거나 쌓여 실행을 미뤘다.
    bool executesWhenReleased = false;
    // 억제되지 않은 적이 있다. 처음 풀리는 것은 붙이기의 일부라 주기를 다시 세지 않는다.
    bool released = false;
    // Applied를 알렸다. 그 전의 억제는 따로 알리지 않는다. Applied가 지금의 억제를 말한다.
    bool announced = false;
    // 마지막으로 알린 억제다. announced일 때만 쓴다.
    bool reportedInhibited = false;
    bool removed = false;
    // 지운 까닭이다. removed일 때만 쓴다.
    AbilityEffectRemoval removal = AbilityEffectRemoval::None;
    // 저장한 상태에서 돌아와 아직 연출 신호를 보내지 않았다. 규칙이 다시 억제를 정한 뒤에 Started
    // 없이 보낸다(10.3절).
    bool awaitsCues = false;
    // 지웠음을 알렸다. 지우는 가운데 컴포넌트가 떠나면 떠나는 쪽이 먼저 알린다.
    bool removalTold = false;

    // --- 복구하는 동안만 쓴다(AbilityStateRestorer) ---

    // 저장하지 않는 AbilityKit의 몫이라 남길 쌓인 수다. 0이면 뗀다.
    uint32 keptStacks = 0;
    // 함께 떨어질 효과에 남길 몫을 옮겼다.
    bool keptLinked = false;
    // 저장한 것에서 돌아올 짝을 linked에서 뺐다.
    bool linksChosen = false;
    // 저장한 효과를 받아들였다.
    bool absorbed = false;
};

} // namespace rocks::detail
