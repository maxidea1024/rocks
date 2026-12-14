#pragma once

namespace rocks {

// AI 이동의 기본값이다(UE UAISystem 생성자의 AcceptanceRadius·bFinishMoveOnGoalOverlap·
// bAcceptPartialPaths·bAllowStrafing 기본 — Docs/Design/AiRuntime 7.8절·8.11절). AiTaskMoveTo
// 생성자, AiSettings 필드 기본, behavior tree MoveTo 노드 기본이 쓴다. 프로젝트 값은 AiSettings다.
//
// 사용 예:
//   request.acceptanceRadius = AiMoveDefaults::AcceptanceRadius;
struct AiMoveDefaults {
    // 도착 반경(cm)이다.
    static constexpr double AcceptanceRadius = 5.0;
    // 도착 판정에 agent 반경을 넣는지다(목표와 겹치면 끝).
    static constexpr bool FinishMoveOnGoalOverlap = true;
    // 부분 경로를 받는지다.
    static constexpr bool AcceptPartialPaths = true;
    // 옆걸음을 허용하는지다.
    static constexpr bool AllowStrafing = false;
    // MoveTo 노드의 key 관찰 허용 오차가 반경에서 차지하는 비율이다(UE 생성자의 0.95).
    static constexpr double ObservedValueToleranceScale = 0.95;
};

} // namespace rocks
