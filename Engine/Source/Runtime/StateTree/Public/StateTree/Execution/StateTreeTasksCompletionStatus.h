#pragma once

#include <Base/Types.h>
#include <StateTree/Execution/StateTreeExecutionTypes.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// 완료 묶음(전역 task 또는 상태 하나)의 task 완료 칸 view다(UE TTasksCompletionStatus —
// Docs/Design/StateTree 4.4절). task 하나가 두 버퍼에 bit 하나씩을 쓴다: 00 Running, 01 Stopped(첫
// 버퍼), 10 Succeeded(둘째 버퍼), 11 Failed. mask는 완료에 드는 bit(시작 bit만큼 민 값)다.
//
// 사용 예:
//   StateTreeTasksCompletionStatus status = frame.StateStatus(templ, state);
//   status.SetStatusWithPriority(taskIndex, StateTreeTaskStatus::Succeeded);
//   if (status.IsCompleted()) { ... }
class ROCKS_STATETREE_API StateTreeTasksCompletionStatus {
public:
    // first·second는 묶음이 든 버퍼 칸이다. taskCount는 묶음 task 수, bitIndex는 첫 task bit다.
    StateTreeTasksCompletionStatus(uint32* first, uint32* second, uint32 mask, uint32 bitIndex,
                                   uint32 taskCount, StateTreeTaskCompletionType control) noexcept;

    // task(묶음 안 번호)의 상태다.
    StateTreeTaskStatus Status(uint32 taskIndex) const noexcept;

    // 묶음 결과다(Failed 우선, All은 모두 끝나야, Any는 하나라도 — UE GetCompletionStatus).
    StateTreeTaskStatus CompletionStatus() const noexcept;

    bool IsConsideredForCompletion(uint32 taskIndex) const noexcept;

    bool IsRunning(uint32 taskIndex) const noexcept;

    bool HasAnyFailed() const noexcept;

    // 실패가 있거나 완료 방식대로 끝났다(UE IsCompleted).
    bool IsCompleted() const noexcept;

    // 높은 값만 덮어쓴다(Failed > Succeeded > Stopped > Running). 결과는 남은 값이다.
    StateTreeTaskStatus SetStatusWithPriority(uint32 taskIndex,
                                              StateTreeTaskStatus status) noexcept;

    // mask의 모든 bit를 status로 둔다(UE SetCompletionStatus).
    void SetCompletionStatus(StateTreeTaskStatus status) noexcept;

    // task bit 전체와 mask(완료 제외 묶음의 자기 bit 포함)를 Running으로 지운다(SRD31 — UE
    // ResetStatus는 task 수만큼만 지운다).
    void ResetStatus() noexcept;

private:
    uint32 TaskBit(uint32 taskIndex) const noexcept;

    uint32* first_;
    uint32* second_;
    uint32 mask_;
    uint32 bitIndex_;
    uint32 taskCount_;
    StateTreeTaskCompletionType control_;
};

} // namespace rocks
