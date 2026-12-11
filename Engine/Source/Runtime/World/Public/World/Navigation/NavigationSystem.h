#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <World/Navigation/NavAgentProperties.h>
#include <World/Navigation/NavElementChange.h>
#include <World/Navigation/NavLocation.h>
#include <World/Navigation/NavPathQuery.h>
#include <World/Navigation/NavPathResult.h>
#include <World/Navigation/NavRaycastResult.h>
#include <Core/Delegate.h>
#include <World/Navigation/NavPathEvent.h>
#include <World/Navigation/NavPathWatchId.h>
#include <World/Navigation/NavPath.h>

namespace rocks {

class PrimitiveComponent;
struct NavQueryFilter;
class RandomStream;

// 경로 관찰 사건 delegate다. 결과 인자는 Repathed·RepathFailed일 때만 null이 아니다(호출
// 동안만 산다).
using NavPathWatchDelegate = Delegate<void(NavPathWatchId, NavPathEvent, const NavPathResult*)>;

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

    // 경로를 관찰한다(Docs/Design/Navigation 6.4절 NV6b — UE FNavigationPath 관찰자·자동 다시
    // 찾기). 통로·agent·빌드 번호를 복사하고, repath가 있으면 질의와 filter를 복사해 죽었을 때 다시
    // 찾는다. 매 Tick 끝에 통로 생존을 보고 onEvent를 부른다(Invalidated 뒤 다시 찾기 결과). 새
    // 관찰은 다음 Tick에 첫 확인을 한다(이미 죽은 경로도 그때 알린다). 실패는 0이다(Warning — 경로
    // agent의 navmesh 없음, 할당 실패).
    // 예: id = navigation->WatchPath(result.path, NavPathWatchDelegate::CreateRaw(this,
    //         &Mover::OnPathEvent), &query);
    virtual NavPathWatchId WatchPath(const NavPath& path, NavPathWatchDelegate onEvent,
                                     const NavPathQuery* repath = nullptr) noexcept = 0;

    // 관찰을 끝낸다(사건을 부르지 않는다 — delegate 안에서 불러도 된다). 끝난 id는 false다.
    virtual bool UnwatchPath(NavPathWatchId id) noexcept = 0;

    // 다시 찾기 질의의 시작점을 바꾼다(경로를 따라가는 쪽이 지금 위치를 넣는다). 끝난 id이거나
    // 다시 찾기 질의가 없는 관찰이면 false다.
    virtual bool SetWatchedPathStart(NavPathWatchId id, const Vec3d& start) noexcept = 0;

    // Primitive가 바뀌었다(2.5절 NV4 — NavElementChange). Registered·Unregistered·DataChanged는
    // 등록된 모든 Primitive가 보내고 Moved는 navigationTracked가 참인 것만 보낸다. 받는 쪽이 관여를
    // 다시 보고 PrimitiveComponent::SetNavigationTrackTag로 표지를 정한다. 안에서 World
    // 구조(등록· 파괴)를 바꾸지 않는다.
    virtual void OnNavigationElementChanged(PrimitiveComponent& primitive,
                                            NavElementChange change) noexcept = 0;

    // 레벨이 편입된다(Docs/Design/Navigation 5.4절 NV5 — 레벨 navigation 데이터).
    // World::AdoptLevel이 편입이 확정된 뒤 Actor를 시작하기 전에 부른다. data는
    // LevelAdoptOptions::navigationData이고 호출 동안만 유효하다(비어도 부른다). 붙이지 못하면 받는
    // 쪽이 Warning을 남기고 데이터 없이 간다(World는 결과를 보지 않는다). 기본 구현은 아무것도 하지
    // 않는다.
    virtual void OnLevelAdopting(ObjectHandle level, Span<const uint8> data) noexcept {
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

    // level에 저장할 navigation 데이터를 out에 쓴다(5.6절 — 편집기 저장이 부른다, out은 비운 뒤
    // 채운다. 그 레벨에 경계 volume이 없어도 걷는 영역 없음 표지를 쓴다). 성공 값은 그 레벨 tile
    // 가운데 아직 대기 중이거나 짓는 중인 좌표 수다(저장 쪽이 알린다). 오류: NotReady(이 세션에서
    // navmesh를 짓지 않음 — 저장은 이전 byte를 그대로 쓴다), Unsupported(기본 구현), StaleHandle(이
    // World의 Level이 아님), OutOfMemory.
    virtual Result<uint32> ExportLevelData(ObjectHandle level, Array<uint8>& out) noexcept {
        (void)level;
        (void)out;
        return Result<uint32>::Failure(ErrorCode::Unsupported);
    }
};

} // namespace rocks
