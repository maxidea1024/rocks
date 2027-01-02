#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Navigation/NavAgentSettings.h>
#include <Navigation/NavAreaTable.h>
#include <Navigation/NavGeometry.h>
#include <Navigation/NavLevelData.h>
#include <Navigation/NavMesh.h>
#include <Navigation/NavMeshGenerationSettings.h>
#include <Navigation/NavTileBuildContext.h>
#include <Navigation/NavTileCoord.h>
#include <Navigation/NavTileData.h>

namespace rocks {

class WorkerScheduler;

namespace navigation {
struct NavTileSurface;
} // namespace navigation

// 월드 삼각형으로 tile navmesh를 짓는다(Docs/Design/Navigation 2.3절 — UE FRecastNavMeshGenerator의
// tile 빌드, upstream 직접 경로 heightfield → region → contour → poly mesh → detail mesh, 결정
// ND6). 빌드 경계와 겹치는 tile을 짓고, scheduler가 있으면 tile을 worker에 나눈다(NV2c).
//
// 사용 예:
//   NavGeometry geometry;
//   geometry.AddTriangle(...);
//   const Box<double> bounds[] = {levelBounds};
//   Result<NavMesh> navMesh = NavMeshBuilder::Build(geometry, bounds, NavAgentSettings{},
//                                                   NavMeshGenerationSettings{}, NavAreaTable());
class ROCKS_NAVIGATION_API NavMeshBuilder {
public:
    // geometry를 bounds(Rocks 월드 좌표 cm 상자 여럿 — UE InclusionBounds) 안에서 agent·generation
    // 설정으로 짓는다. 어느 경계와 겹치는 tile만 짓고, 경계 밖 voxel은 넓힌 경계 모두의 밖일 때
    // 지운다. 높이 범위와 원점은 경계들의 합 상자다. 삼각형이 없는 경계는 tile 없는 navmesh다(오류
    // 아님).
    //
    // geometry.modifiers를 침식 뒤 칠한다(2.6절 — agent 반경만큼 넓혀 UE 순서로). poly flag는
    // areas의 area flag이고 navmesh가 areas 사본을 쥔다(NavMesh::Areas). 기본 area만이면
    // NavAreaTable()을 넘긴다.
    //
    // scheduler가 있으면 tile을 worker와 함께 짓는다(부른 스레드도 일한다 — 같은 scheduler의 worker
    // 안에서 부르면 혼자 짓는다). 결과 tile 데이터는 scheduler 유무와 같다. tile 하나라도 실패하면
    // 빌드 전체가 tile 순서로 처음 실패한 오류로 실패한다.
    //
    // navmesh는 빌드 문맥(Recast 설정·원점·높이 범위·경계·agent·generation·area 표)을 쥐어
    // BuildTile이 같은 값으로 tile을 다시 짓는다(4.10절 NV4a2). tile 자리(TilePoolSize)는 경계 격자
    // tile 수 × 2다.
    //
    // 실패: InvalidArgument(설정 범위 밖·비유한, 비유한 꼭짓점, 3의 배수가 아닌 색인 수, 범위 밖
    // 색인, 경계 없음·빈·비유한 경계, 합 높이가 span 한도를 넘음, 경계가 원점(합 상자 중심)에서
    // 2^22 cm(float 정밀도 한도 — 경계끼리 너무 멀어도 그렇다)를 넘음, 경계마다 더한 tile 수나 tile
    // 자리가 Detour tile bit(2^28)를 넘음, 잘못된 modifier — 모양·좌표·크기·area 표 밖 번호·Null
    // 바꾸기),
    // OutOfMemory(Recast·Detour 할당 실패 — 그 navmesh는 만들지 않는다).
    //
    // off-mesh link(6.3.1절 NV6a1): geometry.links 가운데 agentMask에 agentIndex bit가 있는 것을
    // 짓는다(agentIndex는 navmesh가 쥐어 tile 다시 짓기도 같은 bit를 쓴다). 시작점이나 끝점이 든
    // tile이 link를 받고 Detour가 시작 tile에 담는다. 시작 tile에 담기지 못한 link는
    // NavMesh::DroppedLinks다. link 실패: InvalidArgument(비유한 끝점·반경, area 표에 없는 area —
    // 수집하는 쪽이 모르는 area를 기본 area로 바꿔 넣는다).
    //
    // keepSurfaces면 tile마다 표면(modifier를 칠하기 앞의 중간 결과)도 만들어 navmesh가
    // 쥔다(14.4절). 그 뒤 이 navmesh로 짓는 tile도 표면을 만든다. 표면이 있는 좌표는 형상 없이
    // BuildTileFromSurface로 다시 짓는다. tile 데이터는 keepSurfaces와 상관없이 같다.
    static Result<NavMesh> Build(const NavGeometry& geometry, Span<const Box<double>> bounds,
                                 const NavAgentSettings& agent,
                                 const NavMeshGenerationSettings& generation,
                                 const NavAreaTable& areas, WorkerScheduler* scheduler = nullptr,
                                 uint32 agentIndex = 0, bool keepSurfaces = false) noexcept;

    // navMesh의 빌드 문맥으로 tile 하나를 geometry에서 짓는다(4.10절 NV4a2 — 처음 빌드와 같은 tile
    // 함수라 같은 입력이면 같은 tile 데이터다). geometry는 tile 범위(가장자리 포함)와 겹치는
    // 입력이면 되고 더 있어도 된다. 경계 tile 범위 밖 좌표는 빈 tile이다(처음 빌드가 짓지 않는
    // 좌표 — 4.10절 NV4a3b). navMesh는 읽기만 한다(질의 context도 건드리지 않는다). 실패:
    // NotReady(빈 navmesh), InvalidArgument(좌표가 원점에서 float 정밀도 한도 밖, 비유한 꼭짓점 등
    // Build와 같은 입력 오류 — Warning), OutOfMemory.
    //
    // 스레드: navMesh를 소유한 스레드 전용이다(빌드 문맥을 navMesh에서 직접 읽는다 — worker에서는
    // 아래 문맥 사본 판을 쓴다).
    static Result<NavTileData> BuildTile(const NavMesh& navMesh, NavTileCoord tile,
                                         const NavGeometry& geometry) noexcept;

    // 문맥 사본으로 tile 하나를 짓는다(4.10절 NV4b — worker용). navmesh를 읽지 않으므로 어느
    // 스레드에서나 부를 수 있다(geometry는 부르는 동안 다른 스레드가 바꾸지 않는다). 결과와 오류는
    // navmesh 판과 같고, 결과의 빌드 번호는 문맥의 것이다(그 사이 다시 지은 navmesh는 commit을
    // 거부한다). 실패: NotReady(빈 문맥), InvalidArgument, OutOfMemory.
    static Result<NavTileData> BuildTile(const NavTileBuildContext& context, NavTileCoord tile,
                                         const NavGeometry& geometry) noexcept;

    // 저장한 표면에서 tile 하나를 짓는다(14.5절). inputs에서는 modifier와 link만 쓰고 형상은 보지
    // 않는다. 표면을 만든 형상과 inputs로 BuildTile을 부른 것과 tile 데이터가 같다. 결과를
    // commit해도 navmesh가 쥔 표면은 그대로다. 경계 tile 범위 밖 좌표는 빈 tile이다.
    //
    // 사용 예(문을 닫은 좌표):
    //   NavGeometry inputs;                            // 지금 modifier와 link
    //   (void)inputs.AddBoxModifier(door, Transform(), NavAreaNull);
    //   auto tile = NavMeshBuilder::BuildTileFromSurface(
    //       navMesh, coord, *NavMeshBuilder::TileSurface(navMesh, coord), inputs);
    //
    // 실패: NotReady(빈 navmesh나 문맥), InvalidArgument(BuildTile과 같은 입력 오류),
    // CorruptData(손상됐거나 tile 크기가 다른 표면 — 로그 없음, 부른 쪽이 알린다), OutOfMemory.
    // 스레드: navmesh 판은 소유 스레드 전용이고 문맥 판은 어느 스레드에서나 부른다.
    static Result<NavTileData> BuildTileFromSurface(const NavMesh& navMesh, NavTileCoord tile,
                                                    const navigation::NavTileSurface& surface,
                                                    const NavGeometry& inputs) noexcept;
    static Result<NavTileData> BuildTileFromSurface(const NavTileBuildContext& context,
                                                    NavTileCoord tile,
                                                    const navigation::NavTileSurface& surface,
                                                    const NavGeometry& inputs) noexcept;

    // navmesh가 쥔 좌표의 표면이다. 없으면 null이다: 표면을 쥐지 않는 navmesh, 걸을 바닥이 없는
    // 좌표, 레벨 데이터로 붙은 좌표.
    static SharedPtr<const navigation::NavTileSurface> TileSurface(const NavMesh& navMesh,
                                                                   NavTileCoord tile) noexcept;

    // 표면의 걸을 수 있는 바닥을 삼각형으로 geometry 뒤에 더한다(월드 cm — 디버그 표시용). 가장자리
    // 여유는 빼고, 높이가 같은 이웃 칸은 X 방향으로 합친다. 실패: NotReady(빈 navmesh),
    // InvalidArgument(좌표가 한도 밖), CorruptData(손상된 표면), OutOfMemory(geometry는 더하던 중일
    // 수 있다).
    static Result<void> AppendSurfaceGround(const NavMesh& navMesh, NavTileCoord tile,
                                            const navigation::NavTileSurface& surface,
                                            NavGeometry& geometry) noexcept;

    // navMesh의 빌드 문맥(원점·높이 범위·경계·설정)으로 tiles만 geometry에서 지은 새
    // navmesh다(8.8절 NV9d — 다른 입력으로 지은 tile을 navMesh와 견주거나 대신 저장할 때).
    // navMesh는 읽기만 한다. tile 데이터는 BuildTile이 같은 입력으로 지은 것과 같다. 경계 tile 범위
    // 밖 좌표는 짓지 않는다(남는 좌표가 없으면 tile 없는 navmesh다). tiles의 순서는 상관없지만
    // 겹치지 않아야 한다. geometry는 tile마다의 TileInputBounds와
    // 겹치는 입력이면 되고 더 있어도 된다. scheduler가 있으면 Build처럼 worker와 함께 짓는다. 빌드
    // 번호는 새 번호라 두 navmesh의 tile을 섞어 commit하지 못한다.
    //
    // 사용 예:
    //   Result<NavMesh> without = NavMeshBuilder::BuildSubset(navMesh, changed.View(), geometry,
    //                                                         world.GcScheduler());
    //
    // 실패: NotReady(빈 navmesh), InvalidArgument(좌표가 원점에서 float 정밀도 한도 밖, Build와
    // 같은 입력 오류 — Warning), OutOfMemory.
    static Result<NavMesh> BuildSubset(const NavMesh& navMesh, Span<const NavTileCoord> tiles,
                                       const NavGeometry& geometry,
                                       WorkerScheduler* scheduler) noexcept;

    // navMesh 빌드 문맥의 바뀌지 않는 사본을 잡는다(4.10절 NV4b). 사본은 뒤의 UpdateBounds·다시
    // 짓기와 상관없이 잡은 때의 값이다. 소유 스레드에서 부른다. 실패: NotReady(빈 navmesh),
    // OutOfMemory.
    static Result<NavTileBuildContext> CaptureTileContext(const NavMesh& navMesh) noexcept;

    // 지은 tile을 navMesh에 넣는다: 좌표마다 있던 tile을 지우고 새 데이터를 더한다(빈 tile은
    // 지우기만). 넣은 tile은 tiles에서 비워진다. navMesh가 바뀌면(지우기나 더하기가 하나라도 됨)
    // 판(Version)이 1 오른다 — 빈 묶음, 없는 tile만 지우는 빈 tile 묶음, 첫 좌표 실패는 그대로.
    // 형상에서 지은 tile이면 쥔 표면도 그 tile의 것으로 바꾼다(빈 tile도 표면은 남는다).
    // 실패: NotReady(빈 navmesh), OutOfMemory(표면 자리 — 바꾸지 않는다), InvalidArgument(다른
    // navmesh가 지은 tile — 아무것도 바꾸지 않는다, Warning),
    // CapacityExceeded·InvalidArgument(Detour addTile 실패 — 그 좌표는 지운 채이고 앞선 좌표는 이미
    // 바뀌었다, Warning).
    static Result<void> CommitTiles(NavMesh& navMesh, Span<NavTileData> tiles) noexcept;

    // tile을 지을 입력 범위다(월드 cm): tile XY 범위에 가장자리(borderSize·cs)와 여유(한 cell +
    // modifier가 agent 반경으로 넓어지는 최대 거리 2r)를 더하고, Z는 빌드 높이 범위 ± cellHeight다.
    // 이 상자와 겹치는 삼각형·modifier를 원래 순서대로 넘기면 BuildTile은 전체 형상으로 지은 것과
    // 같은 tile이다(4.10절 NV4a2). 실패: NotReady(빈 navmesh), InvalidArgument(BuildTile과 같은
    // 정밀도 한도 밖 — Warning).
    static Result<Box<double>> TileInputBounds(const NavMesh& navMesh, NavTileCoord tile) noexcept;

    // area(월드 cm — dirty 영역)가 바꿀 수 있는 tile 좌표를 (y, x) 순서·중복 없이 out 뒤에 더한다
    // (4.10절 NV4a3a — UE MarkDirtyTiles·GrowDirtyBounds): area Z가 빌드 높이 범위(± cellHeight)와
    // 겹치고, area가 TileInputBounds와 겹치며(XY를 borderSize·cs와 같은 여유만큼 넓힘), 어떤 빌드
    // 경계 tile 범위 안인 좌표다. includeAgentHeight면 area 아래를 그 navmesh의 agent 높이만큼
    // 넓혀 본다(UE GrowDirtyBounds의 UseAgentHeight — Docs/Design/Navigation 2.7.2절). 실패:
    // NotReady(빈 navmesh), InvalidArgument(유효하지 않은 상자 — Warning), OutOfMemory(out은
    // 그대로).
    static Result<void> AppendDirtyTiles(const NavMesh& navMesh, const Box<double>& area,
                                         Array<NavTileCoord>& out,
                                         bool includeAgentHeight = false) noexcept;

    // navMesh 빌드 경계와 겹치는 tile 좌표를 (y, x) 순서로 out 뒤에 더한다(겹친 경계는 한 번).
    // 실패: NotReady(빈 navmesh), OutOfMemory.
    static Result<void> AppendBoundsTiles(const NavMesh& navMesh,
                                          Array<NavTileCoord>& out) noexcept;

    // navMesh의 빌드 경계를 bounds로 바꾼다(4.10절 NV4a3b — 경계 volume 바뀜의 tile 처리). 경계
    // 목록과 거르기 상자만 바꾸고 원점·높이 범위·Recast 설정·tile 자리·빌드 번호·판은 그대로다.
    // 바꾸기 전에 BoundsChangedTiles로 고른 tile을 바꾼 뒤 다시 지으면 새 경계로 처음 지은
    // navmesh와 같다.
    //
    // 사용 예(경계 volume이 움직인 뒤):
    //   Array<NavTileCoord> coords;
    //   if (!NavMeshBuilder::BoundsChangedTiles(navMesh, bounds.View(), coords) ||
    //       !NavMeshBuilder::UpdateBounds(navMesh, bounds.View())) {
    //       // 전체 다시 짓기
    //   }
    //   // coords를 BuildTile·CommitTiles로 다시 짓는다
    //
    // 실패(navMesh는 그대로): NotReady(빈 navmesh), CapacityExceeded(경계 없음, 상자 tile 범위가
    // 고정 원점의 float 정밀도 한도 밖, 상자 높이가 고정 높이 범위 밖, 경계 tile 수가 tile 자리를
    // 넘음 — 로그 없음, 전체 다시 짓기로 맞춘다), InvalidArgument(빈·유효하지 않은 상자 — Warning),
    // OutOfMemory.
    static Result<void> UpdateBounds(NavMesh& navMesh, Span<const Box<double>> bounds) noexcept;

    // navMesh 경계를 bounds로 바꿀 때 결과가 달라질 수 있는 tile 좌표를 (y, x) 순서·중복 없이 out
    // 뒤에 더한다(4.10절 NV4a3b 리뷰 M1 — navMesh는 바꾸지 않는다). 이전·새 경계 tile 목록 한쪽에만
    // 있는 좌표와, 둘 다 있으면서 바뀐 상자(한쪽 목록에만 있는 상자 — 값 비교)의 넓힌 거르기 상자가
    // tile heightfield 범위와 겹치는 좌표다. 이전·새 경계 모두에서 그 범위 전체를 덮는 상자가
    // 있으면 고르지 않는다. 고르지 않은 좌표의 tile은 경계를 바꾼 뒤에도 byte가 같다. 경계가 같으면
    // 좌표가 없다.
    // 실패(out은 그대로): UpdateBounds와 같다(같은 bounds면 두 함수의 들어맞음 결과가 같다).
    static Result<void> BoundsChangedTiles(const NavMesh& navMesh, Span<const Box<double>> bounds,
                                           Array<NavTileCoord>& out) noexcept;

    // 레벨 데이터 agent 항목으로 tile 없는 navmesh를 만든다(Docs/Design/Navigation 5.5절 NV5 —
    // 데이터만 있는 navmesh): 원점은 data의 원점, 빌드 계획은 설정의 Recast 설정과 data의 높이
    // 범위, 경계는 data 상자다. tile은 LevelTile·CommitTiles로 붙인다.
    //
    // 사용 예:
    //   Result<NavMesh> navMesh = NavMeshBuilder::CreateForLevelData(agentData, agent, generation,
    //                                                                areas, tilePoolSize);
    //   Result<NavTileData> tile = NavMeshBuilder::LevelTile(navMesh.Value(), agentData, 0);
    //
    // 실패: InvalidArgument(설정 범위 밖, tile 자리 0이거나 Detour 한도 넘음, data tile 폭이 설정과
    // 다름 — Warning), CapacityExceeded(data 상자·높이가 원점의 float 정밀도·span 한도 밖 — 로그
    // 없음), OutOfMemory.
    static Result<NavMesh> CreateForLevelData(const NavLevelAgent& data,
                                              const NavAgentSettings& agent,
                                              const NavMeshGenerationSettings& generation,
                                              const NavAreaTable& areas, uint32 tilePoolSize,
                                              uint32 agentIndex = 0) noexcept;

    // data 원점을 navMesh 원점으로 옮길 수 있는지 본다(5.5절 재배치): tile 폭이 같고, X·Y 차이가
    // tile 폭의 정수배, Z 차이가 cell 높이의 정수배이고, 각 축 차이가 원점 거리 한도(2^22 cm)의 두
    // 배 안이다(그 밖이면 옮긴 tile이 어차피 한도를 넘는다). 실패(로그 없음 — 부른 쪽이 레벨을 밝혀
    // 알린다): NotReady(빈 navmesh), InvalidArgument.
    static Result<void> CheckLevelOrigin(const NavMesh& navMesh,
                                         const NavLevelAgent& data) noexcept;

    // data의 tile 좌표 coord를 navMesh 원점 기준 좌표로 옮긴다(LevelTile이 붙이는 자리). 실패(로그
    // 없음): NotReady, InvalidArgument(CheckLevelOrigin 실패, 옮긴 tile이 원점의 float 정밀도 한도
    // 밖).
    static Result<NavTileCoord> LevelTileCoord(const NavMesh& navMesh, const NavLevelAgent& data,
                                               NavTileCoord coord) noexcept;

    // data.tiles[index]의 표면을 복사한다(14.4절). 높이 범위만 navMesh 원점으로 옮긴다. 표면이 없는
    // tile이면 null이다. 내용은 보지 않는다(손상은 BuildTileFromSurface가 알린다). 실패(로그 없음):
    // LevelTileCoord와 같다, InvalidArgument(범위 밖 index), OutOfMemory.
    static Result<SharedPtr<const navigation::NavTileSurface>>
    LevelSurface(const NavMesh& navMesh, const NavLevelAgent& data, usize index) noexcept;

    // LevelTile이 만든 tile에서 표면을 꺼낸다. 표면이 없었으면 null이다.
    static SharedPtr<const navigation::NavTileSurface> TakeSurface(NavTileData& tile) noexcept;

    // data의 표면을 모두 navMesh가 쥔 표면으로 넣는다. keepSurfaces로 지은 navmesh처럼 되어, 뒤에
    // 형상에서 다시 지은 tile도 표면을 남긴다. 편집 World가 저장본으로 navmesh를 되살릴 때 쓴다.
    // 실패: LevelSurface와 같다, InvalidArgument(표면을 담지 않은 data — 로그 없음). 실패하면
    // navMesh의 표면은 일부만 들어 있을 수 있다.
    static Result<void> AdoptLevelSurfaces(NavMesh& navMesh, const NavLevelAgent& data) noexcept;

    // 지을 때 표면도 남기는 navmesh인지다(Build의 keepSurfaces, AdoptLevelSurfaces).
    static bool KeepsSurfaces(const NavMesh& navMesh) noexcept;

    // data.tiles[index]를 navMesh 원점으로 옮긴 tile 사본으로 만든다(5.5절 — Recast 이동량
    // (on.x − od.x, od.z − on.z, on.y − od.y), tile 좌표 이동량 X·Y 차이 / tile 폭. header
    // 경계·정점· detail 정점·off-mesh 끝점을 옮기고 BV tree는 그대로). 결과는 navMesh의 빌드 번호를
    // 쥐어 CommitTiles로 붙는다. 데이터 높이 범위는 원점 기준이라, 붙이는 쪽은 od.z − on.z를 더해
    // SetLevelBounds에 넘긴다. 표면이 있으면 사본을 함께 쥔다(TakeSurface로 꺼낸다. CommitTiles는
    // 보지 않는다). 표면만 있는 좌표는 빈 tile이다. 실패(로그 없음): NotReady,
    // InvalidArgument(CheckLevelOrigin 실패, 옮긴 tile이 원점의 float 정밀도 한도 밖, 범위 밖
    // index), OutOfMemory.
    static Result<NavTileData> LevelTile(const NavMesh& navMesh, const NavLevelAgent& data,
                                         usize index) noexcept;

    // 좌표의 tile을 navMesh에서 떼어 그 byte 사본을 돌려준다(5.5절 쌓기 — 없으면 빈 tile). 떼면
    // 판이 1 오른다. 결과는 navMesh 빌드 번호를 쥐어 CommitTiles로 되돌릴 수 있다. 실패:
    // NotReady, OutOfMemory(navMesh는 그대로).
    static Result<NavTileData> TakeTile(NavMesh& navMesh, NavTileCoord coord) noexcept;

    // 좌표의 tile을 navMesh에서 지운다(5.5절 떼기 — 사본을 뜨지 않아 할당이 없다, 없으면 그대로).
    // 지우면 판이 1 오른다. 실패: NotReady, InvalidArgument(Detour가 지우지 못함 — Warning).
    static Result<void> RemoveTile(NavMesh& navMesh, NavTileCoord coord) noexcept;

    // tile 자리를 tilePoolSize로 키운다(8.6.2절). tile을 복사하거나 다시 잇지 않고 자리 배열만 새로
    // 잡는다. tile의 자리·salt·link가 그대로라 옛 poly ref는 같은 뜻이고(6.4절 — 경로 관찰) 질의
    // 문맥과 crowd도 그대로 쓴다. 판이 1 오른다. 실패하면 navMesh는 그대로다: NotReady,
    // InvalidArgument(지금 자리 수보다 작음 — 키우기만, Detour 한도 넘음), OutOfMemory.
    static Result<void> ResizeTilePool(NavMesh& navMesh, uint32 tilePoolSize) noexcept;

    // 데이터만 있는 navmesh의 경계와 높이 범위(원점 기준 cm)를 바꾼다(5.5절 — 붙은 레벨 상자의 합,
    // 재배치한 데이터의 높이는 od.z − on.z만큼 옮긴 값). 경계는 비어도 된다. 빌드 계획이 바뀌지만
    // 빌드 번호는 그대로이므로, tile 빌드 문맥(CaptureTileContext)을 쥔 쪽은 다시 잡는다.
    // 실패(navMesh는 그대로): NotReady, InvalidArgument(빈·비유한 상자, 비유한·뒤집힌 높이 —
    // Warning), CapacityExceeded(상자가 원점의 float 정밀도 한도 밖, 높이 범위가 span 한도를 넘음 —
    // 로그 없음), OutOfMemory.
    static Result<void> SetLevelBounds(NavMesh& navMesh, Span<const Box<double>> bounds,
                                       float minHeight, float maxHeight) noexcept;

private:
    // 빌드 문맥(navmesh 상태나 그 사본)으로 tile 하나를 짓는다. source가 있으면 그 표면에서 짓는다.
    template <typename ContextT>
    static Result<NavTileData> BuildOneTile(const ContextT& context, NavTileCoord tile,
                                            const NavGeometry& geometry,
                                            const navigation::NavTileSurface* source) noexcept;
};

} // namespace rocks
