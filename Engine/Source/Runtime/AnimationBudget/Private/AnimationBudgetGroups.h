#pragma once

#include "AnimationBudgetEntry.h"
#include "AnimationBudgetSlot.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 등록된 컴포넌트를 leader pose의 묶음으로 모은다(Docs/Design/AnimationBudget 2.1절). World를
// 모른다. 더할 때만 할당한다.
//
//   groups.BeginGather();
//   for (자리마다) { groups.Slot(slot).member = ...; groups.Join(slot, leaderSlot); }
//   groups.GatherMembers();
//   planner.Plan(groups.Entries(), frame);
class ROCKS_ANIMATIONBUDGET_API AnimationBudgetGroups {
public:
    explicit AnimationBudgetGroups(Allocator& allocator) noexcept
        : slots_(allocator), entries_(allocator), roots_(allocator), usedOffsets_(allocator) {
    }

    // 컴포넌트를 더하고 자리를 준다. 오류: OutOfMemory(바뀐 것이 없다).
    Result<uint32> Add(ObjectHandle component) noexcept;

    // 자리를 비운다. 이끌던 묶음도 없앤다. 따르던 것은 다음에 모을 때 다시 정한다.
    void Remove(uint32 slot) noexcept;

    // 빈 자리도 센 자리의 수다.
    uint32 SlotCount() const noexcept {
        return static_cast<uint32>(slots_.Size());
    }

    bool IsUsed(uint32 slot) const noexcept {
        return !slots_[slot].component.IsNull();
    }

    AnimationBudgetSlot& Slot(uint32 slot) noexcept {
        return slots_[slot];
    }

    // 모든 묶음의 입력을 비운다.
    void BeginGather() noexcept;

    // slot을 root가 이끄는 묶음에 넣는다. 자기 자리면 스스로 이끌고, None이면 배분에 넣지 않는다.
    void Join(uint32 slot, uint32 root) noexcept;

    // 자리마다 적어 둔 입력을 묶음에 모은다.
    void GatherMembers() noexcept;

    // slot이 든 묶음이다. 배분에 넣지 않는 것이면 null이다. 묶음이 늘거나 줄기 전까지 유효하다.
    const AnimationBudgetEntry* EntryOf(uint32 slot) const noexcept;

    Span<AnimationBudgetEntry> Entries() noexcept {
        return entries_.View();
    }

    // 묶음을 모두 없앤다. 등록은 남는다. 예산을 껐다 켤 때 쓴다.
    void ClearEntries() noexcept;

private:
    void AddEntry(uint32 slot) noexcept;
    void RemoveEntry(uint32 slot) noexcept;
    // 비어 있는 가장 작은 번호를 쓴다고 적고 준다.
    uint32 TakeOffset() noexcept;

    Array<AnimationBudgetSlot> slots_;
    // 자리의 수만큼 용량이 있어서 묶음을 만들 때 할당하지 않는다.
    Array<AnimationBudgetEntry> entries_;
    // entries_와 같은 차례로, 묶음을 이끄는 자리다.
    Array<uint32> roots_;
    // 쓰는 묶음 번호를 비트로 적은 것이다.
    Array<uint64> usedOffsets_;
    uint32 firstFree_ = AnimationBudgetSlot::None;
};

} // namespace rocks
