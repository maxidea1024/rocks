# 2. 데이터

이 장의 칸은 모두 Rocks 리플렉션 필드다. 새 `ROCKS_PROPERTY`·`ROCKS_STRUCT`·`ROCKS_ENUM`은 안정 ID를 등록한다(`ids add --field`·`--type`). EditorOnly 필드는 `#if ROCKS_WITH_EDITOR_DATA` 바로 안에 둔다.

## 2.1 스트리밍 설정(`WorldStreamingSettings`)

`WorldSettings`에 `ROCKS_PROPERTY(Edit, ScriptReadOnly, Category = "World Streaming") WorldStreamingSettings streaming`을 더한다(UE는 `AWorldSettings`의 `UWorldPartition` 객체 — WorldSettings 3장 표 88행이 이 칸을 가리킨다).

| 칸 | 형 | 기본 | 뜻 |
| --- | --- | --- | --- |
| `enabled` | `bool` | 거짓 | 참이면 스트리밍 레벨이다. 쿠킹이 셀로 나누고(3장) 게임 World가 셀을 스트리밍한다(4장) |
| `grids` | `Array<StreamingGrid>` | 격자 하나 `"Main"`(2.2절 기본값) | 이름 있는 격자. 첫 원소가 기본 격자다 |
| `layers` | `Array<WorldLayerEntry>` | 빈 목록 | 이 맵의 월드 층(2.4절) |
| `layerOperator` | `WorldLayerOperator` | `Or` | 층이 여럿인 셀의 원하는 상태를 합치는 법(UE `EWorldPartitionDataLayersLogicOperator` — `WPH/WorldPartition.h:89-93`) |

규칙:

1. **주 Level만**(LevelScript LD11과 같다). 스트리밍 레벨을 주가 아닌 Level로 요청하면(레벨 인스턴스·`main` 거짓) `LevelLoader::RequestLevel`·`PrepareLevelNow`가 `Unsupported`다. 셀 요청(4.3.1절)은 예외다. 바깥 셀에 넣는 길은 쿠킹 굽기(3.8절)다.
   - 로더는 본문을 해석하기 전에 이것을 알아야 한다. 그래서 `LevelAsset`에 `ROCKS_PROPERTY(ReadOnly) bool streaming`을 두고 저장이 WorldSettings 값을 옮겨 적는다(편집·쿠킹 패키지 모두). 쿠킹은 두 값이 다르면 `StreamingDescriptorsStale`로 실패한다. 셀 표가 빈 스트리밍 레벨도 이 칸으로 구분된다.
2. 저장 검사(LevelEditing 저장): `enabled`면 격자 이름이 비지 않고 서로 다르며, `cellSize`·`loadingRange` > 0, `layers`의 에셋이 서로 다르고 부모 번호가 앞 원소를 가리킨다(순환 없음). 어기면 저장 `InvalidArgument`(진단 칸 이름).
3. `enabled`를 바꾸는 것은 맵의 쿠킹 모양을 바꾼다 — 쿠킹 키에 든다(본문 해시가 담는다).

## 2.2 격자(`StreamingGrid`)

UE `URuntimePartitionLHGrid`에 해당한다(1.2.1·1.2.2절).

| 칸 | 형 | 기본 | 뜻 |
| --- | --- | --- | --- |
| `name` | `Name` | `"Main"` | Actor `runtimeGrid`가 고르는 이름 |
| `cellSize` | `int32`(cm) | 12800 | 단계 0 셀 한 변 |
| `loadingRange` | `int32`(cm) | 25600 | 소스 모양이 격자 범위를 쓸 때의 반지름 |
| `origin` | `Vec3d` | 0 | 격자 원점 |
| `is2D` | `bool` | 참 | 참이면 Z를 보지 않는다(셀 bounds Z는 무한) |
| `priority` | `int32` | 0 | 셀 정렬 값(작을수록 먼저 — 4.5절) |
| `blockOnSlowStreaming` | `bool` | 거짓 | 4.7절 막고 기다리기에 드는지 |
| `clientOnlyVisible` | `bool` | 거짓 | 서버가 읽지 않는 격자(4.9절) |

다른 기능(물리 region 격자·지형 — 1.4절)은 `World::WithWorldSettings<WorldSettings>`로 `streaming`을 읽는다. WorldSettings Actor 안의 값이라 포인터를 내주는 API는 두지 않는다(재생성·주 Level 파괴 뒤 매달린다). 기본값은 UE 생성자·`SetDefaultValues`와 같다(`RuntimePartition.cpp:20-28`, `RuntimePartitionLHGrid.cpp:175-179`).

## 2.3 Actor 칸

`Actor`에 EditorOnly 필드 셋을 더한다(UE도 셋 다 EditorOnly — `Actor.h:806-819`, `:1113-1145`, `:1262-1339`). 게임에서는 셀이 그 정보를 가진다.

| 칸 | 형 | 기본 | 뜻 |
| --- | --- | --- | --- |
| `runtimeGrid` | `Name` | 빈 값 | 격자 이름. 빈 값은 기본 격자(`grids[0]`) |
| `spatiallyLoaded` | `bool` | 참 | 거짓이면 공간 밖 셀(층이 없으면 항상 로드 — 3.5절) |
| `worldLayers` | `Array<SoftObjectRef<WorldLayerAsset>>` | 빈 목록 | 이 Actor가 든 월드 층 |

- 클래스가 공간 로드를 막을 수 있다: `virtual bool CanBeSpatiallyLoaded() const noexcept`(기본 참, UE `CanChangeIsSpatiallyLoadedFlag`). 거짓인 클래스의 `spatiallyLoaded`는 저장이 거짓으로 적는다(진단 없음 — 클래스 규칙).
- 클래스별 기본값(UE와 같다. 표에 없는 클래스는 참·바꿀 수 있음):

| 클래스 | `spatiallyLoaded` 기본 | 바꿀 수 있나 | UE |
| --- | --- | --- | --- |
| `WorldSettings`·레벨 스크립트·그 밖의 정보 Actor(UE Info 파생) | 거짓 | 아니오 | `Info.cpp:40`, `Info.h:48` |
| directional light Actor | 거짓 | 아니오 | `Light.cpp:266`, `DirectionalLight.h:40` |
| 범위 없는 후처리 볼륨 | 거짓 | 범위가 없는 동안 아니오 | `PostProcessVolume.cpp:172`, `.h:85` |
| `PlayerStart` | 거짓 | 예 | `PlayerStart.cpp:68` |

  `PlayerStart`는 로그인 때 World의 Actor에서 찾는다(`FindPlayerStart`). 셀에 두면 첫 막고 기다리기(4.7.3절) 앞이라 찾지 못한다. 그래서 기본이 항상 로드다. WS1에서 Rocks에 있는 클래스를 모두 훑어 이 표를 채운다.
- 없는 격자 이름은 기본 격자로 보고 쿠킹 Warning 한 줄(격자마다)을 낸다.
- 맵 `layers`에 없는 층이나 `Editor` 종류 층(2.4절)은 런타임 층 목록에서 뺀다(Editor 층은 Warning 없음, 맵에 없는 층은 Warning).

## 2.4 월드 층

### 2.4.1 `WorldLayerAsset`

`Asset` 파생 클래스다(InputAction처럼 에셋이 곧 타입 — 감싸개 없음). 클래스는 `LevelAssets` 모듈에 둔다. World 모듈은 AssetRuntime에 의존하지 않으므로 World의 칸(`Actor::worldLayers`·`WorldLayerEntry::layer`)은 `SoftObjectRef<Object>`에 에셋 타입 제한을 단다(`ReflectionCaptureComponent`의 큐브맵 칸과 같은 방식). 아래 표의 `SoftObjectRef<WorldLayerAsset>`는 그 뜻이다.

| 칸 | 형 | 기본 | 뜻 |
| --- | --- | --- | --- |
| `layerType` | `WorldLayerType` | `Runtime` | `Runtime`(실행 중 상태가 있다) · `Editor`(편집 정리용 — 쿠킹이 무시) |
| `debugColor` | `Color` | 회색 | 편집기·디버그 그리기 색(EditorOnly) |

### 2.4.2 맵의 층(`WorldLayerEntry`)

| 칸 | 형 | 기본 | 뜻 |
| --- | --- | --- | --- |
| `layer` | `SoftObjectRef<WorldLayerAsset>` | null | 층 에셋 |
| `initialState` | `WorldLayerState` | `Unloaded` | 게임 시작 상태(UE `InitialRuntimeState` 기본 Unloaded — `DataLayerInstance.cpp:34`) |
| `parent` | `int32` | −1 | 부모 층 번호(이 목록의 앞 원소). 실효 상태 = 부모 사슬 최솟값 |
| `priority` | `int32` | 0 | 셀 정렬에 더하는 값(UE 층 우선순위 — `...HashSetStreamingGeneration.cpp:167-168`) |

`WorldLayerState`는 `Unloaded = 0`, `Loaded = 1`, `Activated = 2`다(순서가 비교 뜻이다). `WorldLayerOperator`는 `Or = 0`, `And = 1`이다.

## 2.5 Actor 기술자 표

쿠킹은 Actor별 bounds가 필요하다. bounds는 메시 에셋·컴포넌트 등록이 있어야 바르게 나오므로 UE처럼 **편집기 저장 때** 적는다(UE `FWorldPartitionActorDesc`를 Actor 저장 때 채움 — `WorldPartitionActorDesc.cpp:186-252`).

`LevelAsset`에 EditorOnly 필드 `Array<StreamingActorDescriptor> streamingDescriptors`를 더한다. 저장(LevelEditing)이 **`streaming.enabled`와 무관하게 모든 레벨에** 적는다. 스트리밍하지 않는 레벨도 다른 스트리밍 레벨의 셀에 구워질 수 있기 때문이다(3.8절 — 안쪽 레벨을 켜게 하면 규칙 1 때문에 단독 인스턴스로 쓸 수 없다). 쿠킹 패키지에는 남지 않는다(EditorOnly).

행은 두 종류다.

- `Actor`: Level의 저장 Actor(`actors`) 하나. EditorOnly 클래스의 Actor는 적지 않는다(쿠킹에서 사라질 Actor가 서로 무관한 Actor를 한 셀로 묶지 않게 — UE `WorldPartitionStreamingGeneration.cpp:951`).
- `Placement`: 배치 기록(Prefab 14.7절) 하나. 펼친 노드는 실행 중 생성 목록(`spawnedActors`)에 있고 저장 Actor가 아니므로 자기 행이 없다. 그 bounds와 참조를 이 행에 합친다.

| 칸 | 형 | 뜻 |
| --- | --- | --- |
| `kind` | `StreamingDescriptorKind` | `Actor` · `Placement` |
| `entity` | `Guid` | `Actor`는 저장 entityGuid(레벨 지역 값), `Placement`는 배치 instanceGuid |
| `type` | `TypeId` | Actor 클래스(`Placement`는 배치 원소 타입) |
| `bounds` | `Box3d` | 레벨 좌표 런타임 bounds(`Placement`는 펼친 Actor bounds의 합) |
| `runtimeGrid` | `Name` | 2.3절 값 그대로(`Placement`는 첫 root Actor의 값 — 층도 같다) |
| `spatiallyLoaded` | `bool` | `spatiallyLoaded && CanBeSpatiallyLoaded()`(`Placement`는 펼친 Actor 모두의 AND) |
| `worldLayers` | `Array<AssetId>` | 2.3절 값의 에셋 id(정렬, 중복 없음) |
| `references` | `Array<Guid>` | 이 Actor와 그 Component가 강한·weak 객체 참조로 가리키는 같은 Level 다른 행의 `entity`(정렬, 중복 없음). `Placement`는 펼친 Actor들이 가리키는 바깥 행이다. 펼친 prefab 노드를 가리키는 weak 값(Prefab 14.8절 행으로 저장하는 것)도 넣는다 — 대상은 그 노드가 든 배치의 instanceGuid다. EditorOnly 필드를 통한 참조는 넣지 않는다 |

bounds 규칙:

1. Actor의 `SceneComponent` 가운데 `TryLocalBounds`가 참인 것의 `CalcBounds(월드 Transform)` 합집합이다(Component의 편집 World 월드 Transform — 레벨 좌표).
2. 그런 Component가 없으면 root Component 위치의 크기 0 상자다.
3. root Component도 없으면 `spatiallyLoaded`를 거짓으로 적는다(위치가 없다 — 저장 Warning 한 줄).

쿠킹은 표를 본문과 대조한다(3.1절). 표가 본문과 다르면(빠진 Actor·배치, 남는 행, 클래스나 참조 다름) 쿠킹은 `CorruptData`로 실패하고 "레벨을 다시 저장하라"는 진단을 낸다. 표를 쿠킹이 다시 계산하지 않는다(조용한 대체 금지 — 쿠킹 World에는 등록된 Component가 없다).

## 2.6 스트리밍 소스

### 2.6.1 `StreamingSource`

`ROCKS_STRUCT`(Sparks가 읽을 수 있게)다. UE `FWorldPartitionStreamingSource`(1.2.4절)의 런타임 칸과 같다.

| 칸 | 형 | 기본 | 뜻 |
| --- | --- | --- | --- |
| `name` | `Name` | 빈 값 | 진단 이름 |
| `location` | `Vec3d` | 0 | 월드 위치 |
| `rotation` | `Quat` | 항등 | 부채꼴 모양 방향 |
| `targetState` | `StreamingSourceTargetState` | `Activated` | `Loaded`·`Activated` |
| `blockOnSlowLoading` | `bool` | 거짓 | 4.7절 |
| `priority` | `uint8` | 128 | 작을수록 먼저(상수 `StreamingSourcePriority::Highest 0·High 64·Normal 128·Low 192·Lowest 255` — `WorldPartitionStreamingSource.h:328-337`) |
| `velocity` | `Vec3d` | 0 | 정렬에 쓰는 속도(cm/s). 0이면 쓰지 않는다(4.5절) |
| `targetBehavior` | `StreamingSourceTargetBehavior` | `Include` | `Include`면 `targetGrids`만, `Exclude`면 그것 빼고. 빈 `Include` 목록은 모든 격자 |
| `targetGrids` | `Array<Name>` | 빈 목록 | 격자 이름 |
| `shapes` | `Array<StreamingSourceShape>` | 빈 목록 | 비면 격자 로드 범위 구 하나 |
| `force2D` | `bool` | 거짓 | 3D 격자에서도 Z를 보지 않는다 |

`StreamingSourceShape`(기본값 `WorldPartitionStreamingSource.h:99-107`):

| 칸 | 형 | 기본 | 뜻 |
| --- | --- | --- | --- |
| `useGridLoadingRange` | `bool` | 참 | 참이면 반지름 = 격자 `loadingRange × loadingRangeScale` |
| `loadingRangeScale` | `float` | 1 | |
| `radius` | `float`(cm) | 10000 | `useGridLoadingRange`가 거짓일 때 반지름 |
| `isSector` | `bool` | 거짓 | 부채꼴 |
| `sectorAngle` | `float`(도) | 360 | 0–360 |
| `location` | `Vec3d` | 0 | 소스 기준 상대 위치 |
| `rotation` | `Rotator` | 0 | 소스 기준 상대 회전 |

### 2.6.2 제공자

```cpp
// 셀 스트리밍 소스를 내는 객체다(UE IWorldPartitionStreamingSourceProvider).
class StreamingSourceProvider {
public:
    // 이번 프레임의 소스를 out 끝에 더한다. 낼 것이 없으면 아무것도 더하지 않는다.
    // 오류: 할당 실패(OutOfMemory) — 정책이 이번 판정을 버리고 다음 프레임에 다시 한다.
    virtual Result<void> AppendStreamingSources(Array<StreamingSource>& out) const noexcept = 0;
    // 진단 이름의 주인이다(소스 name이 비면 이 객체 이름을 쓴다).
    virtual ObjectHandle StreamingSourceOwner() const noexcept = 0;
protected:
    ~StreamingSourceProvider() = default;
};
```

두 형은 World 모듈에 둔다(Gameplay·컴포넌트 모듈이 `WorldStreaming`에 의존하지 않게). 등록은 `World::AddStreamingSourceProvider`·`RemoveStreamingSourceProvider`다(4.2절). Game 스레드에서, 소스를 모으는 중(`AppendStreamingSources` 안)이 아닐 때 부른다.

### 2.6.3 `PlayerController`

`PlayerController`에 필드 다섯을 더하고 제공자가 된다(UE `PlayerController.h:557-577`, 기본값 `PlayerController.cpp:226-229`).

| 칸 | 형 | 기본 |
| --- | --- | --- |
| `streamingSourceEnabled` | `bool` | 참 |
| `streamingSourceShouldActivate` | `bool` | 참 |
| `streamingSourceShouldBlockOnSlowStreaming` | `bool` | 참 |
| `streamingSourcePriority` | `uint8` | 128 |
| `streamingSourceShapes` | `Array<StreamingSourceShape>` | 빈 목록 |

- 소스는 로컬 controller이거나 권한이 있을 때만 낸다(UE `:3733-3742`). 위치·회전은 view target Actor의 눈 시점(`ActorEyesViewPoint` — UE `:3705-3717`)이다. 카메라가 갱신되기 전에도 맞다(4.7.3절 — BeginPlay 앞 막고 기다리기). view target이 없으면 Pawn의 눈 시점, Pawn도 없으면 내지 않는다.
- `targetState`는 `streamingSourceShouldActivate`면 `Activated`, 아니면 `Loaded`다.
- 등록은 controller가 World의 controller 목록에 들 때, 해제는 빠질 때다(UE `OnAddedToPlayerControllerList` — `:3684-3691`).

### 2.6.4 `StreamingSourceComponent`(Components CM11)

`Component` 파생, tick 없음, 제공자(UE `WorldPartitionStreamingSourceComponent.h:56-90`, 기본값 `.cpp:11-23`). 칸: `streamingSourceEnabled`(참) · `targetState`(`Activated`) · `priority`(128) · `targetBehavior`(`Include`) · `targetGrids` · `shapes`. 위치·회전은 소유 Actor root Component의 월드 값이다. Register에서 `World::AddStreamingSourceProvider`, Unregister에서 `RemoveStreamingSourceProvider`. 층을 고르는 칸은 없다(UE 소스도 층이 아니라 격자를 고른다 — 층은 4.4절 상태 API가 켠다). 완료 질의 `IsStreamingCompleted()`는 4.7절 API를 이 소스 하나로 부른다.
