#pragma once

#include <World/Navigation/NavCrowdAgentParams.h>

namespace rocks {

// 경로를 따라가는 crowd agent의 기본 매개변수다(Docs/Design/Navigation 7.3절 — UE
// UCrowdFollowingComponent 생성자 값). 따라가기 쪽(AI 컨트롤러 — CR39)이 쓴다. UE 따라가기의 다른
// 동작(멈춘 동안 속도 × 0.25, 일시 정지 중 갱신 표지 가림)은 값이 아니라 CR39 따라가기 몫이다.
//
// 사용 예:
//   NavCrowdAgentParams CrowdParams() const noexcept override {
//       return NavCrowdFollowerDefaults::Params();
//   }
struct NavCrowdFollowerDefaults {
    static constexpr float CollisionQueryRange = 400.0f;    // cm
    static constexpr float PathOptimizationRange = 1000.0f; // cm
    static constexpr float SeparationWeight = 2.0f;
    static constexpr float AvoidanceRangeMultiplier = 1.0f;
    static constexpr NavCrowdAvoidanceQuality AvoidanceQuality = NavCrowdAvoidanceQuality::Low;
    static constexpr NavCrowdUpdateFlags UpdateFlags =
        NavCrowdUpdateFlags::ObstacleAvoidance | NavCrowdUpdateFlags::OptimizeVisibility |
        NavCrowdUpdateFlags::OptimizeTopology | NavCrowdUpdateFlags::SlowdownAtGoal;

    // 위 값을 묶은 매개변수다(simulation Enabled).
    static constexpr NavCrowdAgentParams Params() noexcept {
        NavCrowdAgentParams params;
        params.avoidanceQuality = AvoidanceQuality;
        params.collisionQueryRange = CollisionQueryRange;
        params.pathOptimizationRange = PathOptimizationRange;
        params.separationWeight = SeparationWeight;
        params.avoidanceRangeMultiplier = AvoidanceRangeMultiplier;
        params.updateFlags = UpdateFlags;
        return params;
    }
};

} // namespace rocks
