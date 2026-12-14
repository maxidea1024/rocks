#pragma once

#include <GameplayTasks/GameplayTaskResourceId.h>

namespace rocks {

// AI gameplay task 자원 번호다(UE UAIResource_Movement·UAIResource_Logic — Docs/Design/AiRuntime
// 7.2·7.6절). 엔진 번호 0–7 가운데 AI가 둘을 쓴다. 게임 자원은 GameplayTaskResourceId::
// FirstGameResource(8)부터다.
//
// 사용 예:
//   task.AddRequiredResource(AiResourceMovement);   // 이동 task — 같은 자원 낮은 task를 멈춘다
//   controller.ClaimTaskResource(AiResourceLogic);  // 판단(brain)을 잠근다
inline constexpr GameplayTaskResourceId AiResourceMovement{0};
inline constexpr GameplayTaskResourceId AiResourceLogic{1};

} // namespace rocks
