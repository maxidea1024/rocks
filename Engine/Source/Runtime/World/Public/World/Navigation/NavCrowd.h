#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <World/Navigation/NavCrowdAgentId.h>
#include <World/Navigation/NavCrowdAvoidanceConfig.h>
#include <World/Navigation/NavPath.h>

namespace rocks {

class INavCrowdAgent;
struct NavQueryFilter;

// 군중 회피·경로 따라가기 계산 접점이다(Docs/Design/Navigation 7.3절 — UE UCrowdManager). World
// 모듈은 이 추상 클래스만 알고 구현은 Navigation 모듈이다. NavigationSystem::Crowd()로 얻는다(crowd
// 설정이 꺼졌으면 null). crowd는 맵의 기본 agent(없으면 켜진 첫 agent)의 navmesh 하나를 쓴다(ND37).
//
// 호출 시점(ND45): 이동 요청·Pause·Resume·매개변수 갱신은 바로 반영하고 성공 여부를 돌려준다(crowd
// Tick 안 알림에서 불러도 된다). 등록은 Tick 안이면 Tick 끝에 crowd에 넣는다. 해제는 늘 바로 접점을
// 끊는다(돌아온 뒤 agent 객체를 풀어도 된다). 모르는 id·crowd에 들지 못한 agent(ND40)의 요청은
// 거짓이다. navmesh가 바뀐 뒤 다음 crowd Tick 전까지는 요청이 거짓이다(crowd는 Tick 처음에 다시
// 만든다).
//
// 사용 예:
//   if (NavCrowd* crowd = navigation->Crowd()) {
//       id = crowd->RegisterAgent(walker);
//       (void)crowd->SetAgentMoveTarget(id, goal);
//   }
//
// 스레드: World의 게임 스레드에서만 부른다.
class NavCrowd {
public:
    virtual ~NavCrowd() = default;

    // agent를 등록한다(crowd가 아직 없어도 받고 만들 때 넣는다 — ND40). 자리가 없으면 등록은 남고
    // agent는 OnCrowdRejected를 받는다. 실패는 InvalidNavCrowdAgentId다(할당 실패, 이미 등록한 객체
    // — Warning).
    virtual NavCrowdAgentId RegisterAgent(INavCrowdAgent& agent) noexcept = 0;
    // 등록을 지운다(알리지 않는다). 모르는 id는 거짓이다.
    virtual bool UnregisterAgent(NavCrowdAgentId id) noexcept = 0;
    // agent 매개변수·충돌·group을 다시 읽는다(UE UpdateAgentParams).
    virtual bool UpdateAgentParams(NavCrowdAgentId id) noexcept = 0;
    // 순간 이동·link 끝처럼 위치가 갑자기 바뀐 뒤 상태를 맞춘다(UE UpdateAgentState).
    virtual bool UpdateAgentState(NavCrowdAgentId id) noexcept = 0;

    // 찾은 경로의 통로 구간 [sectionStart, sectionEnd]를 따라가게 한다(UE SetAgentMovePath). 목표는
    // 구간 끝이 통로 마지막이면 sectionEndLocation, 아니면 구간 끝 다각형 중심이다. 거짓: 경로의
    // agent·빌드 번호가 crowd navmesh와 다름, 점 2개 미만, 구간이 통로 밖이거나 시작 > 끝, 비유한
    // 위치, 시뮬레이션 agent가 아님, filter 칸 없음(Warning). filter는 그 경로를 찾은 filter와
    // 같아야 한다(NavPath는 filter를 쥐지 않아 crowd가 확인하지 못한다 — null이면 navmesh 기본,
    // crowd가 비용을 복사한다).
    virtual bool SetAgentMovePath(NavCrowdAgentId id, const NavPath& path, int32 sectionStart,
                                  int32 sectionEnd, const Vec3d& sectionEndLocation,
                                  const NavQueryFilter* filter = nullptr) noexcept = 0;
    // target으로 가는 경로를 crowd 경로 대기열이 찾게 한다(UE SetAgentMoveTarget — target을
    // 투영하지 못하면 거짓 — UE처럼 filter·상태는 이미 바꿨다, 잘못된 filter면 아무것도 바꾸지 않고
    // 거짓).
    virtual bool SetAgentMoveTarget(NavCrowdAgentId id, const Vec3d& target,
                                    const NavQueryFilter* filter = nullptr) noexcept = 0;
    // 경로 없이 direction × CrowdMaxSpeed 속도로 걷게 한다(UE SetAgentMoveDirection — 정규화하지
    // 않는다).
    virtual bool SetAgentMoveDirection(NavCrowdAgentId id, const Vec3d& direction) noexcept = 0;
    // 이동 요청을 지우고 속도를 0으로 둔다(UE ClearAgentMoveTarget).
    virtual bool ClearAgentMoveTarget(NavCrowdAgentId id) noexcept = 0;
    // 이동을 멈춘다(UE PauseAgent — 대기 상태, 속도 0).
    virtual bool PauseAgent(NavCrowdAgentId id) noexcept = 0;
    // 멈춘 이동을 다시 한다(UE ResumeAgent). replan이면 경로를 다시 찾는다.
    virtual bool ResumeAgent(NavCrowdAgentId id, bool replan = true) noexcept = 0;
    // smart link 사용자 이동이 끝났다 — 대기 중인 agent를 link 이동 상태로 되돌려 link 끝까지
    // 지나게 한다(Docs/Design/Navigation 6.11절 ND50 — UE OnAgentFinishedCustomLink). 모르는 id·
    // crowd 밖 agent·link 위가 아닌 agent는 거짓이다.
    virtual bool OnAgentFinishedCustomLink(NavCrowdAgentId id) noexcept = 0;

    // 등록했고 crowd에 들어 있으면 참이다(UE IsAgentValid).
    virtual bool IsAgentValid(NavCrowdAgentId id) const noexcept = 0;
    // 가까운 이웃 agent 수다(UE GetNumNearbyAgents — 모르는 id는 0).
    virtual int32 NearbyAgentCount(NavCrowdAgentId id) const noexcept = 0;
    // 가까운 이웃 agent 위치를 out 끝에 붙이고 붙인 수를 돌려준다(UE GetNearbyAgentLocations —
    // 시뮬레이션 agent만, 아니면 0).
    virtual int32 NearbyAgentLocations(NavCrowdAgentId id, Array<Vec3d>& out) const noexcept = 0;
    // 등록한 agent 수다(crowd에 들지 못한 agent 포함).
    virtual uint32 AgentCount() const noexcept = 0;
    // crowd가 쓰는 navmesh의 설정 agent 번호다(NavPath::agentIndex와 견준다 — ND37).
    virtual uint32 AgentIndex() const noexcept = 0;
    // crowd가 쓰는 navmesh의 빌드 번호다(NavPath::navMeshBuildSerial과 견준다, navmesh가 없으면 0).
    virtual uint64 BuildSerial() const noexcept = 0;
    // navmesh가 바뀌어 다음 crowd Tick에 crowd를 다시 만드는지다(그때까지 이동 요청은 거짓이고,
    // 넣은 agent는 OnCrowdReset을 받는다 — Docs/Design/Navigation 7.3절 개정 92). 따라가기 쪽이
    // 요청 실패를 잠깐의 대기와 가를 때 쓴다.
    //   if (!crowd->SetAgentMovePath(id, path, 0, end, goal) && crowd->IsRebuildPending()) {
    //       // OnCrowdReset에서 다시 건다
    //   }
    virtual bool IsRebuildPending() const noexcept = 0;

    // 회피 설정 index(0–7)를 out에 쓴다(UE GetAvoidanceConfig). 여덟 번호는 늘 정해져 있다(설정하지
    // 않은 번호는 NavCrowdDefaultAvoidanceConfig — UE는 설정 배열 밖이면 거짓). 8 이상이면
    // 거짓이다.
    virtual bool AvoidanceConfig(uint32 index, NavCrowdAvoidanceConfig& out) const noexcept = 0;
    // 회피 설정 index를 바꾼다(다시 만들지 않고 바로 반영 — UE SetAvoidanceConfig). 범위 밖이거나
    // 값이 맞지 않으면 거짓이다(NavCrowdSettings 검사와 같은 규칙).
    virtual bool SetAvoidanceConfig(uint32 index,
                                    const NavCrowdAvoidanceConfig& config) noexcept = 0;
    // 참이면 시작한 off-mesh 연결을 통로에서 자른다(UE SetOffmeshConnectionPruning).
    virtual void SetOffmeshConnectionPruning(bool prune) noexcept = 0;
    // 단일 area 가시 최적화를 켜고 끈다(UE SetSingleAreaVisibilityOptimization).
    virtual void SetSingleAreaVisibilityOptimization(bool enable) noexcept = 0;
};

} // namespace rocks
