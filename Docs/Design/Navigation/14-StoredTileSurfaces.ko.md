# 14. 저장한 tile 표면에서 다시 짓기(NV14)

[내비게이션 상세 설계](README.ko.md)의 14장이다. `DynamicModifiersOnly`에서 tile을 다시 지을 때 World의 형상을 모으지 않고, tile마다 저장해 둔 중간 결과(tile 표면)에서 이어 짓는다. 5.5절의 형상 고정과 8.7.2절의 규칙 6을 대신한다. 경로 약어는 README와 같다.

상태: 설계, 교차 검증 1회 반영(14.11절). 크기와 시간은 저장소 밖 프로브로 쟀고(14.3절) 엔진 코드로는 아직 재지 않았다. NV14-0은 트렁크에 있고 NV14a는 코드와 시험을 썼다(빌드 전). 다음은 NV14b다.

## 14.1 고칠 것

`DynamicModifiersOnly`는 modifier가 바뀐 tile을 World 형상으로 다시 짓는다. 형상은 처음 다시 지을 때 한 번 모아 고정하고, 그 뒤 편입한 레벨의 형상은 편입이 끝날 때까지(`OnLevelAdopted`) 온 것만 더한다(5.5절).

- 정적 메시의 형상은 늘 편입보다 늦게 온다. `ComponentAssetLoader::Request`는 에셋이 이미 상주해도 다음 Pump에 알린다. 그래서 고정한 뒤에 편입한 레벨은, tile을 다시 지으면 그 레벨의 정적 메시가 빠진다.
- 고정하는 때에 메시를 아직 읽지 못했어도 같다.
- 식생처럼 다른 Actor가 나중에 만드는 컴포넌트도 같다(식생 8.6절).
- 옆 셀이 올라오지 않았을 때 다시 지은 tile에는 옆 셀의 형상이 없다. 규칙 6이 그 셀이 올라온 뒤 고친다.

앞의 셋은 코드를 읽고 안 것이다. 14.7절의 재현 시험이 확인한다. 까닭은 하나다. 다시 짓는 데 필요한 것이 그때 World에 있다는 보장이 없다.

`Static`은 tile을 다시 짓지 않는다. `Dynamic`은 저장한 데이터를 붙이지 않고 올라온 형상으로 짓는다(ND19). 둘 다 이 문제가 없고 이 장이 바꾸지 않는다.

## 14.2 UE

| 몫 | UE |
| --- | --- |
| 다시 짓기가 되는 navmesh는 tile과 함께 tile cache layer를 레벨 데이터에 담는다 | `NS/Private/NavMesh/RecastNavMesh.cpp:3215`, `:3679`(`CopyDataAndCacheData`) |
| modifier만 바뀌었고 layer가 있으면 형상을 모으지 않고 layer에서 다시 짓는다. 링크 생성(`bGenerateLinks`)을 켰으면 형상부터 짓는다 | `NS/Private/NavMesh/RecastNavMeshGenerator.cpp:1837–1852` |
| 게임 World의 octree는 `Dynamic`이거나 첫 빌드가 필요한 nav data가 있을 때만 형상을 담는다 | `NS/Private/NavigationSystem.cpp:5357–5376`(`DoesAnyNavDataRequireGeometryStorage`) |
| 활성 tile이 꺼지면 layer도 버린다 | `RecastNavMeshGenerator.cpp:6254`(`RemoveTileLayers`) |
| Detour tile이 있는 좌표의 layer만 저장한다 | `NS/Private/NavMesh/RecastNavMeshDataChunk.cpp:540` |

셋째 줄 때문에 `DynamicModifiersOnly`만 있는 UE 게임 World에는 다시 지을 형상이 없다. layer가 없는 tile에 modifier가 닿으면 형상부터 짓는 갈래를 타지만 지을 형상이 비어 있다. 코드를 읽은 것이고 돌려 보지는 않았다.

UE의 layer는 DetourTileCache 형식이고 다각형화도 tile cache builder가 한다. Rocks는 그 builder를 들이지 않는다(ND6). 정적 tile과 동적 tile의 다각형화가 같아야 하고, upstream builder에는 detail mesh가 없기 때문이다.

## 14.3 무엇을 저장하나

`BuildTile`(`NavMeshBuilder.cpp`)의 순서는 rasterize, 거르기, compact heightfield, 침식, **modifier 칠하기**, 분할, 윤곽, 다각형, detail mesh다. modifier는 침식 바로 뒤에 처음 쓰인다. 침식이 끝난 compact heightfield를 저장하면, 거기서부터는 처음 지을 때와 같은 코드가 같은 입력으로 돈다. 그래서 ND6의 두 이유가 그대로 지켜진다.

**tile 표면**은 그 상태에서 다시 셈할 수 있는 것을 뺀 값이다.

| 값 | 담는 법 |
| --- | --- |
| cell마다 span 수 | byte 하나. Recast의 `count`가 8 bit다. 한 cell에 256개 이상이면 담지 않는다(cell의 합이 전체 span 수와 다르면 어느 cell이 넘친 것이다) |
| span의 바닥 `y` | 앞 cell의 같은 차례 span과의 차이. 아래 byte와 위 byte를 따로 모은다 |
| span 위 빈 높이 `h` | byte 하나. Recast가 8 bit로 자른 값이다 |
| 걸을 수 있는지 | bit 하나. 침식 뒤의 area는 `RC_NULL_AREA`나 `RC_WALKABLE_AREA`뿐이다 |

이웃 연결(`con`)은 `rcBuildCompactHeightfield`의 뒤 절반과 같은 식으로 다시 셈한다. 크기, `cs`, `ch`, `walkableHeight`, `walkableClimb`는 agent 설정이라 데이터에 이미 있거나 지문이 지킨다. tile마다 Compression 모듈의 Zstd(기본 수준)로 누른다. 실행 중에도 누른 채로 쥔다.

**잰 값.** Recast 1.6.0 소스로 만든 프로브(`gameplay-tools/probe.cpp`)다. 기본 agent와 기본 생성 설정(cell 19 cm, tile 988 cm)이고, 장면마다 tile 256개다. 시간은 같은 실행에서 두 길을 번갈아 셋씩 재어 짧은 것의 평균이다. 다른 빌드가 도는 중에 쟀으므로 비율만 본다.

| 장면 | 삼각형/tile | Detour tile | 표면(누름) | 가장 큰 표면 | 표면에서 / 형상부터 |
| --- | --- | --- | --- | --- | --- |
| 평지와 상자 | 23 | 1.3 KB | 0.20 KB | 0.48 KB | 53% |
| 언덕 | 325 | 0.5 KB | 0.77 KB | 0.83 KB | 51% |
| 언덕과 나무 | 2,316 | 5.2 KB | 1.23 KB | 1.49 KB | 49% |
| 언덕과 촘촘한 바위 | 8,895 | 5.9 KB | 1.73 KB | 2.18 KB | 20% |
| 3층 건물 | 303 | 9.1 KB | 0.48 KB | 0.65 KB | 43% |

- **결과가 같다.** tile마다 modifier 없음, 흩어진 것, 다섯 겹친 것, tile 경계에 걸친 것의 네 경우를 두 길로 지었다. 5,120번 모두 Detour byte가 같았다. 구멍으로 통째로 비는 tile은 이 장면들에 없었으므로 시험에서 본다.
- **시간**에는 형상을 World에서 모으는 시간과 표면을 푸는 시간(Zstd)이 들어 있지 않다.
- **레벨 하나.** 1 km²는 tile 약 10,200개다. 표면은 2 MB(평지)에서 18 MB(촘촘한 바위)이고, 쿠킹한 navigation 데이터에 그만큼 더해진다. 누른 Detour tile이 나무 장면에서 약 9 MB이므로 그 데이터는 2–2.5배가 된다. agent마다 따로다.
- **실행 메모리.** 붙은 tile마다 표면을 쥔다. 붙은 Detour tile(푼 채로 1–9 KB)에 0.2–1.7 KB가 더해진다. 대신 고정 형상(World 삼각형 전체)이 사라진다.

## 14.4 데이터 형식

`NavLevelDataVersion`을 3으로 올리고, 쓰기는 늘 3이다. **판 2도 읽는다.** agent 항목과 tile의 형식이 같으므로 `hasSurfaces`가 거짓이고 표면 길이가 0인 데이터로 다루면 된다. `OpenFrame`이 판을 `ReadAgent`에 넘기고, 판 2에서는 새 두 값을 읽지 않는다. 그래서 `Static`으로 도는 맵은 다시 짓지 않아도 된다. 판 1과 그 밖의 판은 지금처럼 `Unsupported`다.

- agent 항목에 표면을 담았는지(`hasSurfaces`)를 둔다. 표면이 하나도 없는 것과 담지 않은 것을 가른다.
- tile 항목에 표면 byte를 둔다. 없으면 길이가 0이다.
- **tile 없는 표면.** 저장할 때 modifier가 통째로 비운 좌표는 Detour tile이 없지만 표면은 있다. 실행 중에 그 modifier가 사라지면 tile이 생겨야 한다. 그래서 tile 길이가 0이고 표면만 있는 항목을 허용한다.
- **담지 않는 표면.** compact heightfield는 tile 바깥 가장자리(`borderSize`)까지 덮는다. 가장자리를 뺀 안쪽에 걸을 수 있는 span이 없으면 어떤 modifier에서도 tile이 생기지 않으므로 담지 않는다. 이 거르기가 없으면 옆 tile의 바닥이 걸친 좌표마다 쓸모없는 항목이 생긴다.
- 셀 나누기(8.3절)는 표면을 tile과 같은 셀에 싣는다. 표면만 있는 좌표도 주 데이터의 좌표 목록에 든다. 셀이 올라오기 전에는 미상주로 보인다. 막힌 것인지 올라오지 않은 것인지 그때는 알 수 없으므로 맞는 답이다.
- 재배치(원점이 다른 navmesh에 붙이기)는 표면 byte를 고치지 않고, 표면과 함께 쥐는 높이 바닥과 천장만 옮긴다. navmesh의 높이 범위는 붙은 레벨의 합이라 대신 쓸 수 없다. 셀은 셀 데이터에 있는 값을 쓴다. 옮긴 값은 float이므로 다시 지은 tile은 옮기지 않은 것과 반올림만큼 다를 수 있다.

tile 길이가 0일 수 없다고 보는 자리를 함께 고친다. 그대로 두면 데이터를 버리거나 header를 범위 밖에서 읽는다.

| 자리 | 고칠 것 |
| --- | --- |
| `ValidTile`(`NavLevelData.cpp`) | 표면이 있으면 길이 0을 받는다 |
| `TileWorldBox`(`NavLevelDataSplit.cpp`) | header 대신 agent의 `minHeight`·`maxHeight`로 높이를 정한다 |
| `NavMeshBuilder::LevelTile` | 빈 tile은 좌표만 옮긴다 |
| 셀의 `MatchesKind` | 표면만 있는 항목도 셀의 항목이다 |
| `GrowForLevelTiles` | 빈 tile은 자리로 세지 않는다. 나중에 tile이 생기면 `CommitRebuiltTiles`가 자리를 키운다 |

**읽기 검사.** 표면은 믿지 않는 byte다. 누른 길이와 푼 길이의 상한은 붙일 때 본다. 내용은 풀 때 본다: span 수의 합, 한 cell의 span이 아래에서 위로 겹치지 않음, 높이가 `RC_SPAN_MAX_HEIGHT` 안. 어긋나면 그 좌표는 다시 짓지 않고 지금 tile을 두며, Warning을 레벨마다 한 번 남긴다.

**누가 담나.** 그 맵이 게임에서 `DynamicModifiersOnly`로 도는 경우만 담는다. 셋이 모두 맞아야 한다.

- 프로젝트 설정의 `runtimeGeneration`이 `DynamicModifiersOnly`다. 편집 World는 자기 값(`projectGeneration_`)을 `Dynamic`으로 두므로 설정에서 직접 읽는다.
- 그 World의 맵 설정이 `strictlyStatic`이 아니다. 서브레벨만 열어 저장하면 실제로 쓸 맵의 값을 알 수 없으므로, 연 World의 값으로 정한다.
- 활성 tile 모드가 아니다. 그 모드는 데이터를 붙이지 않는다.

`runtimeGeneration`을 나중에 바꾸면 이미 저장한 데이터에는 표면이 없다. 이때는 14.5절의 "표면이 없는 데이터"를 따른다.

**짓는 때.** 표면은 tile과 같은 짓기에서 나온다. 담는 맵을 연 편집 World는 tile을 지을 때 표면도 만들어 navmesh와 함께 쥔다. UE 편집기도 layer를 navmesh에 쥔다. 저장할 때 따로 만들지 않는 까닭은 셋이다.

- tile과 표면이 늘 같은 형상에서 나온다. 저장할 때 만들면, 아직 다시 짓지 않은 tile은 옛 형상인데 표면은 새 형상일 수 있다.
- `ExportLevelData`는 Tryout을 시작할 때와 사본을 저장할 때도 불린다. 그때마다 레벨 전체를 다시 짓지 않는다.
- 뺄 Actor가 있는 저장(8.8절)은 그 좌표만 다시 짓는데, 그 짓기도 표면을 함께 만든다.

드는 것은 tile마다 표면을 누르는 시간과 14.3절의 메모리다.

편집 World가 저장본으로 navmesh를 되살릴 때(15.4절)는 저장본의 표면도 navmesh에 넣는다(`AdoptLevelSurfaces`). 그래야 일부만 다시 지은 레벨을 저장해도 나머지 좌표의 표면이 남는다.

**표면 없이 지은 navmesh.** 판 2의 저장본을 열었거나, 지은 뒤에 맵의 `strictlyStatic`을 끈 경우다. 저장은 막지 않고 표면 없는 데이터로 쓴다. 대신 `BuildStatus`가 `StoredOutdated`를 세우고, 전체 짓기가 끝나면 풀린다. 저장본에는 `navigationOutdated`가 적히므로 쿠킹도 알린다. 저장할 때 레벨 전체를 지어 담는 처음 안은 버렸다(ND131). 전체 짓기는 사용자가 시키는 일이고(15장), 저장과 Tryout 시작이 큰 레벨에서 그때마다 멈추기 때문이다.

## 14.5 실행

**짓기 나누기.** `BuildTile`을 둘로 나눈다. 앞은 형상에서 tile 표면까지, 뒤는 tile 표면에서 Detour tile까지다. 처음 짓기는 둘을 이어 부른다. 앞 절반이 만든 compact heightfield를 그대로 뒤에 넘기므로 `Static`과 `Dynamic`에 드는 비용은 그대로다.

코드에서는 `NavMeshBuilder::Build`의 `keepSurfaces`가 표면을 만들어 쥘지를 정하고, 그 값은 빌드 계획에 남아 tile 다시 짓기, 문맥 사본, 일부 좌표 빌드(`BuildSubset`)가 따른다. 표면에서 짓는 것은 `BuildTileFromSurface`, 쥔 표면을 묻는 것은 `TileSurface`다. commit은 형상에서 지은 tile만 쥔 표면을 바꾼다. 표면이나 레벨 데이터에서 온 tile은 아래에 있는 형상 표면을 건드리지 않는다.

**다시 짓기.** `DynamicModifiersOnly`의 좌표는 이렇게 다시 짓는다.

| 좌표 | 하는 일 |
| --- | --- |
| 표면이 있다 | 표면을 풀어 지금 modifier와 링크로 뒤 절반을 돈다. 형상은 모으지 않는다 |
| 표면이 없다 | 지금 tile을 그대로 두고 대기에서 뺀다 |
| 활성 tile 모드에서 켜진 좌표 | 형상을 모아 앞 절반부터 짓고 표면을 쥔다 |

표면이 없는 까닭은 여럿이다. 걸을 바닥이 없거나, 담지 않은 데이터이거나, 손상됐거나, tile 상한 때문에 버렸다. 어느 쪽이든 빈 tile을 commit하면 멀쩡한 tile이 사라질 수 있으므로 한 규칙으로 둔다. 전체 다시 짓기 요청이 경계 안의 모든 좌표를 대기에 넣을 때도 같다.

지금 `SubmitTileJobs`와 `BuildTile`은 형상이 없으면 바로 빈 tile을 낸다. 두 판정은 앞 절반의 몫으로 옮긴다. job은 표면을 공유 소유로 쥔다. job이 도는 동안 셀을 떼면 쌓기의 항목이 사라지기 때문이다.

**표면의 주인.** 표면은 바뀌지 않는 값(누른 byte와 옮긴 높이 바닥·천장)이고 공유 소유다.

| 표면 | 두는 곳 |
| --- | --- |
| 데이터로 붙인 것 | 좌표 쌓기의 항목(`NavTileLayer`) |
| 형상으로 지은 것 | navmesh 상태(`NavMesh::State`)의 좌표 테이블 |

형상 쪽을 navmesh 상태에 두면 agent 끄기, 전체 다시 짓기, 다시 짓기에 실패해 옛 navmesh를 두는 경우에 표면이 늘 자기 navmesh를 따라간다. `CommitTiles`가 tile과 표면을 함께 넣는다. tile이 비어도 표면은 남긴다.

데이터에 표면이 있으면 World가 `Static`이어도 쥔다. `Static` 맵에서 `DynamicModifiersOnly` 맵으로 바뀔 때 남는 서브레벨은 붙은 tile을 그대로 쓰고(12.5절), 그때는 다시 읽을 byte가 없다.

**쌓기와 빈 tile.** 여러 레벨이 같은 좌표를 덮으면 **tile이 비지 않은 맨 위 항목**이 보인다.

- 붙일 때 새 항목의 tile이 비어 있으면 쌓기에만 넣고 지금 tile을 떼지 않는다. 아래 레벨의 바닥이 그대로 보인다. `Static`에서도 같다.
- 쌓기의 항목은 저마다 보이는지(`NavTileLayer::shown`)를 쥔다. 보이는 항목의 tile은 navmesh에 있다. `TileTopOwnedBy`는 맨 위가 아니라 보이는 항목의 레벨을 본다. 가려지지 않은 레벨의 편입 통지가 그 좌표를 다시 짓게 해야 하기 때문이다.
- 다시 지을 때는 위 항목부터 뒤 절반을 돌려 처음으로 비지 않은 결과를 쓴다. 표면 없이 tile만 있는 항목에 닿으면 그 tile을 쓴다. 모두 비면 빈 tile을 commit한다.
- 보이는 항목을 떼면 같은 규칙으로 다음 항목을 찾는다. 비지 않은 것이 없으면 tile을 떼어 내고 그 좌표를 대기에 넣는다.

마지막 규칙은 NV14와 상관없이 필요하다. NV14-0 앞의 코드는 실행 중에 통째로 비운 좌표에 레벨을 얹었다 내리면, 아래 항목이 빈 `NavTileData`라 commit이 거부됐다. 쌓기가 지워지고 Warning이 나며 다시 짓지도 않았다. NV14를 기다리지 않고 먼저 고쳤다(NV14-0).

**형상으로 지은 World.** 빌드가 표면을 함께 만든다. 나중에 읽힌 형상이나 실행 중에 만든 형상은 들어가지 않는다. 지금과 같다.

**활성 tile 모드.** 켜진 좌표를 그때의 형상으로 지으므로, 이 모드에서는 색인이 형상 요소도 따라가야 한다. 지금은 갱신 방식 하나(`AcceptsKind`)가 색인이 따라가는 종류와 tile을 다시 짓게 하는 종류를 함께 정한다. 둘로 나눈다.

| 형상의 바뀜 | 색인 | tile |
| --- | --- | --- |
| 없던 형상이 처음 들어옴(새 컴포넌트, 비어 있던 컴포넌트의 메시가 읽힘, 인스턴스 메시의 첫 형상) | 넣는다 | 닿은 켜진 좌표를 형상부터 다시 짓는다 |
| 움직임, 모양 바뀜, 인스턴스 바뀜, 사라짐 | 고친다 | 다시 짓지 않는다. 다음에 켜질 때 반영된다 |

첫 줄이 없으면 시작 지점 둘레처럼 메시보다 먼저 켜진 좌표에 14.1절의 문제가 남는다. 둘째 줄은 `DynamicModifiersOnly`의 뜻(형상 바뀜을 따르지 않음) 그대로다. tile을 버리면 표면도 버린다.

**표면이 없는 데이터.** `DynamicModifiersOnly` World가 표면 없는 데이터(판 2와, 담지 않은 판 3)를 만나면 tile은 붙이고 Warning을 레벨마다 한 번 남긴다. Warning에는 레벨, agent, 실행 중 modifier를 따르지 않는다는 것, 할 일을 적는다: `rebuild the navigation data of the level (RocksStrata <project> --run=build-navigation --level=<path>) and save it`. 그 tile은 실행 중 modifier를 따르지 않는다. World 형상으로 대신 짓지 않는다. 그 길이 14.1절의 문제다. 쿠킹도 같은 Warning을 낸다.

**agent 켜기**(12.7절).

- 데이터에 있던 agent는 붙인 데이터의 표면으로 다시 짓는다.
- 형상으로 지은 World에서 켠 agent는 그때의 World 형상으로 짓고 표면을 쥔다. 지금은 고정한 형상이 있으면 그것을 쓰므로 계속 켜져 있던 agent와 바닥이 같다. 앞으로는 그 사이에 바뀐 형상만큼 다를 수 있다.
- 데이터만 쓰는 World에서 데이터에 없던 agent는 지금처럼 navmesh가 없다.

**채우기를 막는 volume**(11.3절 `maskFillCollisionUnderneath`). rasterize 단계의 값이라 표면에 이미 반영됐다. `DynamicModifiersOnly`에서 실행 중에 바꾸면 tile에 반영되지 않는다. 형상의 바뀜을 따르지 않는 것과 같은 규칙이라 로그는 남기지 않는다. UE도 layer에서 다시 지을 때 이 값을 보지 않는다.

**실패.** 표면을 풀 메모리가 없으면 그 좌표를 대기에 남겨 다음 Tick에 다시 한다. 표면이 손상됐으면 그 항목에서 표면만 버리고 레벨마다 한 번 Warning을 남긴 뒤 좌표를 다시 대기에 넣는다. 다음에는 표면 없는 항목의 규칙을 따르므로 저장한 tile이 남는다.

**코드.** 다시 지을 좌표마다 쌓기의 표면을 위에서부터 `NavTileLayers`에 모은다(`ListTileLayers`). 짓기는 동기와 job이 같은 `BuildTopLayer`를 쓰고, 처음으로 비지 않은 결과와 그 항목 번호를 낸다. `CommitLayerTiles`가 보이는 항목을 바꾸며 tile을 넣는다. 에디터 World는 늘 `Dynamic`이라 이 길을 쓰지 않는다.

**달라지는 동작.** 지금과 비교해 셋이 더 바뀐다.

- 저장할 때 형상이던 컴포넌트를 실행 중에 장애물로 바꾸면, 지금은 다시 지은 tile에서 형상이 빠진다. 앞으로는 표면에 남고 그 위에 장애물 modifier를 칠한다.
- navigation 데이터가 없는 레벨의 형상은 데이터를 쓰는 World의 tile에 들어가지 않는다. 지금은 고정할 때 올라와 있으면 다시 지은 tile에만 들어가 저장한 tile과 어긋났다.
- 같은 좌표를 덮는 두 레벨은 다시 지어도 위 레벨의 바닥만 보인다. 지금은 다시 지은 tile에 두 형상이 섞인다.

## 14.6 지우는 것과 남는 것

지운다.

- 형상 고정 상태: `frozenIndex`, `frozenGeometry`, `frozenRanges`, `frozenByLevel`, 버린 수 셋, `geometryPending`, `freezeRetrying_`, `geometryFreezeCount_`, `NavDebugCollection::frozenRevision`, `NavPendingInstances`의 `freezes`·`frozenOrigin`, `Frozen…Count` API.
- 형상 고정 함수: `FreezeWorldGeometry`, `FreezeElement`, `FreezeAdoptedElement`, `DropFrozenLevel`, `CompactFrozenGeometry`, `ProcessPendingInstances`의 `frozenOnly`, `FreezesOnNotice`, `PushAwaitingFreeze`, `PushFrozenElement`, `PushFrozenDirty`, `WarnNotFrozen`, `AppendFrozenSurface`, `NavCollectedRange::FrozenRange`.
- 고정 형상을 보는 갈래: `CollectAgentGeometry`, `FillIndex`, `DropIndex`, `DropFollowedElements`.
- 고정 형상의 레벨 소속과 compaction(5.5절).
- 규칙 6(8.7.2절)과 `NavDirtyFrozen`. 옆 셀이 없어도 표면에는 그 셀의 형상이 들어 있다.
- 인스턴스 메시를 `OnLevelAdopted`에서 고정하는 일(13.3절). 활성 tile 모드가 아니면 `DynamicModifiersOnly`는 인스턴스 메시의 바뀜을 쌓지 않는다.
- 차이 26. UE처럼 중간 결과를 함께 저장한다.

바꾼다.

- **입력 형상 표시**(9.6절 ND80). `DynamicModifiersOnly` World는 고정 형상을 그렸다. 앞으로는 표면의 걸을 수 있는 span을 그린다. 다시 지을 때 쓰는 입력이 그것이기 때문이다.
- `DropTilesLeftOutside`와 `TileLive`의 마지막 경계 갈래는 데이터만 있는 navmesh에서 할 일이 없어진다. NV14c에서 시험으로 확인하고 지운다. `LeavesGeometryOut`은 `IsStoredLevel`이 쓰므로 남긴다.

고칠 문서: 2장의 형상 고정, 4장의 ND 표, 5.5절과 차이 26, 8.7.2절 규칙 6과 8.7.3절 표, 8장의 시험, 9.6절, 11.3절, 13.3절.

남긴다.

- 편입 창과 통지의 출처(5.5절, 8.7.2절 규칙 1–5·7–9). 저장한 modifier와 실행 중 바뀐 modifier를 가르는 일은 그대로 필요하다.
- 바뀐 좌표(ND68). 까닭이 하나로 준다. 형상 때문이 아니라, 파괴한 문처럼 실행 중에 바뀐 modifier가 셀을 다시 올렸을 때 되살아나지 않게 하는 것이다. 차이 60의 설명을 이에 맞춘다.
- 좌표 쌓기, 미상주 좌표, 자리 키우기.

남는 한계: 옆 셀이 내려가 있으면 그 셀의 **modifier**는 다시 지은 tile에 없다. 셀이 올라오면 규칙 2가 바뀐 좌표를 다시 짓는다. 지금과 같다.

식생(FL1e)은 따로 할 일이 없다. 저장할 때 편집 World에 식생의 인스턴스 메시가 있으면 표면에 들어가고, 게임에서 언제 만들어지든 상관없다.

## 14.7 시험

- **재현**(`NavLateGeometryTests.cpp`): 고정한 뒤 편입한 레벨의 메시가 편입이 끝나고 읽힘, 메시를 읽기 전에 tile을 다시 지음. 지금 코드에서 실패해야 한다.
- **같은 결과**: 표면에서 지은 tile과 형상부터 지은 tile의 byte가 같다. modifier 없음, 하나, 겹친 여럿, tile 경계에 걸침, 통째로 비움, agent 높이를 쓰는 것, 바꾸기(`replaceArea`), 링크가 있는 tile. heightfield, 인스턴스 메시, 아래 채우기, 여러 층, 분할 방식 셋.
- **형식**: 왕복, 두 번 쓴 byte가 같음, 표면만 있는 좌표, 바닥이 가장자리에만 있는 좌표가 담기지 않음, 모든 byte 변이에서 Fatal 없음, 푼 길이를 속인 표면, 판 2를 표면 없는 데이터로 읽음(다시 쓰면 판 3), 판 1 `Unsupported`, 셀로 나누고 합친 결과가 같음(표면만 있는 좌표 포함).
- **재배치**: 원점이 다른 navmesh에 붙인 뒤 다시 짓기(허용 오차로 견줌), 원점은 같고 높이 바닥이 다른 두 레벨, 바닥이 다른 셀.
- **쌓기**: 위 레벨이 표면만 있는 좌표에서 아래 바닥이 보임(`Static`과 `DynamicModifiersOnly`), 위 레벨의 modifier를 치우면 위 바닥이 나옴, 아래 tile이 빈 채 위 레벨을 뗀 뒤 modifier를 치움, 형상 World에 데이터 레벨을 붙였다 뗀 뒤 형상 표면으로 짓기.
- **실행**: 다시 짓는 동안 형상을 한 번도 모으지 않음(수집 횟수), 통째로 비운 modifier를 치우면 tile이 생김, 옆 셀이 없는 채 다시 지어도 그 셀의 형상이 남음, 표면 없는 데이터의 Warning 한 번, 손상된 표면, 할당 실패 뒤 다시 하기, 셀을 떼는 동안 도는 job, 전체 다시 짓기를 요청해도 표면 없는 좌표의 tile이 남음, 표면만 있는 좌표의 미상주 질의와 `IsDataReadyAround`.
- **방식과 agent**: `Static` 맵에서 `DynamicModifiersOnly` 맵으로 바꿀 때 남은 서브레벨, 실행 중에 켠 agent, 껐다 켠 agent, 다시 짓기에 실패해 옛 navmesh를 둔 agent.
- **활성 tile 모드**: 껐다 켠 좌표, 켜진 뒤에 읽힌 메시, 움직인 메시가 새 자리에서 켜진 좌표에 보임, 인스턴스를 바꿔도 다시 짓지 않음.
- **저장**: `Static` 맵과 활성 tile 맵의 데이터에는 표면이 없음, 뺄 Actor가 있는 저장, 대기 tile이 남은 저장과 Tryout에서 저장한 tile과 표면이 같은 형상임, 설정을 바꾼 뒤의 저장, 편집 World의 navmesh가 바뀌지 않음.
- **디버그 표시**: 표면의 span 그리기.
- **재기**: 14.3절의 크기를 엔진 코드로 다시 재고, 다시 짓는 시간(표면 풀기 포함), 편집 World의 짓기에 더해진 시간과 메모리를 적는다.

지금 있는 고정 형상 시험(`NavLevelAttachTests`, `NavInstancedMesh*Tests`의 `Frozen…Count` 단언)은 결과를 보는 단언만 남기고 고친다.

## 14.8 단계

| 단계 | 내용 | 선행 |
| --- | --- | --- |
| NV14-0 | 빈 아래 항목을 떼는 결함(14.5절 "쌓기와 빈 tile"). 지금 코드의 고침이라 따로 push할 수 있다. 코드와 시험(`NavLevelRestoreTests.cpp`)을 썼고 빌드 전이다 | 없음 |
| NV14a | 재현 시험, `BuildTile` 나누기, 표면 담기와 풀기, byte 비교 시험. 코드와 시험을 썼다(빌드 전) | NV13이 트렁크에 듦 |
| NV14b | 데이터 형식 판 3, 셀 나누기, `ExportLevelData`, 저장본 되살리기. 코드와 시험을 썼다(빌드 전). 쿠킹 Warning은 NV14c에서 실행 Warning과 함께 넣는다 | NV14a |
| NV14c | 실행 중 다시 짓기, 활성 tile 모드, 형상 고정 지우기, 실행과 쿠킹 Warning, 5·8·13장 고치기. 코드와 시험을 썼다(빌드 전) | NV14b |
| NV14d | 재기 | NV14c |
| NV14e | 한꺼번에 다시 짓는 명령(14.12절) | NV14b, NV15a |

셋(a–c)은 한 묶음으로 push한다. 형식만 바뀌면 맵을 두 번 다시 쿠킹하게 된다.

**다시 만들 것**: navigation 데이터가 있고 게임에서 `DynamicModifiersOnly`로 도는 레벨은 navmesh를 다시 짓고 저장한 뒤 쿠킹해야 한다. 저장만으로는 표면이 생기지 않는다. navmesh를 짓지 않은 세션의 저장은 옛 byte를 그대로 옮긴다. `Static` 레벨은 판 2 그대로 쓴다. 2027-01-01에 세어 보니 저장소의 레벨 여섯(`TestContent` 다섯, `TestContentSponza` 하나)에는 navigation 데이터가 하나도 없다. 저장소 밖 프로젝트는 세지 않았다.

## 14.9 결정

| ID | 항목 | 권장 | 이유 |
| --- | --- | --- | --- |
| ND112 | 다시 지을 입력 | tile마다 저장한 표면 | World에 그때 무엇이 있는지에 기대지 않는다. UE도 layer를 저장한다 |
| ND113 | 저장할 단계 | 침식이 끝난 compact heightfield | modifier 바로 앞이다. 뒤의 코드가 같아 결과가 byte까지 같고 ND6을 지킨다 |
| ND114 | 이웃 연결 | 저장하지 않고 다시 셈한다 | 나머지 값에서 정해지고, 저장하면 span마다 3 byte가 는다 |
| ND115 | 담는 맵 | 게임에서 `DynamicModifiersOnly`로 도는 맵만. 활성 tile 모드는 뺀다 | 나머지는 저장한 표면을 쓰지 않는다 |
| ND116 | 표면 없는 데이터 | tile은 붙이고, 다시 짓지 않고 알린다 | 형상으로 대신 지으면 늦게 온 형상이 조용히 빠진다 |
| ND117 | 편집 World | 담는 맵이면 tile을 지을 때 표면도 만들어 쥔다 | tile과 표면이 늘 같은 형상이고, Tryout과 저장이 레벨을 다시 짓지 않는다. UE 편집기도 쥔다 |
| ND118 | 겹친 레벨 | tile이 비지 않은 맨 위 항목이 보인다 | 위 레벨이 비운 좌표 때문에 아래 레벨의 바닥에 구멍이 나지 않는다 |
| ND119 | 표면 없는 좌표 | 지금 tile을 두고 대기에서 뺀다 | 표면이 없는 까닭을 가릴 수 없고, 빈 tile은 되돌릴 수 없다 |
| ND120 | 활성 tile 모드의 형상 | 색인은 모두 따라가고, 처음 들어온 형상만 켜진 tile을 다시 짓는다 | 늦게 읽힌 메시가 빠지지 않고, 움직임은 `DynamicModifiersOnly`의 뜻대로 따르지 않는다 |
| ND131 | 표면 없이 지은 navmesh의 저장 | 표면 없이 쓰고 낡은 것으로 표시한다. 전체 짓기는 사용자가 시킨다 | 저장과 Tryout 시작이 레벨을 통째로 짓느라 멈추지 않는다. 저장본을 되살리는 NV15와 같은 규칙이다 |
| ND132 | `build-navigation`의 자리와 장면 | `LevelEditor` 모듈, `needsScene` | 메시를 읽는 `AssetManager`가 장면 연결에 있다. 셸(`EditorFramework`)은 정적 메시 컴포넌트를 모르고, 편집기 코드는 Navigation 모듈에 의존하지 않는다 |

## 14.10 UE와 다른 점(13.6절에서 이어짐)

- 102. 저장하는 중간 결과가 tile cache layer가 아니라 compact heightfield 하나다. layer마다 나누지 않으므로 modifier가 한 층만 건드려도 tile의 모든 층을 다시 짓는다. 다각형화는 정적 tile과 같다.
- 103. 표면이 없는 tile은 실행 중 다시 짓지 않고 지금 것을 둔다(ND116·ND119). UE는 형상부터 짓는 갈래를 타는데, `DynamicModifiersOnly` 게임 World의 octree에는 형상이 없다.
- 104. tile 없이 표면만 있는 좌표도 저장한다. UE는 Detour tile이 있는 좌표의 layer만 저장하므로, 저장할 때 통째로 막혀 있던 tile은 실행 중에 막은 것을 치워도 돌아오지 않는다.
- 105. 활성 tile 모드의 `DynamicModifiersOnly`는 형상을 색인에 두고, 켜진 좌표를 그 형상으로 짓는다. UE는 이 모드에서 게임 World에 형상을 두지 않는다.

## 14.11 교차 검증

| 회차 | 지적 | 처리 |
| --- | --- | --- |
| 1 | 22건(높음 2, 중간~높음 6, 중간 6, 중간~낮음 6, 낮음 2) | 모두 반영했다. 저장할 단계와 형식의 뼈대는 그대로다. 크게 바뀐 것은 표면을 만드는 때(ND117), 겹친 레벨의 규칙(ND118), 활성 tile 모드(ND120), UE 서술 둘(14.2절, 차이 103)이다. 지금 코드의 결함 하나(NV14-0)도 여기서 나왔다 |

## 14.12 한꺼번에 다시 짓는 명령(NV14e)

셸 명령 틀([Strata 55장](../RocksStrata/55-ShellCommandlets.ko.md))에 `build-navigation`을 더한다. 레벨을 열고 저장하는 함수(`OpenCommandletLevel`, `SaveCommandletLevel`)는 이미 있고, navmesh를 짓는 명령은 없다.

- 쓰기: `RocksStrata <프로젝트> --run=build-navigation [--level=<경로>]… [--check]`. `--level`이 없으면 프로젝트의 모든 레벨이다. 프로젝트 플러그인의 레벨도 넣고, 엔진과 엔진 플러그인의 레벨은 뺀다.
- 레벨마다 열고, 메시가 모두 올 때까지 편집 World와 에셋을 진행한 뒤 navmesh를 짓고 저장한다. 기다리지 않으면 메시가 빠진 navmesh를 저장한다. 에셋 읽기가 10분 동안 나아가지 않으면 그 레벨은 실패다.
- 경계 volume도 저장한 navigation 데이터도 없는 레벨과 맵이 navigation을 끈 레벨은 건너뛰고 저장하지 않는다. 경계를 지웠는데 데이터가 남은 레벨은 지어서 그 데이터를 지운다.
- navmesh에 형상을 내야 하는 정적 메시 컴포넌트가 메시를 읽지 못했으면 그 레벨은 저장하지 않고 실패로 센다. 소리나 머티리얼을 읽지 못한 것은 보지 않는다.
- 다 짓지 못했거나 저장본이 낡은 것으로 적혔어도 실패다. 나머지 레벨은 계속한다. 하나라도 실패하면 종료 코드가 1이고, 인자가 틀리면 2다.
- `--check`는 저장하지 않고 다시 지어야 할 레벨(지은 적 없음, 판이 옛것, 설정 지문이 다름, 필요한 표면이 없음)을 적는다. 있으면 1이다. 저장한 데이터의 표시만 보므로 메시를 기다리지 않는다. 레벨을 고치지 않고 메시 에셋만 바꾼 것은 찾지 못한다.

명령은 `LevelEditor` 모듈에 두고(ND132) `World`의 `NavigationSystem`만 부른다. 짓기는 15.3절의 `RequestBuild`와 `FinishBuild`로 하므로 가상 함수를 더하지 않는다. `AssetManager`는 장면이 있는 명령에만 있어 `needsScene`으로 등록한다([Strata 55.3.1절](../RocksStrata/55-ShellCommandlets.ko.md)). UE는 `ResavePackages -BuildNavigationData`와 World Partition의 `WorldPartitionNavigationDataBuilder`로 같은 일을 한다.

**먼저 있어야 할 것(NV15).** 이 명령을 설계하다가 Strata에서 navmesh를 지을 길이 없는 것을 알았다. `NavigationWorldSubsystem`은 `TickInEditor`가 거짓이라 편집 World에서 갱신되지 않고, 처음 짓기인 `Rebuild()`를 부르는 에디터 코드도 없다. 그래서 Strata로 저장한 레벨에는 navigation 데이터가 들어갈 수 없다. 2장이 "Strata 연결 때 확인"으로 남긴 자리다. NV15가 이것을 풀고, 이 명령은 그 첫 단계(NV15a)를 쓴다.
