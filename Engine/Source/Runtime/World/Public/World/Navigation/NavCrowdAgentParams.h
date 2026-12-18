#pragma once

#include <World/Navigation/NavCrowdAvoidanceQuality.h>
#include <World/Navigation/NavCrowdSimulation.h>
#include <World/Navigation/NavCrowdUpdateFlags.h>

namespace rocks {

// crowd agent 매개변수다(Docs/Design/Navigation 7.3절 — UE UCrowdManager::GetAgentParams). 기본값은
// UE 순수 접점(ICrowdAgentInterface) 값이라 다른 agent가 피할 장애물로만 있다(충돌 질의 범위 0).
// 경로를 따라가는 agent는 NavCrowdFollowerDefaults::Params()에서 시작한다.
// INavCrowdAgent::CrowdParams가 돌려주고 crowd가 등록·NavCrowd::UpdateAgentParams 때 읽는다.
//
// 사용 예:
//   NavCrowdAgentParams params = NavCrowdFollowerDefaults::Params();
//   params.avoidanceQuality = NavCrowdAvoidanceQuality::High;
struct NavCrowdAgentParams {
    // ObstacleOnly면 갱신 표지를 쓰지 않는다(UE와 같다).
    NavCrowdSimulation simulation = NavCrowdSimulation::Enabled;
    // 회피 설정 번호다.
    NavCrowdAvoidanceQuality avoidanceQuality = NavCrowdAvoidanceQuality::Low;
    // 이웃·벽을 모으는 반경(cm)이다. 0이면 계산하지 않는다(UE와 같다 — 장애물로만 있다).
    float collisionQueryRange = 0.0f;
    // 보이는 곳까지 통로를 줄이는 거리(cm)다.
    float pathOptimizationRange = 0.0f;
    // 분리 가중치다(Separation 표지일 때).
    float separationWeight = 0.0f;
    // 회피 표본 범위 배수다(최대 속력 × 배수까지 본다, 양수).
    float avoidanceRangeMultiplier = 1.0f;
    // 켤 계산이다(simulation이 Enabled일 때만).
    NavCrowdUpdateFlags updateFlags = NavCrowdUpdateFlags::None;
};

} // namespace rocks
