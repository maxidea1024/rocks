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
| ND63 | 셀 자리 | 묶음은 Actor가 없는 "공간 자료"로 셀 나누기에 들어간다(월드 스트리밍 3.11절). 주 격자, 층 없음, 공간 로드다. 셀을 고르는 상자는 UE와 같다(칸 XY를 1 cm 줄이고 Z는 tile 범위를 1 cm 넓힘). 스트리밍 판정에 쓰는 내용 상자에는 칸 밖으로 나온 tile까지 넣는다 | 같은 배치 규칙을 쓰면 UE와 같은 셀에 들어간다. 내용 상자가 tile을 모두 덮어야 소스가 tile에 닿았을 때 셀이 켜진다 |
| ND64 | 주 데이터 | 주 Level 데이터에는 경계 상자 전부와 "셀에 있는 tile 좌표 목록"을 두고 tile은 두지 않는다. 붙일 때 그 좌표를 모두 미상주 집합(ND22)에 넣는다 | 한 번도 올라오지 않은 셀의 tile에 막힌 경로도 `needsStreaming`으로 알린다. ND22가 CR22에 미뤄 둔 World 단위 tile 목록이다 |
| ND65 | 원점·계획 | navmesh는 주 데이터의 원점과 높이 범위로 만든다. 셀 데이터는 같은 원점이다 | 셀을 붙이는 순서와 상관없이 원점이 같고 tile을 옮기지 않는다 |
| ND66 | 자리 | navmesh의 처음 tile 자리는 좌표 목록 크기와 `NavStreamingInitialTiles`(16,384) 가운데 작은 값이다. 모자라면 5.5절 규칙으로 두 배씩 키운다 | 맵 전체만큼 미리 잡으면 큰 맵에서 빈 자리만 수백 MB가 된다 |
| ND67 | 데이터 없는 맵 | 주 데이터가 없는 스트리밍 맵은 형상으로 짓고 Warning을 한 번 낸다: 시작 뒤 올라오는 셀에는 navmesh가 없다. 셀마다 다시 알리지 않는다 | 지금 규칙(ND20)대로면 셀마다 "데이터 없음"을 알린다 |
| ND68 | 셀 통지 | `DynamicModifiersOnly`에서 셀이 오르내려 생긴 등록·해제는, 저장 navmesh에 든 요소이고 그 tile이 저장한 그대로면 다시 짓지 않는다. 실행 중에 다시 지은 tile이면 다시 짓는다 | 앞 조건은 UE와 같다. 뒤 조건은 다르다(차이 60): Rocks는 tile cache layer 대신 World 형상으로 다시 지으므로, 옆 셀이 없을 때 다시 지은 tile은 그 셀이 올라오면 고쳐야 한다 |
| ND69 | 층에 든 Actor | 저장 navmesh에는 층이 없는 Actor와 `WorldStreamingSettings::baseNavigationLayers`의 층에 든 Actor만 넣는다. `Editor` 종류 층은 층이 없는 것으로 본다(쿠킹이 뺀다) | UE `BaseNavmeshDataLayers`. 지금 저장은 편집 World의 모든 Actor로 지은 navmesh를 내보내므로, 켜지 않은 층의 벽도 길을 막는다 |
| ND70 | Tryout | 스트리밍을 켠 Tryout은 편집 World에서 내보낸 데이터를 나눠 쓴다. 편집 World가 navmesh를 짓지 않았으면 레벨 에셋에 저장된 데이터를 쓴다. 둘 다 없으면 ND67이다 | 형상으로 지으면 시작할 때 올라온 셀 밖에는 navmesh가 없다. 쿠킹한 게임과 결과도 다르다 |

`Dynamic` World와 활성 tile 모드(invoker)는 지금처럼 저장 데이터를 쓰지 않고 올라온 형상으로 짓는다(차이 27). 셀 데이터도 Debug 로그만 남기고 쓰지 않는다.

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
// 묶음 하나다. agents[i].tiles는 원본 agent i의 tile 번호다.
struct NavTileChunk {
    Box<double> placement;   // 셀을 고르는 상자(ND63)
    Box<double> content;     // 든 tile을 모두 덮는 상자
    // agent마다의 tile 번호 구간
};

// whole(kind Whole)의 tile을 chunkSize 칸으로 묶는다. (칸 y, 칸 x) 순이고 빈 묶음은 없다.
// 오류: InvalidArgument(chunkSize ≤ 0, kind가 Whole이 아님, 칸 번호가 2^53을 넘음), OutOfMemory.
Result<void> BuildNavTileChunks(const NavLevelData& whole, double chunkSize,
                                Array<NavTileChunk>& out) noexcept;

// 주 데이터를 쓴다. chunks에 든 tile은 좌표 목록으로 간다.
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
2. 스트리밍 레벨이면 셀 나누기가 `BuildNavTileChunks`로 묶음을 만들어 공간 자료로 넣는다. 묶음만 든 셀도 생긴다. 그 셀의 본문은 Actor가 없는 `Level`이다.
3. 셀마다 `WriteNavCellData`의 byte를 `StreamingCellRecord`의 새 칸 `navigationData`·`navigationCodec`·`navigationRawBytes`에 둔다. 배치와 codec은 셀 본문과 같다.
4. 주 `navigationData`는 `WriteNavMainData`의 byte다.
5. 데이터를 열거나 나누지 못하면 지금처럼 Warning을 내고 navigation 데이터 없이 쿠킹한다. 할당 실패와 셀 배치 오류는 쿠킹을 멈춘다.
6. tile이 하나도 없는 데이터(경계 volume이 없는 레벨 등)는 나누지 않고 `Whole` 그대로 옮긴다.

- `navigationChunkSize`는 EditorOnly 칸이다. 저장·쿠킹 검사는 `enabled`일 때 1 미만이면 `InvalidStreamingSettings`다. 값은 본문 해시로 쿠킹 키에 든다. 처리기 버전 Guid를 올린다.
- 굽는 레벨 인스턴스(월드 스트리밍 3.8절)의 안쪽 레벨 데이터는 쓰지 않는다. 편집 World의 navmesh가 안쪽 형상까지 보고 지은 바깥 레벨 데이터만 나눈다. 경계 volume은 바깥 레벨의 것만 세므로(ND16), 안쪽 레벨에만 있는 경계는 navmesh를 만들지 않는다.
- 쿠킹 보고 로그에 묶음 수, navigation byte가 가장 큰 셀의 이름과 byte 수를 더한다.

## 8.5 로드

- `LevelLoader`의 셀 요청이 셀 칸의 navigation 데이터를 본문과 함께 읽고 worker에서 푼다. 실패는 주 Level과 같다(Warning 뒤 데이터 없이 편입).
- 읽은 byte는 `PreparedLevel`이 편입까지 쥔다. `Loaded`로 기다리는 셀은 tile을 붙이지 않는다. UE도 `Activated`(BeginPlay)에서만 붙인다.
- Tryout은 레벨을 뜰 때(`EncodeLevelStreamingForTryout`) `TryoutLevelBody`에 navigation byte를 담고(ND70), 셀을 나눌 때 같은 함수로 나눠 `TryoutLevelCells`에 셀마다 둔다. 스트리밍을 켜지 않은 Tryout은 지금처럼 형상으로 짓는다.

## 8.6 붙이기와 떼기

`OnLevelAdopting(level, data)`에서 셀 Level인지는 `World::GetLevelStreamingCell(level) >= 0`으로 안다.

- **주 데이터(`Main`)**
  1. 5.5절 붙이기와 같이 agent를 맞추고 지문을 본다.
  2. 주 데이터의 원점·높이·상자로 빈 navmesh를 만든다(ND65·ND66). 이미 형상으로 지은 navmesh가 있으면 5.5절의 base 규칙을 따른다.
  3. 좌표 목록을 미상주 집합에 넣고, agent 기록에 "주 데이터가 있는 agent"와 주 Level을 적는다.
  - 데이터 모드다(ND20). 붙은 tile이 없어도 형상으로 짓지 않는다.
- **셀 데이터(`Cell`)**
  1. 주 데이터 기록이 없으면 붙이지 않는다. 주 데이터를 버릴 때 이미 Warning을 냈으므로 Debug 로그다.
  2. agent마다 주 데이터 기록과 이름·지문·원점·tile 폭이 같아야 한다. 다르면 그 agent를 Warning과 함께 버린다. 셀마다 지문을 다시 계산하지 않고 주 데이터에서 읽은 값과 견준다.
  3. 좌표가 주 데이터의 목록에 없으면 그 agent를 Warning과 함께 버린다(다른 쿠킹의 셀).
  4. tile을 붙이고 미상주 집합에서 뺀다. 쌓기의 주인은 셀 Level이다.
  - 셀 데이터에는 상자가 없으므로 경계를 고치지 않는다(`RefreshLevelBounds`를 부르지 않는다).
  - 셀에 데이터가 없으면 아무것도 하지 않는다. 그 셀에 navigation tile이 없다는 뜻이다.
- **셀 떼기**: 5.5절과 같다. 빈 좌표는 미상주 집합으로 돌아간다.
- **주 Level 떼기**: 주 데이터 기록과 상자를 빼고, 아직 붙지 않은 목록 좌표를 미상주 집합에서 뺀다. 그 뒤에 내려가는 셀의 좌표는 미상주로 남기지 않는다. 맵이 사라졌으므로 기다려도 오지 않는다.
- 주 Level이 아닌 `Level`에 `Main`이나 `Cell`이 오거나, 셀 Level에 `Whole`·`Main`이 오면 Warning을 내고 쓰지 않는다.
- 옮긴 레벨(레벨 Transform)은 스트리밍 레벨이 될 수 없으므로 여기서 다루지 않는다.

비용: 셀 하나를 붙이는 일은 편입 한 번 안에서 끝난다(시간 예산은 셀 단위다 — 월드 스트리밍 4.6절). 기본값이면 묶음 하나에 tile이 최대 약 10,500개(1,024 m 칸, 10 m tile)라 한 프레임에 붙이기에 클 수 있다. NV9b에서 재고 이 절에 적는다. 한 프레임 예산을 크게 넘으면 묶음을 여러 프레임에 나눠 붙이는 단계를 더한다.

## 8.7 `DynamicModifiersOnly`(NV9c)

5.5절 NV5d 규칙에서 "그 레벨에 데이터가 붙었다"를 스트리밍 맵에서는 "주 데이터가 있다"로 읽는다. 요소가 든 셀과 그 요소가 닿는 tile이 든 셀이 다를 수 있기 때문이다.

1. **저장 요소**: 셀 Level이나 주 Level의 저장 Actor(배치가 펼친 Actor 포함)가 가진 요소이고, 그 셀에 층이 없거나 층이 모두 `baseNavigationLayers`에 있으면 저장 navmesh에 든 요소다. 실행 중에 만든 Actor는 아니다.
2. **오를 때**: 편입 창 안에서 온 저장 요소의 등록·값 바뀜·이동은, 닿는 좌표 가운데 "저장한 그대로인 tile"을 빼고 쌓는다.
3. **내려갈 때**: 셀이 내려가며 온 저장 요소의 해제도 같다. 지금은 해제를 늘 쌓으므로 `OnLevelRemoving`이 받은 셀 Level을 "내리는 중 레벨" 집합에 넣고, 그 Level이 파괴될 때 뺀다. 스트리밍하지 않는 레벨의 해제는 지금처럼 쌓는다.
4. **저장한 그대로인 tile**: agent마다 "다시 지은 좌표" 집합을 둔다. 실행 중 다시 지은 tile을 commit하면 넣고, 저장 tile을 붙이거나 떼면 뺀다. 쌓기에 있고 이 집합에 없으면 저장한 그대로다.
5. **붙인 뒤**: 저장 요소가 아닌 색인 요소(실행 중에 만든 modifier, 층에 든 modifier)가 방금 붙인 tile에 닿으면 그 좌표를 쌓는다. 붙인 좌표 전체를 덮는 상자로 색인을 한 번 묻고 좌표마다 거른다.
6. **살아 있는 좌표**: 미상주 집합에 있는 좌표는 경계 안이어도 짓지 않는다. 주 데이터의 경계가 맵 전체라 지금 판정(`TileLive`)만으로는 올라오지 않은 셀 자리에 tile이 생긴다. 저장할 때 비어 있던 좌표는 목록에 없으므로 지금처럼 짓는다.
7. **형상 고정**: 고정 뒤 편입한 셀의 형상은 주 데이터가 있으면 고정 형상에 더하고, 셀이 내려가면 뺀다(5.5절 그대로).

한계: 다시 짓는 tile에 닿는 형상이 아직 올라오지 않은 셀에 있으면 그 형상 없이 짓는다. 그 셀이 올라오면 4번에 따라 다시 짓는다.

## 8.8 저장 navmesh에 드는 층(NV9d)

- `WorldStreamingSettings`에 `Array<SoftObjectRef<WorldLayerAsset>> baseNavigationLayers`(EditorOnly, 기본 빈 목록)를 더한다. 맵 `layers`에 없는 층은 저장 검사가 `InvalidStreamingSettings`로 막는다.
- 내보내기는 스트리밍 레벨에서 빼야 할 요소(층이 있고, 그 층이 `Runtime` 종류이며 목록에 없는 Actor의 요소)가 닿는 좌표를 모은다. 그 좌표만 그 요소를 뺀 입력으로 다시 지어 데이터에 담는다. 편집 World의 navmesh는 바꾸지 않는다.
- 층의 종류는 부르는 쪽(LevelAssetsEditor)이 읽어 "뺄 Actor" 목록으로 넘긴다. Navigation은 층 에셋을 모른다.
- Static 게임에서는 층을 켜도 navmesh가 바뀌지 않는다. UE와 같다. 층에 따라 길이 바뀌어야 하면 `DynamicModifiersOnly`의 modifier나 `Dynamic`을 쓴다.

## 8.9 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| NV9a | 형식 판 2, `NavLevelDataSplit`, 셀 나누기의 공간 자료(월드 스트리밍 3.11절), `navigationChunkSize`, 쿠킹 | WS7 |
| NV9b | 셀 칸 읽기, `Main`·`Cell` 붙이기와 떼기(Static), Tryout, 붙이는 시간 측정 | NV9a |
| NV9c | `DynamicModifiersOnly`(8.7절) | NV9b |
| NV9d | `baseNavigationLayers`(8.8절) | NV9a |

## 8.10 시험

- **NV9a**
  - 형식: 세 kind 왕복, 8.3절 검사 위반마다, 판 1 `Unsupported`, 모든 위치의 byte 변이에서 Fatal 없음.
  - 묶음: tile마다 묶음 하나에만 든다. 중심이 칸 경계에 정확히 있는 tile, 음수 칸, tile 폭이 다른 agent 둘, 원점이 다른 agent 둘, 칸보다 큰 tile, 칸 크기 0, 할당 실패.
  - 상자: 배치 상자가 UE 식과 같고, 내용 상자가 든 tile을 모두 덮는다.
  - 셀 나누기: 묶음이 Actor 셀에 합쳐짐, 묶음만 든 셀, 여러 묶음이 한 셀에 모임, 입력 순서를 섞어도 같은 결과.
  - 쿠킹: 주 데이터의 좌표 목록 = 셀 데이터 tile의 합 = 원본 tile. 두 번 쿠킹한 byte가 같다. sidecar와 패키지 안 bulk. 손상된 데이터는 Warning 뒤 데이터 없음. 스트리밍하지 않는 레벨은 `Whole` 그대로. 칸 크기를 바꾸면 다시 쿠킹한다.
- **NV9b**
  - 쿠킹한 맵에서 셀이 오르면 그 tile만 붙고 내려가면 떨어진다. 형상 빌드는 0번이다.
  - 모든 셀이 오른 navmesh의 경로가 나누지 않은 데이터의 경로와 같다.
  - 한 번도 오르지 않은 셀을 지나는 경로와 raycast가 `needsStreaming`이다. 셀이 오르면 표지가 없다.
  - 자리 키우기, 주 데이터의 지문이 다름(셀마다 알리지 않음), 셀 데이터의 지문·좌표가 다름, 주 데이터 없는 맵의 Warning 한 번, 주 Level을 먼저 내림, 읽기 실패.
  - 전용 서버 방식(모든 셀)에서 tile이 모두 붙는다.
  - Tryout: 편집 navmesh로 나눈 셀 tile이 쿠킹과 같다. 짓지 않은 편집 World는 저장 데이터를 쓴다. 둘 다 없으면 Warning이다.
- **NV9c**: 8.7절 규칙마다 하나 이상. 특히 옆 셀의 modifier가 내려갈 때 다시 짓지 않음, 다시 지은 tile은 다시 지음, 붙은 뒤 실행 중 modifier 반영, 미상주 좌표를 짓지 않음.
- **NV9d**: 층에 든 벽이 저장 navmesh를 막지 않음, 목록에 든 층은 막음, `Editor` 층은 막지 않음, 편집 World navmesh는 그대로, 목록에 없는 층 저장 오류.

## 8.11 UE와 다른 점(6.11절에서 이어짐)

60. 셀이 오르내려도, 실행 중에 다시 지은 tile은 다시 짓는다(ND68). UE는 저장 요소면 늘 무시한다.
61. tile은 묶음 하나에만 든다(ND62). UE는 경계 tile을 이웃 묶음에도 담는다.
62. 쿠킹이 묶음을 만든다(ND61). UE는 편집기 commandlet이 Actor로 저장한다.
63. 올라오지 않은 셀의 tile 좌표를 주 데이터가 가진다(ND64). UE에는 없다.
