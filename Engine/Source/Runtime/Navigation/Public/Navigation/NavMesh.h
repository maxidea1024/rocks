#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Navigation/NavAgentSettings.h>
#include <Navigation/NavAreaTable.h>
#include <Navigation/NavDroppedLink.h>
#include <Navigation/NavTileCoord.h>
#include <Navigation/NavWall.h>
#include <World/Navigation/NavLinkId.h>
#include <World/Navigation/NavLocation.h>
#include <Navigation/NavMeshGenerationSettings.h>
#include <World/Navigation/NavPathQuery.h>
#include <World/Navigation/NavPathResult.h>
#include <World/Navigation/NavPathingDistanceResult.h>
#include <World/Navigation/NavProjectionWork.h>
#include <World/Navigation/NavQueryFilter.h>
#include <World/Navigation/NavRaycastResult.h>

namespace rocks {

struct NavDebugGeometry;
struct NavDebugGeometryOptions;
struct NavSearchStep;

// 지은 navmesh다(Docs/Design/Navigation 3장·4.2절 — UE ARecastNavMesh의 navmesh 데이터와 질의).
// NavMeshBuilder::Build가 만든다. Detour navmesh, 게임 스레드 질의 context(node pool
// maxSearchNodes), 원점, 지을 때 쓴 설정 사본을 소유하는 이동 전용 객체다. 기본 생성·이동된 원본은
// 빈 navmesh다 (IsValid 거짓 — 질의는 Error·NotReady와 Warning).
//
// 위치 인자·결과는 Rocks 월드 좌표(double, cm)다. 안에서는 원점 상대 float(Recast 좌표)로 바꾼다
// (1.3절 — 원점에서 41 km 안이면 0.5 cm 간격).
//
// 스레드: 질의는 내부 질의 context를 고치므로 한 스레드(게임 스레드)에서만 부른다(비동기 질의는
// NV6).
//
// filter(3.6절): 질의 filter 인자(경로는 NavPathQuery::filter)가 null이면 지을 때 area 표로 만든
// 기본 filter다(area마다 기본 이동·진입 비용, Null 제외). 모르는 area 이름·비유한 덮어쓰기 값은
// 경로·raycast Invalid, 투영·임의 점 InvalidArgument다(Warning은 navmesh마다 한 번).
//
// 사용 예:
//   Result<NavMesh> built = NavMeshBuilder::Build(geometry, bounds, agent, generation, areas);
//   if (!built) { ... }
//   NavMesh navMesh = Move(built.Value());
//   NavPathQuery query;
//   query.start = from;
//   query.end = to;
//   NavPathResult path = navMesh.FindPath(query);
//   if (path.result == NavQueryResult::Success) { /* path.path.points */ }
class ROCKS_NAVIGATION_API NavMesh {
public:
    // 내부 상태다(Detour 형식을 숨긴다 — Private/NavMeshState.h).
    struct State;

    NavMesh() noexcept;
    explicit NavMesh(UniquePtr<State> state) noexcept;
    NavMesh(NavMesh&& other) noexcept;
    NavMesh& operator=(NavMesh&& other) noexcept;
    ~NavMesh();

    NavMesh(const NavMesh&) = delete;
    NavMesh& operator=(const NavMesh&) = delete;

    bool IsValid() const noexcept;

    // navmesh 원점(Rocks 월드 좌표)이다. Recast에는 이 점을 뺀 상대 좌표를 넘긴다. 빈 navmesh는
    // 0이다.
    Vec3d Origin() const noexcept;
    // 지을 때 쓴 설정이다. 빈 navmesh는 기본값이다.
    NavAgentSettings Agent() const noexcept;
    NavMeshGenerationSettings Generation() const noexcept;
    // 지을 때 쓴 area 표다(3.6절). 빈 navmesh는 기본 area만 있는 표다.
    const NavAreaTable& Areas() const noexcept;
    // 다각형의 area 번호·flag다(UE ARecastNavMesh::GetPolyAreaID·GetPolyFlags). 실패:
    // InvalidArgument(이 navmesh의 다각형이 아닌 ref), NotReady(빈 navmesh).
    Result<uint8> PolyArea(NavPolyRef poly) const noexcept;
    Result<uint16> PolyFlags(NavPolyRef poly) const noexcept;
    // 다각형 정점 평균 위치다(Docs/Design/Navigation 7.6절 NV7b1 — UE GetPolyCenter, off-mesh 연결
    // 다각형은 두 끝점 가운데). 실패는 PolyArea와 같다(로그 없음 — crowd 따라가기가 매 Tick
    // 부른다).
    Result<Vec3d> PolyCenter(NavPolyRef poly) const noexcept;
    // poly 둘레의 점을 vertices에 담는다(앞 내용은 버린다 — UE GetPolyVerts). off-mesh 연결은 두
    // 끝점이다. 실패는 PolyArea와 같고 할당 실패가 더 있다.
    Result<void> PolyVertices(NavPolyRef poly, Array<Vec3d>& vertices) const noexcept;
    // poly가 off-mesh 연결 다각형이면 참이고 start·end에 연결 시작·끝점을 쓴다(UE GetLinkEndPoints
    // — UE는 Detour prevRef 0 차례라 점이 거꾸로일 수 있다, 7.8절 50). 지면 다각형·무효 ref·빈
    // navmesh는 거짓이고 출력은 그대로다.
    bool LinkEndPoints(NavPolyRef poly, Vec3d& start, Vec3d& end) const noexcept;
    // poly가 off-mesh 연결 다각형이면 그 연결의 userId(smart link id), 아니면(지면 다각형·무효
    // ref·빈 navmesh) 0이다(Docs/Design/Navigation 6.11절 ND50 — UE GetNavLinkUserId).
    NavLinkId CustomLinkIdOf(NavPolyRef poly) const noexcept;
    // poly가 칠하기로 닫힌 off-mesh 연결 다각형(flags 0)인지다(6.11절 ND47 — 경로 관찰이 판이 바뀐
    // 통로에서 본다). 지면 다각형·무효 ref·빈 navmesh는 거짓이다.
    bool IsClosedLinkPoly(NavPolyRef poly) const noexcept;
    // point에 가장 가까운 poly 위 점이다(UE GetClosestPointOnPoly — Detour closestPointOnPoly,
    // 높이는 detail mesh). 실패: InvalidArgument(비유한 point·이 navmesh의 다각형이 아닌 ref),
    // NotReady(빈 navmesh). 로그는 남기지 않는다.
    Result<Vec3d> ClosestPointOnPoly(NavPolyRef poly, const Vec3d& point) noexcept;
    // 다각형이 있는 tile 수다.
    uint32 TileCount() const noexcept;
    // tile 자리 수다(4.10절 NV4a2 — 경계 격자 tile 수 × 2). 빈 navmesh는 0이다.
    uint32 TilePoolSize() const noexcept;
    // navmesh 판이다(지을 때 1 — NavMeshBuilder::CommitTiles 묶음마다 1 오른다). 빈 navmesh는
    // 0이다.
    uint64 Version() const noexcept;
    // 빌드 번호다(프로세스 안 증가 값 — 다시 지은 navmesh는 다르다, 4.10절 NV4b 세대 검사). 빈
    // navmesh는 0이다.
    uint64 BuildSerial() const noexcept;
    // 지원 agent 번호다(NavMeshBuilder::Build·CreateForLevelData 인자 — link agent 마스크 bit).
    uint32 AgentIndex() const noexcept;

    // ref가 지금 navmesh의 살아 있는 다각형인지다(Detour isValidPolyRef — tile을 바꾸면 그 tile
    // ref가 죽는다, 6.4절 NV6b). navmesh가 없으면 거짓이다.
    bool IsValidPolyRef(NavPolyRef ref) const noexcept;
    // 전체 빌드(NavMeshBuilder::Build)가 시작 tile에 저장하지 못한 off-mesh link다(6.2절 ND26 —
    // 부른 쪽이 Warning을 낸다). tile 다시 짓기의 것은 NavTileData::DroppedLinks다.
    Span<const NavDroppedLink> DroppedLinks() const noexcept;

    // 경로를 찾는다(3.2절 — 시작·끝 투영, A*, string pulling). 결과 상태와 표지는 NavPathResult를
    // 본다. 비유한 위치·음수 범위·음수(또는 NaN) 비용 상한·잘못된 filter는 Invalid다. 경로 비용은
    // A* 누적 filter 비용이다(다각형 하나 경로는 직선 거리 × 그 area 이동 비용).
    NavPathResult FindPath(const NavPathQuery& query) noexcept;

    // 점을 범위 안 가장 가까운 다각형 위 가장 가까운 점에 투영한다(3.3절 — UE
    // ProjectPointToNavigation). extent가 없으면 agent 기본 범위(높이에 수직 보정을 더한다).
    // 실패: InvalidArgument(비유한 점·음수 범위), NotFound(범위 안에 다각형 없음), NotReady(빈
    // navmesh).
    Result<NavLocation> ProjectPoint(const Vec3d& point, const Optional<Vec3d>& extent = {},
                                     const NavQueryFilter* filter = nullptr) noexcept;

    // filter(null이면 기본 filter)의 heuristic 배율이다: 생성 heuristicScale × filter의 가장 낮은
    // 이동 비용(UE getModifiedHeuristicScale). 실패: NotReady(빈 navmesh), InvalidArgument(잘못된
    // filter — Warning).
    Result<double> HeuristicScale(const NavQueryFilter* filter = nullptr) const noexcept;

    // start에서 end로 navmesh 위를 걷는 raycast다(3.4절 — UE NavMeshRaycast). 시작점은 기본 범위
    // 안에서 그 점을 수평으로 품는 다각형에 놓는다. 비유한 위치는 Invalid, 빈 navmesh는 Error다.
    NavRaycastResult Raycast(const Vec3d& start, const Vec3d& end,
                             const NavQueryFilter* filter = nullptr) noexcept;

    // 점들을 한 번에 투영한다(3.7절 ND52 — UE BatchProjectPoints: 3차원 가장 가까운 다각형, 범위
    // 대각 구 확인). 실패: InvalidArgument(비유한·음수 범위, 잘못된 filter), NotReady(빈 navmesh).
    Result<void> BatchProjectPoints(Span<NavProjectionWork> work,
                                    const Optional<Vec3d>& extent = {},
                                    const NavQueryFilter* filter = nullptr) noexcept;

    // 점을 수평으로 품는 minZ..maxZ 사이 지면 다각형마다 투영한다(3.7절 ND53 — UE
    // ProjectPointMulti). 실패: InvalidArgument, NotReady, OutOfMemory(out).
    Result<void> ProjectPointMulti(const Vec3d& point, const Vec3d& extent, double minZ,
                                   double maxZ, Array<NavLocation>& out,
                                   const NavQueryFilter* filter = nullptr) noexcept;

    // origin에서 경로 거리 distance 안의 다각형을 찾는다(3.7절 ND54 — UE
    // GetPolysWithinPathingDistance). 실패: InvalidArgument, NotReady, OutOfMemory(out은 빈다).
    Result<void> SearchPathingDistance(const Vec3d& origin, double distance,
                                       NavPathingDistanceResult& out,
                                       const NavQueryFilter* filter = nullptr) noexcept;

    // origin에서 이어진 다각형 가운데 반경 radius(cm) 원과 닿는 것을 면적 비례로 골라 그 안 임의
    // 점을 돌려준다(3.5절 — UE GetRandomReachablePointInRadius). 점은 원 밖일 수 있다(고른 다각형이
    // 원과 닿기만 하면 된다). random은 호출 동안만 쓴다(같은 상태면 같은 점). 실패:
    // InvalidArgument(비유한 origin·음수·비유한 반경), NotFound(origin 투영 실패·Detour 실패),
    // NotReady(빈 navmesh).
    Result<NavLocation>
    RandomReachablePointInRadius(const Vec3d& origin, double radius, RandomStream& random,
                                 const NavQueryFilter* filter = nullptr) noexcept;

    // 반경 radius(cm) 원 안 임의 점을 navmesh에 투영한다(6.6절 — UE
    // GetRandomPointInNavigableRadius). origin과 이어지지 않은 다각형도 고른다. 투영이 실패하면
    // 원과 닿는 다각형을 무작위로 보며 origin에 가장 가까운 점이 반경 안인 첫 다각형의 그 점이다.
    // 투영한 점은 원 밖일 수 있다(대체 경로의 점은 늘 원 안). random은 호출 동안만 쓴다(같은
    // 상태면 같은 점). 실패: InvalidArgument(비유한 origin·음수·비유한 반경, 잘못된 filter),
    // NotFound(원 안에 쓸 다각형 없음), NotReady(빈 navmesh), OutOfMemory(후보 배열),
    // CapacityExceeded(후보 다각형 2^32개 이상). random을 뽑는 횟수는 navmesh에 따라 다르다(오류는
    // 0번, 첫 투영 3번, 대체 경로는 고른 수만큼 더 — 같은 난수열을 다시 쓰려면 상태를 저장한다).
    // 예: RandomStream random(seed); auto point = navMesh.RandomPointInNavigableRadius(spot,
    //         500.0, random);
    Result<NavLocation>
    RandomPointInNavigableRadius(const Vec3d& origin, double radius, RandomStream& random,
                                 const NavQueryFilter* filter = nullptr) noexcept;

    // origin에서 가장 가까운 벽을 찾는다(Docs/Design/Navigation 10.3.2절 — UE FindDistanceToWall).
    // 벽은 이웃이 없거나 filter가 지나지 못하는 변이다. maxRadius(cm)가 없으면 거리를 제한하지
    // 않는다. 실패: InvalidArgument(비유한 origin, 음수 반경, 잘못된 filter), NotReady(빈
    // navmesh), NotFound(origin을 투영하지 못함, 반경 안에 벽이 없음).
    Result<NavWall> FindNearestWall(const Vec3d& origin, const Optional<double>& maxRadius = {},
                                    const NavQueryFilter* filter = nullptr) noexcept;

    // query의 경로 탐색을 한 단계씩 돌려 step번째 단계의 node를 out에 담는다(Docs/Design/
    // Navigation 10.3.1절). 단계마다 가장 싼 node 하나를 닫고 이웃을 연다. step이 단계 수보다 크면
    // 마지막 단계이고, 음수면 단계의 수만 센다. 진단용이다. 탐색을 두 번 돌린다. 실패하면 out은
    // 비어 있다. 실패: InvalidArgument(FindPath가 Invalid로 보는 입력), NotReady(빈 navmesh),
    // OutOfMemory, DependencyFailed(Detour 오류 — Warning).
    Result<void> InspectSearch(const NavPathQuery& query, int32 step, NavSearchStep& out) noexcept;

    // path의 꺾이는 점을 모서리에서 distance(cm)만큼 띄운다(Docs/Design/Navigation 10.6절 — UE
    // FNavMeshPath::OffsetFromCorners). 좁은 곳에서는 가운데를 지난다. 옮긴 선도 통로 안에 있다.
    // 시작점, 끝점, off-mesh link의 두 끝은 그대로다. 비용과 통로도 그대로다. 점이 100개를 넘는
    // 경로는 고치지 않는다. path는 이 navmesh에서 찾은 것이어야 한다.
    //
    // 실패하면 path는 그대로다. 실패: InvalidArgument(비유한이거나 0 이하의 거리, 통로가 지금
    // navmesh에 없음), NotReady(빈 navmesh), OutOfMemory.
    //
    // 사용 예(벽에 스치지 않게 20 cm 띄운다):
    //   NavPathResult found = navMesh.FindPath(query);
    //   if (found.result == NavQueryResult::Success) {
    //       (void)navMesh.OffsetPathFromCorners(found.path, 20.0);
    //   }
    Result<void> OffsetPathFromCorners(NavPath& path, double distance) const noexcept;

    // coord의 tile에서 디버그 형상을 꺼내 out 뒤에 더한다(Docs/Design/Navigation 9.4절). tile이
    // 없으면 아무것도 더하지 않는다. 오류: NotReady(빈 navmesh), OutOfMemory(out은 부르기 전
    // 그대로).
    Result<void> AppendDebugGeometry(NavTileCoord coord, const NavDebugGeometryOptions& options,
                                     NavDebugGeometry& out) const noexcept;

    // point에서 칸까지 수평 거리가 distance(cm) 이하인 tile 좌표를 가까운 차례로 out 뒤에 더한다.
    // 거리가 같으면 y, x 순이다. distance가 0이면 모든 tile이다. 오류: NotReady(빈 navmesh),
    // InvalidArgument(비유한 위치, 음수나 비유한 거리), OutOfMemory(out은 부르기 전 그대로).
    //
    // 사용 예(카메라 둘레의 navmesh 그리기):
    //   Array<NavTileCoord> tiles(allocator);
    //   (void)navMesh.AppendTileCoordsNear(camera, 5000.0, tiles);
    Result<void> AppendTileCoordsNear(const Vec3d& point, double distance,
                                      Array<NavTileCoord>& out) const noexcept;

private:
    // 모듈 안과 시험이 Detour 상태를 본다(Private/NavMeshState.h).
    friend struct NavMeshInternal;

    UniquePtr<State> state_;
};

} // namespace rocks
