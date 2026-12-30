#pragma once

#include <Base/NumericLimits.h>
#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>
#include <World/Navigation/NavCrowdAgentParams.h>
#include <World/Navigation/NavPolyRef.h>

namespace rocks {

// 모든 group을 피한다는 마스크다(UE GetCrowdAgentGroupsToAvoid 기본 MAX_int32).
inline constexpr uint32 NavCrowdAllGroups = static_cast<uint32>(NumericLimits<int32>::Max());

// crowd agent 접점이다(Docs/Design/Navigation 7.3절 — UE ICrowdAgentInterface와 따라가기 컴포넌트가
// 받는 알림). crowd가 매 Tick 위치·속도·최대 속력을 읽고, 계산한 속도를 ApplyCrowdVelocity로
// 돌려준다. 위치는 UE 좌표(cm)다.
//
// 반사 interface다(ROCKS_INTERFACE(NativeOnly) — UE ICrowdAgentInterface도 UInterface). 반사
// 클래스는 데이터 기반 뒤에 함께 상속해 구현한다(CrowdFollowingComponent). 소멸자는 protected라
// 이 타입 포인터로 지우지 않는다.
//
// 수명: NavCrowd::RegisterAgent에 넘긴 객체는 UnregisterAgent까지 살아야 한다(UE와 같은 계약 —
// 어기면 해제된 메모리를 읽는다). 알림은 crowd Tick 안(게임 스레드)에서 오고, 안에서 NavCrowd 이동
// 요청을 불러도 된다(7.2절 ND45). 조회 함수(Crowd로 시작하는 const 함수) 안에서는 NavCrowd를
// 바꾸지 않는다 — 등록·해제·UpdateAgentParams·UpdateAgentState는 Error 뒤 거부되고 subsystem
// Rebuild는 Busy다.
//
// 사용 예:
//   class Walker : public INavCrowdAgent {
//   public:
//       Vec3d CrowdLocation() const noexcept override { return location; }
//       Vec3d CrowdVelocity() const noexcept override { return velocity; }
//       void CrowdCollision(float& radius, float& halfHeight) const noexcept override {
//           radius = 34.0f;
//           halfHeight = 88.0f;
//       }
//       float CrowdMaxSpeed() const noexcept override { return 600.0f; }
//       NavCrowdAgentParams CrowdParams() const noexcept override {
//           return NavCrowdFollowerDefaults::Params();
//       }
//       void ApplyCrowdVelocity(const Vec3d& newVelocity, const Vec3d&, bool, bool) noexcept
//       override {
//           velocity = newVelocity;
//       }
//       Vec3d location;
//       Vec3d velocity;
//   };
ROCKS_INTERFACE(NativeOnly)
class ROCKS_WORLD_API INavCrowdAgent {
    ROCKS_GENERATED_BODY()

public:
    // 지금 위치다(발 위치 — navmesh 높이 근처).
    virtual Vec3d CrowdLocation() const noexcept = 0;
    // 지금 속도(cm/s)다.
    virtual Vec3d CrowdVelocity() const noexcept = 0;
    // 충돌 원기둥 반경·반 높이(cm)다.
    virtual void CrowdCollision(float& radius, float& halfHeight) const noexcept = 0;
    // 최대 속력(cm/s)이다(매 Tick 읽는다).
    virtual float CrowdMaxSpeed() const noexcept = 0;

    // 회피 group bit다(기본 1).
    virtual uint32 CrowdAvoidanceGroup() const noexcept {
        return 1;
    }

    // 피할 이웃 group 마스크다(기본 모두).
    virtual uint32 CrowdGroupsToAvoid() const noexcept {
        return NavCrowdAllGroups;
    }

    // 무시할 이웃 group 마스크다(기본 없음 — 피할 마스크보다 우선한다).
    virtual uint32 CrowdGroupsToIgnore() const noexcept {
        return 0;
    }

    // crowd 매개변수다(등록·NavCrowd::UpdateAgentParams 때 읽는다 — 기본은 장애물로만).
    virtual NavCrowdAgentParams CrowdParams() const noexcept {
        return NavCrowdAgentParams{};
    }

    // 움직이는 목표를 따라가면 참이고 goal에 지금 목표 위치를 쓴다(UE PostMovePointUpdate — 기본
    // 거짓).
    virtual bool CrowdTrackMovingGoal(Vec3d& goal) const noexcept {
        (void)goal;
        return false;
    }

    // crowd가 계산한 속도다(UE ApplyVelocity). nextCorner는 다음 꺾이는 점(link를 지나는 중이면
    // link 끝점, 꺾이는 점이 없으면 지금 위치), traversingLink는 off-mesh link를 지나는 중인지,
    // nearEndOfPath는 남은 꺾이는 점이 하나이고 off-mesh link 시작이 아닌지다.
    virtual void ApplyCrowdVelocity(const Vec3d& velocity, const Vec3d& nextCorner,
                                    bool traversingLink, bool nearEndOfPath) noexcept {
        (void)velocity;
        (void)nextCorner;
        (void)traversingLink;
        (void)nearEndOfPath;
    }

    // 충돌 해소가 옮긴 위치다(NavCrowdSettings::resolveCollisions일 때).
    virtual void ApplyCrowdPosition(const Vec3d& position) noexcept {
        (void)position;
    }

    // 통로 첫 다각형이 바뀌었다(UE OnNavNodeChanged). corridorCount는 남은 통로 다각형 수다.
    virtual void OnCrowdPolyChanged(NavPolyRef newPoly, NavPolyRef previousPoly,
                                    int32 corridorCount) noexcept {
        (void)newPoly;
        (void)previousPoly;
        (void)corridorCount;
    }

    // smart link(link — INavLinkCustom 객체)를 지나기 시작했다(Docs/Design/Navigation 6.11절 ND50 —
    // UE CrowdManager UpdateAgentPaths의 StartUsingCustomLink). crowd는 agent를 대기 상태로 두고
    // 속도를 0으로 했다. end는 link 끝 점(cm)이다. 받는 쪽(crowd 경로 추종)이 link에 이동 시작을
    // 알린다. 참이면 받는 쪽이 이동을 맡아 끝나면 NavCrowd::OnAgentFinishedCustomLink를 부르고,
    // 거짓(기본 — 알림만)이면 crowd가 바로 link 이동을 잇는다(UE는 늘 기다린다 — 6.11.4절 58).
    virtual bool OnCrowdCustomLinkStarted(ObjectHandle link, const Vec3d& end) noexcept {
        (void)link;
        (void)end;
        return false;
    }

    // 움직이는 목표를 따라 crowd 목표를 goal로 옮겼다.
    virtual void OnCrowdMovingGoalUpdated(const Vec3d& goal) noexcept {
        (void)goal;
    }

    // crowd 상태가 바뀌어 이동 요청이 없다 — 이동 요청을 다시 건다(ND39). crowd를 만들며(다시
    // 짓기·설정 바뀜·처음) agent를 넣었거나, navmesh가 사라져 crowd에서 빠졌을 때 온다(crowd Tick
    // 처음).
    virtual void OnCrowdReset() noexcept {
    }

    // crowd에 넣지 못해 계산에서 빠졌다(ND40 — 자리 없음(maxAgents 초과), 반경이 maxAgentRadius
    // 초과, 비유한·음수 매개변수, 비유한 위치). Warning도 남는다. 다음에 crowd를 다시 만들 때까지
    // 빠져 있다.
    virtual void OnCrowdRejected() noexcept {
    }

protected:
    ~INavCrowdAgent() = default;
};

} // namespace rocks
