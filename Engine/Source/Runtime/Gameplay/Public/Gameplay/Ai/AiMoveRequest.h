#pragma once

#include <Base/NumericLimits.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct NavQueryFilter;

// 이동 요청이다(UE FAIMoveRequest — Docs/Design/EngineRuntime 39.5절). 목표는 goalActor 또는
// goalLocation 하나다(ToActor·ToLocation으로 만든다). 경로 추종 RequestMove·HasReached와
// AiController MoveTo가 받는다.
//
// 사용 예:
//   AiMoveRequest request = AiMoveRequest::ToLocation(Vec3d(500.0, 0.0, 0.0));
//   request.acceptanceRadius = 50.0; // cm
//   request.reachTestIncludesAgentRadius = false;
//
// filter는 빌린 포인터다: 요청을 받는 함수가 끝날 때까지만 살아 있으면 된다(경로 추종은 사본을
// 둔다). null은 기본 filter다.
struct AiMoveRequest {
    // 경로 추종 기본 도착 반경을 쓰라는 값이다(UE
    // UPathFollowingComponent::DefaultAcceptanceRadius).
    static constexpr double DefaultAcceptanceRadius = -1.0;

    static AiMoveRequest ToActor(ObjectHandle actor) noexcept {
        AiMoveRequest request;
        request.goalActor = actor;
        return request;
    }

    static AiMoveRequest ToLocation(const Vec3d& location) noexcept {
        AiMoveRequest request;
        request.goalLocation = location;
        return request;
    }

    // goalActor가 있는지다(UE IsMoveToActorRequest).
    bool IsMoveToActorRequest() const noexcept {
        return !goalActor.IsNull();
    }

    // 목표 Actor다(세대 handle — 파괴되면 죽은 것으로 본다).
    ObjectHandle goalActor;
    // 목표 위치다(cm).
    Optional<Vec3d> goalLocation;
    // 경로를 찾는다(거짓이면 직선 이동).
    bool usePathfinding = true;
    // 닿지 못하면 가장 가까운 곳까지의 부분 경로를 받는다.
    bool allowPartialPath = true;
    // 목표가 navmesh 위여야 한다.
    bool requireNavigableEndLocation = true;
    // 목표 위치를 navmesh에 투영한다.
    bool projectGoalLocation = true;
    // 비용 상한을 heuristic 거리에서 정한다(costLimitFactor 배, 최소 minimumCostLimit).
    bool applyCostLimitFromHeuristic = false;
    double costLimitFactor = NumericLimits<double>::Max();
    double minimumCostLimit = 0.0;
    // 지금 경로의 끝에서 이어 찾는다.
    bool startFromPreviousPath = false;
    // 도착 판정에 agent 반경·목표 반경을 더한다(UE bReachTestIncludesAgentRadius·GoalRadius).
    bool reachTestIncludesAgentRadius = true;
    bool reachTestIncludesGoalRadius = true;
    // 이동 중 목표 Actor를 바라본다(AiController allowStrafe).
    bool canStrafe = false;
    // 도착 반경(cm)이다. DefaultAcceptanceRadius(−1)는 경로 추종 기본 값이다.
    double acceptanceRadius = DefaultAcceptanceRadius;
    // 경로 찾기 filter다(빌린 포인터, null은 기본).
    const NavQueryFilter* filter = nullptr;
};

} // namespace rocks
