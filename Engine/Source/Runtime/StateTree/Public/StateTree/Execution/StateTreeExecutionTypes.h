#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// 실행 공용 값이다(UE StateTreeExecutionTypes.h 중 SR1b 몫 — Docs/Design/StateTree 4.2·4.4절).

// 한 Tick의 전환 판정·적용 반복 상한이다(UE MaxIterations — SRD8).
inline constexpr uint32 StateTreeMaxTransitionIterations = 5;

// frame 하나의 완료 칸 버퍼 수다(전역 하나 + 깊이 단계마다 많아야 하나 — 4.4절, SRD30).
inline constexpr uint32 StateTreeMaxTasksStatusMasks = 1 + StateTreeMaxActiveStates;

// 판정 밖에서 넣은 전환 요청 대기열의 칸 수다(UE MaxPendingTransitionRequests — SRD38).
inline constexpr uint32 StateTreeMaxPendingTransitionRequests = 32;

// task 하나의 완료 상태다(UE UE::StateTree::ETaskCompletionStatus — 값 순서가 우선순위다).
enum class StateTreeTaskStatus : uint8 {
    Running,
    Stopped,
    Succeeded,
    Failed
};

// 실행 상태의 영어 이름이다("Running" — 로그와 진단용).
ROCKS_STATETREE_API StringView StateTreeRunStatusName(StateTreeRunStatus status) noexcept;

// 둘 중 우선하는 실행 결과다(UE GetPriorityRunStatus — Unset < Running < Stopped < Succeeded <
// Failed).
ROCKS_STATETREE_API StateTreeRunStatus StateTreePriorityRunStatus(StateTreeRunStatus a,
                                                                  StateTreeRunStatus b) noexcept;

// run status → task status다(Unset은 Running — UE CastToTaskStatus).
ROCKS_STATETREE_API StateTreeTaskStatus StateTreeToTaskStatus(StateTreeRunStatus status) noexcept;

// task status → run status다(같은 값 — UE CastToRunStatus).
ROCKS_STATETREE_API StateTreeRunStatus StateTreeToRunStatus(StateTreeTaskStatus status) noexcept;

// 완료 결과의 대상 handle이다(Succeeded·Failed는 같은 이름, 그 밖은 Stopped — UE
// FStateTreeStateHandle::FromCompletionStatus).
ROCKS_STATETREE_API StateTreeStateHandle
StateTreeCompletionHandle(StateTreeRunStatus status) noexcept;

// 완료 handle → 실행 결과다(Succeeded·Failed는 같은 이름, Stopped는 Stopped, 그 밖은 Unset —
// UE FStateTreeStateHandle::ToCompletionStatus).
ROCKS_STATETREE_API StateTreeRunStatus
StateTreeCompletionStatusOf(StateTreeStateHandle state) noexcept;

} // namespace rocks
