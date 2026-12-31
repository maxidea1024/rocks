# 14. 저장한 tile 표면에서 다시 짓기(NV14)

[내비게이션 상세 설계](README.ko.md)의 14장이다. `DynamicModifiersOnly`에서 tile을 다시 지을 때 World의 형상을 모으지 않고, tile마다 저장해 둔 중간 결과(tile 표면)에서 이어 짓는다. 5.5절의 형상 고정과 8.7.2절의 규칙 6을 대신한다. 경로 약어는 README와 같다.

상태: 설계, 교차 검증 전. 크기와 시간은 저장소 밖 프로브로 쟀고(14.3절) 엔진 코드로는 아직 재지 않았다. 구현은 NV13이 트렁크에 든 뒤다.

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
| modifier만 바뀌었고 layer가 있으면 형상을 모으지 않고 layer에서 다시 짓는다 | `NS/Private/NavMesh/RecastNavMeshGenerator.cpp:1837–1852` |
| layer가 없으면 형상을 모아 layer부터 만든다 | 같은 자리(`bRegenerateCompressedLayers`) |

UE의 layer는 DetourTileCache 형식이고 다각형화도 tile cache builder가 한다. Rocks는 그 builder를 들이지 않는다(ND6). 정적 tile과 동적 tile의 다각형화가 같아야 하고, upstream builder에는 detail mesh가 없기 때문이다.

## 14.3 무엇을 저장하나

`BuildTile`(`NavMeshBuilder.cpp`)의 순서는 rasterize, 거르기, compact heightfield, 침식, **modifier 칠하기**, 분할, 윤곽, 다각형, detail mesh다. modifier는 침식 바로 뒤에 처음 쓰인다. 침식이 끝난 compact heightfield를 저장하면, 거기서부터는 처음 지을 때와 같은 코드가 같은 입력으로 돈다. 그래서 ND6의 두 이유가 그대로 지켜진다.

**tile 표면**은 그 상태에서 다시 셈할 수 있는 것을 뺀 값이다.

| 값 | 담는 법 |
| --- | --- |
| cell마다 span 수 | byte 하나. Recast의 `count`가 8 bit다 |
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

`NavLevelDataVersion`을 3으로 올린다. 옛 데이터는 `Unsupported`이고, navmesh를 다시 지어 저장하고 쿠킹해야 한다.

- agent 항목에 표면이 있는지(`hasSurfaces`)를 둔다.
- tile 항목에 표면 byte를 둔다. 없으면 길이가 0이다.
- **tile 없는 표면.** 저장할 때 modifier가 통째로 비운 좌표는 Detour tile이 없지만 표면은 있다. 실행 중에 그 modifier가 사라지면 tile이 생겨야 한다. 그래서 tile 길이가 0이고 표면만 있는 항목을 허용한다. 걸을 수 있는 span이 하나도 없는 좌표는 담지 않는다.
- 셀 나누기(8.3절)는 표면을 tile과 같은 셀에 싣는다. 표면만 있는 좌표도 주 데이터의 좌표 목록에 든다.
- 재배치(원점이 다른 navmesh에 붙이기)는 표면을 고치지 않는다. 표면의 높이는 데이터를 지은 바닥(`minHeight`)에서 잰 값이고 tile 번호만 옮긴다. 다시 지을 때 그 바닥을 옮긴 값을 쓴다.

**읽기 검사.** 표면은 믿지 않는 byte다. 누른 길이와 푼 길이의 상한은 붙일 때 본다. 내용은 풀 때 본다: span 수의 합, 한 cell의 span이 아래에서 위로 겹치지 않음, 높이가 `RC_SPAN_MAX_HEIGHT` 안. 어긋나면 그 좌표는 다시 짓지 않고 지금 tile을 두며, Warning을 레벨마다 한 번 남긴다.

**누가 담나.** 그 맵이 게임에서 `DynamicModifiersOnly`로 도는 경우만 담는다. 프로젝트의 `runtimeGeneration`이 그 값이고 맵이 `strictlyStatic`이 아닐 때다. `Static` 맵의 데이터는 커지지 않는다.

**짓는 때.** 편집 World는 `Dynamic`이라 평소에는 표면을 쥐지 않는다. `ExportLevelData`가 담을 좌표의 표면을 그때 형상에서 worker로 만든다. 8.8절처럼 뺄 Actor가 있는 좌표는 그 Actor를 뺀 형상으로 만든다. 저장이 느려지는 만큼은 구현에서 재서 여기에 적는다.

## 14.5 실행

**짓기 나누기.** `BuildTile`을 둘로 나눈다. 앞은 형상에서 tile 표면까지, 뒤는 tile 표면에서 Detour tile까지다. 처음 짓기는 둘을 이어 부른다. 앞 절반이 만든 compact heightfield를 그대로 뒤에 넘기므로 `Static`과 `Dynamic`에 드는 비용은 그대로다.

**다시 짓기.** `DynamicModifiersOnly`의 좌표는 이렇게 다시 짓는다.

| 좌표 | 하는 일 |
| --- | --- |
| 표면이 있다 | 표면을 풀어 지금 modifier와 링크로 뒤 절반을 돈다. 형상은 모으지 않는다 |
| 붙은 데이터의 좌표인데 표면이 없다 | 걸을 바닥이 없는 좌표다. 짓지 않는다 |
| 활성 tile 모드(invoker)에서 처음 켜진 좌표 | 형상을 모아 앞 절반부터 짓고 표면을 쥔다 |

**표면의 주인.**

- 데이터로 붙인 tile: 표면은 좌표 쌓기의 항목(`NavTileLayer`)이 쥔다. 위 레벨을 떼면 아래 항목의 tile과 표면이 함께 돌아온다.
- 형상으로 지은 World: 빌드가 표면을 함께 만들어 쥔다. 나중에 읽힌 형상이나 실행 중에 만든 형상은 들어가지 않는다. 지금과 같다.
- 활성 tile 모드: tile을 버릴 때 표면도 버린다. 다시 켜지면 그때의 형상으로 짓는다. 이 모드만 형상 요소를 색인에 두고 따라가되 바뀜으로 tile을 다시 짓지는 않는다. 켤 때 고정하던 지금과 달라지는 자리이고 UE와 같다.

**표면이 없는 데이터.** `Static`으로 저장한 레벨을 `DynamicModifiersOnly` World가 만나면 tile은 붙이고 Warning을 레벨마다 한 번 남긴다. 그 tile은 실행 중 modifier를 따르지 않는다. World 형상으로 대신 짓지 않는다. 그 길이 14.1절의 문제다. 쿠킹도 같은 Warning을 낸다.

**agent 켜기**(12.7절). 데이터에 있던 agent는 붙인 데이터의 표면으로 다시 짓는다. 데이터에 없던 agent는 지금처럼 그때의 World 형상으로 짓고 표면을 쥔다.

**채우기를 막는 volume**(11.3절 `maskFillCollisionUnderneath`). rasterize 단계의 값이라 표면에 이미 반영됐다. `DynamicModifiersOnly`에서 실행 중에 바꾸면 tile에 반영되지 않는다. 처음 한 번 Info를 남긴다. UE도 layer에서 다시 지을 때 이 값을 보지 않는다.

**실패.** 표면을 풀 메모리가 없으면 그 좌표를 대기에 남겨 다음 Tick에 다시 한다.

## 14.6 지우는 것과 남는 것

지운다.

- 형상 고정 전체: `frozenIndex`, `frozenGeometry`, `frozenRanges`, `frozenByLevel`, 버린 수 셋, `geometryPending`, `FreezeWorldGeometry`, `FreezeElement`, `FreezeAdoptedElement`, `DropFrozenLevel`, `CompactFrozenGeometry`.
- 고정 형상의 레벨 소속과 compaction(5.5절).
- 규칙 6(8.7.2절)과 `NavDirtyFrozen`. 옆 셀이 없어도 표면에는 그 셀의 형상이 들어 있다.
- 인스턴스 메시를 `OnLevelAdopted`에서 고정하는 일(13.3절). `DynamicModifiersOnly`는 인스턴스 메시의 바뀜을 따라가지 않는다.
- 차이 26. UE처럼 중간 결과를 함께 저장한다.

남긴다.

- 편입 창과 통지의 출처(5.5절, 8.7.2절 규칙 1–5·7–9). 저장한 modifier와 실행 중 바뀐 modifier를 가르는 일은 그대로 필요하다.
- 바뀐 좌표(ND68). 까닭이 하나로 준다. 형상 때문이 아니라, 파괴한 문처럼 실행 중에 바뀐 modifier가 셀을 다시 올렸을 때 되살아나지 않게 하는 것이다. 차이 60의 설명을 이에 맞춘다.
- 좌표 쌓기, 미상주 좌표, 자리 키우기.

남는 한계: 옆 셀이 내려가 있으면 그 셀의 **modifier**는 다시 지은 tile에 없다. 셀이 올라오면 규칙 2가 바뀐 좌표를 다시 짓는다. 지금과 같다.

식생(FL1e)은 따로 할 일이 없다. 저장할 때 편집 World에 식생의 인스턴스 메시가 있으면 표면에 들어가고, 게임에서 언제 만들어지든 상관없다.

## 14.7 시험

- **재현**(`NavLateGeometryTests.cpp`): 고정한 뒤 편입한 레벨의 메시가 편입이 끝나고 읽힘, 메시를 읽기 전에 tile을 다시 지음. 지금 코드에서 실패해야 한다.
- **같은 결과**: 표면에서 지은 tile과 형상부터 지은 tile의 byte가 같다. modifier 없음, 하나, 겹친 여럿, tile 경계에 걸침, 통째로 비움, agent 높이를 쓰는 것, 바꾸기(`replaceArea`), 링크가 있는 tile. heightfield, 인스턴스 메시, 아래 채우기, 여러 층, 분할 방식 셋.
- **형식**: 왕복, 두 번 쓴 byte가 같음, 표면만 있는 좌표, 모든 byte 변이에서 Fatal 없음, 푼 길이를 속인 표면, 판 2 `Unsupported`, 셀로 나누고 합친 결과가 같음, 원점이 다른 navmesh에 붙인 뒤 다시 짓기.
- **실행**: 다시 짓는 동안 형상을 한 번도 모으지 않음(수집 횟수), 통째로 비운 modifier를 치우면 tile이 생김, 옆 셀이 없는 채 다시 지어도 그 셀의 형상이 남음, 쌓은 레벨을 뗀 뒤 아래 표면으로 짓기, 표면 없는 데이터의 Warning 한 번, 손상된 표면, 할당 실패 뒤 다시 하기, 활성 tile 모드에서 껐다 켠 좌표, 실행 중에 켠 agent.
- **저장**: `Static` 맵의 데이터에는 표면이 없음, 뺄 Actor가 있는 저장, 편집 World의 navmesh가 바뀌지 않음.
- **재기**: 14.3절의 크기를 엔진 코드로 다시 재고, 다시 짓는 시간(표면 풀기 포함)과 저장 시간을 적는다.

지금 있는 고정 형상 시험(`NavLevelAttachTests`, `NavInstancedMesh*Tests`의 `Frozen…Count` 단언)은 결과를 보는 단언만 남기고 고친다.

## 14.8 단계

| 단계 | 내용 | 선행 |
| --- | --- | --- |
| NV14a | 재현 시험, `BuildTile` 나누기, 표면 담기와 풀기, byte 비교 시험 | NV13이 트렁크에 듦 |
| NV14b | 데이터 형식 판 3, 셀 나누기, `ExportLevelData`와 쿠킹 | NV14a |
| NV14c | 실행 중 다시 짓기, 활성 tile 모드, 형상 고정 지우기, 5·8·13장 고치기 | NV14b |
| NV14d | 재기 | NV14c |

셋(a–c)은 한 묶음으로 push한다. 형식만 바뀌면 맵을 두 번 다시 쿠킹하게 된다.

**다시 만들 것**: navigation 데이터가 있는 레벨은 모두 다시 지어 저장하고 쿠킹해야 한다.

## 14.9 결정

| ID | 항목 | 권장 | 이유 |
| --- | --- | --- | --- |
| ND112 | 다시 지을 입력 | tile마다 저장한 표면 | World에 그때 무엇이 있는지에 기대지 않는다. UE도 layer를 저장한다 |
| ND113 | 저장할 단계 | 침식이 끝난 compact heightfield | modifier 바로 앞이다. 뒤의 코드가 같아 결과가 byte까지 같고 ND6을 지킨다 |
| ND114 | 이웃 연결 | 저장하지 않고 다시 셈한다 | 나머지 값에서 정해지고, 저장하면 span마다 3 byte가 는다 |
| ND115 | 담는 맵 | 게임에서 `DynamicModifiersOnly`로 도는 맵만 | `Static`은 쓰지 않는다 |
| ND116 | 표면 없는 데이터 | tile은 붙이고, 다시 짓지 않고 알린다 | 형상으로 대신 지으면 늦게 온 형상이 조용히 빠진다 |
| ND117 | 편집 World | 저장할 때 표면을 만든다 | 편집하는 내내 쥐고 있을 까닭이 없다 |

## 14.10 UE와 다른 점(13.6절에서 이어짐)

- 102. 저장하는 중간 결과가 tile cache layer가 아니라 compact heightfield 하나다. layer마다 나누지 않으므로 modifier가 한 층만 건드려도 tile의 모든 층을 다시 짓는다. 다각형화는 정적 tile과 같다.
- 103. 표면이 없는 데이터의 tile은 실행 중 다시 짓지 않는다(ND116). UE는 형상을 모아 layer를 만든다.
