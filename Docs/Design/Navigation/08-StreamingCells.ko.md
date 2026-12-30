# 내비게이션 — 8. 월드 스트리밍 셀의 navigation 데이터(NV9)

[목차](README.ko.md)

스트리밍 레벨([월드 스트리밍](../WorldStreaming/README.ko.md))은 쿠킹이 Actor를 셀로 나누지만, navmesh tile은 아직 주 Level 데이터 하나에 모두 들어 있다. 맵을 열 때 맵 전체의 tile을 읽어 붙이므로 큰 맵일수록 메모리와 여는 시간이 늘어난다. NV9는 저장한 tile을 셀에 나눠 싣고, 셀이 편입될 때 붙이고 내려갈 때 뗀다. 월드 스트리밍 단계 WS8의 내비게이션 몫이다.

이 장은 5장(레벨 navigation 데이터)의 규칙 위에 선다. 따로 적지 않은 것은 5장과 같다.

## 8.1 UE 동작

경로 약어는 README와 같고 `ED/` = `Engine/Source/Editor/`다.

- **만들기**(`ED/UnrealEd/Private/WorldPartition/WorldPartitionNavigationDataBuilder.cpp`)
  - commandlet이 맵을 큰 칸으로 나눠 읽으며 navmesh를 짓는다(`NavigationDataBuilderLoadingCellSize` 기본 409600 cm).
  - 지은 tile은 `NavigationDataChunkGridSize`(기본 102400 cm — `E/Private/WorldSettings.cpp:121`) 격자 칸마다 `ANavigationDataChunkActor` 하나에 담는다. 칸에 걸친 tile을 모두 담으므로 칸 경계의 tile은 두 Actor에 들어간다.
  - Actor의 bounds는 격자 칸이다. XY는 1 cm 줄이고(옆 셀로 넘치지 않게), Z는 tile 범위를 1 cm 넓힌다.
  - 이 Actor는 공간 로드 Actor라 World Partition의 보통 규칙대로 셀에 들어간다. data layer는 없다(`@todo_ow: Properly handle data layers`).
- **붙이기·떼기**: Actor의 BeginPlay·EndPlay가 `AddNavigationDataChunk`·`RemoveNavigationDataChunk`를 부른다(`E/Private/WorldPartition/NavigationData/NavigationDataChunkActor.cpp`).
- **경계**: `ANavMeshBoundsVolume`은 공간 로드하지 않는다(`NS/Private/NavMesh/NavMeshBoundsVolume.cpp:49`). 전체 경계는 늘 있다.
- **동적 갱신**(`ModifiersOnly`·`Dynamic`)
  - 셀이 오르내려 생긴 등록·해제는, 그 요소가 저장 navmesh에 든 것이면 tile을 다시 짓게 하지 않는다(`NS/Private/NavigationDirtyAreasController.cpp:136–152`).
  - 저장 navmesh에 든 요소는 data layer가 없는 Actor와 `AWorldSettings::BaseNavmeshDataLayers`의 층에 든 Actor다(`E/Private/AI/Navigation/NavigationTypes.cpp:49`). 만들기도 그 층만 읽고 짓는다.
  - tile을 붙인 뒤에는, 저장 navmesh에 없고 이미 World에 있던 요소의 영역을 다시 짓는다(`OnStreamingNavDataAdded` — `NS/Private/NavMesh/RecastNavMesh.cpp:3698–3724`).

## 8.2 결정

| ID | 항목 | 결정 | 근거 |
|---|---|---|---|
| ND61 | 나누는 때 | 쿠킹과 Tryout 준비가 나눈다. 편집 레벨의 `navigationData`는 지금처럼 하나다 | Rocks 편집기는 레벨 전체를 열고 저장하므로 UE의 나눠 짓기 commandlet이 필요 없다. 격자 설정을 바꿔도 다시 짓지 않고 다시 쿠킹하면 된다 |
| ND62 | 묶음 | `WorldStreamingSettings::navigationChunkSize`(int32 cm, 기본 102400 — UE와 같다) 격자의 칸 하나가 tile 묶음 하나다. 격자 원점은 World 원점이다. tile은 중심이 든 칸 하나에만 들어간다 | UE는 경계 tile을 두 Actor에 담고 하나만 내려도 그 tile을 지운다. 하나에만 두면 같은 tile을 두 번 싣지 않고, 하나를 내려도 옆 묶음의 tile이 그대로 남는다 |
| ND63 | 셀 자리 | 묶음은 Actor가 없는 "공간 자료"로 셀 나누기에 들어간다(월드 스트리밍 3.11절). 주 격자, 층 없음, 공간 로드다. 주 격자가 `clientOnlyVisible`이면 UE처럼 전용 서버는 그 셀을 읽지 않아 navmesh가 없으므로 쿠킹이 Warning을 낸다. 셀을 고르는 상자는 UE와 같다(칸 XY를 1 cm 줄이고 Z는 tile 범위를 1 cm 넓힘). 스트리밍 판정에 쓰는 내용 상자에는 칸 밖으로 나온 tile까지 넣는다 | 같은 배치 규칙을 쓰면 UE와 같은 셀에 들어간다. 내용 상자가 tile을 모두 덮어야 소스가 tile에 닿았을 때 셀이 켜진다 |
| ND64 | 주 데이터 | 주 Level 데이터에는 경계 상자 전부와 "셀에 있는 tile 좌표 목록"을 두고 tile은 두지 않는다. 붙일 때 그 좌표를 모두 미상주 집합(ND22)에 넣는다 | 한 번도 올라오지 않은 셀의 tile에 막힌 경로도 `needsStreaming`으로 알린다. ND22가 CR22에 미뤄 둔 World 단위 tile 목록이다 |
| ND65 | 원점·계획 | navmesh는 주 데이터의 원점과 높이 범위로 만든다. 셀 데이터는 같은 원점이다. 주 맵이 바뀌면 옛 셀 몫을 떼고 새 원점으로 다시 만든다(8.6절) | 셀을 붙이는 순서와 상관없이 원점이 같고 tile을 옮기지 않는다. 옛 원점에 붙이면 원점 차이가 tile 폭의 정수배가 아닌 맵은 navmesh를 잃는다 |
| ND66 | 자리 | navmesh의 처음 tile 자리는 좌표 목록 크기와 `NavStreamingInitialTiles`(16,384) 가운데 작은 값이다. 모자라면 5.5절 규칙으로 두 배씩 키운다 | 맵 전체만큼 미리 잡으면 큰 맵에서 빈 자리만 수백 MB가 된다 |
| ND67 | 데이터 없는 맵 | 주 데이터가 없는 스트리밍 맵은 형상으로 짓고 Warning을 한 번 낸다: 시작 뒤 올라오는 셀에는 navmesh가 없다. 데이터 없음 알림은 주 Level에서만 하고 셀 Level은 세지 않는다. 경계 volume이 없는 맵(상자 0개)은 "걷는 영역 없음"이라 알리지 않는다. 상자는 있고 tile이 0개인 데이터는 "데이터 있음"이다 | 지금 규칙(ND20)대로면 셀마다 "데이터 없음"을 알린다 |
| ND68 | 셀 통지 | `DynamicModifiersOnly`에서 agent마다 "바뀐 좌표" 집합을 둔다. 실행 중 바뀜이 닿은 좌표가 들어가고, 셀이 내려가도 남는다. 셀이 오르내려 생긴 등록·해제는 저장 navmesh에 든 요소면 바뀐 좌표만 다시 짓는다. 바뀐 좌표의 tile을 붙이면 다시 짓는다 | 저장한 그대로인 tile을 다시 짓지 않는 것은 UE와 같다. 바뀐 좌표를 다시 짓는 것은 다르다(차이 60): Rocks는 tile cache layer 대신 World 형상으로 다시 지으므로, 옆 셀이 없을 때 다시 지은 tile은 그 셀이 올라오면 고쳐야 한다 |
| ND69 | 층에 든 Actor | 저장 navmesh에는 층이 없는 Actor와 `WorldStreamingSettings::baseNavigationLayers`의 층에 하나라도 든 Actor만 넣는다. 층은 셀 나누기의 묶음이 확정한 값이다(층이 섞인 묶음은 층이 없다). `Editor` 종류 층은 층이 없는 것으로 본다(쿠킹이 뺀다) | UE `BaseNavmeshDataLayers`(하나라도 들면 넣는다 — `IsInBaseNavmesh`). 셀과 다른 층 값을 쓰면 늘 올라오는 셀의 Actor가 저장 navmesh에서 빠질 수 있다. 지금 저장은 편집 World의 모든 Actor로 지은 navmesh를 내보내므로, 켜지 않은 층의 벽도 길을 막는다 |
| ND70 | Tryout | 스트리밍을 켠 Tryout은 편집 World에서 내보낸 데이터를 나눠 쓴다. 편집 World가 navmesh를 짓지 않았으면 레벨 에셋에 저장된 데이터를 쓴다. 둘 다 없으면 ND67이다 | 형상으로 지으면 시작할 때 올라온 셀 밖에는 navmesh가 없다. 쿠킹한 게임과 결과도 다르다 |
| ND71 | 나눠 붙이기 | 셀의 tile은 한 Tick에 `NavigationSettings::maxStreamedTilesPerTick`(기본 512)개까지만 붙이고 뗀다(NV9e — 8.6.1절). 시간이 아니라 수로 자른다. 아직 붙지 않은 좌표는 미상주 집합에 남아 `needsStreaming`으로 알린다. 주 데이터와 `Whole`은 지금처럼 한 번에 붙인다 | 기본 묶음의 붙이기가 한 프레임을 넘는다. 수로 자르면 기계와 부하에 상관없이 같은 Tick에 같은 tile이 붙는다. UE는 묶음을 한 번에 붙인다 |
| ND72 | 자리 키우기 | tile의 데이터와 이음을 옮기지 않고 자리 배열만 새로 잡는다(NV9e). 자리 번호와 salt가 그대로라 tile ref도 그대로다. vendoring한 Detour에 함수를 하나 더한다(`Rocks.patch`) | 키우는 시간의 대부분이 tile 복사와 다시 잇기다 |

`Dynamic` World와 활성 tile 모드(invoker)는 지금처럼 저장 데이터를 쓰지 않고 올라온 형상으로 짓는다(차이 27). 셀 데이터도 Debug 로그만 남기고 쓰지 않는다.

원점이 하나이므로 navmesh가 덮는 범위는 지금처럼 원점에서 ±2²² cm(약 41.9 km)다(ND18). 이 장은 그 한계를 없애지 않는다.

## 8.3 데이터 형식(판 2)

`NavLevelDataVersion`을 2로 올린다. 바뀌는 칸만 적는다(나머지는 5.3절).

| 칸 | 형식 | 내용 |
|---|---|---|
| kind | uint32 | layoutKey 다음 칸. 0 `Whole`(편집 레벨과 스트리밍하지 않는 쿠킹 레벨), 1 `Main`(나눈 주 데이터), 2 `Cell`(셀 데이터) |
| agent마다 — streamedCount | uint32 | 상자 목록 다음 칸. `Main`만 0이 아닐 수 있다. ≤ `NavMaxTiles` |
| — streamed마다 | int32 × 2 | tile 좌표 x·y. (y, x) 순이고 중복이 없다 |

`Open`은 5.3절 검사에 더해 다음을 `CorruptData`로 본다.

- 모르는 kind.
- `Main`인데 tile이 있다.
- `Cell`인데 상자나 좌표 목록이 있다. 또는 agent가 없거나 tile 없는 agent가 있다.
- `Whole`인데 좌표 목록이 있다.
- 좌표 목록의 순서가 어긋나거나 중복이 있다.

판 1 데이터는 `Unsupported`다. 저장된 레벨은 다시 짓고 저장해야 한다(판이 다르면 다시 짓게 하는 5.3절 규칙 그대로).

나누는 함수는 Navigation 공개 헤더 `Navigation/NavLevelDataSplit.h`에 둔다. World와 파일을 쓰지 않는 순수 계산이다.

```cpp
// 묶음 하나다. NavChunkTile은 원본의 agent 번호와 그 agent 안 tile 번호다.
struct NavTileChunk {
    Box<double> placement;   // 셀을 고르는 상자(ND63)
    Box<double> content;     // 든 tile을 모두 덮는 상자
    Array<NavChunkTile> tiles;  // (agent, tile) 순
};

// whole(kind Whole)의 tile을 chunkSize 칸으로 묶는다. (칸 y, 칸 x) 순이고 빈 묶음은 없다.
// 오류: InvalidArgument(chunkSize < NavMinTileChunkSize(100 cm), kind가 Whole이 아님, 칸 번호가 2^53을 넘음), OutOfMemory.
Result<void> BuildNavTileChunks(const NavLevelData& whole, double chunkSize,
                                Array<NavTileChunk>& out) noexcept;

// 주 데이터를 쓴다. whole의 모든 tile 좌표가 좌표 목록으로 간다.
Result<Array<uint8>> WriteNavMainData(const NavLevelData& whole) noexcept;

// 셀 데이터를 쓴다. chunks는 그 셀에 놓인 묶음이다(하나 이상).
Result<Array<uint8>> WriteNavCellData(const NavLevelData& whole,
                                      Span<const NavTileChunk* const> chunks) noexcept;
```

- tile 중심은 원점과 tile 폭에서 계산한다. Recast 축이 (−X, Z, −Y)이므로 World 중심은 `origin.x − (x + 0.5) × 폭`, `origin.y − (y + 0.5) × 폭`이다.
- agent마다 원점과 tile 폭이 달라도 묶음 칸은 같다. 묶음 하나에 여러 agent의 tile이 들어간다.
- Z 범위는 tile header의 bmin·bmax에서 읽는다(World 높이 = 원점 + Recast y).
- 셀 데이터의 이름·지문·원점·폭·높이는 원본 그대로다. tile byte도 그대로 옮긴다.
- 같은 입력이면 같은 byte다.

## 8.4 쿠킹

월드 스트리밍 쿠킹(그 문서 3장)의 순서에 끼운다.

1. navigation byte를 읽고 푸는 일을 본문 읽기 앞으로 옮긴다. 셀을 나누기 전에 묶음이 있어야 하기 때문이다. 지문 Warning(5.6절)도 이때 낸다.
2. 스트리밍 레벨이면 셀 나누기가 `BuildNavTileChunks`로 묶음을 만들어 공간 자료로 넣는다. 묶음만 든 셀도 생긴다. 그 셀의 본문은 Actor가 없는 `Level`이다. 공간 자료에는 볼륨 라이트맵 벽돌도 있으므로(Ignis 14.17.7절) 셀의 묶음은 `LevelStreamingSplitState::NavigationRegions`로 얻는다.
3. 셀마다 `WriteNavCellData`의 byte를 `StreamingCellRecord`의 새 칸 `navigationData`·`navigationCodec`·`navigationRawBytes`에 둔다. 배치와 codec은 셀 본문과 같다.
4. 주 `navigationData`는 `WriteNavMainData`의 byte다.
5. 스트리밍 레벨의 데이터를 열거나 나누지 못하면 Warning을 내고 navigation 데이터 없이 쿠킹한다. 스트리밍하지 않는 레벨은 지금처럼 Warning만 내고 byte를 그대로 옮긴다(5.6절). 할당 실패와 셀 배치 오류는 쿠킹을 멈춘다. 할당 실패로 멈추는 것은 스트리밍하지 않는 레벨도 같다. 메모리가 모자라 navmesh만 빠진 패키지를 조용히 만들지 않으려는 것이다.
6. tile이 하나도 없는 데이터(경계 volume이 없는 레벨 등)는 나누지 않고 `Whole` 그대로 옮긴다.
7. 묶음이 있는데 주 격자가 `clientOnlyVisible`이면 Warning을 낸다: 전용 서버에는 navmesh가 없다(ND63). 쿠킹과 Tryout이 함께 쓰는 셀 나누기가 로그로만 알리고, 쿠킹 진단 코드는 두지 않는다.

- `navigationChunkSize`는 EditorOnly 칸이다. 저장·쿠킹 검사는 `enabled`일 때 100 cm(`NavMinTileChunkSize`) 미만이면 `InvalidStreamingSettings`다. 값은 본문 해시로 쿠킹 키에 든다. 처리기 버전 Guid를 올린다.
- 굽는 레벨 인스턴스(월드 스트리밍 3.8절)의 안쪽 레벨 데이터는 쓰지 않는다. 편집 World의 navmesh가 안쪽 형상까지 보고 지은 바깥 레벨 데이터만 나눈다. 경계 volume은 바깥 레벨의 것만 세므로(ND16), 안쪽 레벨에만 있는 경계는 navmesh를 만들지 않는다.
- 쿠킹 보고 로그에 묶음 수, navigation byte가 가장 큰 셀의 이름과 byte 수를 더한다.

## 8.5 로드

- `LevelLoader`의 셀 요청이 셀 칸의 navigation 데이터를 본문과 함께 읽고 worker에서 푼다. 실패는 주 Level과 같다(Warning 뒤 데이터 없이 편입).
- 읽은 byte는 `PreparedLevel`이 편입까지 쥔다. `Loaded`로 기다리는 셀은 tile을 붙이지 않는다. UE도 `Activated`(BeginPlay)에서만 붙인다.
- Tryout은 레벨을 뜰 때(`EncodeLevelStreamingForTryout`) `TryoutLevelBody`에 navigation byte를 담고(ND70), 셀을 나눌 때 같은 함수로 나눠 `TryoutLevelCells`에 셀마다 둔다.
  - 셀 준비가 그 byte를 `PreparedLevel`에 복사한다. 편입까지 쥐는 쪽은 로더 경로와 같이 `PreparedLevel`이다. 그래서 셀 표를 갈아도 준비 중인 셀이 흔들리지 않는다.
  - 셀 갱신(`RefreshTryoutCells` — Sparks reload)은 `TryoutLevelBody`의 원본 byte에서 다시 나눈다. navigation 내용은 바뀌지 않는다.
  - 스트리밍을 켜지 않은 Tryout과, `WorldStreamingSubsystem`이 없어 통째로 편입하는 Tryout은 지금처럼 형상으로 짓는다.

## 8.6 붙이기와 떼기

`OnLevelAdopting(level, data)`에서 셀 Level인지는 `World::GetLevelStreamingCell(level) >= 0`으로 안다.

- **주 데이터(`Main`)**
  1. 앞선 주 데이터 기록이 있으면(주 맵이 바뀜) 그 기록의 셀 몫을 모두 떼고, 좌표 목록·바뀐 좌표·미상주 집합을 비운다. 옛 셀 Level이 아직 World에 있어도 뗀다. 그 뒤 그 Level이 내려갈 때는 할 일이 없다.
  2. 5.5절 붙이기와 같이 agent를 맞추고 지문을 본다.
  3. 붙은 데이터도 형상 base도 없으면 주 데이터의 원점·높이·상자로 빈 navmesh를 새로 만든다(ND65·ND66). 앞 맵이 남긴 빈 navmesh는 버린다. 다른 레벨의 `Whole`이나 형상 base가 남아 있으면 그 navmesh에 5.5절 재배치로 붙인다.
  4. 좌표 목록을 navmesh 원점 기준으로 옮겨(5.5절 Δt) 적고, tile이 없는 좌표를 미상주 집합에 넣는다. 형상이나 다른 레벨의 tile이 이미 있는 좌표는 셀이 올라올 때 쌓기에 얹는다. agent 기록에 주 데이터의 이름·지문·원점·tile 폭과 주 Level을 적는다.
  - 데이터 모드다(ND20). 붙은 tile이 없어도 형상으로 짓지 않는다.
  - tile 자리는 좌표 목록 수만큼 잡되 16,384개(`NavStreamingInitialTiles`)를 넘지 않는다. 그보다 큰 맵은 셀이 오르며 5.5절대로 두 배씩 키운다. 목록이 수백만인 맵이 시작할 때 자리를 모두 잡지 않게 하려는 것이다.
- **셀 데이터(`Cell`)**
  1. 주 데이터 기록이 없으면 붙이지 않는다. 주 데이터를 버릴 때 이미 Warning을 냈으므로 Debug 로그다.
  2. agent마다 주 데이터 기록과 이름·지문·원점·tile 폭이 같아야 한다. 다르면 그 agent를 Warning과 함께 버린다. 셀마다 지문을 다시 계산하지 않고 주 데이터에서 읽은 값과 견준다.
  3. 좌표가 주 데이터의 목록에 없으면 그 agent를 Warning과 함께 버린다(다른 쿠킹의 셀).
  4. tile을 붙이고 미상주 집합에서 뺀다. 쌓기의 주인은 셀 Level이다.
  - 셀 데이터에는 상자가 없으므로 경계를 고치지 않는다(`RefreshLevelBounds`를 부르지 않는다).
  - 셀에 데이터가 없으면 아무것도 하지 않는다. 그 셀에 navigation tile이 없다는 뜻이다.
- **셀 떼기**: 5.5절과 같다. 빈 좌표는 지금 주 데이터의 목록에 있을 때만 미상주 집합으로 돌아간다. 주 맵이 사라졌으면 기다려도 오지 않기 때문이다.
- **주 Level 떼기**: 주 데이터 기록·상자·좌표 목록·바뀐 좌표를 빼고, 목록에서 온 좌표를 미상주 집합에서 뺀다. 실행 중 지은 tile을 지우는 일(5.5절 유령 tile)은 맵 전체 상자의 좌표를 훑지 않고 navmesh에 지금 있는 tile을 훑는다. 바뀐 좌표만 보면 NV9b 단계에서는 집합이 없고, 집합에 넣지 못한 좌표(할당 실패)의 tile이 남는다. 지운 자리는 미상주로 두지 않는다. 내려간 주 맵은 기다려도 오지 않기 때문이다. 다른 레벨의 `Whole`을 뗄 때는 5.5절대로 미상주로 둔다.
- **살아 있는 좌표**: 미상주 집합에 있는 좌표는 경계 안이어도 짓지 않는다. 주 데이터의 경계가 맵 전체라 지금 판정(`TileLive`)만으로는 올라오지 않은 셀 자리에 tile이 생긴다. 저장할 때 비어 있던 좌표는 목록에 없으므로 지금처럼 짓는다. 막는 것은 주 데이터의 목록에 있는 좌표뿐이다. 따로 편입한 레벨의 `Whole`을 떼어 비운 좌표가 주 데이터의 경계 안이고 목록에 없으면, 형상으로 다시 지을 수 있다.
- **진행 중인 job**: `Cell`을 붙이거나 뗄 때는 그 좌표의 job에 버림 표지(`NavTileJob::stale`)를 두고, 거둘 때 결과를 버린 뒤 좌표를 다시 쌓는다. 그때 미상주면 짓기 직전에 빠진다. 지금의 agent 전체 세대(`attachStamp`)를 올리면, 셀이 계속 오르내리는 동안 무관한 tile까지 되풀이해 버린다. 경계와 높이가 바뀌는 `Whole`·`Main`은 지금처럼 전체 세대를 올린다.
- **링크 알림**: smart link 등록 확인(`WarnUnregisteredLevelLinks`)은 셀 Level에서 하지 않는다. 링크 Actor가 다른 셀에 있을 수 있고, 그 Actor가 올라오면 칠하기가 맞춘다.
- 주 Level이 아닌 `Level`에 `Main`이나 `Cell`이 오거나, 셀 Level에 `Whole`·`Main`이 오면 Warning을 내고 쓰지 않는다. `Main`을 받은 주 Level이 아닌 레벨은 그 뒤 데이터가 없는 레벨로 다룬다. 셀 Level도 주 Level도 아닌 레벨(따로 편입한 레벨 인스턴스)의 `Whole`은 5.5절대로 붙인다.
- 옮긴 레벨(레벨 Transform)은 스트리밍 레벨이 될 수 없으므로 여기서 다루지 않는다.

### 8.6.1 나눠 붙이고 떼기(NV9e)

셀의 tile을 붙이고 떼는 일은 줄 하나에 들어온 순서대로 쌓고, Tick마다 정한 수만큼 앞에서부터 처리한다. 붙이기와 떼기가 같은 줄과 같은 수를 쓴다. 같은 셀을 내렸다가 바로 다시 올려도 떼기가 먼저 끝나고 붙이기가 온다.

- **편입 때 하는 일**: 데이터의 틀(머리, agent 항목, 좌표 순서, tile 길이)만 읽고 agent를 맞추고 지문·원점·tile 폭을 본다. 어긋나면 지금처럼 그 agent를 Warning과 함께 버린다. 남은 agent가 있으면 줄에 넣는다.
- **tile마다 하는 일**: 붙이기 직전에 tile 내용 검사(5.3절의 tile 내부 검사), 주 데이터 좌표 목록 확인, 자리 키우기, 쌓기, job 버리기를 한다.
  - 내용 검사나 좌표 확인에 걸리면 Warning을 내고 그 셀을 모두 버린다. 이미 붙인 tile은 떼기로 줄에 넣는다. agent가 여럿이면 다른 agent의 몫도 버린다.
  - 할당에 실패하면 그 agent의 남은 tile을 버린다(지금 규칙).
- **byte 소유**: `LevelAdoptOptions::navigationData`는 `LevelNavigationData`다. byte를 스스로 쥐거나(옮길 수 있다), Level의 `keepAlive`가 쥔 byte를 가리킨다. `OnLevelAdopting(level, data)`에서 받는 쪽이 옮겨 가져도 된다. 가리키는 byte는 Level이 World에 있는 동안만 유효하다. Level이 내려가면 붙이지 않은 몫은 바로 버리므로 그보다 오래 읽지 않는다. 셀이 다 붙으면 byte를 놓는다.
- **한 번에 끝내는 때**
  - World가 `BeginPlay`하기 전에 편입한 셀.
  - `World::BlockTillStreamed`의 끝. World가 `NavigationSystem::OnStreamingBlocked()`를 불러 줄을 비운다. 맵 바꾸기와 느린 스트리밍의 기다리기가 이 길이다. 이미 멈춘 프레임이라 더 나누어도 얻는 것이 없다.
  - 새 주 데이터가 붙기 전. 옛 셀의 붙이기는 버리고 떼기는 모두 끝낸다(원점이 바뀔 수 있다).
  - `maxStreamedTilesPerTick`이 0이면 늘 한 번에 끝낸다. 음수는 `Validate`가 거부한다.
- **셀이 내려갈 때**: 줄에 남은 붙이기를 버리고, 붙인 tile을 떼기로 줄에 넣는다. 다 떼기 전까지 tile은 남아 있고 경로에도 쓰인다. 형상과 modifier의 통지는 지금처럼 바로 처리하되(8.7절), 그 셀의 tile이 맨 위인 좌표는 다시 짓지 않는다. 셀의 바닥이 이미 빠져 구멍만 나기 때문이다. 떼고 나서 아래 tile이 나오면 그때 다시 짓는다.
- **쌓는 차례**: 같은 좌표의 tile은 붙은 때가 아니라 레벨을 편입한 차례로 쌓는다(ND21). 셀이 붙는 동안 편입한 레벨 인스턴스의 `Whole`은 한 번에 붙으므로, 셀의 남은 tile은 그 아래로 들어간다. 상한이 얼마든 끝 상태가 같다.
- **주 Level이 내려갈 때**: 붙이는 중이던 셀은 남은 tile을 버린다. 이미 붙인 tile은 그 셀이 내려갈 때 뗀다(지금 규칙).
- **바뀐 좌표**: 붙는 순간에 본다(8.7.2절 규칙 4). 줄에 있는 동안 바뀐 좌표도 그때 다시 짓는다. 줄에 있는 좌표는 미상주라 그 전에는 짓지 않는다.
- **일시정지**: navigation Tick이 돌지 않으므로 줄도 멈춘다.
- **기다리기**: `NavigationSystem::HasPendingLevelTiles()`는 붙일 tile이 줄에 남았는지다. `WorldStreamingSubsystem::IsStreamingCompleted`는 셀 상태만 보므로, 목적지의 길까지 필요하면 둘 다 확인한다. 셀에 든 Actor의 `BeginPlay`는 tile이 다 붙기 전에 올 수 있다. 그때 찾은 경로는 `needsStreaming`으로 알린다.
- **로그**: 떼기는 Level이 World에서 사라진 뒤에도 이어지므로 레벨 AssetId와 셀 번호를 기록에 둔다.

기본값 512를 다 채운 Tick은 약 1.2 ms, 가장 길어도 2.5 ms 이하다(아래 비용). 기본 묶음(tile 10,816개)은 22 Tick, 60 Hz에서 0.4초에 붙는다. UE는 묶음을 한 번에 붙인다(차이 64).

### 8.6.2 자리 키우기(NV9e)

- `Rocks.patch`가 `dtNavMesh::growTiles(maxTiles)`를 더한다. 새 자리 배열과 좌표 조회 배열을 먼저 잡고, 자리마다 옛 값을 그대로 옮긴 뒤 바꿔 끼운다. tile의 data, link, 자리 번호, salt가 모두 그대로다. 빈 자리 줄은 옛 순서 뒤에 새 자리를 번호 순으로 잇는다. 할당에 실패하면 아무것도 바뀌지 않는다.
- `NavMeshBuilder::ResizeTilePool`은 이것을 부르기만 한다. `dtNavMesh` 객체가 그대로이므로 질의 문맥과 crowd를 다시 묶지 않고, `detourMeshSerial`도 그대로다. link에 칠한 값도 남으므로 smart link를 다시 칠하지 않는다.
- crowd의 다시 묶기(`rebindNavMesh`, `dtPathQueue::rebind`)는 patch에서 뺐다. Detour navmesh가 바뀌면 늘 다시 만들기다.

### 비용(2026-12-24 측정)

`StreamingBench`가 2,048 m 바닥(tile 43,264개, 폭 988 cm)을 묶음 크기 셋으로 나눠 모두 올렸다 내린다. Development, i5-13600KF, 한 Tick에 tile 512개(기본값)다. 칸은 다섯 번 실행의 평균 범위이고, 괄호는 그 가운데 가장 긴 값이다. 다른 빌드가 CPU를 다 쓰고 있어 측정 프로세스의 우선순위를 높였다. 높이지 않으면 평균은 비슷하지만, 밀려난 Tick이 가장 긴 값을 100 ms까지 늘린다.

| 묶음 | tile 최대 | 편입 | 붙이는 Tick | 자리를 키운 Tick | 떼는 Tick | 한 번에 붙이기 |
|---|---|---|---|---|---|---|
| 256 m | 676 | 0.03–0.04 ms | 0.7 ms(2.3 ms) | 6.3–8.7 ms(11.3 ms) | 0.4–0.5 ms(3.6 ms) | 1.5–1.7 ms(8.6 ms) |
| 512 m | 2,704 | 0.11 ms | 1.0–1.1 ms(2.4 ms) | 5.8–6.9 ms(9.0 ms) | 0.6 ms(2.3 ms) | 6.6–8.1 ms(15.1 ms) |
| 1,024 m(기본) | 10,816 | 0.9–1.1 ms | 1.1–1.2 ms(2.2 ms) | 5.6–6.8 ms(8.9 ms) | 0.6–0.7 ms(5.3 ms) | 28–35 ms(41 ms) |

- **나눠 붙이기.** 기본 묶음은 한 번에 붙이면 60 Hz의 한 프레임(16.7 ms)을 넘는다. 나눠 붙이면 Tick마다 약 1.2 ms다. 한 번에 붙이기는 막고 기다리기와 `maxStreamedTilesPerTick` 0의 시간이고, 괄호의 값에는 자리 키우기가 들어 있다.
- **편입.** tile을 붙이지 않고 데이터의 틀만 검사한다. 묶음의 tile 수만큼 길어지고, 기본 묶음에서 약 1 ms다. navigation 데이터가 없는 셀의 편입은 0.004 ms 이하다.
- **데이터.** 기본 묶음(8.4 MB)의 모든 tile을 한 번에 검사하면 2.0–3.0 ms, 새 버퍼에 복사하면 2.3–3.0 ms다. 그래서 검사는 tile마다 나누고 byte는 복사하지 않는다.
- **자리 키우기.** 자리는 16,384개에서 65,536개까지 두 번 키웠다. 그 Tick의 시간에는 tile 512개를 붙이는 몫이 들어 있다. NV9e 전에는 tile을 모두 복사하고 이웃을 다시 이어 키운 편입이 44–95 ms, 가장 길게 151 ms였다. 같은 때 기본 묶음의 붙이기는 22.5–25.3 ms, 떼기는 12–25 ms였다. 이 값은 우선순위를 높이지 않고 쟀다.
- **할 일이 없는 Tick**은 평균 0.03 ms 미만이다.

## 8.7 `DynamicModifiersOnly`(NV9c)

주 데이터가 있는 agent에 적용한다. 주 데이터가 없는 agent와 스트리밍하지 않는 맵은 5.5절 NV5d 그대로다.

### 8.7.1 말

- **저장 셀**: 저장 navmesh에 형상과 modifier가 든 셀이다. 층이 없거나, 층 가운데 하나라도 `baseNavigationLayers`에 있는 셀이다. 주 Level은 늘 저장 셀로 본다.
  - 런타임은 층과 이 목록을 모른다. 쿠킹과 Tryout 나누기가 셀마다 계산해 `StreamingCellRecord::baseNavigation`(bool, 기본 true)에 적는다. 셀 편입이 `LevelAdoptOptions::baseNavigation`으로 넘기고 World가 Level 기록에 둔다(`World::IsLevelBaseNavigation(level)`).
  - NV9c에서는 층 없는 셀만 true다. NV9d가 목록을 더한다.
- **스트리밍 통지**: 저장 셀이 오르내려 생긴 통지다. 둘 가운데 하나다.
  - 편입 창(5.5절) 안에서 온 등록·값 바뀜·이동.
  - 소유 Level이 파괴 대기(`IsLevelPendingDestroy`)일 때 온 해제. 해제는 Tick 끝에 오므로 게임이 같은 프레임에 먼저 파괴한 Actor도 Level이 파괴 대기일 수 있다. 파괴 이유(`Component::GetEndReason()`)가 `Destroyed`면 실행 중 바뀜이다. 먼저 정해진 이유가 남는다.
- **앞 맵의 레벨**: 새 주 데이터가 붙을 때 이미 파괴 대기인 레벨과 앞 맵의 셀이다. 그 Actor의 통지는 새 맵이 붙은 뒤에도 온다. 파괴 이유와 상관없이 스트리밍 통지로 본다. 이 레벨들이 World에서 모두 사라지면 잊는다.
- **실행 중 바뀜**: 그 밖의 모든 통지다. 저장 셀이 아닌 셀의 등록·해제와, 따로 편입한 레벨의 통지도 여기에 든다.
- **바뀐 좌표**: agent마다 두는 좌표 집합이다. 저장한 내용과 지금 World가 다를 수 있는 좌표다.

### 8.7.2 규칙

1. **실행 중 바뀜**: 닿은 좌표를 모두 바뀐 좌표에 넣고 쌓는다. 미상주 좌표도 넣는다. 미상주 좌표는 짓기 때 대기에서 빠지지만(8.6절 살아 있는 좌표) 바뀐 좌표에는 남는다.
2. **스트리밍 통지**: 닿은 좌표 가운데 바뀐 좌표만 쌓는다. 저장한 그대로인 tile과 저장할 때 비어 있던 좌표는 그대로 둔다.
3. **한 Tick의 차례**: 실행 중 바뀜을 먼저 처리하고 스트리밍 통지를 나중에 처리한다. 같은 Tick에 온 둘의 순서에 결과가 달라지지 않는다.
4. **붙인 뒤**: 붙인 tile의 좌표가 바뀐 좌표면 쌓는다. 셀이 내려가 있는 동안 바뀐 것과, 전에 바뀌었다가 저장본으로 되돌아온 것이 모두 다시 반영된다. 파괴한 문도 되살아나지 않는다. 다시 지을 때까지 몇 프레임은 저장 당시 tile이 보인다.
5. **셀을 떼도 바뀐 좌표는 남는다.** 새 주 데이터가 붙거나 주 Level이 내려갈 때만 비운다. 크기는 맵의 tile 좌표 수를 넘지 않는다. 새 주 데이터가 붙기 전에 쌓인 통지는 앞 맵에서 일어난 일이므로 모두 스트리밍 통지로 바꾼다. 맵을 한 프레임 안에 바꿔도 앞 맵의 바뀜이 새 맵에 적히지 않는다.
6. **형상 고정**
   - 고정 뒤 편입한 저장 셀의 형상은 그 셀에 navigation 데이터가 없어도 고정 형상에 더한다. 그 상자를 스트리밍 통지로 쌓는다(규칙 2). 그 형상 없이 다시 지은 옆 tile이 여기서 고쳐진다.
   - 셀이 내려가면 지금처럼 고정 형상에서 뺀다. 좌표 목록에 있는 tile은 그대로 둔다. 바닥 형상이 사라졌다고 다시 지으면 tile에 구멍만 난다. 목록에 없는 바뀐 좌표(저장할 때 비어 있던 자리에 실행 중 지은 tile)는 쌓는다. 떼어 줄 셀이 없으므로 다시 지어 지워야 한다.
   - 저장 셀이 아닌 셀의 형상은 고정 형상에 넣지 않는다. 처음 고정할 때 이미 올라와 있어도 뺀다. `Static`의 결과와 같게 하려는 것이다.
7. **진행 중인 job**: 좌표는 쌓을 때 이미 바뀐 좌표에 들어 있다. job이 도는 동안 옆 셀이 올라와도 규칙 2가 그 좌표를 다시 쌓고, 대기 처리는 앞 job이 끝난 뒤 한 번 더 짓는다.
8. **전체 다시 짓기 요청**: 맵 전체 경계를 훑지 않는다. 쌓기에 있는 좌표와 바뀐 좌표를 쌓고, 쌓은 좌표를 모두 바뀐 좌표에 넣는다. 잃어버린 통지가 어느 좌표였는지 모르기 때문이다. 아직 처리하지 않은 실행 중 바뀜의 영역은 버리기 전에 바뀐 좌표에 적는다. 올라오지 않은 좌표에 닿은 바뀜이 여기서 사라지지 않는다. 대기 중인 링크와 nav 관여 Component는 색인을 다시 채우기 전에 처리한다. 채우고 나면 옛 상자를 알 수 없다.
9. **시작 전 편입**: 색인을 켜기 전에 온 통지는 지금처럼 버리고 `FillModifierIndex`가 World를 훑는다. 이때 저장 셀이 아닌 레벨의 modifier·링크·nav 관여 Component는 실행 중 바뀜으로 다룬다(규칙 1). 층에 든 셀, 따로 편입한 레벨, 영구 Level이 여기에 든다. 저장 셀의 요소는 저장한 그대로로 본다. 시작 전에 게임 코드가 주 Level에 만든 modifier도 그렇게 보는 것은 NV5d와 같은 한계다. 실행 중에 새 주 데이터가 붙을 때도 같다. 그때 World에 남아 있는 다른 레벨의 요소를 실행 중 바뀜으로 다룬다. 이 규칙은 주 데이터를 가진 agent만 따른다.

집합에 넣다가 할당에 실패하면 전체 다시 짓기를 요청한다(지금 dirty 처리와 같다).

### 8.7.3 통지 경로

판정은 통지를 받은 때 하고 결과를 값으로 나른다. 다음 Tick에 처리하는 경로는 그때 편입 창이 이미 닫혀 있다.

| 경로 | 바꿀 것 |
|---|---|
| Primitive 등록·값 바뀜·이동·해제 | `NavDirtyArea`에 스트리밍 통지 표지를 더한다 |
| 링크 투영 대기(`QueueLinkProjection`)와 `RemoveNavLink` | 대기 항목과 해제가 같은 표지를 나른다. 지금 해제는 늘 실행 중 바뀜으로 쌓는다 |
| nav 관여 Component(`QueueRelevant`·`UnregisterNavRelevant`) | 대기 집합을 표지가 있는 표로 바꾼다. 한 프레임에 둘 다 오면 실행 중 바뀜이 이긴다 |
| 처음 형상 고정(`FreezeWorldGeometry`) | 저장 셀이 아닌 셀의 형상을 거른다 |

한계

- 다시 짓는 tile에 닿는 형상이 아직 올라오지 않은 셀에 있으면 그 형상 없이 짓는다. 그 셀이 올라오면 규칙 6이 다시 짓는다.
- 전체 다시 짓기에서 색인 채우기까지 할당에 실패하면 다음 Tick에 다시 한다. 그 사이에 온 통지는 놓친다. 붙어 있는 좌표는 규칙 8이 모두 다시 짓고, 올라오지 않은 좌표의 바뀜만 빠진다.

셀로 나누지 않은 맵에서 NV5d와 달라지는 것은 nav 관여 Component뿐이다. modifier volume과 같은 규칙이 된다.

- 편입 창 안에서 온 nav 관여 Component의 통지는 그 레벨의 데이터로 막 붙인 좌표를 다시 짓지 않는다.
- 시작 전에 있던 nav 관여 Component도 색인에 든다. 실행 중에 바뀌거나 없어지면 그 자리를 다시 짓는다.

## 8.8 저장 navmesh에 드는 층(NV9d)

- `WorldStreamingSettings`에 `Array<SoftObjectRef<Object>> baseNavigationLayers`(EditorOnly, 기본 빈 목록)를 더한다. 맵 `layers`에 없는 층은 저장 검사가 `InvalidStreamingSettings`로 막는다.
- **뺄 Actor**: 묶음이 확정한 `Runtime` 층이 있고, 그 가운데 목록에 든 층이 하나도 없는 Actor다. LevelAssetsEditor가 저장할 스트리밍 행을 셀 나누기와 같은 함수(`BuildStreamingPartition`)로 나눠, `baseNavigation`이 false인 셀의 행을 Actor로 바꾼다. 배치 행은 그 배치가 펼친 Actor 모두다. 쿠킹처럼 굽는 레벨 인스턴스의 행과 그것을 가리키는 참조를 먼저 뺀다. 남겨 두면 인스턴스에 붙은 Actor의 층이 섞여 저장과 쿠킹의 판정이 갈린다. 셀의 `baseNavigation`을 적는 쪽도 같은 판정 함수를 쓴다. Navigation은 층을 모르고 Actor 목록만 받는다.
- **내보내기**: `NavigationSystem::ExportLevelData(level, excludedActors, out)`이다. 목록이 비면 지금처럼 편집 navmesh의 tile을 그대로 쓴다. 목록이 있으면 agent마다 다음을 한다.
  1. 뺄 Actor의 Component가 색인에 낸 상자와 링크 상자로 `AppendDirtyTiles`를 불러, 레벨 상자 안에서 바뀔 수 있는 좌표를 모은다.
  2. 그 좌표들의 입력 범위에 닿는 요소를 색인에서 모아 뺄 요소를 거르고, 한 번에 handle 순으로 수집한다. 링크 표에서도 뺄 Component의 링크를 거른다.
     남는 링크 가운데 끝점이 뺄 Actor 위에 떨어져 있던 것은 그 Actor를 무시하고 다시 투영한 점을 쓰고, 1의 좌표에 그 링크의 옛 상자와 새 상자를 더한다. 링크 표 자체는 바꾸지 않는다.
  3. `NavMeshBuilder::BuildSubset`이 편집 navmesh와 같은 원점·높이 범위·설정으로 그 좌표만 든 navmesh를 짓는다(worker와 함께).
  4. 데이터를 쓸 때 그 좌표는 새 navmesh의 tile을, 나머지는 편집 navmesh의 tile을 쓴다. 새로 지어 비면 그 좌표에는 tile이 없다.
  - 결과 byte는 뺄 Actor 없이 처음부터 지은 navmesh를 내보낸 것과 같다. 편집 World의 navmesh는 바꾸지 않는다.
  - 경계 volume은 층과 무관하게 모두 쓴다. 층에 따라 데이터의 상자가 바뀌면 주 데이터의 좌표 목록과 맞지 않는다.
  - 색인이 모든 요소를 따라가는 `Dynamic` World(편집 World는 늘 그렇다)만 목록을 받는다. 다른 World는 `Unsupported`다.
- **레벨 인스턴스의 안쪽 레벨**: 지금 편집 World에는 안쪽 레벨이 없다(`LevelInstanceActor`는 Game·Tryout World에서만 읽는다). Strata가 안쪽 레벨을 편집 World에 펼치는 단계는, 층을 물려받아 `baseNavigation`이 false인 셀에 구워질 안쪽 Actor도 이 목록에 넣어야 한다.
- **층의 종류**: 저장은 스트리밍을 켠 레벨에 층이 있는 행이 있을 때만 층 에셋을 열어 읽고, 저장이 연 패키지는 닫는다. Tryout은 셀을 나누려고 이미 읽은 값을 쓴다. 읽지 못하면 Warning을 남기고 저장된 navigation 데이터를 그대로 둔다(내비게이션 때문에 저장을 막지 않는다).
- **옛 데이터**: 목록이나 층을 바꾸고 편집 navmesh를 짓지 않은 채 저장하면 옛 데이터가 남고, 셀의 `baseNavigation`은 새 목록을 따른다. 이 세션에서 navmesh를 짓지 않은 모든 저장과 같은 규칙이고, 저장이 남기는 "저장된 데이터를 그대로 둔다" 로그가 이것도 알린다. 층 에셋의 종류만 바꿔도 레벨을 다시 저장해야 데이터가 바뀐다.
- Static 게임에서는 층을 켜도 navmesh가 바뀌지 않는다. UE와 같다. 층에 따라 길이 바뀌어야 하면 `DynamicModifiersOnly`의 modifier나 `Dynamic`을 쓴다.

## 8.9 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| NV9a | 형식 판 2, `NavLevelDataSplit`, 셀 나누기의 공간 자료(월드 스트리밍 3.11절). 쿠킹 출력은 아직 바꾸지 않는다(`Whole` 그대로) | WS7 |
| NV9b | `navigationChunkSize`, 쿠킹이 나눠 싣기, 셀 칸 읽기, `Main`·`Cell` 붙이기와 떼기, 살아 있는 좌표(8.6절), Tryout. 붙이는 시간은 NV9c와 함께 처음 빌드할 때 재서 push 전에 8.6절에 적는다 | NV9a |
| NV9c | `baseNavigation` 칸, `DynamicModifiersOnly`(8.7절) | NV9b |
| NV9d | `baseNavigationLayers`(8.8절) | NV9c |
| NV9e | 셀 tile을 여러 프레임에 나눠 붙이고 떼기, tile을 다시 잇지 않는 자리 키우기(ND71·ND72, 8.6.1절, 8.6.2절) | NV9d |

나눠 쓰는 쿠킹과 읽는 로더를 같은 단계에 둔다. 따로 두면 그 사이에 쿠킹한 스트리밍 맵에는 navmesh가 없다. NV9b만 있으면 `DynamicModifiersOnly` 맵에서 셀이 오를 때 옆 tile을 불필요하게, 또는 형상이 모자란 채 다시 지으므로 NV9b와 NV9c는 한 번에 push한다.

## 8.10 시험

- **NV9a**
  - 형식: 세 kind 왕복, 8.3절 검사 위반마다, 판 1 `Unsupported`, 모든 위치의 byte 변이에서 Fatal 없음.
  - 묶음: tile마다 묶음 하나에만 든다. 중심이 칸 경계에 정확히 있는 tile, 음수 칸, tile 폭이 다른 agent 둘, 원점이 다른 agent 둘, 칸보다 큰 tile, 칸 크기 0, 할당 실패.
  - 상자: 배치 상자가 UE 식과 같고, 내용 상자가 든 tile을 모두 덮는다.
  - 셀 나누기: 묶음이 Actor 셀에 합쳐짐, 묶음만 든 셀, 여러 묶음이 한 셀에 모임, 입력 순서를 섞어도 같은 결과, 유효하지 않은 상자의 issue.
- **NV9b**
  - 쿠킹: 주 데이터의 좌표 목록 = 셀 데이터 tile의 합 = 원본 tile. 두 번 쿠킹한 byte가 같다. sidecar와 패키지 안 bulk. 손상된 데이터는 Warning 뒤 데이터 없음. 스트리밍하지 않는 레벨은 `Whole` 그대로. 칸 크기를 바꾸면 다시 쿠킹한다. `clientOnlyVisible` 주 격자의 Warning.
  - Actor도 배치도 없는 셀: 쿠킹 → 읽기 → 편입 → 내리기 → 다시 편입.
  - 쿠킹한 맵에서 셀이 오르면 그 tile만 붙고 내려가면 떨어진다. 형상 빌드는 0번이다.
  - 모든 셀이 오른 navmesh의 경로가 나누지 않은 데이터의 경로와 같다.
  - 한 번도 오르지 않은 셀을 지나는 경로와 raycast가 `needsStreaming`이다. 셀이 오르면 표지가 없다.
  - 자리 키우기, 주 데이터의 지문이 다름(셀마다 알리지 않음), 셀 데이터의 지문·좌표가 다름, 주 데이터 없는 맵의 Warning 한 번, 경계 volume 없는 맵은 Warning 없음, 상자만 있고 tile이 없는 맵, 주 Level을 먼저 내림, 읽기 실패(셀은 navigation 없이 편입).
  - 셀을 붙이면 그 좌표에서 돌던 job의 결과를 버린다(job gate hook).
  - 옛 셀이 남은 채 원점이 다른 맵으로 바꿈. 그 뒤 옛 셀이 내려가도 새 맵의 tile과 미상주 집합이 그대로다.
  - 따로 편입한 레벨 인스턴스의 `Whole`과 셀 tile이 같은 좌표에 쌓임.
  - 셀을 붙이는 동안 무관한 좌표의 job 결과가 살아남음(job gate hook).
  - 전용 서버 방식(모든 셀)에서 tile이 모두 붙는다.
  - Tryout: 편집 navmesh로 나눈 셀 tile이 쿠킹과 같다. 짓지 않은 편집 World는 저장 데이터를 쓴다. 둘 다 없으면 Warning이다. 셀 갱신(Sparks reload) 뒤에도 다시 올린 셀의 tile이 같다.
- **NV9c**: 8.7절 규칙마다 하나 이상이다.
  - 저장 셀의 modifier·링크·nav 관여 Component가 오르내려도 저장한 그대로인 tile과 저장할 때 빈 좌표를 다시 짓지 않는다.
  - 옆 셀 형상 없이 다시 지은 tile이 그 셀이 오르면 고쳐진다.
  - 문 modifier를 끄기·옮기기·파괴한 뒤 tile이 든 셀만 내렸다 올려도 바뀐 결과가 남는다. tile이 내려가 있는 동안 바꿔도 같다.
  - 옮긴 저장 modifier의 셀을 내리면 옮겨 간 자리가 풀린다.
  - 실행 중 만든 modifier와 링크가 나중에 붙은 tile에 반영된다.
  - job이 도는 동안 옆 셀이 올라옴(job gate hook으로 순서 고정).
  - 저장할 때 빈 좌표에 실행 중 지은 tile이 그 형상의 셀이 내려가면 지워진다.
  - 층에 든 셀의 modifier는 오르내릴 때마다 반영되고, 형상은 어느 쪽 고정 시점에도 들어가지 않는다.
  - 게임이 파괴한 구멍과 같은 프레임에 그 셀이 내려감, 자기 tile이 없는 저장 셀의 형상, 한 Tick 안 통지 순서.
  - 시작 전에 편입한 셀, 전체 다시 짓기 요청의 범위와 처리하지 않은 바뀜(구멍·nav 관여 Component·링크), 새 주 데이터가 집합을 비움.
  - 한 프레임 안에 맵을 바꿀 때 앞 맵의 통지가 새 주 데이터의 앞과 뒤에 옴, 그때 남아 있던 영구 Level의 요소.
  - 나누지 않은 데이터를 쓰는 agent와 나누지 않은 맵의 nav 관여 Component.
  - 쿠킹·로더·Tryout이 `baseNavigation`을 넘김.
- **NV9d**: 층에 든 벽이 저장 navmesh를 막지 않음, 목록에 든 층은 막음, 두 층 가운데 하나만 목록에 있어도 막음, 층이 섞인 묶음은 막음, `Editor` 층에만 든 벽은 막음, 편집 World navmesh는 그대로, 목록에 없는 층 저장 오류.
  - 내보내기: 벽·modifier·링크를 뺀 byte가 그것 없이 지은 byte와 같다(좌표가 떨어진 여럿, agent 둘, 층에 든 바닥은 좌표가 비워짐). 목록이 비면 지금과 같은 byte. 뺄 받침 위로 떨어지던 남는 링크는 바닥에 닿는다(받침이 navigation 형상이든 아니든). 레벨 상자 밖만 바꾸는 Actor, 이미 없는 Actor handle, `Static` World의 `Unsupported`.
  - 저장: 배치가 펼친 Actor가 모두 목록에 듦, 굽는 인스턴스에 붙은 Actor는 층이 섞이지 않고 따로 읽는 인스턴스에 붙은 Actor는 섞임, 스트리밍을 끈 레벨은 빈 목록, 저장이 연 층 패키지가 닫힘, 읽을 수 없는 층의 Warning. Tryout이 저장과 같은 목록을 넘김.

- **NV9e**
  - 나눠 붙이기: 상한보다 큰 셀이 Tick마다 상한만큼 붙고, 끝난 navmesh의 byte가 한 번에 붙인 것과 같다. 상한 0은 편입 안에서 끝난다. 셀 둘이 상한을 나눠 쓴다. agent 둘.
  - 붙는 동안: 남은 좌표를 지나는 경로는 `needsStreaming`이고, 다 붙으면 표지가 없다. `HasPendingLevelTiles`.
  - 한 번에 끝내는 때: BeginPlay 전 편입, `BlockTillStreamed` 끝, 새 주 데이터.
  - 내리기: 붙이는 중에 내림(붙인 것만 뗀다), 내리는 중에 같은 셀을 다시 올림, 떼는 중인 셀 위에 다른 레벨의 `Whole`을 쌓음, 붙이는 중인 셀 위에 `Whole`을 쌓아도 한 번에 붙인 것과 같은 byte, 떼는 중인 tile은 다시 짓지 않음, Level이 World에서 사라진 뒤에도 떼기가 끝남, 붙이는 중에 주 Level이 내려감.
  - 손상: 뒤쪽 tile의 내용 손상과 목록에 없는 좌표는 그 셀의 tile을 모두 떼고 Warning 한 번. 틀의 손상은 편입 때 버린다.
  - 바뀐 좌표: 줄에 있는 동안 바뀐 좌표가 붙은 뒤 다시 지어진다. 붙인 좌표의 job 결과를 버리고 무관한 좌표의 결과는 남는다.
  - byte 소유: 넘겨받은 byte는 다 붙으면 놓고, 가리키는 byte는 Level이 있는 동안만 읽는다.
  - 자리 키우기: 키운 뒤 tile ref·salt·link·질의 결과가 그대로이고 자리 순서로 새 tile이 붙는다. 뗀 tile의 옛 ref는 죽은 채다. 비동기 문맥과 crowd가 다시 묶지 않고 이어 간다. 잘못된 크기는 `InvalidArgument`다.
  - 설정: 음수 거부.

## 8.11 UE와 다른 점(6.11절에서 이어짐)

60. 셀이 오르내려도, 실행 중 바뀜이 닿은 tile은 다시 짓는다(ND68). UE는 저장 요소면 늘 무시하고, tile을 붙인 뒤 남아 있는 요소만 다시 본다. 그래서 UE에서는 실행 중 파괴한 저장 modifier가 tile을 다시 붙이면 되살아난다.
61. tile은 묶음 하나에만 든다(ND62). UE는 경계 tile을 이웃 묶음에도 담는다.
62. 쿠킹이 묶음을 만든다(ND61). UE는 편집기 commandlet이 Actor로 저장한다.
63. 올라오지 않은 셀의 tile 좌표를 주 데이터가 가진다(ND64). UE에는 없다.
64. 셀의 tile을 여러 Tick에 나눠 붙이고 뗀다(ND71). UE는 묶음 Actor의 BeginPlay·EndPlay에서 한 번에 한다.
