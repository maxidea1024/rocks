#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <WorldIntegration/Components/PrimitiveInstanceId.h>

namespace rocks {

// 인스턴스 번호와 안정 id를 잇는 테이블이다(Docs/Design/EngineRuntime 43.11절 — UE
// FPrimitiveInstanceDataManager의 id 테이블). InstancedStaticMeshComponent가 하나를 갖고 인스턴스
// 배열과 같은 순서로 바꾼다.
//
// 한 번도 지우지 않은 동안은 slot이 번호와 같고 배열을 만들지 않는다. 첫 지우기가 배열을 만든다.
// 지운 slot은 세대를 올려 다시 준다.
//
// 사용 예(확보가 먼저다 — 확보한 뒤의 변경은 실패하지 않는다):
//   if (auto reserved = table.TryReserveAdd(1); !reserved) { return reserved; }
//   const PrimitiveInstanceId id = table.Add();
//   if (auto prepared = table.TryPrepareRemove(); !prepared) { return prepared; }
//   table.RemoveAt(table.Find(id));
//
// 확보하지 않은 변경과 범위 밖 번호는 Fatal이다. 스레드: 한 스레드 전용이다.
class ROCKS_WORLDINTEGRATION_API InstanceIdTable {
public:
    static constexpr int32 InvalidIndex = -1;

    // firstGeneration은 처음 주는 세대다(세대가 끝에 닿는 시험만 바꾼다). 0이면 1로 본다.
    explicit InstanceIdTable(Allocator& allocator, uint32 firstGeneration = 1) noexcept;

    int32 Count() const noexcept {
        return count_;
    }

    // 지금까지 쓴 slot 수다. 모든 id의 slot은 이보다 작다. 전체를 다시 만들 때만 줄어든다.
    uint32 SlotCount() const noexcept;

    // 배열을 만들었으면 참이다(지운 적이 있다).
    bool HasArrays() const noexcept {
        return hasArrays_;
    }

    // count개를 더할 자리를 확보한다. 오류: 할당 실패(바뀌지 않는다).
    Result<void> TryReserveAdd(int32 count) noexcept;

    // 끝에 하나 더하고 그 id를 준다. 비운 slot이 있으면 나중에 비운 것부터 쓴다.
    PrimitiveInstanceId Add() noexcept;

    // 지우기 전에 배열을 만든다. 한 번 성공하면 전체를 다시 만들 때까지 다시 할당하지 않는다.
    // 오류: 할당 실패(바뀌지 않는다).
    Result<void> TryPrepareRemove() noexcept;

    // 지우고 무효가 된 id를 준다. RemoveAt은 뒤를 당기고 RemoveAtSwap은 끝을 그 자리로 옮긴다.
    PrimitiveInstanceId RemoveAt(int32 index) noexcept;
    PrimitiveInstanceId RemoveAtSwap(int32 index) noexcept;

    // count개로 새로 만든다. 앞에서 준 id는 모두 무효가 된다. 할당하지 않는다.
    void Reset(int32 count) noexcept;

    PrimitiveInstanceId IdAt(int32 index) const noexcept;

    // slot에 있는 인스턴스의 번호다. 빈 slot과 쓴 적 없는 slot은 InvalidIndex다.
    int32 IndexOfSlot(uint32 slot) const noexcept;

    // id의 지금 번호다. 빈 id와 무효인 id는 InvalidIndex다.
    int32 Find(PrimitiveInstanceId id) const noexcept;

private:
    uint32 GenerationOf(uint32 slot) const noexcept;
    // slot을 비운다. 세대가 끝에 닿은 slot은 다시 주지 않는다.
    void FreeSlot(uint32 slot) noexcept;

    int32 count_ = 0;
    bool hasArrays_ = false;
    // 처음 받는 slot의 세대와, 지금까지 쓴 가장 큰 세대다.
    uint32 baseGeneration_ = 1;
    uint32 lastGeneration_ = 1;
    // 번호 → slot(길이 = 인스턴스 수).
    Array<uint32> slotOfIndex_;
    // slot → 번호(빈 slot은 InvalidIndex)와 slot의 세대(길이 = SlotCount). 빈 slot의 세대는 다음에
    // 줄 세대다.
    Array<int32> indexOfSlot_;
    Array<uint32> generationOfSlot_;
    // 다시 줄 slot이다(끝부터 쓴다). 용량이 늘 SlotCount 이상이라 지우기가 할당하지 않는다.
    Array<uint32> freeSlots_;
};

} // namespace rocks
