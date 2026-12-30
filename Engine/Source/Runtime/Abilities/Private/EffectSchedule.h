#pragma once

#include "EffectScheduleKind.h"

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks {

class GameplayTask;

namespace detail {

class AbilitySystemState;

// World 하나의 효과와 능력 task의 일정이다(Docs/Design/Abilities 4.4절 ABD6). 일을 (시각, 종류,
// 넣은 순서)로 꺼낸다. 효과는 붙을 때 자리를 만들어 두고 떠날 때 버린다. 자리가 있으면 시각을
// 정하고 바꾸는 일은 할당하지 않으므로 실패하지 않는다.
//
// 사용 예:
//   auto slot = schedule.Create(EffectScheduleKind::Expiry, owner, serial);
//   schedule.Start(slot.Value(), now + 5.0);
//   while (schedule.PopDue(now, item)) { Run(item); }
//   schedule.Destroy(slot.Value());
class ROCKS_ABILITIES_API EffectSchedule {
public:
    // 자리가 없다는 번호다.
    static constexpr uint32 NoSlot = NumericLimits<uint32>::Max();

    struct Item {
        double time = 0.0;
        EffectScheduleKind kind = EffectScheduleKind::Period;
        // Timer면 비었다.
        WeakPtr<AbilitySystemState> owner{};
        // owner 안에서 효과의 번호다.
        uint64 serial = 0;
        // Timer만 있다. AbilityTask다.
        WeakPtr<GameplayTask> task{};
    };

    explicit EffectSchedule(Allocator& allocator) noexcept
        : slots_(allocator), free_(allocator), heap_(allocator) {
    }

    // 아직 예정이 없는 자리를 만든다. 오류: 할당 실패, 자리의 번호가 모자라면 CapacityExceeded.
    Result<uint32> Create(EffectScheduleKind kind, const SharedPtr<AbilitySystemState>& owner,
                          uint64 serial) noexcept;

    // Timer의 자리다. task는 AbilityTask여야 한다. 오류는 위와 같다.
    Result<uint32> CreateTimer(const SharedPtr<GameplayTask>& task) noexcept;

    // 예정을 지우고 자리를 버린다. NoSlot이면 아무 일도 하지 않는다.
    void Destroy(uint32 slot) noexcept;

    // time(초, World의 게임 시간)에 일을 예정한다. 이미 예정이 있으면 바꾼다. 지난 시각이어도 된다.
    void Start(uint32 slot, double time) noexcept;

    // 예정을 지운다. 자리는 남는다.
    void Stop(uint32 slot) noexcept;

    // 예정된 시각이다. 예정이 있어야 한다.
    double TimeOf(uint32 slot) const noexcept;

    // limit까지의 일 가운데 가장 앞선 것을 꺼낸다. 없으면 거짓이다.
    bool PopDue(double limit, Item& out) noexcept;

    // 예정된 일의 수다.
    usize Count() const noexcept {
        return heap_.Size();
    }

    // 쓰고 있는 자리의 수다.
    usize SlotCount() const noexcept {
        return slots_.Size() - free_.Size();
    }

private:
    static constexpr uint32 NotQueued = NumericLimits<uint32>::Max();

    struct Slot {
        Item item;
        // 넣은 순서다.
        uint64 order = 0;
        // heap_ 안의 자리다.
        uint32 position = NotQueued;
    };

    Result<uint32> AddSlot(Slot&& slot) noexcept;
    bool IsBefore(uint32 left, uint32 right) const noexcept;
    void Place(uint32 slot, uint32 position) noexcept;
    void MoveUp(uint32 position) noexcept;
    void MoveDown(uint32 position) noexcept;

    Array<Slot> slots_;
    // 버린 자리다. 다시 쓴다. 크기는 slots_만큼 잡아 둔다.
    Array<uint32> free_;
    // 앞선 것이 위인 이진 힙이다. 크기는 slots_만큼 잡아 둔다.
    Array<uint32> heap_;
    uint64 nextOrder_ = 1;
};

} // namespace detail
} // namespace rocks
