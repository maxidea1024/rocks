# 3. 쿠킹

스트리밍 레벨(`streaming.enabled`)의 쿠킹은 레벨 쿠킹 처리기(LevelAssetsEditor `LevelCook`)가 한다. 결과는 **쿠킹 패키지 하나**다: 주 본문(항상 로드)과 셀 표, 셀마다 본문 bulk와 의존 목록을 담는다(WSD3 — UE는 셀마다 생성 패키지를 만든다). 셀 나누기 계산은 새 Developer 모듈 `WorldStreamingEditor`가 한다(`LevelCook`이 부른다).

## 3.1 입력과 검사

1. 편집기 Level 본문(Actor·Component·펼친 prefab 노드·배치 기록·펼친 노드 참조 행·componentData 행), `LevelAsset::streamingDescriptors`(2.5절), 주 Level `WorldSettings::streaming`.
2. 기술자 표 대조는 종류마다 한다(2.5절). 다르면 `CorruptData`, 진단 `StreamingDescriptorsStale`(asset = 레벨, 첫 어긋난 entity). 쿠킹은 표를 고쳐 쓰지 않는다.
   - `Actor` 행의 `entity` 집합 = EditorOnly를 뺀 본문 저장 Actor 집합. 행마다 `type`이 Actor 클래스와 같다.
   - `Placement` 행의 `entity` 집합 = 본문 배치 기록의 instanceGuid 집합.
   - `LevelAsset::streaming` = 본문 `WorldSettings::streaming.enabled`.
   - 본문에 있는 Actor 사이 강한·weak 참조는 모두 표의 `references`에 있어야 한다(표에만 있는 것은 괜찮다 — 묶음이 커질 뿐이다). 펼친 노드에서 나가는 참조는 본문에 없어 표만 믿는다.
   - 펼친 노드 참조 행이 있는 Actor는 표의 `references`에 `Placement` 행이 하나는 있어야 한다. 행의 대상은 펼친 Actor의 entity라서 쿠킹이 배치를 펼치지 않고는 어느 배치인지 알 수 없다. 없으면 저장할 때 그 노드를 찾지 못해 편집기가 지켜 둔 참조다([Prefab 16.45.16절](../Prefab/38-Pf10Stages.ko.md)). 다시 저장해도 같으므로 오류가 아니라 Warning `UnresolvedEntityReference`다 — 레벨마다 한 줄이고 수와 첫 Actor를 적는다.
   - 인스턴스 Guid를 읽는 hook이 없거나 Guid가 빈 배치 원소는 행이 없고 주 본문에 남는다.
   - 배치의 prefab이 레벨 저장 뒤에 바뀌면 bounds와 나가는 참조가 낡을 수 있다. 배치 기록의 `baseRevision`이 지금 원형과 다르면 Warning `StreamingPlacementStale`이다 — 레벨마다 한 줄이고 수와 첫 배치(인스턴스와 에셋 — 진단의 `related`도 그 에셋)를 적는다. 배치 쿠커의 `LevelPlacementCooker::FindStalePlacement`가 답한다(쿠킹은 계속한다 — prefab 하나를 고칠 때마다 모든 레벨을 다시 저장하게 하지 않는다).
3. 배치는 묶음·셀 규칙에서 Actor와 같게 다룬다.
4. 같은 Level 안이라 지형 이웃 조회(LP-D24)는 스트리밍 레벨이면 레벨 하나 안에서 끝난다 — 쿠커가 행을 셀로 나누는 것은 행 쿠킹 뒤다(3.7절).

## 3.2 묶음(cluster)

UE `GenerateObjectsClusters`(1.2.6절)와 같다. 묶음과 셀 배치(3.3절)는 `WorldStreamingEditor`의 순수 함수 `BuildStreamingPartition`이 한다. 로그를 쓰지 않고 경고를 `StreamingPartitionIssue` 목록으로 돌려주며, 쿠킹이 그것을 Warning으로 적는다. 셀 하나의 자리는 `PlaceInStreamingGrid`, 칸 상자는 `StreamingCellBounds`다.

1. 기술자 행을 꼭짓점으로, `references`를 무향 간선으로 본 연결 요소가 묶음이다. 같은 Level에 없는 entity를 가리키는 참조는 무시한다(정의상 생기지 않는다 — 진단 없음). 종류가 다른 두 행이 같은 entity를 쓰면 그것을 가리키는 행은 둘 다와 묶는다.
2. 묶음 안 어긋남을 고친다(UE `WorldPartitionStreamingGeneration.cpp:1693-1750`). 고침은 묶음 단위이고, 고칠 때마다 Warning 한 줄(묶음의 첫 entity·고친 칸):
   - `spatiallyLoaded`가 섞이면 묶음 전부 거짓.
   - 런타임 층 집합이 다르면 묶음 전부 층 없음.
   - 격자가 다르면 묶음 전부 기본 격자.
3. 묶음 bounds = 행 bounds 합집합. 묶음의 격자·공간 여부·층은 고친 뒤 공통 값이다.

## 3.3 셀 배치

격자마다 UE 느슨한 계층 격자(1.2.2절) 규칙 그대로다.

1. 공간 로드 묶음: bounds(2D면 Z를 0으로)에서 단계 `L = ceil(max(log2(maxLength / cellSize), 0))`, L > 0이고 단계 L−1 셀 밖으로 나간 최대 길이 < `cellSize / 4`면 L−1. 셀 좌표 = `floor((중심 − origin) / (cellSize × 2^L))`(2D면 Z 좌표 0). `maxLength` = bounds 축 길이 최댓값.
2. 공간 밖 묶음: 공간 밖 셀(좌표 없음).
3. 셀 열쇠 = (격자 번호, 공간 여부, L, x, y, z, 층 번호 정렬 목록). 같은 열쇠의 묶음은 한 셀이다 — **층 조합마다 다른 셀**(UE `...HashSetStreamingGeneration.cpp:83-107`). 셀 표도 이 순서로 정렬하고, 같은 격자 안에서는 공간 셀이 먼저다.
4. 단계 상한 `MaxStreamingCellLevel = 40`(2^40 × cellSize가 좌표 범위를 넘는다). 넘으면 `InvalidArgument`(묶음이 지나치게 크다). 칸 번호가 2^53을 넘거나, 행의 bounds가 유효하지 않거나, 같은 (종류, entity) 행이 둘이어도 `InvalidArgument`이고 어느 행인지 issue로 남긴다.
5. 셀 bounds = 셀 좌표 칸(2D면 Z는 ±`HalfWorldMax` — UE와 같다). 공간 밖 셀은 내용 bounds와 같다. 내용 bounds = 묶음 bounds 합. **소스 교차와 정렬은 내용 bounds를 쓴다**. UE 새 맵의 기본 `UseContent`와 같다(`SetDefaultValues` — `RuntimePartition.cpp:20-28`. 생성자의 `UseMinContentCellBounds`는 옛 자료 호환용이다). bounds 방식을 고르는 칸은 두지 않는다.

## 3.4 격자 고르기와 다른 기능의 격자

- Actor의 `runtimeGrid`가 격자를 고른다(2.3절). 지형 region은 지형이 정한 격자 이름을 `runtimeGrid`로 적는다(지형 격자 크기는 region 크기 — Terrain 9장, 셀 크기와 따로). 지형이 자기 격자를 쓰려면 맵 `additionalGrids`에 그 이름이 있어야 한다(없으면 기본 격자 + Warning — 2.3절).
- HLOD 격자(UE HLOD partition)의 셀은 보통 셀 뒤에 잇는다([HLOD](../Hlod/README.ko.md) 5장). 보통 셀의 번호와 내용은 HLOD가 있어도 그대로다.

## 3.5 항상 로드

공간 밖이고 층이 없는 셀은 **주 본문**이다(UE가 persistent Level로 옮기는 것과 같다 — 1.2.6절). 주 본문에는 그 Actor들과 Level 단위 객체(WorldSettings·레벨 스크립트·Level 소유 객체)가 든다. 공간 밖이지만 층이 있는 셀은 셀 표의 셀이다(층 상태로만 켜진다).

## 3.6 쿠킹 출력

셀의 하드 의존에는 그 셀에 든 Sparks 객체의 클래스가 본문에서 쓰는 에셋이 들어간다. 주 본문과 셀은 저마다 자기 객체의 몫만 갖는다([Sparks 출시](../SparksRelease.ko.md) 4.1절).

`LevelAsset`에 쿠킹 전용 필드를 더한다(`ReadOnly` — 에디터 소스에서는 비어 있다).

| 필드 | 형 | 뜻 |
| --- | --- | --- |
| `streamingCells` | `StreamingCellTable` | 셀 표(열쇠 순 — 3.3절 열쇠 비교, 결정적). 저장하는 모양은 3.12절이고, 셀 하나는 `ReadStreamingCell`이 `StreamingCellRecord`로 꺼낸다 |
| `streamingLayerTypes` | `Array<WorldLayerType>` | `WorldStreamingSettings::layers`와 같은 순서의 층 종류. 런타임은 층 에셋을 읽지 않으므로 쿠킹이 옮겨 적는다. 색인에 없는 층은 `Editor`다 |
| `hlodStreamingGrids` | `Array<StreamingGrid>` | HLOD 셀의 격자. 셀의 `grid`가 설정의 격자 수 + i면 이 표의 i다(HLOD 5.3절) |

기존 본문 필드(`body`·`bodyTypes`·`bodySubobjects`·`objectCount`·`actorCount`·`assetReferences`·`softReferences`·`entityLevels`·`componentData`·`navigationData`·`lightingData`)는 **주 본문**의 것이다.

`StreamingCellRecord`(`ROCKS_STRUCT`):

| 칸 | 형 | 뜻 |
| --- | --- | --- |
| `name` | `String` | 진단 이름 `<격자>_L<L>_X<x>_Y<y>[_Z<z>]` 또는 `<격자>_NonSpatial`, 층이 있으면 `_` + 층 번호들 |
| `grid` | `uint16` | 격자 번호(`WorldStreamingSettings::Grid` — 0이 주 격자) |
| `spatial` | `bool` | |
| `hierarchyLevel` | `uint8` | L. 공간 밖 셀은 `NonSpatialHierarchyLevel`(255 — UE도 최댓값, `...HashSetStreamingGeneration.cpp:166`) |
| `x`·`y`·`z` | `int64` | 칸 번호(공간 밖이면 0) |
| `layers` | `Array<uint16>` | `streaming.layers` 번호(정렬) |
| `cellMin`·`cellMax`·`contentMin`·`contentMax` | `Vec3d` | 3.3절 칸 상자와 내용 상자(cm). 스트리밍 판정은 내용 상자를 쓴다 |
| `priority` | `int32` | 격자 `priority` + 셀 층 `priority` 합 |
| `blockOnSlowStreaming`·`clientOnlyVisible` | `bool` | 격자 값 |
| `hlod` | `bool` | 내려간 먼 셀을 대신 그리는 셀인지다 |
| `hlodSources` | `Array<HlodCellSource>` | 든 `HlodActor`마다의 소스 셀 번호(entity 순, HLOD 5.3절) |
| `body`·`bodyCodec`·`bodyRawBytes`·`bodyTypes`·`bodySubobjects`·`objectCount`·`actorCount` | 주 본문과 같은 형 | 셀 본문(레벨 본문 인코딩 그대로 — 셀 Actor만) |
| `assets` | `Array<SoftObjectRef<>>` | 셀 본문이 Hard로 쓰는 에셋(주 본문의 `assetReferences`에 해당) |
| `softReferences` | `Array<SoftObjectRef<>>` | 셀 본문의 Soft 값 |
| `componentData` | `Array<LevelComponentData>` | 셀 Actor의 componentData 행 |
| `lightingPart`·`lightingCodec`·`lightingRawBytes`·`lightingTextures` | [Ignis 14.17.4절](../Ignis/14-Stages/14.17-IG13Details.ko.md) | 셀 Actor와 배치의 구운 조명과 그 텍스처. 주 본문의 몫은 `LevelAsset`의 같은 이름 칸에 있다 |
| `lightingVolume` | [Ignis 14.17.7절](../Ignis/14-Stages/14.17-IG13Details.ko.md) | 셀에 놓인 볼륨 라이트맵 벽돌의 byte |

배치 기록과 펼친 노드 참조 행은 에셋 칸이 아니라 본문 graph 안 `Level` 객체의 필드다(`Level.h` — `placements`·`expandedReferences`). 셀 본문의 `Level` 객체가 자기 셀 몫을 가진다.

셀 본문을 만드는 법: 쿠킹의 임시 Registry에서 EditorOnly를 뺀 뒤, 원래 `Level`의 `actors`·배치·참조 행을 셀별 새 `Level` 객체로 옮기고 하나씩 `EncodeLevelBody`한다. 원래 `Level`에는 주 본문 몫만 남는다. 나누기는 World API `SplitLevelForCells`(편입하지 않은 `Level` 전용)가 하고, 순서는 Strip → 배치 쿠커 → 나누기 → 본문마다 인코딩 → componentData 쿠킹이다. WorldSettings와 레벨 스크립트는 셀에 넣을 수 없다(저장이 두 Actor의 층을 적지 않는다).

규칙:

1. **셀 의존은 Soft로 적는다.** 주 패키지의 Hard 의존(`assetReferences`)은 주 본문의 것만이다. 셀의 Hard 에셋은 `assets`(Soft)에 두어 주 레벨과 함께 상주하지 않게 한다. 쿠커는 소스 간선(편집기 레벨의 Hard)을 따라 그 에셋을 쿠킹 대상에 넣는다. 매니페스트 검증은 대상 밖 Soft를 오류로 잡지 않으므로(로드 때 `NotFound`), 셀 `assets`가 모두 대상이라는 것을 쿠킹이 보장해야 한다. 레벨과 구운 레벨의 소스 간선은 대상 계산이 걷고, 그 Hard 대상이 색인에 없거나 NeverCook이면 쿠킹이 오류로 멈춘다. 저장한 의존 표에 없는 값은 레벨 처리기가 `MissingDependency`로 실패한다. NeverCook인 레벨은 걷지 않으므로 구울 수 없다(`NeverCookReferenced` 오류). 파생 에셋(저장 태그로 선언한 것 — AssetSystem 24.5절)도 같다: 셀 본문의 노드가 선언한 것은 그 셀의 `assets`에, 주 본문의 노드가 선언했거나 어느 노드도 선언하지 않은 것은 주 레벨의 `assetReferences`에 둔다(Terrain 9.8.4절).
2. 셀 본문 bulk는 주 본문과 같은 배치(sidecar가 있으면 sidecar)·같은 codec을 쓴다. 셀마다 범위 읽기 한 번이다(LevelLoader 본문 읽기와 같은 길).
3. 셀 표는 entity가 셀 하나에만 든다(셀 사이 중복 없음). 주 본문 entity와도 겹치지 않는다. 본문 인코딩은 강한 참조로 닿는 객체를 모두 담으므로, 인코딩 뒤 본문 노드의 Actor 집합이 그 셀(또는 주 본문)의 소속과 정확히 같은지 검사한다. 다르면 `CorruptData`(`StreamingDescriptorsStale`)다. 셀 Actor가 자기 `Level` 객체를 강한 참조로 가리켜도 같다(셀마다 `Level`이 다르다). weak로 가리키면 본문에서 null이 되므로 Warning이다.
4. `entityLevels`(SoftEntityId가 가리키는 레벨 — Prefab 14.8절)는 주 Level 것 그대로다(셀은 같은 레벨 에셋의 일부다 — 4.8절).
5. navigation 자료는 셀에 나눠 싣는다(3.11절). 구운 조명도 셀에 나눠 싣고 `lightingData`는 비운다. 조명 자료 패키지는 함께 쿠킹하지 않고 그 텍스처만 대상이다(Ignis 14.17.4절 IG13b). 유도 키에 조명 자료의 id와 콘텐츠 해시를 넣는다.
6. 쿠킹 키: 본문·기술자 표·WorldSettings 값은 이미 패키지 콘텐츠 해시에 든다. 처리기 버전 Guid를 올린다(출력 모양이 바뀜). 층 에셋은 Soft 의존이라 콘텐츠 해시에 들지 않는데 셀 나누기는 층의 종류(`layerType`)를 읽는다. 그래서 레벨 처리기의 유도 키에 저장한 의존 가운데 지금 색인에 있는 `WorldLayerAsset`의 수와 층마다 (id, 색인의 패키지 지문)을 쓴다. 층을 고치면 지문이, 지우면 수가 바뀌어 레벨을 다시 쿠킹한다. 저장할 때 없던 층은 의존 표에 없으므로, 나중에 만들면 레벨을 다시 저장해야 한다.
7. 상한: `streamingDescriptors`·`streamingCells`·`componentData`(레벨과 셀)는 원소 1,048,576개까지다(셀 표는 셀과 데이터 행 배열의 상한이다 — `Level::actors`·`MaxLevelObjects`와 같다). 배열 필드의 기본 상한 65,536이면 그보다 Actor가 많은 레벨을 저장하지 못한다.

셀 본문의 로드 검증: 지금 쿠킹 로드 검증(`CheckLevelActors`)은 모든 `Level`에 WorldSettings 하나를 요구한다. 셀 본문용 검증 지점 `LevelCheckPoint::CookedCell`을 더해 WorldSettings 0개·레벨 스크립트 0개를 요구한다(하나라도 있으면 진단 `DuplicateWorldSettings`·`DuplicateLevelScript` — 주 본문에 이미 있다 — 이고 로드는 `CorruptData`). 쿠킹도 셀 본문을 쓰기 전에 같은 검증을 돌린다. 편입 쪽은 주가 아닌 `Level`의 WorldSettings 0개를 이미 받는다.

## 3.7 행 나누기

- componentData 행(LevelPackage 7장)은 행 `entity`가 든 셀로 간다. 행은 레벨 전체의 행 표를 보는 쿠커가 한꺼번에 쿠킹한 뒤 나누므로, 쿠킹 행 키와 이웃 가장자리 hash는 나누기와 무관하다(3.1절 4).
- 펼친 노드 참조 행(Prefab 14.8절)은 referrer가 든 셀로 간다. 행은 weak 참조라 대상도 묶음 규칙(2.5절 `references`)으로 같은 셀이다. 그 참조가 표에 있는지는 3.1절 2가 본다(4.8절).
- 배치 기록은 기술자 행(3.1절 3)이 든 셀로 간다.

## 3.8 레벨 인스턴스 굽기(Prefab PF9d)

UE Partitioned(1.2.7절)에 해당한다. 바깥 레벨이 스트리밍 레벨일 때만 굽는다. 바깥 레벨이 스트리밍 레벨이 아니면 레벨 인스턴스는 지금처럼 로드 때 별도 Level로 편입한다(PF9b — UE도 World Partition이 아닌 World에서는 레벨 인스턴스를 레벨 스트리밍으로 연다).

1. `LevelInstanceActor`에 `ROCKS_PROPERTY(Edit) LevelInstanceRuntimeBehavior runtimeBehavior`를 더한다 — `Embedded`(기본, UE `Partitioned` — `LevelInstanceActor.cpp:33`) · `Standalone`(UE `LevelStreaming`). Prefab 34장 I1의 "칸을 두지 않는다"는 PF9d에서 바뀐다.
2. `Embedded` 인스턴스는 쿠커가 안쪽 레벨 소스를 의존 열기(`CookDependencyOpener`)로 열고 그 기술자 표·본문을 읽어, 안쪽 Actor를 바깥 Actor처럼 묶고 나눈다. 안쪽 레벨이 스트리밍 레벨일 필요는 없다(기술자 표는 모든 레벨에 있다 — 2.5절). 이 개정 앞에 저장해 표가 없는 레벨과 표가 낡은 레벨은 `CorruptData`다(3.1절 2와 같은 진단 — 다시 저장, asset = 안쪽 레벨). 안쪽 레벨의 `streaming` 설정(격자·층 목록)은 쓰지 않는다.
3. 안쪽 Actor의 바깥 값(UE `WorldPartitionStreamingGeneration.cpp:1221-1374`):
   - entity = PF9b 레벨 인스턴스 편입과 같은 유도(레벨 인스턴스 Guid 사슬 + 지역 entity — WE-D15). 실행 결과의 Entity ID가 Standalone과 같다. 셀 `Level`에는 인스턴스 Guid가 없어 실행 중 유도가 돌지 않으므로, 쿠킹이 안쪽 지역 값을 담은 자리를 모두 유도한 값으로 바꾼다(8번).
   - bounds·Transform = 인스턴스 levelTransform을 적용한 값(PF9a T1 규칙 — 편입과 같은 함수).
   - 인스턴스 levelTransform은 저장이 적은 값이다(`LevelAsset::embeddedLevels` — 7번). 인스턴스 Actor가 다른 Actor나 socket에 붙어 있으면 등록된 Component가 없는 쿠킹은 자리를 계산할 수 없다. 부모 없는 인스턴스는 본문의 상대 Transform과 대조해(`RemoveEmbeddedLevelActors`), 다르면 `StreamingDescriptorsStale`이다. 셀을 고를 bounds는 안쪽 행의 상자를 옮긴 것이다. 비균등 scale이면 가장 큰 배율을 모든 축에 쓴 어림이다. 편입 규칙이 성분별로 곱하므로 내용이 pivot에서 먼 Component는 이 상자를 벗어날 수 있다(행은 pivot을 모른다). UE도 안쪽 상자를 그대로 옮긴다.
   - 공간 로드 = 안쪽 값 AND 인스턴스 Actor 값. 격자 = 인스턴스 Actor 사슬의 합친 격자가 있으면 그것, 없으면 안쪽 값(가장 바깥에서 처음으로 비지 않은 값이 이긴다 — 1.2.7절). 층 = 안쪽 ∪ 인스턴스 Actor 층.
4. 중첩 `Embedded`는 되풀이로 내려간다. 순환(조상 레벨과 같은 에셋)은 `InvalidArgument`(PF9 순환 검사와 같은 진단). 깊이 상한은 Prefab `MaxPrefabEntityPathDepth`(64).
5. 인스턴스 Actor 자신은 쿠킹 출력에 없다(UE도 컨테이너 Actor를 셀에 넣지 않는다 — :958-967). 다른 Actor와의 관계는 다음과 같다.
   - 인스턴스 Actor의 root에 붙은 Component는 레벨 좌표의 자리를 지키며 부모 없는 Component가 된다. root가 아닌 Component나 socket에 붙었으면 자리를 계산할 수 없어 `Unsupported`다.
   - 인스턴스 Actor를 가리키는 weak 참조는 null이 되고, Component까지 포함해 Actor에 있는 `SoftEntityId`는 빈 값이 된다(값마다 Warning 로그). 게임에 없는 Entity를 가리키는 값을 남기면, 편집 본문을 한 번 더 검사하는 Tryout에서 레벨 스크립트의 값이 저장 위반이 된다. 배치 덮어쓰기 안의 값은 건드리지 않는다(실행 때 찾지 못할 뿐이다). 강한 참조는(그 Actor의 Component나 안쪽 `Level`을 가리켜도) 본문이 그 Actor를 담게 하므로 `InvalidArgument`로 멈춘다(참조를 지우거나 인스턴스를 `Standalone`으로 바꾸라고 알린다). 조용히 null로 바꾸면 Required 참조가 깨진다.
6. 안쪽 레벨의 WorldSettings·레벨 스크립트는 굽지 않는다. 이 둘을 가리키는 참조와 이 둘에 붙은 Component는 5번과 같이 다루되, 붙은 Component는 모두 `Unsupported`다(바깥 레벨 것만 — UE도 하위 컨테이너의 WorldSettings를 쓰지 않는다).
7. 의존과 쿠킹 키: 어느 인스턴스가 `Embedded`인지는 본문 안에 있어 색인만 보는 쿠커가 알 수 없다. 저장이 `Embedded` 인스턴스마다 한 행(`LevelInstanceRow` — 인스턴스 Actor의 entity, 레벨 에셋 id, root의 레벨 좌표 Transform)을 `LevelAsset::embeddedLevels`(EditorOnly, entity 순)에 적고, 레벨 에셋 id를 색인 태그 `Level.EmbeddedLevel`(중복 없음)로 낸다. 이 태그를 되풀이로 따라간 닫힘(중첩 포함)을 "굽는 레벨 집합"이라 한다. 바깥 레벨이 스트리밍 레벨일 때만(색인 태그 `Level.Streaming`) 쓴다.
   - 대상 계산: 처리기가 굽는 레벨로 가는 Soft 간선에 Follow로 답한다. 이 답만은 그 레벨이 스트리밍 레벨인지 보지 않는다 — 바깥에 구워지는 안쪽 레벨은 보통 스트리밍 레벨이 아닌데, 그 레벨이 다시 담은 레벨까지 따라가야 중첩한 레벨의 에셋이 대상에 든다. 안쪽 레벨의 Hard 에셋이 그 레벨을 거쳐 쿠킹 대상에 든다. 안쪽 레벨 자신의 쿠킹 패키지도 만들어진다(다른 비스트리밍 레벨이 쓸 수 있다).
   - 의존 부분집합 검사(LP4d): 허용 집합 = 바깥 레벨의 저장 의존 ∪ 굽는 레벨들의 저장 의존.
   - 쿠킹 키(`WriteDerivedKey`): 굽는 레벨마다 id와 콘텐츠 해시를 넣는다. 배치·componentData 쿠커의 키 입력도 굽는 레벨마다 넣는다. 태그가 가리키는 레벨이 색인에 없으면 `NotFound`다.
   - 본문의 실제 `Embedded` 집합이 `embeddedLevels` 행과 다르면 `StreamingDescriptorsStale`이다(태그는 같은 저장이 그 행에서 만든다).
8. 유도한 값으로 바꾸는 자리(편입하지 않은 사본에서 `RemapEntities`로 — 대응표 = 안쪽 저장 Actor와 펼친 노드 파생 값마다 지역 값 → 유도 값). 표에 없는 값(다른 레벨의 Entity ID)은 그대로다.
   - Actor의 `entityGuid`, 기술자 행의 `entity`·`references`(묶음 계산이 인스턴스 사이에서 섞이지 않게).
   - Actor·Component·배치 원소(wire payload 포함)의 `SoftEntityId`.
   - componentData 행의 `entity`, 펼친 노드 참조 행의 대상.
   - 조명 구움 키는 World 안 Entity Guid라 바꾼 `entityGuid`에서 그대로 나온다.
9. 안쪽 prefab 배치: 배치의 `instanceGuid`는 그대로 두고(바꾸면 펼친 값이 Standalone과 달라진다), `PrefabPlacement`에 쿠킹 전용 칸 `levelInstanceGuid`(기본 빈 Guid)를 더해 유도한 레벨 인스턴스 Guid를 적는다. spawn은 이 칸이 있으면 소유 `Level`의 인스턴스 Guid 자리에 이것을 쓴다.
   - 추적 열쇠 = `PrefabInstanceKey(levelInstanceGuid, instanceGuid)`. 같은 안쪽 레벨을 두 번 놓아도 부딪치지 않는다.
   - 펼친 Actor의 Entity ID = `DeriveGuid(LevelInstanceEntityDomain, levelInstanceGuid, 지역 값)`. 셀 `Level`은 유도하지 않으므로 spawn이 유도한 값을 넘긴다. 펼친 노드끼리의 `SoftEntityId`도 같은 값으로 다시 매긴다.
   - 소유 `Level`에 인스턴스 Guid가 있는데 이 칸도 있으면 `InvalidArgument`다.
   - 배치 Transform에는 인스턴스 levelTransform을 적용한 값을 적는다.
10. 구현 구조: 안쪽 레벨을 바깥 레벨과 같은 임시 Registry에 해석하고, 셀을 나누기 앞에서 바깥 `Level`에 합친다. 묶음·격자·셀 본문·componentData 옮기기는 합친 결과에 3.1–3.6절 규칙을 그대로 쓴다.
    - 바깥에서 안쪽으로 내려간다. 할 일 하나는 (안쪽 레벨, 레벨 인스턴스 Guid, levelTransform, 물려받은 격자·층·공간 로드, 조상 레벨)이고, 중첩 인스턴스를 만나면 바뀐 값으로 할 일을 더한다. 레벨 인스턴스 Guid는 Standalone과 같은 식으로 인스턴스 Actor의 World 안 Entity ID에서 유도한다(`LevelInstanceSubsystem::DeriveLevelInstanceGuid` — Prefab 34장 I3). 중첩 인스턴스 Actor는 바뀐 entity가 그 Entity ID다. 모두 바깥 `Level`에 바로 합치므로 감싼 값을 다시 감싸는 일이 없다.
    - 안쪽 레벨 하나의 순서: 레벨 에셋 열기 → componentData 행의 노드 찾기 → EditorOnly 객체 빼기 → 기술자 표를 본문과 대조(3.1절 2 — 저장한 행에는 EditorOnly Actor가 없다) → 중첩 인스턴스를 `embeddedLevels` 행과 짝짓기 → Entity 다시 매기기(8번) → 배치 쿠커 → `RemoveEmbeddedLevelActors`(5번) → `MergeEmbeddedLevel`(3번·6번) → 기술자·componentData 행 합치기.
    - 다시 매기기는 `RemapEntities`의 굽기 경로(`EntityRemapCallbacks::embed`)다. Actor와 펼친 노드의 새 값이 모두 `DeriveGuid(LevelInstanceEntityDomain, 레벨 인스턴스 Guid, 지역 값)`이다. 레벨 복제용 hook(`apply`)은 배치의 파생 틀을 비워 펼친 값이 Standalone과 달라지므로 쓰지 않고, 굽기용 hook(`EntityRemapPlacementHook::embed`)이 `levelInstanceGuid`와 Transform을 적는다.
    - 기술자 행의 `entity`와 `references`는 Actor 행·배치 행을 가리지 않고 같은 식으로 감싼다. 배치 행의 지역 값은 `instanceGuid`라, 감싸지 않으면 같은 안쪽 레벨을 두 번 놓았을 때 두 행이 같은 값이 된다. 나누기 앞의 대조는 `levelInstanceGuid`가 있는 배치 원소를 감싼 값으로 찾는다.
    - 굽는 레벨의 배치·componentData 쿠커는 그 레벨의 bulk 저장소로 읽는다(`CookDependencyOpener::BulkSource`).
    - 쿠커의 `CookContext`는 행이나 배치가 온 레벨의 것이다. 진단과 너겟 키가 그 레벨을 가리킨다.
    - 안쪽 레벨의 WorldSettings에 딸린 값(스트리밍 설정, 내비게이션·라이팅 설정)은 쓰지 않는다. 레벨 Actor에 실린 데이터(componentData)는 다른 Actor와 같이 옮긴다.
    - 레벨 배치(prefab)가 펼치는 레벨 인스턴스는 굽지 않는다. 쿠킹은 배치를 펼치지 않으므로 실행 때 별도 Level로 읽는다.
11. Tryout도 굽는다. Tryout 레벨을 뜰 때(`EncodeLevelStreamingForTryout` — 4.12절 1) 같은 합치기를 돌려, 편집 본문을 안쪽 레벨까지 든 편집 구성 본문으로 바꾼다. 뒤의 나누기·셀 읽기·Sparks reload는 안쪽 레벨을 모른다.
    - 바깥 레벨은 지금 편집 상태이고, 안쪽 레벨은 편집기 패키지 집합의 레벨 에셋(마지막으로 저장한 상태)이다. 뜬 뒤에 안쪽 레벨을 저장해도 섞이지 않는다.
    - componentData 행은 쿠킹하지 않는다. 행을 임시 객체에 읽고(LevelSave 용도) Tryout 용도 native 블록으로 다시 써 `TryoutLevelBody::nativeNodes`에 더한다. 뺀 인스턴스 Actor의 native 노드는 버린다. 읽지 못한 행과 대상 객체가 없는 행은 Error 한 줄이고 Tryout은 이어진다(4.12절 4와 같다). 쿠킹은 그런 행에서 멈춘다. 행 표 자체가 규칙에 어긋나면 Tryout도 멈춘다.
    - 배치 쿠커는 부르지 않는다(주 본문의 Tryout과 같다).
    - 층과 안쪽 레벨을 읽으려고 새로 연 패키지는 뜬 뒤 바로 닫는다. 다음 Tryout은 디스크의 새 저장을 읽는다.
    - Tryout World에 `WorldStreamingSubsystem`이 없어 통째로 편입할 때(4.12절)도 본문은 이미 구운 것이다. 안쪽 Actor의 Entity ID와 자리는 같고, 따로 된 안쪽 `Level`만 없다.
    - 쿠킹이 멈추는 레벨(낡은 저장, 고리, 강한 참조)은 Tryout 시작도 같은 오류로 실패한다.
    - 스트리밍을 켜지 않았거나 `tryout.world_streaming`을 끈 레벨은 굽지 않는다.

## 3.9 진단

| 코드 | 종류 | 뜻 |
| --- | --- | --- |
| `StreamingDescriptorsStale` | 오류(CorruptData) | 기술자 표와 본문이 다름 — 다시 저장 |
| `StreamingClusterFixed` | Warning | 묶음 어긋남 고침(3.2절 2) |
| `StreamingPlacementStale` | Warning | 배치의 prefab이 레벨 저장 뒤 바뀜(3.1절 2) |
| `UnresolvedEntityReference` | Warning | 저장할 때 prefab 노드를 찾지 못한 참조가 있음(3.1절 2) |
| `StreamingUnknownGrid` | Warning | 없는 격자 이름(격자마다 한 번) |
| `StreamingUnknownLayer` | Warning | 맵에 없는 층(층마다 한 번) |
| `StreamingCellTooLarge` | 오류(InvalidArgument) | 단계 상한 넘음 |
| `HlodOutOfDate` | Warning(쿠킹 설정 `failOnStaleHlod`면 오류) | HLOD를 구운 뒤 레벨이 바뀜 — 다시 굽는다([HLOD](../Hlod/README.ko.md) 5.4절) |
| `UnsupportedCycle` | 오류(InvalidArgument) | 굽기 순환 |
| `StaleIndexTags` | Warning | 본문의 노드가 선언한 파생 에셋이 저장 태그에 없음 — 그 노드가 있는 레벨을 다시 저장(3.6절 1). 구운 레벨이 있으면 로그가 그 id도 적는다 |
| `NeverCookReferenced` | 오류(InvalidArgument) | 쿠킹에서 뺀 레벨을 굽는 인스턴스(3.6절 1) |
| (로그만) | Warning | 뺀 Actor를 가리키는 `SoftEntityId`를 비움(3.8절 5) |

## 3.10 따로 읽는 레벨 인스턴스(WS7e)

굽지 않는 레벨 인스턴스는 실행 때 자기 레벨 패키지를 읽는다. `Standalone` 인스턴스, 스트리밍 레벨이 아닌 레벨의 인스턴스, 배치(prefab)가 펼치는 인스턴스가 그렇다. 둘을 맞춘다: 그 레벨을 쿠킹 대상에 넣기(1–3)와, 스트리밍 레벨에서 인스턴스 행의 상자를 안쪽 레벨의 크기로 바꾸기(4–5).

1. 저장은 따로 읽는 인스턴스마다 한 행을 `LevelAsset::standaloneLevels`(EditorOnly)에 적는다. 행은 `embeddedLevels`와 같은 구조체 `LevelInstanceRow`다. `entity`는 기술자 행의 `entity`라서, 배치가 펼친 인스턴스는 배치의 `instanceGuid`이고 한 배치에 여러 행이 있을 수 있다. 배치가 펼친 인스턴스는 `runtimeBehavior`와 무관하게 여기에 든다. 레벨 id는 색인 태그 `Level.StandaloneLevel`(중복 없음)로 낸다.
2. 레벨 쿠킹 처리기는 이 태그에 있는 Soft 간선에도 Follow로 답한다. `cookSoftReferences`와 무관하다. 배치 덮어쓰기로 바꾼 레벨은 그 레벨 패키지의 Soft 의존이라 같은 규칙에 든다.
3. prefab은 바꾸지 않는다. prefab 본문이 가리키는 레벨은 Hard 의존이라(LevelPackage 2.4절의 "다른 레벨은 Soft"는 레벨 규칙이다) 이미 대상에 든다.
4. 스트리밍 레벨의 쿠킹(과 Tryout)은 셀을 나누기 앞에서, 행이 있는 기술자 행의 상자를 안쪽 레벨 상자(3.8절 3의 규칙으로 옮긴 것)로 바꾼다. 크기가 있는 행(배치가 펼친 다른 Actor, 인스턴스 Actor 자신의 Component)이면 합친다. 구운 안쪽 레벨의 행도 옮기기 전에 같은 일을 한다.
   - 안쪽 레벨 상자는 그 레벨 기술자 행 상자의 합이다. 크기 0이고 `spatiallyLoaded`가 거짓인 행은 자리가 없는 것이므로 뺀다. 그 레벨의 `embeddedLevels`·`standaloneLevels` 행은 다시 안쪽 레벨의 상자로 센다. 레벨마다 한 번만 계산하고 기억한다. 고리에 든 레벨만은 어느 레벨 안에 있는지에 따라 상자가 다르므로 다시 센다(4096번을 넘으면 `CapacityExceeded`로 멈춘다).
   - 셀 수 있는 행이 없는 레벨, 색인에 없는 레벨, scale이 0이라 실행 때 읽지 못하는 인스턴스는 점을 그대로 둔다.
   - 자기로 돌아오는 레벨은 Warning을 남기고 세지 않는다. 실행 때 읽지 않는 레벨이다(Prefab 34장 I5). 굽기와 달리 쿠킹을 멈추지 않는다.
   - 스트리밍을 켠 안쪽 레벨도 Warning을 남기고 세지 않는다. 스트리밍 레벨은 주 Level로만 읽는다(2.1절 규칙 1). 그 레벨은 `Embedded`로 굽거나 스트리밍을 꺼야 게임에 나온다.
   - 안쪽 레벨은 레벨 에셋의 표만 읽고 본문은 풀지 않는다. 기술자 표가 없는 레벨(이 개정 앞에 저장)은 `StreamingDescriptorsStale`이다.
5. 상자가 안쪽 레벨의 저장에 달렸으므로, 스트리밍 레벨의 쿠킹 키에 `Level.StandaloneLevel`과 `Level.EmbeddedLevel`을 함께 따라간 닫힘의 id와 콘텐츠 해시를 넣는다(색인에 없는 레벨은 빈 해시). 굽지 않는 레벨에는 배치·componentData 쿠커 입력을 넣지 않는다.
6. 쿠킹은 본문의 레벨 인스턴스마다 저장한 행이 있고 같은 레벨을 가리키는지 본다. 이 개정 앞에 저장한 레벨은 행과 태그가 없어 2번을 지키지 못한다. 스트리밍 레벨과 그 안에 굽는 레벨은 `StreamingDescriptorsStale`로 멈추고, 스트리밍을 켜지 않은 레벨은 다시 저장하라는 Warning을 남기고 쿠킹한다.
7. UE와 다른 점: UE는 Soft 참조를 기본으로 쿠킹하므로 2번 같은 규칙이 없다. Rocks는 기본이 따라가지 않는 쪽(`cookSoftReferences` 거짓)이라 레벨 인스턴스만 골라 따라간다.

시험:

- `LevelStandalone_SaveWritesRows`, `LevelStandalone_SaveCopyRestoresRows`, `LevelStandalone_PlacementRows`(배치가 펼친 인스턴스 둘): 행, 태그, 복제, 사본 저장.
- `LevelEmbedded_CookTargetsFollowEmbedded`: `Standalone` 인스턴스의 레벨과 그 안쪽 레벨도 대상에 든다.
- `LevelStandalone_BoundsCoverInnerLevel`(구운 레벨 안의 `Standalone` 포함), `_BoundsCountNestedLevels`, `_BoundsKeepPoint`(빈 레벨·없는 레벨·고리), `_BoundsNeedSavedRows`, `_BoundsFollowScale`(균등·거울·비균등·0), `_BoundsCountCycleOnce`(바깥을 지나지 않는 고리), `_BoundsSkipStreamingLevel`, `_BoundsMergeIntoSizedRow`.
- `LevelStandalone_MissingRowsAreReported`: 6번의 두 갈래와 구운 레벨 안.
- `TryoutLevelEmbed_WidensStandaloneInstances`: 따로 읽는 인스턴스만 있을 때와 굽는 인스턴스가 함께 있을 때.
- `LevelEmbedded_KeyFollowsEmbeddedLevels`: 따로 읽는 레벨만 다시 저장해도 바깥 쿠킹 키가 바뀐다. `LevelEmbedded_KeyFollowsStandaloneClosure`: 중첩과 사라진 레벨.

## 3.11 공간 자료(WS8)

Actor는 아니지만 자리가 있어 셀에 나눠 실을 자료다. 첫 사용자는 navigation tile 묶음이다([내비게이션](../Navigation/08-StreamingCells.ko.md) 8장). 다른 기능도 같은 자리를 쓸 수 있다.

1. `StreamingPartitionInput`에 `regions`(`Span<const StreamingRegion>`)를 더한다. `StreamingRegion`은 상자 둘이다: 셀을 고르는 `placement`와 스트리밍 판정에 쓰는 `content`.
2. 공간 자료는 행과 묶지 않는다. 하나씩 주 격자에 3.3절 규칙으로 놓는다. 층이 없고 공간 로드다.
3. 같은 열쇠의 셀이 있으면 그 셀에 들어가고 없으면 새 셀을 만든다. 셀 내용 상자에 `content`를 합친다. `StreamingCellPlan::regions`가 든 자료의 입력 번호를 오름차순으로 가진다.
4. 공간 자료만 든 셀은 Actor가 없다. 본문은 빈 `Level`이고 편입·내림은 보통 셀과 같다. "빈 셀은 없다"는 규칙은 행도 공간 자료도 없는 셀이 없다는 뜻이 된다.
5. 상자가 유효하지 않거나 격자에 놓을 수 없으면 issue(`InvalidRegion`·`RegionOutOfRange`)를 남기고 `InvalidArgument`다. issue는 행 번호(`row`)가 아니라 새 칸 `region`에 자료 번호를 적는다. 진단을 만드는 쪽은 기술자 행을 읽기 전에 이 둘을 가른다.
6. 자료의 byte는 공간 자료를 넣은 기능이 셀마다 만들어 `StreamingCellRecord`의 자기 칸에 둔다. 셀 나누기는 내용을 모른다.
7. 넣는 기능은 둘이다: navigation 묶음(NV9)과 볼륨 라이트맵 벽돌(Ignis IG13e). 레벨 쿠킹이 이 순서로 한 입력에 잇고, 번호의 구간은 `LevelStreamingSplitState`(`NavigationRegions`·`VolumeRegions`)가 가른다. 기능은 `StreamingCellPlan::regions`를 바로 읽지 않는다.

## 3.12 셀 표의 저장 모양(WS9, 코드 작성 — 빌드와 재현 확인 전)

쿠킹한 레벨의 셀 표는 에셋 패키지의 그래프에 든다. 그 그래프의 한도는 레벨 본문의 한도보다 작아서, 셀이 많은 맵은 쿠킹에 실패한다. 셀의 뜻(3.6절)은 그대로 두고 저장하는 모양만 바꾼다.

### 3.12.1 문제

`StreamingCellRecord`는 struct 배열의 원소라 태그형 Record로 저장된다. 기본값도 적으므로 빈 목록만 든 셀도 필드를 59개 쓴다. 자기 칸 35개, `Vec3d` 넷의 12개, `BulkDataRef` 넷의 12개다. 여기에 타입 행마다 3개, subobject 행마다 3개, componentData 행마다 11개가 더해진다.

| 패키지 한도 | 값 | 걸리는 셀 수(계산) |
| --- | --- | --- |
| 그래프 필드 누계(`ObjectGraphLimits::maxTotalFields`) | 1,048,576 | 타입 4종인 셀(71개)이면 약 14,700 |
| 섹션 하나의 byte(`PackageMaxSectionBytes`) | 64 MiB | 같은 셀(에셋 6, Soft 참조 2)이 약 3.4 KB라 약 19,500 |
| 그래프 배열 원소 누계(`maxTotalElements`) | 4,194,304 | 셀마다 목록 원소 200개일 때 약 20,900 |

128 m 셀로 16 km 사방을 덮는 맵은 보통 셀 15,625개이고 HLOD 셀을 더하면 약 20,800개다(HLOD 설계의 요청 R11). 위 값은 코드로 계산한 것이다. 시험 `StreamingCellTable_LargeMapRoundTrip`이 실제로 실패하는 것을 먼저 확인하고 이 표를 잰 값으로 고친다.

### 3.12.2 견준 안

| 안 | 내용 | 판단 |
| --- | --- | --- |
| A. 한도 올리기 | 패키지 그래프의 필드 한도를 키운다 | 쓰지 않는다. 필드 한도를 풀어도 약 19,500개에서 섹션 64 MiB에 걸린다. 모든 에셋의 한도도 느슨해진다 |
| B. 셀 표를 bulk에 두기 | 레벨 본문처럼 따로 인코딩한 byte를 bulk 하나에 넣고 본문 한도로 읽는다(R11이 적은 안) | 쓰지 않는다. 패키지 저장기는 필드를 돌며 bulk 번호를 새로 매기고 Soft 의존을 모은다. bulk byte 안의 `BulkDataRef`와 `SoftObjectRef`는 보지 못하므로 둘은 어차피 그래프에 남겨야 한다. 읽을 때 푸는 단계도 새로 생긴다 |
| C. 셀 표를 평평한 배열로 펴기 | 숫자는 `Packed` struct 배열로, 목록은 모든 셀의 것을 이은 배열과 구간으로 저장한다 | **고른다.** 새 형식이나 읽기 단계가 없고 이미 있는 저장 방식([숫자 struct 배열](../PackedStructArray.ko.md))만 쓴다. 셀 수에 따라 느는 필드는 `BulkDataRef`뿐이다 |

UE는 셀의 내용을 셀마다 만든 패키지에 두고 맵 쪽에는 셀 목록만 둔다(`WorldPartitionRuntimeLevelStreamingCell.h`, `WorldPartitionRuntimeSpatialHash.h`의 `GridCells`). Rocks는 레벨 하나가 쿠킹 패키지 하나라는 결정(WSD3)을 지킨다.

### 3.12.3 모양

`LevelAsset::streamingCells`의 형을 `StreamingCellTable`(`ROCKS_STRUCT`)로 바꾼다.

| 칸 | 형 | 내용 |
| --- | --- | --- |
| `cells` | `Array<StreamingCellRow>`, `Packed` | 셀의 숫자 칸 전부, bulk 번호 넷, 목록마다의 시작과 수. 순서는 지금과 같다 |
| `names` | `Array<String>` | 셀 이름(셀과 같은 수) |
| `layers` | `Array<uint16>` | 셀의 층 번호를 이은 것 |
| `types`, `subobjects` | `Array<WorldBodyType>`, `Array<WorldBodySubobject>` | 모든 셀 본문의 타입 행과 subobject 행. 같은 행은 하나만 둔다 |
| `typeIndices`, `subobjectIndices` | `Array<uint32>` | 셀마다 쓰는 행의 번호(셀 안 순서 그대로) |
| `assets` | `Array<SoftObjectRef<>>` | 셀의 `assets`, `softReferences`, `lightingTextures`가 가리키는 값. 같은 값은 하나만 둔다 |
| `assetIndices`, `softIndices`, `textureIndices` | `Array<uint32>` | 셀마다의 `assets` 번호 |
| `bulks` | `Array<BulkDataRef>` | 비지 않은 bulk 참조. 셀마다 본문, componentData 행, navigation, 조명, 벽돌 순으로 넣는다 |
| `dataRows` | `Array<StreamingCellDataRow>`, `Packed` | componentData 행의 숫자 칸(`codec`, `rawBytes`, bulk 번호, 타입 번호) |
| `dataEntities`, `dataTypes`, `dataHashes`, `dataSubPaths` | `Array<Guid>`, `Array<Guid>`, `Array<ContentHash>`, `Array<String>` | 행의 나머지 칸. `dataTypes`는 같은 타입을 하나만 둔다 |
| `hlodActors`, `hlodSourceCells` | `Array<Guid>`, `Array<uint32>` | HLOD 셀의 `hlodSources`(HlodActor의 entity와 소스 셀 번호). 같은 수다 |

규칙:

1. 번호는 0부터이고 "없음"은 `uint32` 최댓값이다. bulk 번호는 `bulks`의 자리다. 패키지 안 번호(`bulkId`)를 숫자로 옮겨 적지 않는다. 저장기가 다시 매기기 때문이다. `bulks`를 셀 순으로 넣으므로 한 셀의 번호는 지금처럼 이어진다.
2. 중복을 없애는 배열의 순서는 처음 나온 순이다. 같은 입력이면 같은 byte다.
3. 구간은 셀 순서대로 빈틈없이 잇는다. 시작은 앞 셀의 끝과 같다.
4. `StreamingCellRecord`는 리플렉션 없는 보통 struct로 남는다. 쿠킹 단계들이 셀을 만드는 값이고 저장하지 않는다. 쿠킹은 지금처럼 `Array<StreamingCellRecord>`를 채우고, 콘텐츠 해시와 모든 단계가 끝난 뒤 `LevelAsset`과 맞바꾸기 직전에 `BuildStreamingCellTable`로 바꾼다. 편집 Tryout의 공급자도 그대로 쓴다. componentData 행의 `head`는 쿠킹 행에서 늘 비므로 싣지 않고, 비어 있지 않으면 `InvalidArgument`다.
5. 읽는 쪽은 `ReadStreamingCell(table, index, record)`로 셀 하나를 꺼낸다. 로더의 셀 읽기, 조명, 시험이 이것을 쓴다. 로더는 셀 하나를 한 번만 꺼내 본문과 조명에 넘긴다. 셀 목록을 만드는 쪽은 `StreamingCellRow`와 이름, 층만 본다. `MakeStreamingCellInfo`는 Record를 받는 것(Tryout)과 표의 행을 받는 것 둘이다.
6. 상한은 배열마다 적는다. 셀과 componentData 행은 1,048,576개다(3.6절 규칙 7). 나머지 배열도 기본값 65,536으로 남기지 않고 `MaxArrayElements`를 적는다. 실제로는 원소 누계가 먼저 막는다.
7. 저장 모양이 바뀌므로 레벨 쿠킹 처리기의 버전을 올린다. 쿠킹 키에는 네이티브 타입 전체의 해시가 들어가므로(`CookKeys.cpp`의 `HashTypeTable`) 레벨만이 아니라 모든 쿠킹 패키지가 한 번 다시 만들어진다. 네이티브 타입을 바꾸는 다른 변경과 같은 묶음에 넣는다.
8. HLOD 셀의 소스 목록은 `hlodActors`, `hlodSourceCells`와 행의 구간 `hlodSources`로 싣는다. `Guid`는 `Packed`에 넣을 수 없어 행에 두지 않는다. 셀 목록을 만드는 쪽은 `ReadStreamingCellSources`로 이 목록만 꺼낸다.

검사: `CheckStreamingCellTable`이 배열 길이의 짝, 구간(규칙 3), 모든 번호의 범위, `bulks`의 빈 값과 아무 행도 쓰지 않는 항목, 시작과 수의 합이 넘치는지를 본다. 어긋나면 `CorruptData`이고 Error 로그에 처음 어긋난 셀과 칸을 적는다. 주 레벨을 읽을 때 한 번 돌리고, 셀을 꺼낼 때는 그 셀의 범위만 다시 본다.

남는 한도(코드의 Record 머리 44, 필드 머리 28 byte로 계산한 값):

| 셀 구성 | 20,800개의 byte: 지금 | 새 모양 |
| --- | --- | --- |
| 타입 4, 에셋 6, Soft 참조 2, bulk 1 | 68 MiB | 약 10 MiB |
| 타입 10, subobject 15, 에셋 40, Soft 참조 5, 행 4, bulk 4 | 211 MiB | 약 46 MiB |

- 무거운 쪽 구성에서는 행이 셀마다 약 7개를 넘으면 64 MiB에 걸린다. 행을 내는 쿠커는 지형과 스플라인 메시 충돌이다.
- 그래프 배열 원소 누계는 줄지 않는다. 목록 원소가 셀마다 200개면 약 20,000셀이 끝이다.
- 레벨 하나의 의존 대상은 65,536개까지다(`CookedManifestMaxDependencies`). 서로 다른 대상의 수라 이 설계로 늘지 않는다.
- 행의 byte를 셀마다 bulk 하나로 이으면 `bulks`가 셀마다 다섯 이하로 묶여 여유가 더 생긴다. 로더의 행 읽기가 바뀌고 지금 목표(16 km)에는 필요하지 않아 하지 않는다. 행이 셀마다 7개를 넘는 맵이 나오면 그때 한다.

### 3.12.4 시험

- `StreamingCellTable_LargeMapRoundTrip`: 셀 20,800개(타입 4, 에셋 6, Soft 참조 2)를 쓰고 읽어 값이 같다. 고치기 전에는 `CapacityExceeded`로 실패한다.
- `StreamingCellTable_HeavyCellsRoundTrip`: 위 표의 무거운 구성으로 셀 20,800개를 쓰고 읽는다.
- 표 만들기와 꺼내기: 빈 표, 모든 칸이 찬 셀, 빈 목록, 셀끼리 같은 타입과 에셋, componentData 행, 결정성(두 번 만들면 같은 byte).
- 검사: 길이의 짝, 구간의 틈과 겹침, 번호마다의 범위 밖을 하나씩 어긋내 `CorruptData`.
- 의존: 셀만 쓰는 에셋이 패키지의 Soft 의존으로 남는다(3.6절 규칙 1).
- 지금 있는 셀 쿠킹·읽기·조명·navigation 시험은 뜻을 바꾸지 않고 통과한다.
