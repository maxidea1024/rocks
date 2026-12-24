# 지형 — 9.8 region과 월드 스트리밍(TN12b)

[목차](README.ko.md) · [9. region·스트리밍·쿠킹](09-CookStreaming.ko.md)

지형을 `TerrainRegion`으로 나눠 두면 쿠킹한 게임에서 region이 월드 스트리밍 셀과 함께 드나든다. 이 절은 region을 만들고 지우는 규칙, 격자 바꾸기, 셀마다의 조합 머티리얼, 화면, region마다의 파일을 정한다.

## 9.8.1 근거와 범위

UE 5.8 근거(`L` = `Runtime/Landscape`, `LE` = `Editor/LandscapeEditor`):

- World Partition 레벨의 지형은 component를 streaming proxy가 갖는다. proxy의 칸은 `floor(sectionBase / 격자 quad 수)`이고(`L/Private/LandscapeConfigHelper.cpp:56–94`), proxy의 `sectionBase`는 칸 × 격자 quad 수다. 공유 속성과 자리는 주인에서 받는다.
- `ChangeGridSize`(`LandscapeConfigHelper.cpp:96`)는 component를 새 칸의 proxy로 옮기고, 각 component가 쓰던 머티리얼(구멍, LOD별 포함)을 지키며, 빈 옛 proxy를 지운다.
- 새 지형은 만든 다음 `ChangeGridSize(WorldPartitionGridSize)`를 부른다(`LE/Private/LandscapeEditorDetailCustomization_NewLandscape.cpp:1293`). 기본은 2다. World Partition이 아닌 레벨에서는 줄이 숨고 proxy를 만들지 않는다.
- Add 도구는 `FindOrAddLandscapeProxy`(`L/Private/LandscapeSubsystem.cpp:1312`)로 칸의 proxy를 찾거나 만든다.
- World Partition 레벨에서 Resize와 MoveToLevel 도구는 꺼진다(`LE/Private/SLandscapeEditor.cpp:402`).

Rocks의 월드 스트리밍은 셀로 나누는 일을 쿠킹과 Tryout이 한다. **에디터는 레벨을 통째로 연다**([월드 스트리밍](../WorldStreaming/05-DecisionsStages.ko.md) 5.2절). 그래서 편집 중에는 로드되지 않은 region이 없고, 게임 World에서는 병합이 돌지 않는다. 다음은 이 단계에서 만들지 않는다(TND24).

| 만들지 않는 것 | 까닭 |
| --- | --- |
| 편집 영역 `TerrainEditArea`(UE `RegionSize`의 `ALocationVolume`) | 에디터가 레벨의 일부만 열 때 쓰는 묶음이다 |
| `importExportMode`(LoadedOnly, All) | 로드되지 않은 region이 없어 둘이 같다 |
| 로드되지 않은 칸과 빈 칸의 구별, 붓·Add·Delete의 막기 규칙 | 같다 |
| 자기 지형의 `neighborEdges` 줄 | 같다. 이웃은 늘 World에 있다 |
| Move to Region, Move to Current Level | UE도 World Partition에서 끈다. Rocks에는 하위 레벨이 없다 |
| `TerrainSplineActor` | spline 데이터는 편집 전용이고 늘 로드되는 `Terrain`에 있다. 스트리밍할 것은 메시뿐이고, region마다의 메시 Actor는 TN10b가 만든다 |

이 가운데 위의 네 줄은 "에디터가 레벨의 일부만 열기"가 생기는 때에 그 기능과 함께 정한다.

크기 상한(8.5절 — 한 변 8,191 quad)도 그대로 둔다. UE는 World Partition에서 상한을 두지 않지만, 에디터가 지형 전체를 여는 동안은 메모리와 전체 그림의 크기(한 변 16,384)가 상한을 정한다.

## 9.8.2 데이터

`Terrain`에 두 필드를 더한다(둘 다 EditorOnly).

| 필드 | 형 | 기본 | 뜻 |
| --- | --- | --- | --- |
| `gridSizeInComponents` | `int32` | 0 | region 하나의 한 변이 갖는 component 수. 0이면 region을 만들지 않고 component를 `Terrain`이 갖는다. Inspector는 읽기만 하고, 바꾸는 길은 `ChangeTerrainGridSize`뿐이다 |
| `newRegionsSpatiallyLoaded` | `bool` | 참 | 앞으로 만드는 region의 `spatiallyLoaded`. 이미 있는 region은 바꾸지 않는다(UE `bAreNewLandscapeActorsSpatiallyLoaded`) |

도구가 region에 넣을지는 **지형의 값**이 정한다(TND22). UE는 레벨이 World Partition인지로 정한다. 지형의 값으로 정하면 레벨의 스트리밍을 잠시 껐다 켜도 새 component의 자리가 바뀌지 않는다. 레벨 설정은 새 지형의 기본값에만 쓴다.

**region 하나의 규칙.** 격자가 `G`인 지형에서 component `(x, y)`의 region 칸은 `(floor(x / G), floor(y / G))`이고, region의 `sectionBase`는 칸 × `G` × component quad 수다. 나눗셈은 음수에서도 내림이다. region을 만들 때 정하는 것은 다음과 같다.

- 지형 GUID, component 크기 셋, `sectionBase`, 공유 속성, 자리: 주인에서 온다(2.5절).
- `terrain`: 주인의 `SoftEntityId`.
- `spatiallyLoaded`: 주인의 `newRegionsSpatiallyLoaded`.
- `runtimeGrid`와 `worldLayers`: 주인의 값. 주인은 공간 로드되지 않으므로 주인의 `runtimeGrid`는 region의 기본값 노릇만 한다. 이름이 맵의 격자에 없으면 쿠킹이 기본 격자를 쓰고 `StreamingUnknownGrid` Warning을 낸다. 맵에 격자를 더하는 도구는 두지 않는다. 사용자가 World Settings에 적는다.
- 레벨: 주인과 같다.
- 표시 이름: `<지형 이름>_Region_X<칸 x>_Y<칸 y>`. 지형에 이름이 없거나 합친 이름이 상한(`Actor::MaxLabelBytes`)을 넘으면 `Region_X<칸 x>_Y<칸 y>`다.

만든 뒤에 region의 `runtimeGrid`, `spatiallyLoaded`, `worldLayers`를 사용자가 따로 바꾸는 것은 막지 않는다(UE와 같다). 격자가 있는 지형에 속한 region의 `terrain` 필드는 잠근다(UE `LandscapeActorRef`).

**region 찾기.** 같은 지형의 region 가운데 `sectionBase`가 그 칸과 같은 것을 쓴다. 둘 이상이면 색인에서 앞선 것이다. 격자에 맞지 않는 `sectionBase`의 region은 찾지 않는다. 그런 region이 가진 component는 격자를 바꾸거나 다시 나눌 때까지 그대로 둔다.

## 9.8.3 조작(TN12b1)

모두 `TerrainTools`에 있고 `TerrainChangeSink`로 기록하므로 undo 하나다. 실패하면 부르는 쪽이 Transaction을 취소해 모두 되돌린다.

**격자 바꾸기** `ChangeTerrainGridSize(World&, terrainGuid, gridSizeInComponents, sink)`:

1. 주인이 없거나, 값이 0보다 작거나 256보다 크면 거부한다.
2. 모든 component가 이미 새 값에 맞는 자리(0이면 `Terrain`, 아니면 그 칸의 region)에 있고 값도 같으면 아무것도 바꾸지 않는다.
3. 값을 적는다. 0이면 `Terrain`이 component를 모두 받는다. 0이 아니면 칸마다 region을 새로 만든다. 옛 region은 옛 칸의 이름을 가지므로, `sectionBase`가 새 칸과 우연히 같아도 다시 쓰지 않는다(UE도 이름에 격자 크기를 넣어 막는다). 값이 같고 자리만 틀린 component가 있으면 그 component만 옮기고, 맞는 region은 다시 쓴다.
4. component와 충돌 component를 새 주인 아래에 **새로 만든다**(TND23). 컴포넌트를 다른 Actor로 옮기는 기능은 World에 없고, 새로 만들기는 기존 undo 단계로 되돌아간다. 옮기는 것은 다음과 같다.
   - 편집 소스는 `TerrainEditLayerData`의 복사본이다. 병합 결과와 이웃 줄도 함께 간다.
   - component와 충돌 짝의 필드 가운데 Inspector에서 고칠 수 있는 것 전부. 병합이 계산하는 값은 옮기지 않는다.
   - 앞 주인의 머티리얼과 구멍 머티리얼, LOD별 머티리얼이 새 주인과 다르고 component의 덮어쓰기가 비어 있으면, 앞 주인의 값을 component의 덮어쓰기로 적는다. UE는 proxy의 값을 먼저 바꾸지만 보이는 결과는 같다. 앞 주인의 머티리얼이 비어 있었으면 엔진 기본 머티리얼을 적는다. 앞 주인에는 구멍 머티리얼이 없고 새 주인에만 있으면 "없음"을 적을 덮어쓰기가 없으므로, 구멍은 새 주인의 머티리얼로 그린다. 구멍을 칠한 component가 그렇게 되면 그 수를 Warning 하나로 알린다.
5. 옛 component를 지우고, component가 하나도 남지 않은 region을 지운다. 격자에 맞지 않는 region도 비면 지운다. region에 사용자가 붙인 다른 component도 함께 없어진다(UE와 같다).
6. 전체 병합을 예약한다.

선택 영역은 칸으로 적혀 있어 그대로 남는다(7.6절). 선택한 component는 handle로 적혀 있어, 칸을 기억했다가 새 component를 다시 고른다. sink는 선택을 기록하지 않는다. undo에서 선택까지 되살리도록, 부르는 도구가 Delete처럼 `TerrainSelectionStep`에 앞뒤의 선택을 남긴다(TN12b3). 색인이 지형을 지우지 않게, 새 component를 모두 만든 뒤에 옛 것을 지운다. 같은 칸을 두 component가 잠시 갖지 않도록, 지우고 만드는 차례는 칸 단위가 아니라 "편집 소스를 모두 복사 → 옛 component를 지움 → 새 component를 만듦"이다. 주인은 끝까지 남아 있으므로 색인도 남는다.

**단계의 수.** 에디터의 구조 단계 하나는 undo할 때 전체 GC를 한 번 하고, 기록할 때마다 앞 단계를 모두 훑는다. component나 region마다 단계를 두면 130 × 130 component의 격자를 바꾸는 데 수만 번이 된다. 그래서 `TerrainChangeSink`의 `SpawnActors`, `DestroyActors`, `AddComponents`는 목록을 받고, 에디터 sink는 호출 하나를 단계 하나로 남긴다([다른 세션 요청](../RocksStrata/40-PeerRequests.ko.md) 40.15절 8). 한 조작은 대상의 수와 상관없이 각 함수를 한 번씩만 부른다. 목록 가운데 하나라도 실패하면 그 호출이 만든 것은 남지 않는다.

**새 지형**: `TerrainCreateParams::gridSizeInComponents`(기본 0). 0이 아니면 주인은 component 없이 만들고, component는 처음부터 region에 만든다. UE처럼 만든 뒤 옮기지 않는다.

**Add**: 지형의 격자가 0이면 지금처럼 `Terrain`에, 아니면 칸의 region에 넣는다. region을 새로 만들면 같은 Transaction이다.

**Delete**: component를 지운 region이 비면 region Actor도 지운다. undo하면 region과 component가 함께 돌아온다. region이 비지 않았으면 Actor는 남는다.

**Resize**: region이 있는 지형도 받는다(8.9.8절의 거부를 없앤다). 새 지형은 `TerrainResize::gridSizeInComponents`로 만들고, 옛 주인과 옛 region을 모두 지운다. 주인의 `newRegionsSpatiallyLoaded`, `runtimeGrid`, `worldLayers`는 새 주인에게 옮긴다. region마다 다르게 둔 `runtimeGrid`, `spatiallyLoaded`, 공유 속성 덮어쓰기는 옮기지 않는다. 칸이 짝을 이루지 않기 때문이다. UE는 World Partition에서 Resize를 끈다.

component의 자리는 `TerrainComponent::ExpectedRelativeLocation(sectionBase, 주인의 sectionBase)`다. 지금 만들기 코드는 주인의 `sectionBase`를 (0, 0)으로 두므로 인자로 바꾼다. 층 추가·Fill·가져오기처럼 component를 찾아 쓰는 코드는 색인(`TerrainInfo`)으로 찾으므로 그대로다.

## 9.8.4 쿠킹과 실행(TN12b2)

region은 보통 Actor로 기술자 행을 갖는다. 상자는 component 상자의 합이고, 셀은 월드 스트리밍 3.3절 규칙으로 정한다. 렌더 데이터와 충돌 행은 레벨 전체에서 쿠킹한 뒤 셀로 옮긴다(3.7절). 저장한 병합 결과를 쓰므로 가장자리도 그대로 맞는다(9.3절). 게임 World의 색인은 region이 먼저 오거나 나중에 와도 같은 결과를 낸다(2.7절).

**셀마다의 조합 머티리얼**(TND25). 지금 쿠커는 저장 태그로 선언한 파생 에셋을 모두 주 레벨의 `assetReferences`(Hard)에 넣는다. 셀이 내려가도 조합 머티리얼이 메모리에 남는다. 다음과 같이 나눈다.

1. 본문을 나눠 인코딩한 뒤, 본문마다 실린 노드에서 파생 에셋 선언을 다시 모은다. 저장할 때와 같은 `CollectNodeTags` hook과 같은 id 식을 쓴다.
2. 셀 본문의 노드가 선언한 것은 그 셀의 `StreamingCellRecord::assets`(Soft)에 넣는다. 셀을 편입하기 전에 로드되고, 셀이 내려가면 풀린다.
3. 주 본문의 노드가 선언한 것은 주 레벨의 `assetReferences`에 넣는다. 둘 다 선언했으면 둘 다 넣는다.
4. 저장 태그에는 있으나 어느 본문의 노드도 선언하지 않은 것은 주 레벨에 둔다. 지금과 같고, 빠뜨리면 로드 실패이기 때문이다.

5. 구운 안쪽 레벨(월드 스트리밍 3.8절)이 선언한 것도 함께 나눈다. 바깥 레벨의 태그에는 없으므로 색인에서 안쪽 레벨의 선언을 읽는다.
6. 본문의 노드가 선언했으나 저장 태그에 없는 것은 쿠킹 대상이 아니다. 레벨에 넣지 않고 `StaleIndexTags` 경고와 "다시 저장하라"는 Warning을 id마다 하나 남긴다.
7. 셀에만 실리는 것도 쿠킹할 때 연다. 만들지 못하는 조합은 게임의 로드가 아니라 쿠킹에서 실패한다.

본문의 노드는 World에 있지 않고 쿠킹의 임시 Registry에 있다. 그래서 `CollectNodeTags` hook은 `Component::GetOwner()`가 아니라 `ObjectRegistry::GetOuter`로 Actor를 찾는다. World가 정하는 값도 읽지 않는다.

나누지 않은 레벨은 지금과 같다. 레벨 처리기의 버전 Guid를 올린다. 셀 표의 뜻이 바뀌므로 월드 스트리밍 3.6절 규칙 1에도 적는다. 이 규칙은 지형에만 쓰는 것이 아니라 파생 에셋을 선언하는 모든 component의 것이다.

Tryout도 셀로 나눈다. 조합 머티리얼은 편집기의 에셋 집합에서 오므로 위의 나누기가 필요 없다. region의 편집 소스는 native 블록으로 셀과 함께 온다. region마다 자기 component의 텍스처를 적으므로 셀 하나만 있어도 화면 값이 온전하다. 한 region의 component들은 사본에서도 같은 텍스처를 나눠 쓰고, 내렸다 다시 올린 셀은 새 사본을 갖는다.

## 9.8.5 화면(TN12b3)

| 곳 | 내용 |
| --- | --- |
| New의 "Region Grid Size" 줄 | UE World Partition Grid Size 자리. 대상 레벨이 `streaming.enabled`일 때만 보인다. 1–256, 기본 2, 마지막 값을 사용자 설정에 둔다. 줄이 숨은 레벨에서는 0으로 만든다. Import로 만드는 새 지형도 같다 |
| New와 Import의 viewport 상자 | component 줄 가운데 `Region Grid Size`마다의 줄을 region 줄의 색으로 그린다(UE `LandscapeEdModeComponentTools.cpp:2064`). 격자의 원점은 지형의 (0, 0) component다 |
| Resize의 "Region Grid Size" 줄 | Original과 New 두 칸. Original의 0은 "None"으로 보인다. New는 수 칸이라 0 그대로다. 켤 때 지금 값이다. 격자만 다르면 Apply가 `ChangeTerrainGridSize`를 부르고(제목 "Change Terrain Region Grid"), component 크기도 다르면 Resize 하나로 함께 바꾼다. 레벨의 스트리밍이 꺼져 있어도 보인다. UE에는 이 줄이 없고 명령으로만 격자를 바꾼다 |
| Inspector의 Terrain "Information" | UE `LandscapeProxyUIDetails`의 줄: Component Resolution, Component Count, Subsections, Resolution, Proxy Count(Rocks "Region Count"), Total Component Count, Overall Resolution. 읽기만 하는 글이다. 고른 것이 모두 한 지형의 것일 때만 보인다(UE). Component Count와 Resolution은 고른 Actor 자신의 것이고, 고른 region들의 값이 서로 다르면 "Multiple Values"다. UE의 Resolution은 늘 주인의 것이라 격자가 있는 지형에서는 뜻이 없어 따르지 않는다. Region Count는 주인을 세지 않는다(UE의 Proxy Count는 센다) |
| Inspector의 region 속성 | UE `FLandscapeProxyUIDetails`. 상속 필드는 읽기 전용이고 툴팁 끝에 "This property is inherited from the parent terrain."을 보인다. 덮어쓰기 가능 필드는 이름 앞에 체크 상자가 있다. 끄면 주인의 값이고 고칠 수 없다. 켜거나 끄면 Transaction "Change Property Override" 하나에서 고른 region 모두를 바꾼다(`SetTerrainSharedPropertyOverride`). 되돌리기 화살표는 덮어쓴 region이 하나라도 있으면 보이고 "Reset Property Override"로 모두 끈다. region마다 다르면 상자가 미정 모양이고, 값은 상자를 켜야 고친다. `terrain` 필드는 읽기 전용이다. Inspector의 확장은 RocksStrata 29장 ST6d11이다 |
| Inspector의 "New Regions Spatially Loaded" | 스트리밍이 꺼진 레벨에서는 숨긴다(UE `bAreNewLandscapeActorsSpatiallyLoaded`) |
| Outliner | region은 `Terrain` 아래에 보인다(UE `GetSceneOutlinerParent`). 끌어서 뿌리로 옮기거나 자기 지형에 붙일 수 없다. Actor가 부모를 정하는 자리(`Actor::OutlinerParent`)는 RocksStrata 24.5절 세부 13이다 |

스트리밍이 꺼진 레벨에 region이 있는 지형은 문제가 아니다. region은 레벨과 함께 로드된다. 반대로 스트리밍이 켜진 레벨에서 격자가 0인 지형은 통째로 늘 로드된다. 이때 Resize 패널이 알림 한 줄을 보인다: "This level uses world streaming, but the terrain has no regions, so all of it stays loaded."

## 9.8.6 region마다의 파일(TN12b4)

내보내기에 두 값을 더한다. 격자가 0인 지형에서는 감춘다(UE와 같다).

| 값 | 기본 | 뜻 |
| --- | --- | --- |
| `exportSingleFile` | 거짓 | 참이면 지금처럼 파일 하나다. 거짓이면 region의 격자 칸마다 파일 하나다 |
| `flipYAxis` | 거짓 | 파일 이름의 Y 번호를 뒤집는다. 가져올 때의 같은 값과 짝이다 |

- 이름은 `{이름}_x{X}_y{Y}{확장자}`이고 번호는 `region 칸 − 지형 시작이 든 region 칸`이다. UE는 `(region의 시작 − 지형의 시작) / 격자 quad 수`로 나눠, 지형의 시작이 격자에 맞지 않으면 두 region이 같은 번호를 받을 수 있다.
- 파일의 사각형은 region 칸을 지형의 범위로 자른 것이고, 이웃과 함께 갖는 마지막 줄과 칸은 이웃 파일에만 쓴다(UE). 가져오기의 타일이 겹침 없이 이어 붙기 때문이다. 오른쪽 끝과 아래쪽 끝의 파일에는 이웃이 없으므로 마지막 줄을 넣는다. UE는 그 줄을 잃는다.
- 그래서 끝의 파일은 크기가 다르다. 타일 가져오기(7.9.5절)의 "크기가 모두 같아야 한다"를 "같은 세로줄의 타일은 너비가, 같은 가로줄의 타일은 높이가 같아야 한다"로 넓힌다. 이 규칙이면 빈틈없이 이어 붙는다.
- 지형 범위 안의 칸은 component가 없어도 모두 쓴다. 가져오기는 빠진 자리를 오류로 보기 때문이다. 빈 정점은 가장 가까운 component의 값이다(8.9.8절 규칙). UE는 proxy가 있는 칸만 쓴다.
- 칠 layer도 같은 이름 규칙이다. 파일은 하나씩 만들어 쓰므로 지형 전체의 그림을 메모리에 두지 않는다. 그래서 한 변의 상한은 파일 하나에만 건다.
- 명령줄 내보내기에 `--per-region`과 `--flip-y`를 더한다.

구현(TN12b4)의 세부:

- `TerrainExportTiles`(TerrainTools)가 사각형과 이름을 정하고, `TerrainImageReader`가 지형을 한 번 열어 사각형마다 읽는다. 지형 전체를 파일 하나로 쓰는 길도 같은 코드다. 빈 정점의 값은 사각형 밖의 component까지 보고 정하므로, 나눠 읽은 값과 전체를 읽은 값이 같다.
- 도구와 명령은 모두 `StartTerrainExport`를 쓴다. 파일의 값은 이 함수를 부르는 동안 모두 읽는다. 쓰는 동안 지형을 고쳐도 파일들은 단추를 누른 때의 값이다.
- 쓰기는 작업 스레드에서 한 장씩 차례로 한다. 아직 쓰지 못한 그림이 256 MiB(`TerrainFileWriter::DefaultMaxHeldBytes`)나 128장을 넘으면 새 그림을 받기 전에 앞의 것을 기다린다. 그래서 큰 지형을 내보내면 그동안 화면이 멈춘다. 파일 하나로 쓸 때도 칠 layer가 여럿이면 그렇다. UE는 처음부터 끝까지 멈춘다. 쓰기 시작한 뒤에 할당이 실패하면 앞의 파일은 이미 바뀌었을 수 있다.
- 한 변의 상한은 첫 파일을 쓰기 전에 모든 사각형에서 본다.
- 파일로 이미 쓴 타일(`Alps_x2_y0.png`)을 고르면 그 번호를 떼고 새 번호를 붙인다(UE `FormatFilename`). 두 줄의 파일이 번호를 뗀 뒤에 같으면 겹친 것으로 보고 단추를 끈다.
- `exportSingleFile`이 참이면 `flipYAxis` 줄을 감춘다. 파일 하나에는 번호가 없다. UE는 늘 보인다.
- 전에 더 큰 격자나 더 큰 지형으로 쓴 타일은 지우지 않는다. 가져올 때의 크기 규칙은 섞인 타일을 모두 걸러 내지 못한다(너비 7, 8, 7, 8은 규칙에 맞는다). 그래서 다 쓴 뒤 같은 이름의 타일이 이번 격자 밖에 남아 있으면 그 이름을 Warning으로 알린다(`TerrainFileTiles::FindOutside`). 명령도 같은 글을 쓰고 성공으로 끝난다. UE는 알리지 않는다.
- 명령의 `--flip-y`는 `--per-region`과 함께만 받는다. region이 없는 지형에 `--per-region`을 주면 실패다.

## 9.8.7 단계와 시험

| 단계 | 내용 | 시험 |
| --- | --- | --- |
| TN12b1 | 필드 둘, region 찾기·만들기, 격자 바꾸기, 새 지형·Add·Delete·Resize의 region | 음수 칸의 내림, 0 → 2 → 3 → 0에서 병합한 높이·weight·구멍·component 필드·보이는 머티리얼이 같음, 같은 값은 기록 없음, 크기를 바꾸면 region을 새로 만들고 구조 함수를 한 번씩만 부름, 돌리고 늘인 지형에서 월드 자리가 같음, 빈 region만 지움, 마지막 component를 지운 region의 undo·redo, 격자에 맞지 않는 region에서 가져옴, Resize 뒤 옛 Actor가 남지 않음, 도중 실패의 되돌림, 저장하고 다시 열기 |
| TN12b2 | 셀마다의 파생 에셋, 지형 레벨의 셀 쿠킹과 로드 | 셀에만 있는 조합이 주 레벨 참조에 없고 셀 `assets`에 있음, 둘이 함께 쓰는 조합은 둘 다, 선언하지 않은 저장 태그는 주 레벨. 스트리밍 레벨을 쿠킹해 셀을 하나씩 넣고 빼며 높이 질의·충돌 trace·이웃 LOD·조합 머티리얼·색인 확인, 넣는 차례를 바꿔도 같은 결과. Tryout의 셀에서 region의 텍스처 묶음 |
| TN12b3 | 9.8.5절의 화면 | 줄의 보임과 값, 격자만 바꾸기와 크기까지 바꾸기, 격자를 바꾸고 undo하면 component 선택도 돌아옴, `terrain` 필드 잠금, Outliner의 부모, 상자의 줄 수. 화면 확인 |
| TN12b4 | region마다의 파일, 줄마다 다른 타일 크기 | 내보내고 다시 가져와 같은 값(마지막 줄 포함), `flipYAxis` 짝, 시작이 격자에 맞지 않는 지형, 빈 칸, 같은 세로줄에서 너비가 다른 타일의 거부, 명령줄 |

로드되지 않은 region을 다루는 자리는 코드에 세 곳이 있다(`TerrainGroupNeighbors.cpp`, `TerrainEditorComponentWatch.cpp`, `TerrainEditorGroupWatch.cpp`의 주석 "에디터가 레벨의 일부만 열 때").
