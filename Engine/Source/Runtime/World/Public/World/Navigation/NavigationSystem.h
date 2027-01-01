#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/ObjectHandle.h>
#include <World/Navigation/LevelNavigationData.h>
#include <World/Navigation/NavAgentProperties.h>
#include <World/Navigation/NavElementChange.h>
#include <World/Navigation/NavLinkId.h>
#include <World/Navigation/NavLocation.h>
#include <World/Navigation/NavPathQuery.h>
#include <World/Navigation/NavPathResult.h>
#include <World/Navigation/NavRaycastResult.h>
#include <Core/Delegate.h>
#include <World/Navigation/NavPathEvent.h>
#include <World/Navigation/NavPathWatchId.h>
#include <World/Navigation/NavPath.h>
#include <World/Navigation/NavPathRequestId.h>
#include <World/Navigation/NavPolyRef.h>
#include <World/Navigation/NavPathingDistanceResult.h>
#include <World/Navigation/NavProjectionWork.h>
#include <World/Navigation/NavigationBuildStatus.h>

namespace rocks {

class NavCrowd;
class PrimitiveComponent;
struct NavQueryFilter;
class RandomStream;

// 경로 관찰 사건 delegate다. 결과 인자는 Repathed·RepathFailed일 때만 null이 아니다(호출
// 동안만 산다).
using NavPathWatchDelegate = Delegate<void(NavPathWatchId, NavPathEvent, const NavPathResult*)>;

// 비동기 경로 찾기 결과 delegate다. 결과는 호출 동안만 살고 받는 쪽이 옮겨 가져도 된다.
using NavPathRequestDelegate = Delegate<void(NavPathRequestId, NavPathResult&)>;

// World가 부르는 내비게이션 접점이다(Docs/Design/Navigation 4.6절 NV2a — UE UNavigationSystemV1의
// 질의 몫). World 모듈은 navmesh를 모르므로 이 추상 클래스만 알고, 구현은 Navigation 모듈의
// NavigationWorldSubsystem이다(물리 PhysicsScene과 같은 구조). 접점이 없는 World에서
// World::GetNavigationSystem()은 nullptr이다.
//
// 질의는 agent 값으로 지원 agent의 navmesh 하나를 고른다(UE GetNavDataForProps — 4.6절 NV2e).
// 뜻과 결과는 Docs/Design/Navigation 3장과 같다. 고른 agent의 navmesh가 없으면 경로·raycast는
// Error, 투영·임의 점은 NotReady다(Warning). 결과 배열은 Navigation 모듈의 프로세스 수명
// 할당기로 만든다(쓰는 쪽은 할당기를 넘기지 않는다). filter 인자는 질의 filter다(3.6절 — null이면
// 고른 navmesh의 기본 filter, 호출 동안 살아 있어야 한다. 경로는 NavPathQuery::filter).
//
// 사용 예:
//   if (NavigationSystem* navigation = world.GetNavigationSystem()) {
//       NavPathQuery query;
//       query.start = from;
//       query.end = to;
//       NavPathResult path = navigation->FindPath(query, agent);
//   }
//
// 스레드: World의 게임 스레드에서만 부른다.
class NavigationSystem {
public:
    virtual ~NavigationSystem() = default;

    // 경로를 찾는다(3.2절).
    virtual NavPathResult FindPath(const NavPathQuery& query,
                                   const NavAgentProperties& agent = {}) noexcept = 0;

    // 점을 navmesh에 투영한다(3.3절). extent가 없으면 agent 기본 범위다. 오류: 비유한·음수
    // 인자(InvalidArgument), 찾지 못함(NotFound), navmesh 없음(NotReady).
    virtual Result<NavLocation> ProjectPoint(const Vec3d& point, const Optional<Vec3d>& extent = {},
                                             const NavAgentProperties& agent = {},
                                             const NavQueryFilter* filter = nullptr) noexcept = 0;

    // navmesh 위를 start에서 end로 걷는다(3.4절).
    virtual NavRaycastResult Raycast(const Vec3d& start, const Vec3d& end,
                                     const NavAgentProperties& agent = {},
                                     const NavQueryFilter* filter = nullptr) noexcept = 0;

    // origin에서 이어진 navmesh 위 임의 점을 고른다(3.5절). 오류는 ProjectPoint와 같다.
    virtual Result<NavLocation>
    RandomReachablePointInRadius(const Vec3d& origin, double radius, RandomStream& random,
                                 const NavAgentProperties& agent = {},
                                 const NavQueryFilter* filter = nullptr) noexcept = 0;

    // 원 안 임의 점을 navmesh에 투영한다(Docs/Design/Navigation 6.6절 NV6d — UE
    // GetRandomPointInNavigableRadius). origin과 이어지지 않은 navmesh도 고른다. 오류는
    // RandomReachablePointInRadius와 같고, 후보 배열 할당 실패는 OutOfMemory다.
    // 예: auto point = navigation->RandomPointInNavigableRadius(spot, 500.0, random, agent);
    virtual Result<NavLocation>
    RandomPointInNavigableRadius(const Vec3d& origin, double radius, RandomStream& random,
                                 const NavAgentProperties& agent = {},
                                 const NavQueryFilter* filter = nullptr) noexcept = 0;

    // 이 World가 navigation을 갖는지다(Docs/Design/Navigation 12.4절). 거짓이면 맵이나 네트워크
    // 설정이 끈 것이라 navmesh가 생기지 않는다. 이동을 요청받은 쪽은 navigation system이 없는 것과
    // 같게 다룬다. 참이어도 navmesh가 아직 없을 수 있다(HasNavMesh). 기본 구현은 참이다. 예: if
    // (navigation == nullptr || !navigation->HasNavigation()) { return false; }
    virtual bool HasNavigation() const noexcept {
        return true;
    }

    // agent가 고르는 navmesh가 있는지다(Docs/Design/Navigation 3.7절 ND55 — UE GetNavDataForProps가
    // null이 아님). 질의 전에 nav 일을 건너뛸지 정하는 쪽(EQS)이 부른다. 기본 구현은 거짓이다.
    // 예: if (navigation->HasNavMesh(agent)) { ... }
    virtual bool HasNavMesh(const NavAgentProperties& agent = {}) noexcept {
        (void)agent;
        return false;
    }

    // agent가 고르는 navmesh가 오르는 단 높이(cm)다(UE FNavDataConfig::AgentStepHeight). 오류: 그
    // agent의 navmesh 없음(NotReady — 기본 구현).
    // 예: auto step = navigation->AgentStepHeight(agent);
    virtual Result<float> AgentStepHeight(const NavAgentProperties& agent = {}) noexcept {
        (void)agent;
        return Result<float>::Failure(ErrorCode::NotReady);
    }

    // 점들을 한 번에 투영한다(Docs/Design/Navigation 3.7절 ND52 — UE BatchProjectPoints). 범위는
    // 질의 범위 규칙(없으면 agent 기본 범위, 높이에 수직 보정)이고, 항목마다 3차원 가장 가까운
    // 다각형의 점이 범위 상자 대각의 구 안이면 projected다(단일 ProjectPoint는 상자 확인 — 다르다).
    // 비유한 점 항목은 건너뛴다(projected 거짓). 오류: 비유한·음수 범위·잘못된 filter
    // (InvalidArgument), navmesh 없음(NotReady — 기본 구현). 예:
    //   navigation->BatchProjectPoints(Span<NavProjectionWork>(work.Data(), work.Size()), extent);
    virtual Result<void> BatchProjectPoints(Span<NavProjectionWork> work,
                                            const Optional<Vec3d>& extent = {},
                                            const NavAgentProperties& agent = {},
                                            const NavQueryFilter* filter = nullptr) noexcept {
        (void)work;
        (void)extent;
        (void)agent;
        (void)filter;
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 점 아래·위의 모든 지면 다각형에 투영한다(3.7절 ND53 — UE ProjectPointMulti). 질의 상자는
    // (x, y, (minZ + maxZ) / 2) 중심, 반 크기 (수정 범위 X·Y, (maxZ − minZ) / 2)이고, 점을 수평으로
    // 품는 다각형마다 (x, y, 다각형 높이)를 out에 더한다(먼저 비운다 — 최대 256개, Detour 차례).
    // 오류: 비유한 인자·음수 범위·minZ > maxZ·잘못된 filter(InvalidArgument), navmesh
    // 없음(NotReady), out 할당 실패(OutOfMemory). 예:
    //   navigation->ProjectPointMulti(at, extent, at.z - 1024.0, at.z + 1024.0, hits, agent);
    virtual Result<void> ProjectPointMulti(const Vec3d& point, const Vec3d& extent, double minZ,
                                           double maxZ, Array<NavLocation>& out,
                                           const NavAgentProperties& agent = {},
                                           const NavQueryFilter* filter = nullptr) noexcept {
        (void)point;
        (void)extent;
        (void)minZ;
        (void)maxZ;
        (void)agent;
        (void)filter;
        out.Clear();
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // origin에서 portal 가운데를 잇는 거리 distance 안의 다각형을 찾는다(3.7절 ND54 — UE
    // GetPolysWithinPathingDistance). 결과는 닿았으나 펼치지 않은 다각형도 담는다(3.7.2절). origin
    // 다각형이 없으면 빈 결과로 성공이다. 오류: 비유한 origin·0 이하·비유한 distance·잘못된
    // filter(InvalidArgument), navmesh 없음(NotReady), 할당 실패(OutOfMemory — out은 빈다). 예:
    //   NavPathingDistanceResult reach(allocator);
    //   navigation->SearchPathingDistance(origin, 1500.0, reach, agent);
    virtual Result<void> SearchPathingDistance(const Vec3d& origin, double distance,
                                               NavPathingDistanceResult& out,
                                               const NavAgentProperties& agent = {},
                                               const NavQueryFilter* filter = nullptr) noexcept {
        (void)origin;
        (void)distance;
        (void)agent;
        (void)filter;
        out.Reset();
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 경로를 관찰한다(Docs/Design/Navigation 6.4절 NV6b — UE FNavigationPath 관찰자·자동 다시
    // 찾기). 통로·agent·빌드 번호를 복사하고, repath가 있으면 질의와 filter를 복사해 죽었을 때 다시
    // 찾는다. 매 Tick 끝에 통로 생존을 보고 onEvent를 부른다(Invalidated 뒤 다시 찾기 결과). 새
    // 관찰은 다음 Tick에 첫 확인을 한다(이미 죽은 경로도 그때 알린다). 실패는 0이다(Warning — 경로
    // agent의 navmesh 없음, 통로가 빈 경로(실패한 FindPath 결과), 할당 실패).
    // 예: id = navigation->WatchPath(result.path, NavPathWatchDelegate::CreateRaw(this,
    //         &Mover::OnPathEvent), &query);
    virtual NavPathWatchId WatchPath(const NavPath& path, NavPathWatchDelegate onEvent,
                                     const NavPathQuery* repath = nullptr) noexcept = 0;

    // 관찰을 끝낸다(사건을 부르지 않는다 — delegate 안에서 불러도 된다). 끝난 id는 false다.
    virtual bool UnwatchPath(NavPathWatchId id) noexcept = 0;

    // 다시 찾기 질의의 시작점을 바꾼다(경로를 따라가는 쪽이 지금 위치를 넣는다). 끝난 id이거나
    // 다시 찾기 질의가 없는 관찰이면 false다.
    virtual bool SetWatchedPathStart(NavPathWatchId id, const Vec3d& start) noexcept = 0;

    // 다시 찾기 질의의 끝점을 바꾼다(움직이는 목표 Actor를 따르는 쪽이 넣는다 — UE 다시 찾기의
    // 끝점 갱신). 규칙은 SetWatchedPathStart와 같다.
    virtual bool SetWatchedPathEnd(NavPathWatchId id, const Vec3d& end) noexcept = 0;

    // agent로 고른 navmesh에서 filter(null이면 navmesh 기본 filter)의 heuristic 배율이다: 생성
    // 설정 heuristicScale × filter의 가장 낮은 이동 비용(UE FRecastQueryFilter::
    // GetHeuristicScale — getModifiedHeuristicScale). 경로 비용 상한을 heuristic으로 정하는 쪽이
    // 쓴다(UE ComputeCostLimitFromHeuristic의 배율). 오류: 그 agent의 navmesh 없음(NotReady —
    // Warning), 잘못된 filter(InvalidArgument — Warning).
    // 예: auto scale = navigation->HeuristicScale(agent, query.filter);
    //     query.costLimit = factor * scale.Value() * Distance(query.start, query.end);
    virtual Result<double> HeuristicScale(const NavAgentProperties& agent = {},
                                          const NavQueryFilter* filter = nullptr) noexcept = 0;

    // 경로를 worker에서 찾는다(Docs/Design/Navigation 6.5절 NV6c — UE FindPathAsync). 질의와
    // filter를 복사하고 agent는 지금 고른다(동기 FindPath와 같은 규칙). 요청 뒤 첫 Tick 끝에
    // worker로 넘기고, 그다음 Tick 처음이나 그 뒤 Tick에 요청 차례로 onDone을 부른다(navmesh를
    // 바꾸는 일이 작업을 멈추면 끝내지 못한 질의는 다음 작업으로 미룬다 — 작업마다 첫 질의는
    // 끝난다). scheduler가 없거나 넘기지 못하면 첫 Tick 끝에 게임 스레드에서 돌고 그다음 Tick
    // 처음에 전달한다. 결과 경로의 빌드 번호는 질의한 navmesh 것이다(전달 전에 바뀌었을 수 있다 —
    // 관찰은 WatchPath). 잘못된 인자·navmesh 없음도 결과(Invalid·Error)로 전달한다. 실패는
    // 0이다(할당 실패 — Warning). EndPlay·World 정리는 남은 요청을 전달하지 않는다. 예: id =
    // navigation->FindPathAsync(query, NavPathRequestDelegate::CreateRaw(this,
    //         &Mover::OnPathFound), agent);
    virtual NavPathRequestId FindPathAsync(const NavPathQuery& query, NavPathRequestDelegate onDone,
                                           const NavAgentProperties& agent = {}) noexcept = 0;

    // 아직 전달하지 않은 요청을 버린다(onDone을 부르지 않는다 — delegate 안에서 불러도 된다).
    // 전달했거나 모르는 id는 false다.
    virtual bool AbortFindPathAsync(NavPathRequestId id) noexcept = 0;

    // 다각형 정점 평균 위치다(Docs/Design/Navigation 7.6절 NV7b1 — UE
    // ARecastNavMesh::GetPolyCenter, off-mesh 연결 다각형은 두 끝점 가운데). agentIndex는 설정
    // agent 번호다(crowd는 NavCrowd::AgentIndex). 오류: agentIndex 범위 밖·무효
    // ref(InvalidArgument), 그 agent의 navmesh 없음(NotReady). Warning은 남기지 않는다(따라가기가
    // 매 Tick 부른다). 예: Result<Vec3d> center = navigation->PolyCenter(crowd->AgentIndex(),
    // path.corridor[end]);
    virtual Result<Vec3d> PolyCenter(uint32 agentIndex, NavPolyRef poly) noexcept = 0;

    // poly가 off-mesh 연결 다각형이면 참이고 start·end에 연결 시작·끝점을 쓴다(UE GetLinkEndPoints
    // — UE는 Detour 차례라 점이 거꾸로일 수 있다, 7.8절 50). 지면 다각형·무효 ref·agentIndex 범위
    // 밖·navmesh 없음은 거짓이고 출력은 그대로다.
    virtual bool LinkEndPoints(uint32 agentIndex, NavPolyRef poly, Vec3d& start,
                               Vec3d& end) noexcept = 0;

    // point에 가장 가까운 poly 위 점이다(UE GetClosestPointOnPoly — 높이는 detail mesh). 오류는
    // PolyCenter와 같고 비유한 point는 InvalidArgument다.
    virtual Result<Vec3d> ClosestPointOnPoly(uint32 agentIndex, NavPolyRef poly,
                                             const Vec3d& point) noexcept = 0;

    // agent가 쓰는 navmesh의 이름이다(UE GetNavDataForProps의 GetConfig().Name). 진단에 쓴다.
    // navmesh나 이름이 없으면 None이다(기본 구현).
    virtual Name AgentNameFor(const NavAgentProperties& agent) noexcept {
        static_cast<void>(agent);
        return {};
    }

    // poly 둘레의 점을 vertices에 담고(앞 내용은 버린다) 그 area의 색을 돌려준다(UE GetPolyVerts,
    // GetAreaIDColor). off-mesh 연결은 두 끝점이다. 진단에 쓴다. 오류는 PolyCenter와 같고 할당
    // 실패가 더 있다. 기본 구현은 NotReady다.
    virtual Result<Color> PolyOutline(uint32 agentIndex, NavPolyRef poly,
                                      Array<Vec3d>& vertices) noexcept {
        static_cast<void>(agentIndex);
        static_cast<void>(poly);
        vertices.Clear();
        return Result<Color>::Failure(ErrorCode::NotReady);
    }

    // crowd 접점이다(Docs/Design/Navigation 7장 — UE UCrowdManager). crowd 설정이 꺼졌거나 구현이
    // 없으면 null이다(기본 구현). 포인터는 이 NavigationSystem과 같이 산다.
    virtual NavCrowd* Crowd() noexcept {
        return nullptr;
    }

    // smart link 객체(INavLinkCustom 구현 — 보통 NavLinkCustomComponent)를 id 표에 올린다(Docs/
    // Design/Navigation 6.11절 ND46 — UE RegisterCustomLink). 다른 객체가 쓰는 id면 Warning 뒤 새
    // id를 정해 link의 UpdateLinkId로 되돌려 쓴다. 올린 뒤 올라온 tile의 link 다각형을 지금 area로
    // 칠한다. 오류: INavLinkCustom이 아니거나 id가 0이거나 이미 올린 객체(InvalidArgument), 할당
    // 실패(OutOfMemory), 구현 없음(Unsupported — 기본).
    // 예: (void)navigation->RegisterCustomLink(Handle());
    virtual Result<void> RegisterCustomLink(ObjectHandle link) noexcept {
        (void)link;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 표에서 빼고 올라온 tile의 그 link 다각형을 Null(flags 0 — 지나지 못함)로 칠한다(UE
    // UnregisterCustomLink). 오류: 올리지 않은 객체(InvalidArgument), 구현 없음(Unsupported).
    virtual Result<void> UnregisterCustomLink(ObjectHandle link) noexcept {
        (void)link;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 다시 짓지 않고 올라온 모든 tile에서 id link 다각형의 area·flags를 link의 지금 area로
    // 바꾼다(ND47 — UE UpdateCustomLink). 올리지 않은 id는 Null로 칠한다. area가 area 표에 없으면
    // Warning 뒤 그대로다. 기본 구현은 아무것도 하지 않는다.
    virtual void UpdateCustomLink(NavLinkId id) noexcept {
        (void)id;
    }

    // id로 올린 smart link 객체다(UE GetCustomLink). 없으면 null이다(기본).
    virtual ObjectHandle CustomLink(NavLinkId id) const noexcept {
        (void)id;
        return {};
    }

    // Primitive가 바뀌었다(2.5절 NV4 — NavElementChange). Registered·Unregistered·DataChanged는
    // 등록된 모든 Primitive가 보내고 Moved는 navigationTracked가 참인 것만 보낸다. 받는 쪽이 관여를
    // 다시 보고 PrimitiveComponent::SetNavigationTrackTag로 표지를 정한다. 안에서 World
    // 구조(등록· 파괴)를 바꾸지 않는다.
    virtual void OnNavigationElementChanged(PrimitiveComponent& primitive,
                                            NavElementChange change) noexcept = 0;

    // 인스턴스마다 형상을 놓는 Primitive(PrimitiveComponent::HasNavigationInstances)의 인스턴스
    // 일부가 바뀌었다(Docs/Design/Navigation 13.3절). transforms는 바뀐 인스턴스의 앞·뒤 월드
    // transform이고, 받는 쪽은 그 자리만 다시 지어도 된다. 비었으면 무엇이 바뀌었는지 모른다는
    // 뜻이다. transforms는 호출 안에서만 유효하다. 기본 구현은 DataChanged로 받는다.
    virtual void OnNavigationInstancesChanged(PrimitiveComponent& primitive,
                                              Span<const Transform> transforms) noexcept {
        (void)transforms;
        OnNavigationElementChanged(primitive, NavElementChange::DataChanged);
    }

    // 레벨이 편입된다(Docs/Design/Navigation 5.4절 NV5 — 레벨 navigation 데이터).
    // World::AdoptLevel이 편입이 확정된 뒤 Actor를 시작하기 전에 부른다. data는
    // LevelAdoptOptions::navigationData다(비어도 부른다). 호출 뒤에도 읽으려면 옮겨 가진다. 옮긴
    // 값의 byte는 level이 World에서 내려갈 때까지 유효하다(LevelNavigationData). 붙이지 못하면 받는
    // 쪽이 Warning을 남기고 데이터 없이 간다(World는 결과를 보지 않는다). 기본 구현은 아무것도 하지
    // 않는다.
    virtual void OnLevelAdopting(ObjectHandle level, LevelNavigationData& data) noexcept {
        (void)level;
        (void)data;
    }

    // 레벨 편입이 끝났다(5.5절 NV5d — 배치 펼침·참조 복원 뒤, Actor BeginPlay 전). 레벨 로더의
    // LevelAdopt가 부른다(World::AdoptLevel을 직접 쓰는 쪽은 펼칠 것을 마친 뒤 부른다 — 부르지
    // 않으면 받는 쪽이 다음 갱신에 편입을 끝낸 것으로 본다). 기본 구현은 아무것도 하지 않는다.
    virtual void OnLevelAdopted(ObjectHandle level) noexcept {
        (void)level;
    }

    // 레벨이 떨어진다(5.4절). World::DestroyLevel의 첫 요청에서 Actor 파괴를 큐에 넣기 전에 한 번
    // 부른다(GC 단계의 우회 파괴 복구에서도 불린다 — 안에서 World를 바꾸지 않는다). World 종료
    // 때는 부르지 않는다. 기본 구현은 아무것도 하지 않는다.
    virtual void OnLevelRemoving(ObjectHandle level) noexcept {
        (void)level;
    }

    // World::BlockTillStreamed가 셀을 다 기다렸다(8.6.1절). 여러 Tick에 나눠 붙이던 레벨 navigation
    // 데이터를 지금 모두 붙인다. 기본 구현은 아무것도 하지 않는다.
    virtual void OnStreamingBlocked() noexcept {
    }

    // 편입한 레벨의 navigation 데이터 가운데 아직 붙이지 않은 것이 있는지다(8.6.1절). 셀이 활성이
    // 된 뒤에도 몇 Tick 동안 참일 수 있다. 그동안 그 자리에 닿는 경로는 needsStreaming으로 알린다.
    // 기본 구현은 거짓이다.
    //
    // 사용 예(순간 이동한 자리의 길까지 기다리기):
    //   auto ready = streaming->IsStreamingCompleted(Span<const StreamingSource>(&target, 1));
    //   if (ready && ready.Value() && !navigation->HasPendingLevelTiles()) { ... }
    virtual bool HasPendingLevelTiles() const noexcept {
        return false;
    }

    // level에 저장할 navigation 데이터를 out에 쓴다(5.6절 — 편집기 저장이 부른다, out은 비운 뒤
    // 채운다. 그 레벨에 경계 volume이 없어도 걷는 영역 없음 표지를 쓴다). 성공 값은 그 레벨 tile
    // 가운데 아직 대기 중이거나 짓는 중인 좌표 수다(저장 쪽이 알린다).
    //
    // excludedActors의 Actor는 데이터에 넣지 않는다(8.8절 — 저장 navmesh에 들지 않는 층의 Actor).
    // 그 Actor가 닿는 tile만 빼고 다시 지어 쓰고, 이 navigation system의 navmesh는 바꾸지 않는다.
    // 순서는 결과에 영향이 없고, 없는 handle은 넘어간다. 경계 volume은 넣어도 빼지 않는다.
    //
    // 맵이 navigation을 껐거나(HasNavigation 거짓) 편집 World에 경계 volume이 하나도 없으면 out은
    // 비고 값은 0이다. 저장 쪽은 옛 데이터를 지운다.
    //
    // 사용 예:
    //   Result<uint32> pending = navigation->ExportLevelData(level, excluded.View(), bytes);
    //
    // 오류: NotReady(이 세션에서 navmesh를 짓지 않음 — 저장은 이전 byte를 그대로 쓴다),
    // Unsupported(기본 구현, 바뀜을 모두 따라가지 않는 World에 뺄 Actor를 넘김), StaleHandle(이
    // World의 Level이 아님), OutOfMemory.
    virtual Result<uint32> ExportLevelData(ObjectHandle level,
                                           Span<const ObjectHandle> excludedActors,
                                           Array<uint8>& out) noexcept {
        (void)level;
        (void)excludedActors;
        (void)out;
        return Result<uint32>::Failure(ErrorCode::Unsupported);
    }

#if ROCKS_WITH_EDITOR_DATA
    // 아래는 편집 World의 navmesh를 짓는 접점이다(Docs/Design/Navigation 15.3절). 편집기 코드는
    // Navigation 모듈에 의존하지 않고 이것만 부른다. 편집 World가 아니면 아무것도 하지 않는다.

    // 지금 상태다. 기본 구현은 할 일도 낡은 것도 없는 값이다.
    virtual NavigationBuildStatus BuildStatus() const noexcept {
        return {};
    }

    // World의 지금 형상으로 켜진 agent의 모든 navmesh를 다시 짓게 한다(메뉴 Build Paths). 막지
    // 않는다. 편집 프레임마다 나눠 짓고, 끝나면 BuildStatus().building이 거짓이 된다. 그동안 질의,
    // 화면, 저장은 앞의 navmesh를 쓴다(원점이 그대로면 tile이 하나씩 바뀐다). 자동 갱신이 꺼졌어도
    // 짓는다. 형상을 기다리는 컴포넌트가 있으면 다 온 뒤 시작한다. 도는 중에 다시 부르면 처음부터
    // 다시 짓는다.
    //
    // 사용 예:
    //   if (auto requested = navigation->RequestBuild(); !requested) { ReportError(...); }
    //
    // 오류: Unsupported(기본 구현, 편집 World가 아님, navigation을 끈 맵).
    virtual Result<void> RequestBuild() noexcept {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // RequestBuild로 요청한 짓기를 그만둔다. 앞의 navmesh가 남고 BuildStatus().cancelled가 전체
    // 짓기를 끝낼 때까지 참이다. 요청한 것이 없거나 아직 시작하지 않았으면 요청만 지운다. 편집을
    // 따라 짓던 것은 남는다.
    virtual void CancelBuild() noexcept {
    }

    // 편집을 따라 tile을 짓는지 정한다(기본 켬). 끄면 바뀐 자리를 적어만 두고, 다시 켜면 그 자리만
    // 짓는다. 요청한 짓기는 꺼져 있어도 돈다.
    virtual void SetAutoUpdate(bool enabled) noexcept {
        (void)enabled;
    }

    // 참이면 tile을 새로 내지 않는다(Tryout이 도는 동안). 바뀐 자리는 계속 적고, 도는 작업의 결과는
    // 넣는다. 거짓이면 이어 짓는다.
    virtual void SetBuildPaused(bool paused) noexcept {
        (void)paused;
    }

    // 남은 일을 지금 한다(저장 앞). 다 했으면 참이다. milliseconds가 지나면 그만두고 거짓이다 —
    // 이미 낸 작업은 기다리므로 조금 넘을 수 있다. 0이면 모인 바뀜만 자리로 바꾸고 기다리지 않는다.
    // NumericLimits<uint32>::Max()는 한도가 없다. 레벨을 여는 중이거나 자동 갱신이 꺼졌거나
    // 멈췄으면 할 수 있는 만큼만 하고 거짓이다. 할 일이 없으면 참이다.
    //
    // 사용 예:
    //   const bool finished = navigation->FinishBuild(1000);
    //   Result<uint32> pending = navigation->ExportLevelData(level, excluded.View(), bytes);
    virtual bool FinishBuild(uint32 milliseconds) noexcept {
        (void)milliseconds;
        return true;
    }

    // 레벨을 연 쪽이 저장한 데이터에 들지 않은 Actor를 알린다(8.8절 — ExportLevelData의
    // excludedActors와 같은 목록). 편입을 마친 뒤 한 번 부른다. 그 Actor가 닿는 자리를 형상이 다
    // 온 뒤 다시 지어, 편집 World의 navmesh가 언제나 World의 모든 형상을 담게 한다. 이 일은
    // 상태에 남은 일로 나타나지 않는다. actors는 호출 안에서만 읽는다.
    //
    // 사용 예:
    //   navigation->RefreshStoredActors(opened.level, excluded.View());
    virtual void RefreshStoredActors(ObjectHandle level, Span<const ObjectHandle> actors) noexcept {
        (void)level;
        (void)actors;
    }
#endif
};

} // namespace rocks
