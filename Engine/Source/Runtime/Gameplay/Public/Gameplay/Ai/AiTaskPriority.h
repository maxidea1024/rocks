#pragma once

#include <Base/Types.h>

namespace rocks {

// AI task 우선순위다(UE EAITaskPriority — Docs/Design/AiRuntime 7.6절). gameplay task 우선순위
// (uint8 — 클수록 앞)에 넘긴다. AutonomousAi는 GameplayTaskPriority::Default(127)와 같다.
//
// 사용 예:
//   task->InitTask(world, controller, AiTaskPriority::High);
struct AiTaskPriority {
    static constexpr uint8 Lowest = 0;
    static constexpr uint8 Low = 64;
    static constexpr uint8 AutonomousAi = 127;
    static constexpr uint8 High = 192;
    static constexpr uint8 Ultimate = 254;
};

} // namespace rocks
