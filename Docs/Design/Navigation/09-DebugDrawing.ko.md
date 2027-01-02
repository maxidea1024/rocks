# 내비게이션 — 9. 디버그 표시

[목차](README.ko.md)

NV8이다. 지은 navmesh와 링크를 World에 겹쳐 그린다. 선행이던 렌더 RS13(단순 요소·World 디버그 그리기)은 2026-12-13에 끝났다.

## 9.1 UE 동작

`UNavMeshRenderingComponent`(`NS/Private/NavMesh/NavMeshRenderingComponent.cpp`)가 `ARecastNavMesh`마다 하나 있다.

- **켜기.** 뷰포트의 show flag `Navigation`이다. 바뀜을 1초마다 확인한다(:1849). navmesh마다 `bEnableDrawing`도 참이어야 그린다(:1911).
- **무엇을.** `ARecastNavMesh`의 `bDraw*` 필드 스물넷이 정한다(`RecastNavMesh.h:585–664`). 처음부터 켜진 것은 면, 경계 변, 유효한 링크, 화면 글자다(`RecastNavMesh.cpp:505–510`).
- **자리.** 모든 점을 `DrawOffset`(10 cm)에 agent 반경의 1/10을 더한 만큼 올린다. `DrawOffset`이 0이면 더하지 않는다(:690–693). 반경이 다른 navmesh가 겹쳐 깜박이지 않게 하려는 것이다.
- **거리.** 선은 양 끝이 카메라에서 수평 `DefaultDrawDistance`(5,000 cm — `BaseEngine.ini:3050`) 안일 때만 그린다(`LineInView` — :76). 에디터에서 먼 선을 굵기 0으로 그리는 가지(`bUseThickLines` — :1580)가 있지만, 같은 거리로 먼저 걸러져 닿지 않는다. 면은 거리와 상관없이 모두 그린다.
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
| ND78 | 글자 | NV8c로 나눈다 | World 글자 `DrawDebugString`([엔진 런타임 45장](../EngineRuntime/45-DebugText.ko.md))이 먼저다. 임시 표시를 만들지 않는다 |
| ND79 | 다시 짓는 tile | 기다리는 tile, 짓는 tile, 막 붙은 tile을 모두 붉게 | UE는 막 붙은 tile만 0.2초 표시하고 에디터 빌드에만 있다. 밀린 양과 자리도 보여야 갱신이 늦는 까닭을 안다 |
| ND80 | 입력 형상의 캐시 | 모은 형상을 색인이 바뀔 때까지 쥔다(ND75의 예외) | 모으기는 충돌 형상을 삼각형으로 푸는 일이라 tile에서 꺼내기보다 비싸다. 바뀜은 색인의 판 하나로 안다 |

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
| `navigation.draw_distance` | 5000 | 선을 그리는 거리(cm). 두 끝이 모두 안이어야 그린다 | `DefaultDrawDistance` |
| `navigation.draw_fill_distance` | 20000 | 면을 그리는 거리(cm), 0이면 모두 | 없음(ND76) |

- 색, 굵기, 링크의 호(높이 0.4배, 네 마디)와 화살촉(30 cm), 한 방향 링크의 높이 차이는 UE 값이다. 굵기는 경계 변 4, 다각형 변 1.1, 링크 2, 삼각형 변과 tile 상자 0이다.
- 거리 규칙은 게임과 편집 World가 같다. 링크는 시작점의 tile이 쥐고 끝점은 이웃 tile까지 가므로, 선 거리보다 tile 둘만큼 먼 tile의 링크도 꺼내 도막마다 거리를 본다.
- 스트리밍 셀의 붙지 않은 tile은 그릴 것이 없다. `draw_tile_bounds`가 켜지면 거리 안의 미상주 좌표(5.7절)를 회색 네 변으로 그린다. 높이는 navmesh 경계의 가운데다.

게임플레이 디버거의 `Navmesh` 항목([게임플레이 디버거](../GameplayDebugger/04-SystemCategories.ko.md) 4.5절)도 같은 길로 꺼내고 같은 색을 쓴다(`NavDebugColors.h`). `navigation.draw`와 따로 켜고, 다음 CVar를 읽는다.

| CVar | 기본 | 뜻 |
|---|---|---|
| `navigation.debugger_tiles` | 3 | 대상의 둘레에서 한 변에 보일 tile의 수. 1부터 9까지고 짝수는 하나 올린다 |
| `navigation.debugger_forbidden` | false | 기본 filter가 지나지 못하는 다각형과 링크를 검게 |

## 9.6 나머지 자료(NV8b)

| CVar | 기본 | 뜻 | UE |
|---|---|---|---|
| `navigation.draw_rebuilding` | true | 다시 짓는 tile을 붉은 면(255, 0, 0, 64)으로 | `bDistinctlyDrawTilesBeingBuilt` |
| `navigation.draw_rebuilt_time_ms` | 200 | 다시 지어 붙인 tile을 붉게 두는 시간. 0이면 두지 않는다 | `ai.nav.RecentlyBuildTileDisplayTime` 0.2초 |
| `navigation.draw_forbidden` | false | 기본 filter가 지나지 못하는 다각형과 링크를 검게 | `bDrawMarkedForbiddenPolys` |
| `navigation.draw_build_times` | false | tile을 지은 시간을 다섯 단계 색으로, 파랑(짧음)에서 빨강(김)까지 | `bDrawTileBuildTimesHeatMap` |
| `navigation.draw_geometry` | false | 수집한 입력 형상을 흰 면(255, 255, 255, 40)으로 | `bDrawPathCollidingGeometry` |
| `navigation.draw_elements` | false | nav element 색인의 요소 상자를 흰 선으로 | `bDrawOctree`·`bDrawOctreeDetails` |

형상과 색인은 실행 중 갱신이 켜진 World에만 있다. 없으면 그리지 않는다. 다시 짓는 tile도 그렇다.

**면의 색.** 다시 짓는 tile, 금지된 다각형, 지은 시간, area의 차례로 먼저 맞는 색을 쓴다(UE `GetTilesDebugGeometry`와 같다). 다시 짓는 tile과 지은 시간은 `draw_polygons`가 꺼져 있어도 그린다. 금지된 다각형은 `draw_polygons`를 따른다.

**다시 짓는 tile(ND79).** 대기열에 있거나, worker가 짓고 있거나, 붙은 지 `draw_rebuilt_time_ms`가 지나지 않은 좌표다. 시간은 Tick의 배율 없는 시간으로 잰다. World가 멈추면 이 시간도 멈춘다. 표시가 켜져 있을 때만 적는다. 전체 빌드는 적지 않고, 적어 둔 것을 비운다. 아직 다각형이 없는 좌표는 그릴 면이 없다.

**금지.** 꺼낸 삼각형과 링크에 `passable`을 더한다. 기본 filter의 규칙 그대로다(flag의 include·exclude, 이동·진입 비용). 닫힌 smart link는 Null area라 검게 나온다.

**지은 시간.** tile 하나의 rasterize부터 Detour 데이터까지 걸린 시간(ns)이다. worker마다 단조 시계로 재고, tile을 붙일 때 navmesh가 좌표마다 적는다. `ROCKS_DEBUG_DRAWING`이 0이면 재지 않는다. 레벨 데이터에서 붙은 tile은 시간이 없어 area 색이다. 단계는 그 navmesh에 있는 tile의 최솟값과 최댓값 사이를 다섯으로 나눈 것이다. 둘이 같으면 모두 첫 단계다.

**입력 형상(ND80).** 색인에서 view 둘레의 요소를 찾아 tile 빌드와 같은 길로 모은다. `DynamicModifiersOnly`는 형상 대신 저장한 표면의 걸을 수 있는 바닥을 그린다(14.6절). 다시 지을 때 쓰는 입력이 그것이기 때문이다. agent마다 표면이 다르므로 고른 agent의 것을, 고르지 않았으면 agent 0의 것을 그린다. 이 표시는 navmesh가 바뀔 때도 다시 모은다. 모은 것은 색인이 바뀌거나 view가 여유(면 거리의 1/4)를 벗어날 때까지 다시 쓴다. 그래서 가만히 있는 장면은 매 프레임 다시 모으지 않는다. `NavElementIndex::Revision`이 넣기, 빼기, 켜기, 끄기마다 오른다. 면 거리 밖의 삼각형은 그리지 않는다. heightfield(10장)는 삼각형으로 펴 두지 않으므로 그릴 때 view 둘레의 칸만 만든다. 구멍 칸은 뺀다. 상한에 닿으면 남은 칸을 보지 않는다. 올리지 않고 제자리에 그린다(UE와 같다). agent와 상관없이 한 번, navmesh 뒤에 그린다. 상한에 닿으면 navmesh가 남는다.

**요소 상자.** 선 거리(`draw_distance`)를 쓰되, 상자에서 가장 가까운 점까지의 수평 거리로 본다. 상자는 자르지 않고 통째로 그린다.

## 9.7 글자(NV8c)

글자는 디버그 글자의 공급자([엔진 런타임 45.4절](../EngineRuntime/45-DebugText.ko.md))로 낸다. `navigation.draw`가 켜져 있을 때만이고 agent 고르기도 선과 같다. 모두 기본은 꺼짐이다.

| CVar | 내용 | UE |
|---|---|---|
| `navigation.draw_tile_labels` | tile마다 `(x,y)` | `bDrawTileLabels` |
| `navigation.draw_polygon_labels` | 다각형마다 `Index Tile/Poly: [tile : 다각형]` | `bDrawPolygonLabels` |
| `navigation.draw_polygon_costs` | `Cost Default/Fixed: [이동 : 진입]`. 기본 filter의 값이다 | `bDrawDefaultPolygonCost` |
| `navigation.draw_polygon_flags` | `Flags Poly/Area: [다각형 : area]` | `bDrawPolygonFlags` |
| `navigation.draw_polygon_areas` | `AreaID: 번호`. 화면 줄에 나온 area의 번호와 이름을 붙이고 빈 줄로 끝낸다 | `bDrawPolygonAreaIDs` |
| `navigation.draw_build_time_labels` | tile마다 지은 시간(ms) | `bDrawTileBuildTimes` |
| `navigation.draw_information` | 화면 왼쪽의 요약 | `bDrawOnScreenInformation` |

- **다각형 글자**는 켠 것을 위 표의 차례로 한 글자에 줄마다 담아 다각형 가운데에 둔다. 가운데는 꼭짓점의 평균이다(UE `Poly.Center`). 링크 다각형은 빼고 지면만 낸다(UE `GetPolysInTile`).
- **tile 글자**의 자리는 tile 상자의 가운데를 navmesh에 투영한 곳이다. 먼저 tile 폭의 1/100 안에서 찾고, 없으면 절반 안에서 찾는다. 그래도 없으면 상자의 윗면 가운데다. 좌표마다 하나이고, 지은 시간도 켜져 있으면 그 아래 줄에 붙인다.
- 자리는 면처럼 `draw_offset`만큼 올린다.
- 선 거리(`draw_distance`) 안의 자리만 낸다. 가까운 tile부터 넣는다.
- **요약**은 그리는 agent마다 이 차례다: 전체 다시 짓기를 기다리면(미룬 경계 바뀜 포함) 그 알림, agent 번호와 갱신 방식, navmesh가 없으면 그 알림만, agent 반경과 높이, 셀 크기와 높이와 오르는 높이, 영역 나누기, tile 수, smart link 수. 켜진 것이 있으면 활성 tile 수, invoker 수, 짓는 중과 남은 tile 수. 남은 수에는 짓는 중인 것도 든다. `draw_build_times`나 `draw_build_time_labels`가 켜져 있으면 지은 시간의 평균, 최소와 최대, 합, 100 m²마다와 1 km²마다의 시간도 낸다. agent 사이는 한 줄을 띄운다.
- 글자는 진단이라 번역하지 않는다.

## 9.8 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| NV8a | 공급자 접점(9.3절), 꺼내기(9.4절), 그리기와 CVar(9.5절) | 렌더 RS13(끝) |
| NV8b | 짓는 중 tile, 입력 형상, 색인, 금지 다각형, 지은 시간(9.6절) | NV8a |
| NV8c | 글자(9.7절) | 디버그 글자의 공급자(엔진 런타임 45장 DT3) |

## 9.9 시험(NV8a)

- **접점**: 등록한 차례로 부름, 두 번 더하기, 빼기, 부르는 동안의 더하기와 빼기, view 없는 packet은 비우기만, 앞 packet의 항목이 남지 않음, 멈춘 World.
- **렌더 연결**: 공급자가 그린 선·삼각형이 packet의 단순 요소에 깊이 그룹대로 실림. 카메라 위치가 그대로 넘어옴.
- **꺼내기**: 평평한 바닥의 삼각형 넓이 합이 바닥 넓이와 같음, 감김이 위를 향함, 경계 변 길이의 합이 둘레와 같음, 이웃 tile을 떼면 그 변이 이어진 변에서 경계 변으로 바뀜, 경사에서 변이 면의 높이를 따름, 층이 둘인 좌표, 원점이 먼 navmesh, 켜지 않은 칸은 빔, 없는 좌표, 빈 navmesh, 할당 실패 뒤 `out`이 그대로.
- **링크**: 두 끝이 붙음, 시작만 붙음, 시작이 붙지 않음(Detour는 끝도 잇지 않는다), 한 방향·양방향, area 번호, 칠하기로 닫힌 링크.
- **거리 거르기**: 상자가 닿는 거리의 안과 밖, 가까운 차례, 거리가 같은 좌표의 차례, 거리 0(모두), 음수와 비유한 값, 좌표를 훑는 길과 tile 자리를 훑는 길의 결과가 같음(변에 정확히 닿는 거리 포함).
- **그리기**: 기본은 아무것도 없음, CVar마다 그 칸만 나타남, 올리는 높이(0일 때와 아닐 때), area 색, 거리 밖의 선(게임과 편집 World가 같음), 거리에 걸친 링크, agent 고르기(0·−1·없는 번호), 셀이 올라오고 내려갈 때 다음 packet에 반영, 설정 문맥이 없는 World, `LineBatchSubsystem`이 없는 World, 상한을 넘을 때 가까운 tile이 남음.

### NV8b

- **색 차례**: 네 색이 겹칠 때마다 앞선 것이 이김. 면을 껐을 때 다시 짓는 tile과 지은 시간만 남음.
- **다시 짓는 tile**: 대기, 짓는 중(gate로 멈춘 worker), 붙은 뒤 시간 안과 밖, 시간 0, 전체 빌드 뒤 비움, 꺼져 있을 때는 적지 않음.
- **금지**: flag가 0인 area의 다각형과 링크, 비싸도 지날 수 있는 area. 꺼져 있으면 area 색.
- **지은 시간**: 모든 tile에 시간이 있음(전체 빌드, 다시 짓기), 뗀 tile과 레벨 데이터 tile은 없음, 정한 값으로 다섯 단계의 색, 최솟값과 최댓값이 같을 때.
- **형상**: 바닥 삼각형의 자리와 색, 거리 밖의 삼각형, 요소가 움직이거나 빠지면 다음 packet에 반영, 여유 안의 이동은 다시 모으지 않음, `DynamicModifiersOnly`의 표면, Static World.
- **요소 상자**: 상자의 크기와 색, 거리에 닿는 상자와 모서리에만 드는 상자, 높은 상자.

### NV8c

- **다각형 글자**: 넷을 하나씩과 함께 켰을 때의 내용과 차례, 가운데 자리, 링크 다각형은 없음, 비용과 flag가 다른 area, 나온 area만 화면 줄에 번호 차례로.
- **tile 글자**: 좌표, 투영한 자리와 투영이 없을 때의 자리, 지은 시간은 좌표마다 하나, 시간이 없는 tile(레벨 데이터)은 없음.
- **거리와 상한**: 선 거리의 안과 밖, 가까운 tile이 남음.
- **요약**: 갱신 방식마다, 다시 짓기를 기다리는 동안의 알림, 활성 tile과 invoker, 짓는 중과 남은 수, 지은 시간의 다섯 값, navmesh가 없는 agent, agent가 둘일 때의 빈 줄(area 목록이 끼어도).
- **World**: 모두 꺼짐이 기본, `navigation.draw`가 꺼지면 없음, 글자 목록이 없는 World, 스트리밍 셀이 내려가면 그 글자도 없음.

## 9.10 UE와 다른 점(8.11절에서 이어짐)

65. navmesh Actor의 필드가 아니라 CVar로 켠다(ND73).
66. 면도 거리로 거른다(ND76).
67. 매 프레임 바로 꺼낸다(ND75). UE는 바뀔 때 전체를 모아 둔다. 그래서 UE처럼 1초를 기다리지 않고 바로 켜진다.
68. 붙지 않은 스트리밍 tile을 회색 변으로 보인다. UE에는 없다.
69. 붉은 tile에 기다리는 것과 짓는 것도 든다(ND79). 게임 빌드에서도 보인다.
70. 금지된 다각형은 exclude flag만이 아니라 기본 filter 전체로 가린다. 비용으로 막힌 area도 검게 나온다.
71. 색인은 요소 상자를 그린다. UE는 octree node 상자를 그리고 요소 상자는 따로 켠다.
72. `navigation.draw_polygon_edges`만 켜면 이어진 변만 나온다. UE `GetTilePolyEdges`는 그때 경계 변도 같은 색으로 내고, tile 안의 변을 두 번 낸다.
73. World가 멈추면 막 붙은 tile이 다시 움직일 때까지 붉다. UE는 실제 시간으로 잰다.
74. 입력 형상은 색인이 바뀔 때마다 다시 모은다. 움직이는 장애물이 있으면 매 프레임이다(ND80).
75. 글자도 선 거리로 거른다. UE는 화면 안이면 거리와 상관없이 낸다.
76. 지은 시간을 압축 층과 navigation 자료로 나누어 재지 않는다. 합만 낸다.
77. tile 글자에 층 번호가 없다. Rocks의 tile은 층을 나누지 않고 좌표마다 하나다.
78. 요약에 navigation data 목록과 main navigation data가 없다. Rocks는 agent 번호가 그 구실을 한다.
79. 요약도 기본이 꺼짐이다. UE `bDrawOnScreenInformation`은 켜짐이다.
80. 다시 지어야 한다는 알림은 전체 다시 짓기를 기다릴 때만 낸다. UE `NeedsRebuild`는 navmesh가 없거나 tile 작업이 남아도 참이다. Rocks는 그 둘을 따로 보인다("No navmesh", 남은 tile 수).
81. 지은 시간 글자에 tile 해상도와 삼각형 수가 없다.
