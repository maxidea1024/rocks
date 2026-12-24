# 내비게이션 — 9. 디버그 표시

[목차](README.ko.md)

NV8이다. 지은 navmesh와 링크를 World에 겹쳐 그린다. 선행이던 렌더 RS13(단순 요소·World 디버그 그리기)은 2026-12-13에 끝났다.

## 9.1 UE 동작

`UNavMeshRenderingComponent`(`NS/Private/NavMesh/NavMeshRenderingComponent.cpp`)가 `ARecastNavMesh`마다 하나 있다.

- **켜기.** 뷰포트의 show flag `Navigation`이다. 바뀜을 1초마다 확인한다(:1849). navmesh마다 `bEnableDrawing`도 참이어야 그린다(:1911).
- **무엇을.** `ARecastNavMesh`의 `bDraw*` 필드 스물넷이 정한다(`RecastNavMesh.h:585–664`). 처음부터 켜진 것은 면, 경계 변, 유효한 링크, 화면 글자다(`RecastNavMesh.cpp:505–510`).
- **자리.** 모든 점을 `DrawOffset`(10 cm)에 agent 반경의 1/10을 더한 만큼 올린다. `DrawOffset`이 0이면 더하지 않는다(:690–693). 반경이 다른 navmesh가 겹쳐 깜박이지 않게 하려는 것이다.
- **거리.** 선은 양 끝이 카메라에서 수평 `DefaultDrawDistance`(5,000 cm — `BaseEngine.ini:3050`) 안일 때 제 굵기로 그린다. 밖이면 에디터에서만 굵기 0으로 장면 위에 그린다(`bUseThickLines` — :1451). 면은 거리와 상관없이 모두 그린다.
- **색.** 기본 area는 (140, 255, 0, 164), 그 밖은 area의 `DrawColor`다. 경계 변은 기본 색의 절반 밝기(`DarkenColor`), 링크는 area 색의 3/4 밝기(`SemiDarkenColor`)다. 한쪽 끝이라도 붙지 못한 링크는 `bDrawFailedNavLinks`가 켜졌을 때만 그린다.
- **갱신.** navmesh가 바뀌면 그릴 자료를 모두 다시 모은다.

## 9.2 결정

| ID | 항목 | 결정 | 근거 |
|---|---|---|---|
| ND73 | 켜고 끄기 | CVar `navigation.draw`와 `navigation.draw_*`다. 기본은 꺼짐이다. 설정 문맥이 없는 World는 그리지 않는다 | navmesh는 레벨에 놓인 Actor가 아니라서(ND3) `bDraw*`를 둘 객체가 없다. `world_streaming.draw`와 같은 방식이다. 뷰포트의 표시 메뉴는 Strata가 이 CVar로 만든다 |
| ND74 | 그리는 길 | World 디버그 그리기에 공급자 접점 `DebugDrawSource`를 더한다. 렌더 장면이 packet을 만들 때 view를 넘겨 부른다 | 거리로 거르려면 카메라가 필요한데 World Tick은 카메라를 모른다. 에디터 뷰포트의 카메라도 같은 길로 온다. 다른 모듈의 디버그 표시도 쓸 수 있다 |
| ND75 | 그릴 자료 | 매 프레임 거리 안의 tile에서 바로 꺼낸다. 캐시하지 않는다 | 이웃 tile이 붙거나 떨어지면 자기 tile이 그대로여도 경계 변과 링크 상태가 바뀐다. 거리로 걸러 양이 적고, 꺼져 있으면 비용이 없다 |
| ND76 | 면의 거리 | 면도 거리로 거른다. `navigation.draw_fill_distance` 기본 20,000 cm, 0이면 모두 | 디버그 삼각형은 batcher 하나에 262,144개까지다. 2 km 바닥은 tile이 43,264개라 모두 그리면 넘을 수 있다 |
| ND77 | 그릴 agent | `navigation.draw_agent`다. 기본 0번, −1이면 모두 | UE `bEnableDrawing`도 navmesh마다 고른다. 겹친 면은 읽기 어렵다 |
| ND78 | 글자 | NV8c로 나눈다 | World 글자 `DrawDebugString`이 아직 없다(렌더러 39.5d절). 임시 표시를 만들지 않는다 |

## 9.3 World 접점(NV8a)

`World/Debug/DebugDrawSource.h`와 `DebugDrawView.h`에 둔다.

```cpp
// 그리는 view다. location은 카메라의 월드 위치(cm)다.
struct DebugDrawView {
    Vec3d location;
};

class DebugDrawSource {
public:
    virtual void DrawDebug(const DebugDrawView& view, LineBatcher& out) noexcept = 0;
};
```

- `LineBatchSubsystem::AddSource(DebugDrawSource&)`·`RemoveSource`로 등록한다. 같은 공급자를 두 번 더하면 `AlreadyExists`다. 공급자는 뺄 때까지 살아 있어야 한다.
- `LineBatchSubsystem::DrawSources(view)`가 view 전용 batcher를 비우고 등록한 차례로 부른다. 렌더 장면의 `BuildSimpleElements`가 batcher를 읽기 직전에 부른다. view가 여럿이면 첫 view다(화면 크기를 따르는 표시와 같다). view가 없는 packet이면 부르지 않고 비우기만 한다.
- view 전용 batcher의 항목은 그 packet에만 실린다. World가 멈춰 있어도 그린다. 일시 batcher의 프레임 규칙은 따르지 않는다.
- 상한과 Warning은 다른 batcher와 같다(종류마다 상한, batcher마다 Warning 한 번).
- `DrawSources`가 도는 동안 `AddSource`·`RemoveSource`는 `WrongContext`다.
- `ROCKS_DEBUG_DRAWING`이 0이면 부르지 않는다.

- `LineBatcher::DrawTriangle`을 더한다. area마다 색이 다른 면을 삼각형 하나씩 넣는다.

## 9.4 navmesh에서 꺼내기(NV8a)

`Navigation/NavDebugGeometry.h`의 `NavDebugGeometry`와 `NavMesh::AppendDebugGeometry(NavTileCoord, options, out)`다. Detour 형식은 드러내지 않는다.

| 칸 | 내용 | UE |
|---|---|---|
| `triangles` | 지면 다각형의 detail 삼각형과 area 번호 | `AreaIndices` |
| `polyEdges` | 다른 다각형과 이어진 변 | `PolyEdges` |
| `boundaryEdges` | 이어지지 않은 변 | `NavMeshEdges` |
| `links` | 두 끝, area 번호, 양방향, 붙은 끝(시작·끝), 반경 | `OffMeshLinks` |

- 변은 detail 삼각형의 변 가운데 다각형 변 위에 놓인 것이다. 두 끝이 변에서 0.01 cm 안이면 같은 변이다(UE `GetTilePolyEdges`). 그래서 변이 면의 높이를 따라간다.
- 다각형 변의 분류는 UE와 같다. 같은 tile 안의 이웃이 있으면 이어진 변이다. tile 경계의 변은 그 변에서 나간 Detour link가 있어야 이어진 변이다. 이웃 tile이 아직 붙지 않은 자리는 경계 변으로 보인다. 스트리밍 셀의 가장자리를 눈으로 찾는 데 쓴다.
- `options`는 꺼낼 칸을 고른다. 켜지 않은 칸은 계산하지 않는다.
- tile마다 층이 여럿이면 모두 꺼낸다. 좌표에 tile이 없으면 아무것도 더하지 않는다.
- 비동기 경로 작업은 navmesh를 읽기만 하므로 멈추지 않는다. 게임 스레드에서만 부른다.
- 할당에 실패하면 `OutOfMemory`이고 `out`은 부르기 전 그대로다.

`NavMesh::AppendTileCoordsNear(point, distance, out)`는 tile 상자가 `point`에서 수평 `distance` 안인 좌표를 가까운 차례로 모은다. 거리가 같으면 좌표 y, x 순이다. 그래서 상한에 닿으면 먼 tile이 빠진다.

## 9.5 그리기(NV8a)

`NavigationWorldSubsystem`이 `DebugDrawSource`를 구현한다. `LineBatchSubsystem`이 있는 World에서만 등록한다(선택 의존이라 늘 먼저 초기화된다). 꺼내다가 할당에 실패하면 World마다 한 번 Warning이다.

| CVar | 기본 | 뜻 | UE |
|---|---|---|---|
| `navigation.draw` | false | 전체를 켠다 | show flag `Navigation` |
| `navigation.draw_agent` | 0 | 그릴 agent 번호, −1이면 모두. 없는 번호면 아무것도 그리지 않는다 | `bEnableDrawing` |
| `navigation.draw_polygons` | true | 면 | `bDrawFilledPolys` |
| `navigation.draw_boundaries` | true | 경계 변 | `bDrawNavMeshEdges` |
| `navigation.draw_links` | true | 두 끝이 붙은 링크 | `bDrawNavLinks` |
| `navigation.draw_failed_links` | false | 붙지 못한 링크도 | `bDrawFailedNavLinks` |
| `navigation.draw_polygon_edges` | false | 이어진 변 | `bDrawPolyEdges` |
| `navigation.draw_triangle_edges` | false | 삼각형의 모든 변 | `bDrawTriangleEdges` |
| `navigation.draw_tile_bounds` | false | tile 상자의 가운데 높이 네 변 | `bDrawTileBounds` |
| `navigation.draw_offset` | 10 | 올리는 높이(cm) | `DrawOffset` |
| `navigation.draw_distance` | 5000 | 선을 제 굵기로 그리는 거리(cm) | `DefaultDrawDistance` |
| `navigation.draw_fill_distance` | 20000 | 면을 그리는 거리(cm), 0이면 모두 | 없음(ND76) |

- 색, 굵기, 링크의 호(높이 0.4배, 네 마디)와 화살촉(30 cm), 한 방향 링크의 높이 차이는 UE 값이다. 굵기는 경계 변 4, 다각형 변 1.1, 링크 2, 삼각형 변과 tile 상자 0이다.
- 먼 선은 편집 World에서만 굵기 0, `Foreground`로 그린다. 그때도 두 거리 가운데 먼 쪽보다 먼 tile은 보지 않는다(`draw_fill_distance`가 0이면 모두 본다).
- 스트리밍 셀의 붙지 않은 tile은 그릴 것이 없다. `draw_tile_bounds`가 켜지면 거리 안의 미상주 좌표(5.7절)를 회색 네 변으로 그린다. 높이는 navmesh 경계의 가운데다.

## 9.6 나머지 자료(NV8b)

- 다시 짓는 중인 tile을 붉은 면(255, 0, 0, 64)으로 그린다(`bDistinctlyDrawTilesBeingBuilt` — 기본 참).
- `navigation.draw_geometry`: 수집한 입력 형상을 흰 면(255, 255, 255, 40)으로 그린다(`bDrawPathCollidingGeometry`).
- `navigation.draw_elements`: nav element 색인의 상자를 흰 선으로 그린다(`bDrawOctree`).
- `navigation.draw_forbidden`: 기본 filter가 금지한 다각형을 검게 그린다(`bDrawMarkedForbiddenPolys`).
- `navigation.draw_build_times`: tile을 지은 시간의 순위를 파랑에서 빨강으로 그린다(`bDrawTileBuildTimesHeatMap`). 지은 시간은 개발 빌드에서만 기록한다.

형상과 색인은 실행 중 갱신이 켜진 World에만 있다. 없으면 그리지 않는다.

## 9.7 글자(NV8c)

`DrawDebugString`이 생긴 뒤다. tile 좌표, 다각형 번호·비용·flag·area, 지은 시간, 화면 왼쪽의 요약(UE `bDrawOnScreenInformation`)이 여기에 든다.

## 9.8 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| NV8a | 공급자 접점(9.3절), 꺼내기(9.4절), 그리기와 CVar(9.5절) | 렌더 RS13(끝) |
| NV8b | 짓는 중 tile, 입력 형상, 색인, 금지 다각형, 지은 시간(9.6절) | NV8a |
| NV8c | 글자(9.7절) | `DrawDebugString` |

## 9.9 시험(NV8a)

- **접점**: 등록한 차례로 부름, 두 번 더하기, 빼기, 부르는 동안의 더하기와 빼기, view 없는 packet은 비우기만, 앞 packet의 항목이 남지 않음, 멈춘 World.
- **렌더 연결**: 공급자가 그린 선·삼각형이 packet의 단순 요소에 깊이 그룹대로 실림. 카메라 위치가 그대로 넘어옴.
- **꺼내기**: 평평한 바닥의 삼각형 넓이 합이 바닥 넓이와 같음, 감김이 위를 향함, 경계 변 길이의 합이 둘레와 같음, 이웃 tile을 떼면 그 변이 이어진 변에서 경계 변으로 바뀜, 경사에서 변이 면의 높이를 따름, 층이 둘인 좌표, 원점이 먼 navmesh, 켜지 않은 칸은 빔, 없는 좌표, 빈 navmesh, 할당 실패 뒤 `out`이 그대로.
- **링크**: 두 끝이 붙음, 시작만·끝만 붙음, 한 방향·양방향, area 번호, 칠하기로 닫힌 링크.
- **거리 거르기**: 상자가 닿는 거리의 안과 밖, 가까운 차례, 거리가 같은 좌표의 차례, 거리 0(모두), 음수와 비유한 값, 좌표를 훑는 길과 tile 자리를 훑는 길의 결과가 같음.
- **그리기**: 기본은 아무것도 없음, CVar마다 그 칸만 나타남, 올리는 높이(0일 때와 아닐 때), area 색, 거리 밖의 선(게임과 편집 World), agent 고르기(0·−1·없는 번호), 셀이 올라오고 내려갈 때 다음 packet에 반영, 설정 문맥이 없는 World, `LineBatchSubsystem`이 없는 World, 상한을 넘을 때 가까운 tile이 남음.

## 9.10 UE와 다른 점(8.11절에서 이어짐)

65. navmesh Actor의 필드가 아니라 CVar로 켠다(ND73).
66. 면도 거리로 거른다(ND76).
67. 매 프레임 바로 꺼낸다(ND75). UE는 바뀔 때 전체를 모아 둔다. 그래서 UE처럼 1초를 기다리지 않고 바로 켜진다.
68. 붙지 않은 스트리밍 tile을 회색 변으로 보인다. UE에는 없다.
