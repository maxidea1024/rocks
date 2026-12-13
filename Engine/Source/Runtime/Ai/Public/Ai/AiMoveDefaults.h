#pragma once

namespace rocks {

// AI 이동 task의 기본 이동 요청 값이다(UE UAISystem의 AcceptanceRadius·bFinishMoveOnGoalOverlap·
// bAcceptPartialPaths 기본 — Docs/Design/AiRuntime 7.8절). Config로 바꾸는 길은 AI4다.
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
};

} // namespace rocks
