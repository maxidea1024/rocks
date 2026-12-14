#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks {

// gameplay task 우선순위 기본값이다(UE FGameplayTasks — Docs/Design/AiRuntime 7.2절). 우선순위는
// uint8이고 클수록 대기열 앞이다.
struct GameplayTaskPriority {
    // owner가 정하지 않을 때의 우선순위다(UE DefaultPriority).
    static constexpr uint8 Default = 127;
    // 스크립트가 띄운 task의 우선순위다(UE ScriptedPriority).
    static constexpr uint8 Scripted = 192;
};

// task 상태다(UE EGameplayTaskState). Create 직후 Uninitialized, InitTask 뒤 AwaitingActivation,
// 활성화되면 Active, 자원을 빼앗기면 Paused, 끝나면 Finished다.
enum class GameplayTaskState : uint8 {
    Uninitialized,
    AwaitingActivation,
    Paused,
    Active,
    Finished,
};

// 상태 이름이다(로그용 — "Active" 등, 범위 밖은 "Unknown").
ROCKS_GAMEPLAYTASKS_API StringView GameplayTaskStateName(GameplayTaskState state) noexcept;

// 같은 우선순위의 task 사이에 새 task를 어디에 둘지와 겹치는 주장 자원을 어떻게 할지다(UE
// ETaskResourceOverlapPolicy). RequestCancel…은 우선순위가 같거나 낮고 주장 자원이 겹치는 task를
// 취소한다(ExternalCancel).
enum class TaskResourceOverlapPolicy : uint8 {
    StartOnTop,
    StartAtEnd,
    RequestCancelAndStartOnTop,
    RequestCancelAndStartAtEnd,
};

// GameplayTasksComponent::RunGameplayTask 결과다(UE EGameplayTaskRunResult).
enum class GameplayTaskRunResult : uint8 {
    // null task이거나 다른 owner가 이미 실행 중이다.
    Error,
    // InitTask가 실패했다(owner가 IGameplayTaskOwner를 구현하지 않는다 등).
    Failed,
    // 실행 등록은 됐지만 더 높은 우선순위 task 때문에 멈춰 있다.
    SuccessPaused,
    // 활성화됐다.
    SuccessActive,
    // 활성화 뒤 바로 끝났다(UE와 같이 RunGameplayTask는 이 값을 돌려주지 않는다 — 자리만 둔다).
    SuccessFinished,
};

// component 안 task 번호다(1부터, 0은 없음 — Docs/Design/AiRuntime 7.4절). behavior tree node
// memory처럼 복사 가능한 값이 task를 가리킬 때 GameplayTasksComponent::FindTask와 함께 쓴다.
using GameplayTaskId = uint32;
inline constexpr GameplayTaskId InvalidGameplayTaskId = 0;

} // namespace rocks
