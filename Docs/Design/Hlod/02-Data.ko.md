# 2. 데이터

## 2.1 `HlodLayerAsset`

```cpp
enum class HlodLayerKind : uint8 { Instances, Merge, Simplify, Wrap, Custom };

ROCKS_CLASS()
class HlodLayerAsset final : public Asset {
    HlodLayerKind kind = HlodLayerKind::Instances;
    SoftObjectRef<HlodLayerAsset> parentLayer;   // 다음 단계. 비면 여기서 끝난다
    HlodInstancesSettings instances;             // kind가 Instances일 때
    HlodMergeSettings merge;
    HlodSimplifySettings simplify;
    HlodWrapSettings wrap;
    Name customBuilder;                          // kind가 Custom일 때, 등록한 빌더의 이름
    HlodMaterialSettings material;               // 머티리얼을 굽는 종류가 함께 쓴다(4.6절)
    bool castShadow = true;
};
```

- 층 에셋은 편집 자료다. 쿠킹하지 않는다. 구운 결과는 층 에셋 없이 돈다.
- 설정 struct는 모두 둔다. 화면에 먼저 보이는 것은 `kind`에 맞는 것이다. `hlodBatching`을 쓰는 Component가 있으면 층의 종류와 달라도 인스턴스 빌더는 `instances`를, 합치기 빌더는 `merge`를 쓰므로(4.1절) 그 둘은 접힌 묶음으로 늘 보인다. key에는 실제로 불린 빌더의 것만 넣는다. 종류를 바꿨다 되돌려도 값이 남는다.
- 부모를 따라가다 같은 층이 다시 나오면 저장이 실패한다(`InvalidHlodLayer`, Error). 두 사람이 따로 저장한 층을 소스 관리에서 합치면 저장 검사를 지나지 않은 순환이 생길 수 있어 굽기도 시작할 때 다시 본다. 단계는 8개까지다.
- 머티리얼을 새로 굽는 층(`Simplify`, `Wrap`, 머티리얼을 굽는 `Merge`)의 부모가 소스 머티리얼을 그대로 쓰는 층(`Instances`, 굽지 않는 `Merge`)이면 저장이 실패한다(`InvalidHlodLayer`). 셀마다 다른 메시와 머티리얼은 더 묶이지 않아 단계를 더해도 얻는 것이 없다. UE도 막는다.
- 두 검사의 규칙은 `Hlod` 모듈의 `CheckHlodLayer`와 `CheckHlodLayerChain`이다. 저장 전에 부르는 것은 `HlodEditor`가 셸에 건 저장 전 hook(`RegisterAssetPreSave`)이므로 HL4에서 붙는다. 굽기도 같은 함수로 본다. 저장은 이 층을 고쳐 풀 수 있는 것만 막는다. 부모를 열 수 없거나 부모의 값이 어긋났으면 경고만 남긴다.
- 사용자가 층을 만들지 않아도 쓸 수 있게 엔진이 기본 둘을 준다: `/Engine/Hlod/DefaultInstances`(부모 `DefaultWrap`)와 `/Engine/Hlod/DefaultWrap`. 가까운 단계는 인스턴스, 먼 단계는 감싼 메시다.

설정 struct의 칸은 4장의 각 빌더 절에 있다.

## 2.2 레벨 설정

`WorldStreamingSettings`에 편집 전용 칸 둘을 더한다.

```cpp
// 층을 고르지 않은 Actor의 HLOD 층이다. 비면 그런 Actor는 HLOD가 없다.
ROCKS_PROPERTY(EditorOnly, Edit, LazyLoad) SoftObjectRef<Object> defaultHlodLayer;
// HLOD 격자의 값을 바꾼다. 없으면 자동 값이다.
ROCKS_PROPERTY(EditorOnly, Edit, Advanced) Array<HlodGridSettings> hlodGrids;

struct HlodGridSettings {
    Name name;                              // 이 격자의 이름. 소스 격자 안에서 서로 다르다
    Name sourceGrid;                        // 보통 격자의 이름. 비면 주 격자
    Array<SoftObjectRef<Object>> layers;    // 이 격자에 담을 HLOD 층
    int32 cellSize = 25600;
    int32 loadingRange = 51200;
    bool spatiallyLoaded = true;
    int32 priority = 0;
};
```

`World` 모듈은 `HlodLayerAsset`을 모르므로 참조의 형은 `Object`다. `WorldLayers()`가 같은 방법을 쓴다.

**격자 정하기.** 소스 격자 G에서 층 L의 단계 n 결과는 다음 차례로 격자를 얻는다. 단계 0부터 정한다.

1. `hlodGrids`에서 `sourceGrid`가 G이고 `layers`에 L이 있는 것. 이름은 `"<G>:<name>"`이다.
2. 없으면 자동 격자다. 이름은 `"<G>:Hlod<n>"`, `cellSize`와 `loadingRange`는 G에서 단계 n − 1이 쓴 격자들의 최댓값 × 2(단계 0은 G의 값 × 2), `priority`는 0이다. 같은 단계의 자동 격자는 층이 달라도 하나다.

사용자 격자가 없으면 자동 격자의 값은 G × 2^(n + 1)이다. 앞 단계를 보고 정하는 것은, 앞 단계에 큰 사용자 격자를 두었을 때 다음 단계의 범위가 그보다 좁아지지 않게 하기 위해서다.

두 경우 모두 `origin`과 `is2D`는 G와 같고, `blockOnSlowStreaming`은 거짓, `clientOnlyVisible`은 참이다. 사용자 격자가 없을 때 셀 크기, 로드 범위, `priority`와 이 두 값은 UE의 기본 설정과 같다(`ENG/Private/WorldPartition/RuntimeHashSet/WorldPartitionRuntimeHashSet.cpp:278-303`). 다른 점은 둘이다.

- UE의 갓 만든 기본 설정은 주 격자가 2D여도 HLOD 격자가 3D다. 주 격자의 `bIs2D`와 `Origin`은 편집기에서 설정을 고칠 때 비로소 옮겨진다(같은 폴더 `RuntimePartitionLHGrid.cpp:158-173`). Rocks는 늘 G를 따른다.
- UE는 층마다 격자를 미리 만들어 두고, 자동 격자는 굽는 때에 정한다. 층을 새로 만들 때마다 레벨 설정을 고치지 않아도 된다.

소스 격자의 이름은 늘 정해진 이름으로 바꾼 뒤 견준다. 빈 `sourceGrid`는 주 격자의 이름이고, 이름이 빈 주 격자는 `Main`이다(`DefaultStreamingGridName`). 적힌 대로 견주면 빈 값과 `Main`이 다른 격자로 보여, 겹친 이름을 놓치고 셀 이름이 겹친 맵은 스트리밍이 통째로 실패한다.

저장 검사(`ValidateLevelForSave`)가 막는 것: 이름이 비었거나 `:`이 든 것, `Hlod<숫자>` 꼴이거나 같은 소스 격자 안에서 겹친 이름, 없는 소스 격자, 빈 층, 한 소스 격자에서 겹친 층, 1보다 작은 크기와 범위. 보통 격자의 이름에도 `:`을 막는다.

층의 부모까지 따라가야 아는 것은 `World` 모듈이 볼 수 없어 굽기가 시작할 때 본다(`InvalidHlodSetup`, Error).

- 한 사용자 격자에 두 단계의 결과가 든다. Actor가 층 L을 직접 고르고 다른 층의 부모도 L이면 이렇게 된다. 한 격자에 두 단계가 섞이면 이름이 같은 셀이 둘 생겨 맵의 스트리밍이 통째로 실패하고, 뒤 단계는 앞 단계보다 멀리 읽히지도 않는다. 단계마다 층을 따로 만들거나 자동 격자를 쓴다. 자동 격자는 이름에 단계가 있어 괜찮다.
- 단계 n의 로드 범위가 그 소스 격자의 범위보다 크지 않다. 그 HLOD는 보일 때가 없다. 공간 로드가 아닌 격자는 범위를 쓰지 않으므로 보지 않는다. 다음 단계가 없으므로 자동 격자의 최댓값 계산에도 들지 않는다.
- 셀 크기나 범위가 int32를 넘는다.

## 2.3 Actor와 Component의 칸

모두 편집 전용이다. 쿠킹한 게임에는 없다.

| 자리 | 칸 | 기본 | 뜻 |
|---|---|---|---|
| `Actor` | `includeInHlod` | 참 | 거짓이면 이 Actor는 HLOD의 소스가 아니다. `Embedded` 레벨 인스턴스면 안쪽 Actor도 모두 아니다. UE는 `AInfo` 파생과 시험용 Actor(`AFunctionalTest`)에서 거짓이지만, 그런 Actor에는 소스가 되는 Component가 없거나 드물어 예외를 두지 않는다 |
| `Actor` | `hlodLayer` | 비어 있음 | 비면 2.3.1절의 차례로 정한다 |
| `PrimitiveComponent` | `includeInHlod` | 참 | 거짓이면 이 Component만 뺀다 |
| `PrimitiveComponent` | `hlodBatching` | `None` | `None`, `Instances`, `MeshSections`. 층이 무엇이든 이 Component를 인스턴스로 두거나, 합치되 머티리얼을 굽지 않는다 |

`hlodBatching`은 UE `HLODBatchingPolicy`다. UE 5.8은 `MeshSection`을 아직 만들지 않고 인스턴스로 대신하지만 Rocks는 이름대로 만든다. 감싸는 층에서도 등대나 탑처럼 모양이 중요한 것을 따로 둘 때 쓴다. 값은 모든 단계에서 듣는다. 빌더가 결과 Component에 이어 적기 때문이다(4.1절). UE도 인스턴스로 묶은 Component에 이 값을 옮긴다(`ENG/Private/ISMPartition/ISMComponentDescriptor.cpp:156, 452`).

### 2.3.1 층 정하기

1. 소스 변환이 그 Component의 층을 정했으면 그것(`HlodSource::layerOverride` — 식생 타입, 7.2절).
2. Actor의 `hlodLayer`.
3. Actor가 구운(`Embedded`) 레벨 인스턴스 안에 있으면, 그 레벨 인스턴스 Actor의 `hlodLayer`. 중첩이면 안쪽부터 본다.
4. 맵의 `defaultHlodLayer`.
5. 모두 비면 HLOD가 없다.

안쪽 레벨의 `defaultHlodLayer`는 쓰지 않는다. 그 레벨을 맵으로 열 때의 값이다.

### 2.3.2 소스가 되는 조건

Actor는 다음을 모두 만족해야 한다(UE `AActor::IsHLODRelevant`, `ENG/Private/Actor.cpp:6830`).

- 공간 셀에 든다. 늘 올라와 있는 Actor는 대신할 필요가 없다. 셀은 쿠킹과 같은 나누기가 정하므로, 참조로 묶여 공간 밖으로 간 Actor도 여기서 빠진다.
- 자기와, 자기가 든 `Embedded` 레벨 인스턴스 Actor(중첩이면 모두)의 `includeInHlod`가 참이고, 편집 전용이 아니고, 게임에서 숨기지 않았다.
- 소스가 되는 Component가 하나는 있다.

Component의 조건(UE `UStaticMeshComponent::IsHLODRelevant`, `ENG/Private/Components/StaticMeshComponent.cpp:3037`):

- 등록된 소스 변환이 있다(4.1절). 처음에는 `StaticMeshComponent`, `InstancedStaticMeshComponent`, `SplineMeshComponent`다.
- 메시가 있고 보이며, `Movable`이 아니고, `includeInHlod`가 참이다. 인스턴스 묶음은 인스턴스가 하나는 있다.
- 게임에서 숨기지 않았다(UE도 `IsVisible()`이 `bHiddenInGame`을 본다).

Movable이라서 빠진 것과 변환이 없어서 빠진 종류는 굽기 보고에 수로 남는다. 조용히 빠지지 않는다.

## 2.4 굽기 결과

레벨 `/Game/Maps/Foo`를 구우면 다음이 생긴다.

| 에셋 | 이름 | 내용 |
|---|---|---|
| `LevelHlodData` | `/Game/Maps/Foo_HlodData` | 격자, 소스 셀 표, HLOD Actor 표, key. 이 파일의 저장이 확정이다 |
| `LevelAsset` | `/Game/Maps/Foo_Hlod/Level_<A…Z>` | `HlodActor`만 든 레벨이다(HLOD 레벨) |
| `StaticMesh`, `Texture2D`, `MaterialInstance` | `/Game/Maps/Foo_Hlod/<종류>_<key 앞 16자리>_<번호>_<A…Z>` | HLOD Actor가 쓰는 에셋 |

**자료의 에셋 id는 레벨의 에셋 id에서 만든다**(`DeriveGuid(LevelHlodDataDomain, 레벨 id)`, HLD22). 그래서 어느 자료가 이 레벨의 것인지 찾거나 고를 일이 없다. 자료 파일을 잃거나 레벨의 이름을 바꿔도 id는 그대로다. 복사한 레벨은 id가 달라 원본의 자료를 자기 것으로 쓰지 않는다.

이름은 처음 만들 때만 정한다. `Foo_HlodData`를 다른 파일이 쓰고 있으면 `Foo_HlodData2`, `3`, … 차례로 찾는다. 폴더도 같은 번호를 붙인다. Ignis와 같은 규칙이다([14.16.1절](../Ignis/14-Stages/14.16-IG7PublishDetails.ko.md)).

주 레벨은 `LevelAsset::hlodData`(`SoftObjectRef<LevelHlodData>`)로 자료를 가리키고, 저장할 때 에셋 색인 태그 `Hlod.LevelData`를 적는다. 이 칸은 편집 전용이 아니라 `ReadOnly`고, 쿠킹이 비운다. 닫힌 레벨의 연결은 태그로 읽는다. Ignis의 `lightingData`와 `LightBake.LevelData`가 같은 짝이다. 레벨을 복제하면 `hlodData`는 비운다(`lightingData`와 같다). 그러지 않으면 사본을 쿠킹할 때마다 다른 레벨의 자료라는 경고가 난다(5.4절).

```cpp
ROCKS_CLASS()
class LevelHlodData final : public Asset {
    Guid publishId;                           // 비면 빈 자료다. 굽지 않은 것과 같다(3.6절)
    uint32 formatVersion;
    SoftObjectRef<LevelAsset> hlodLevel;      // 비면 HLOD Actor가 하나도 없다
    Array<HlodGridRecord> grids;              // 쓴 HLOD 격자(단계 순, 같은 단계에서는 이름 순)
    Array<HlodCellRecord> cells;              // 본 소스 셀. HLOD가 없는 셀도 적는다
    Array<HlodActorRecord> actors;            // (단계, 소스 셀, 층) 순
};

struct HlodGridRecord  { StreamingGrid grid; Name sourceGrid; int32 sourceLoadingRange;
                         uint8 stage; bool spatiallyLoaded; };   // 범위는 굽던 때의 값이다
struct HlodCellRecord  { Guid cell; String name; uint8 stage; ContentHash rows; };
struct HlodActorRecord { Guid entity; Guid sourceCell; SoftObjectRef<Object> layer;
                         uint8 stage; uint16 grid; Vec3d boundsMin; Vec3d boundsMax;
                         Array<SoftObjectRef<Object>> worldLayers;
                         ContentHash key;       // 굽기의 입력(3.5절)
                         ContentHash content;   // 나온 결과의 내용. 다음 단계의 key가 쓴다(3.5절)
                         Array<SoftObjectRef<Object>> assets; };   // 새로 만든 에셋
```

- `HlodActorRecord`의 상자(`boundsMin`, `boundsMax`)는 결과 메시의 상자가 아니라 소스 상자다(UE `HLODBounds`). 셀은 이것으로 나눈다. 그래서 굽지 않고도 모든 단계의 셀을 안다. 쓸 에셋이 모두 달라져도 셀은 그대로다.
- `HlodCellRecord::rows`는 그 셀에 든 스트리밍 행(entity, bounds)의 해시다. 쿠킹이 "구운 뒤에 Actor가 오갔다"를 메시를 읽지 않고 안다(5.4절). 단계 0의 소스 셀에만 뜻이 있다. 굽기는 Actor 행이 하나라도 있는 공간 셀을 모두 `cells`에 적는다. 소스가 없어 HLOD가 안 나온 셀도 적어야 "구운 뒤에 생긴 셀"과 구별된다.
- 에셋은 파일 하나에 하나다. 레벨 패키지 안에 메시를 넣지 않는다. 셀이 에셋을 Soft로 따로 상주시키고 쿠킹 너겟도 에셋마다 쓰므로, 보통 메시와 같은 길을 그대로 탄다. 지형 묶음 메시(TND43)는 파일 없이 쿠킹 때 만드는 쪽이지만 HLOD는 만드는 데 오래 걸려 저장한다(HLD1).
- `LevelHlodData`와 HLOD 레벨은 쿠킹 대상이 아니고, HLOD Actor의 에셋만 셀의 의존으로 쿠킹된다. 그렇다고 칸이나 형을 `EditorOnly`로 표시하면 안 된다. 쿠커는 편집 전용 칸의 간선을 처리기에 묻지 않고 지나치고, 편집 전용 형은 거쳐 가기 전에 빼므로 그 너머의 메시가 쿠킹되지 않는다. `hlodLevel`도 보통 Soft 칸이다. 대상에서 빼는 일은 5.5절이 한다.

## 2.5 `HlodActor`

```cpp
ROCKS_CLASS()
class HlodActor final : public Actor {
    ROCKS_PROPERTY(ReadOnly) uint8 stage;   // 디버그 보기와 통계가 쓴다
};
```

- 대신하는 셀은 Actor에 적지 않는다. 굽기 결과에서는 `HlodActorRecord::sourceCell`에, 쿠킹한 레벨에서는 셀 기록의 소스 표에 있다(5.3절).
- 숨긴 상태로 저장한다(6.1절).
- Component는 정적 메시, `HlodInstancedStaticMeshComponent`, 빌더가 만든 다른 Primitive다. 모두 `Static`이고 충돌·overlap·navigation이 꺼지며, 구운 조명은 볼륨 라이트맵만 받는다(7.6절).
- Tick하지 않고 복제하지 않는다. 플레이 중에 만들거나 저장 게임에 넣지 않는다.
- entity id는 `(층 에셋 id, 소스 셀 id)`에서 유도한다. 다시 구워도 같은 셀의 같은 층이면 같다.
- 충돌이 없으므로 로드 범위보다 먼 곳의 line trace는 맞지 않는다. UE도 같다.
- 표시는 `HlodSubsystem`만 바꾼다. `SetActorHiddenInGame`을 게임 코드가 부르면 다음 상태 변화 때 덮인다.

`HlodInstancedStaticMeshComponent`는 `InstancedStaticMeshComponent`의 파생이고 데이터는 더하지 않는다. 파생을 두는 까닭은 디버그 보기와 통계에서 구분하고 인스턴스 쿠킹 규칙을 따로 고르기 위해서다.
