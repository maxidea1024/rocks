#pragma once

#include <World/Navigation/NavCrowdAgent.h>

namespace rocks {

class CrowdFollowingComponent;

// CrowdFollowingComponent를 World NavCrowdAgent로 잇는 접점이다(Docs/Design/EngineRuntime
// 42.5.4절 — UE UCrowdFollowingComponent가 구현하는 ICrowdAgentInterface). 컴포넌트가 멤버로
// 가지고 NavCrowd::RegisterAgent에 넘긴다. 모든 함수는 컴포넌트의 같은 이름 함수로 넘긴다.
//
// 수명: 컴포넌트와 같다. 컴포넌트는 Cleanup·OnUnregister·소멸에서 crowd 등록을 푼 뒤 사라진다.
// 복사·이동하지 않는다(crowd가 주소를 쥔다).
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_GAMEPLAY_API CrowdFollowingAgent final : public NavCrowdAgent {
public:
    explicit CrowdFollowingAgent(CrowdFollowingComponent& owner) noexcept : owner_(owner) {
    }

    CrowdFollowingAgent(const CrowdFollowingAgent&) = delete;
    CrowdFollowingAgent& operator=(const CrowdFollowingAgent&) = delete;

    Vec3d CrowdLocation() const noexcept override;
    Vec3d CrowdVelocity() const noexcept override;
    void CrowdCollision(float& radius, float& halfHeight) const noexcept override;
    float CrowdMaxSpeed() const noexcept override;
    uint32 CrowdAvoidanceGroup() const noexcept override;
    uint32 CrowdGroupsToAvoid() const noexcept override;
    uint32 CrowdGroupsToIgnore() const noexcept override;
    NavCrowdAgentParams CrowdParams() const noexcept override;
    bool CrowdTrackMovingGoal(Vec3d& goal) const noexcept override;
    void ApplyCrowdVelocity(const Vec3d& velocity, const Vec3d& nextCorner, bool traversingLink,
                            bool nearEndOfPath) noexcept override;
    void ApplyCrowdPosition(const Vec3d& position) noexcept override;
    void OnCrowdPolyChanged(NavPolyRef newPoly, NavPolyRef previousPoly,
                            int32 corridorCount) noexcept override;
    bool OnCrowdCustomLinkStarted(ObjectHandle link, const Vec3d& end) noexcept override;
    void OnCrowdMovingGoalUpdated(const Vec3d& goal) noexcept override;
    void OnCrowdReset() noexcept override;
    void OnCrowdRejected() noexcept override;

private:
    CrowdFollowingComponent& owner_;
};

} // namespace rocks
