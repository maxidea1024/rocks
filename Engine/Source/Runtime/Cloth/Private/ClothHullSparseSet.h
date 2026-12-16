#pragma once

#include <Core/Assert.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>

// UE TSparseSet<int32>의 칸 동작을 옮긴 것이다(Docs/Design/ClothSimulation 11.5.4절 — hull의 "점
// 가진 삼각형" 집합). 순회 차례(칸 번호 오름차순)가 hull 결과를 정하므로 칸 배정을 UE와 같게 둔다:
// 넣기는 LIFO 빈 칸 목록 머리 칸(없으면 끝에 새 칸)을 쓰고, 이미 있는 값 넣기는 잡았던 칸을
// 돌려준다 (새 칸이었으면 배열은 늘어난 채 그 칸이 빈 칸이 된다), 빼기는 그 칸을 빈 칸 목록 머리에
// 넣는다. 값은 0 이상(삼각형 번호)이다.
namespace rocks::cloth_convex {

class ClothHullSparseSet {
public:
    explicit ClothHullSparseSet(Allocator& allocator) noexcept
        : slotValues_(allocator), nextFree_(allocator), valueSlots_(allocator) {
    }

    // 값을 넣는다(UE TSparseSet::Add). 할당 실패만 오류다.
    Result<void> Add(int32 value) noexcept {
        ROCKS_ASSERT(value >= 0);
        const usize key = static_cast<usize>(value);
        if (key < valueSlots_.Size() && valueSlots_[key] >= 0) {
            // UE는 칸을 먼저 잡고 같은 값을 찾으면 그 칸을 빈 칸 목록 머리로 돌린다.
            if (freeHead_ < 0) {
                if (auto grown = AppendSlot(); !grown) {
                    return grown;
                }

                const usize slot = slotValues_.Size() - 1;
                nextFree_[slot] = freeHead_;
                freeHead_ = static_cast<int32>(slot);
            }

            return Result<void>::Success();
        }

        if (key >= valueSlots_.Size()) {
            const usize oldSize = valueSlots_.Size();
            if (auto resized = valueSlots_.TryResize(key + 1); !resized) {
                return resized;
            }

            for (usize index = oldSize; index < valueSlots_.Size(); ++index) {
                valueSlots_[index] = -1;
            }
        }

        usize slot = 0;
        if (freeHead_ >= 0) {
            slot = static_cast<usize>(freeHead_);
            freeHead_ = nextFree_[slot];
        } else {
            if (auto grown = AppendSlot(); !grown) {
                return grown;
            }

            slot = slotValues_.Size() - 1;
        }

        slotValues_[slot] = value;
        nextFree_[slot] = -1;
        valueSlots_[key] = static_cast<int32>(slot);
        return Result<void>::Success();
    }

    // 값을 빼고 있었으면 참이다(UE TSparseSet::Remove가 1을 돌려준 경우).
    bool Remove(int32 value) noexcept {
        if (!Contains(value)) {
            return false;
        }

        const usize key = static_cast<usize>(value);
        const usize slot = static_cast<usize>(valueSlots_[key]);
        slotValues_[slot] = -1;
        nextFree_[slot] = freeHead_;
        freeHead_ = static_cast<int32>(slot);
        valueSlots_[key] = -1;
        return true;
    }

    bool Contains(int32 value) const noexcept {
        if (value < 0) {
            return false;
        }

        const usize key = static_cast<usize>(value);
        return key < valueSlots_.Size() && valueSlots_[key] >= 0;
    }

    // 순회 첫 원소(가장 작은 칸의 값)이고, 비었으면 −1이다.
    int32 First() const noexcept {
        for (usize slot = 0; slot < slotValues_.Size(); ++slot) {
            if (slotValues_[slot] >= 0) {
                return slotValues_[slot];
            }
        }

        return -1;
    }

    // 칸 수(빈 칸 포함)와 칸의 값(빈 칸은 −1)이다. 시험이 칸 배정을 본다.
    usize SlotCount() const noexcept {
        return slotValues_.Size();
    }

    int32 SlotValue(usize slot) const noexcept {
        return slotValues_[slot];
    }

private:
    Result<void> AppendSlot() noexcept {
        if (auto reserved = slotValues_.TryReserve(slotValues_.Size() + 1); !reserved) {
            return reserved;
        }

        if (auto reserved = nextFree_.TryReserve(nextFree_.Size() + 1); !reserved) {
            return reserved;
        }

        // 위에서 용량을 확보했으므로 실패하지 않는다.
        (void)slotValues_.TryPushBack(-1);
        (void)nextFree_.TryPushBack(-1);
        return Result<void>::Success();
    }

    Array<int32> slotValues_;
    Array<int32> nextFree_;
    Array<int32> valueSlots_;
    int32 freeHead_ = -1;
};

} // namespace rocks::cloth_convex
