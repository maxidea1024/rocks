# 2. 데이터

이 장의 칸은 모두 Rocks 리플렉션 필드다. 새 `ROCKS_PROPERTY`·`ROCKS_STRUCT`·`ROCKS_ENUM`은 안정 ID를 등록한다(`ids add --field`·`--type`). EditorOnly 필드는 `#if ROCKS_WITH_EDITOR_DATA` 바로 안에 둔다.

## 2.1 스트리밍 설정(`WorldStreamingSettings`)

`WorldSettings`에 `ROCKS_PROPERTY(Edit, Category = "World Streaming") WorldStreamingSettings streaming`을 더한다(UE는 `AWorldSettings`의 `UWorldPartition` 객체 — WorldSettings 3장 표 88행이 이 칸을 가리킨다).

| 칸 | 형 | 기본 | 뜻 |
| --- | --- | --- | --- |
| `enabled` | `bool` | 거짓 | 참이면 스트리밍 레벨이다. 쿠킹이 셀로 나누고(3장) 게임 World가 셀을 스트리밍한다(4장) |
| `mainGrid` | `StreamingGrid` | 2.2절 기본값, 이름 빈 값 | 주 격자. Actor가 격자를 고르지 않으면 쓴다. 이름이 비면 `"Main"`(`DefaultStreamingGridName`)이다 |
| `additionalGrids` | `Array<StreamingGrid>` | 빈 목록 | 이름으로 고르는 격자들 |
| `navigationChunkSize` | `int32`(EditorOnly) | 102400 cm | 셀에 나눠 싣는 navigation tile 묶음의 칸 크기(내비게이션 8.2절 ND62) |
| `layers` | `Array<WorldLayerEntry>` | 빈 목록 | 이 맵의 월드 층(2.4절) |
| `baseNavigationLayers` | `Array<SoftObjectRef<Object>>`(EditorOnly) | 빈 목록 | 저장 navmesh에 넣을 층. `layers`에 있는 층이어야 한다(내비게이션 8.8절, UE `BaseNavmeshDataLayers`) |
| `layerOperator` | `WorldLayerOperator` | `Or` | 층이 여럿인 셀의 원하는 상태를 합치는 법(UE `EWorldPartitionDataLayersLogicOperator` — `WPH/WorldPartition.h:89-93`) |

격자 번호는 0이 `mainGrid`, i + 1이 `additionalGrids[i]`다(`GridCount()`·`Grid(index)`). 주 격자를 배열 밖에 둔 까닭: 배열 기본값에 원소를 두면 지운 배열과 기본 배열을 구분하는 규칙이 따로 필요하고, 격자가 0개인 상태를 검사해야 한다. 따로 두면 주 격자는 늘 하나다.

규칙:

1. **주 Level만**(LevelScript LD11과 같다). 스트리밍 레벨을 주가 아닌 Level로 요청하면(레벨 인스턴스·`main` 거짓) `LevelLoader::RequestLevel`·`PrepareLevelNow`가 `Unsupported`다. 셀 요청(4.3.1절)은 예외다. 바깥 셀에 넣는 길은 쿠킹 굽기(3.8절)다.
   - 로더는 본문을 해석하기 전에 이것을 알아야 한다. 그래서 `LevelAsset`에 `ROCKS_PROPERTY(ReadOnly) bool streaming`을 두고 저장이 WorldSettings 값을 옮겨 적는다(편집·쿠킹 패키지 모두). 쿠킹은 두 값이 다르면 `StreamingDescriptorsStale`로 실패한다. 셀 표가 빈 스트리밍 레벨도 이 칸으로 구분된다.
2. 저장·쿠킹 검사(`ValidateLevelForSave`의 `EditorSave`·`Cook`): `enabled`면 더한 격자의 이름이 비지 않고 주 격자(이름이 비면 `"Main"`)를 포함해 서로 다르며, `cellSize`·`loadingRange` > 0, `origin`이 유한하고, `layers`의 에셋이 비지 않고 서로 다르며 부모 번호가 앞 원소를 가리키고(순환 없음), `navigationChunkSize`가 100 이상이고, `baseNavigationLayers`의 층이 모두 `layers`에 있다. 어기면 `InvalidArgument`이고 위반마다 진단 `InvalidStreamingSettings`(칸 경로 — 예 `streaming.additionalGrids[1].name`)다.
   - 맵과 Actor의 층 칸이 가리키는 에셋이 `WorldLayerAsset`이 아니면 저장이 `TypeMismatch`다(`enabled`와 무관). 색인에 없는 에셋은 막지 않는다(의존 표의 없는 대상 경고).
3. `enabled`를 바꾸는 것은 맵의 쿠킹 모양을 바꾼다 — 쿠킹 키에 든다(본문 해시가 담는다).

## 2.2 격자(`StreamingGrid`)

UE `URuntimePartitionLHGrid`에 해당한다(1.2.1·1.2.2절).

| 칸 | 형 | 기본 | 뜻 |
| --- | --- | --- | --- |
| `name` | `Name` | 빈 값 | Actor `runtimeGrid`가 고르는 이름. 주 격자만 비울 수 있다(그때 `"Main"`) |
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
| `runtimeGrid` | `Name` | 빈 값 | 격자 이름. 빈 값은 주 격자(`mainGrid`) |
| `spatiallyLoaded` | `bool` | 참 | 거짓이면 공간 밖 셀(층이 없으면 항상 로드 — 3.5절) |
| `worldLayers` | `Array<SoftObjectRef<WorldLayerAsset>>` | 빈 목록 | 이 Actor가 든 월드 층 |

- 클래스가 공간 로드를 막을 수 있다: `virtual bool CanBeSpatiallyLoaded() const noexcept`(기본 참, UE `CanChangeIsSpatiallyLoadedFlag`). 거짓인 클래스의 `spatiallyLoaded`는 저장이 거짓으로 적는다(진단 없음 — 클래스 규칙). `Actor::CanEdit`이 그 칸을 사용자·도구 편집에서 잠근다(파생이 자기 `CanEdit`을 두면 `Actor::CanEdit`도 함께 본다). 클래스 기본값은 생성자의 `SetDefaultSpatiallyLoaded(false)`다.
- 세 칸의 Inspector 범주는 "Actor Streaming"이고, 늘 읽는 `WorldSettings`·`LevelScript`는 그 범주를 숨긴다.
- 클래스별 기본값(UE와 같다. 표에 없는 클래스는 참·바꿀 수 있음):

| 클래스 | `spatiallyLoaded` 기본 | 바꿀 수 있나 | UE |
| --- | --- | --- | --- |
| `WorldSettings`·`LevelScript` | 거짓 | 아니오 | `Info.cpp:40`, `Info.h:48` |
| `HeightFog`·`SkyAtmosphere`·`VolumetricCloud`·`HeterogeneousVolume`·`SkyLight`(UE Info 파생) | 거짓 | 아니오 | 위와 같음 |
| `DirectionalLight` | 거짓 | 아니오 | `Light.cpp:266`, `DirectionalLight.h:40` |
| `LocalFogVolume` | 거짓 | 예 | `Info.cpp:40`, `LocalFogVolume.h:36` |
| `PlayerStart` | 거짓 | 예 | `PlayerStart.cpp:68` |
| `NavMeshBoundsVolume` | 거짓 | 예 | `NavMeshBoundsVolume.cpp:49` |
| 범위 없는 후처리 볼륨 Actor(아직 없다 — 만들 때) | 거짓 | 범위가 없는 동안 아니오 | `PostProcessVolume.cpp:172`, `.h:85` |
| 지형 공유 Actor(Terrain 세션 — 5.4절) | 거짓 | 아니오 | — |

  `PlayerStart`는 로그인 때 World의 Actor에서 찾는다(`FindPlayerStart`). 셀에 두면 첫 막고 기다리기(4.7.3절) 앞이라 찾지 못한다. 그래서 기본이 항상 로드다. `GameDirector`·`GameState`·`PlayerState`는 레벨에 놓지 않고 저장하지 않으므로 표에 없다. 새 Actor 클래스가 맵 전체에 하나인 것이면 이 표와 함께 더한다.
- 없는 격자 이름은 기본 격자로 보고 쿠킹 Warning 한 줄(격자마다)을 낸다.
- 맵 `layers`에 없는 층이나 `Editor` 종류 층(2.4절)은 런타임 층 목록에서 뺀다(Editor 층은 Warning 없음, 맵에 없는 층은 Warning).

## 2.4 월드 층

### 2.4.1 `WorldLayerAsset`

`Asset` 파생 클래스다(InputAction처럼 에셋이 곧 타입 — 감싸개 없음). 클래스는 `LevelAssets` 모듈에 둔다. World 모듈은 AssetRuntime에 의존하지 않으므로 World의 칸(`Actor::worldLayers`·`WorldLayerEntry::layer`)은 `SoftObjectRef<Object>`에 에셋 타입 제한을 단다(`ReflectionCaptureComponent`의 큐브맵 칸과 같은 방식). 아래 표의 `SoftObjectRef<WorldLayerAsset>`는 그 뜻이다.

| 칸 | 형 | 기본 | 뜻 |
| --- | --- | --- | --- |
| `layerType` | `WorldLayerType` | `Runtime` | `Runtime`(실행 중 상태가 있다) · `Editor`(편집 정리용 — 쿠킹이 무시) |
| `debugColor` | `LinearColor` | 회색 | 편집기·디버그 그리기 색(EditorOnly) |

### 2.4.2 맵의 층(`WorldLayerEntry`)

| 칸 | 형 | 기본 | 뜻 |
| --- | --- | --- | --- |
| `layer` | `SoftObjectRef<WorldLayerAsset>` | null | 층 에셋. `LazyLoad` 칸이라 레벨의 Soft 의존이다(런타임은 층을 id로만 다룬다 — 3.6절) |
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
| `boundsMin`·`boundsMax` | `Vec3d` | 레벨 좌표 런타임 bounds 상자의 두 모서리(`Placement`는 펼친 Actor bounds의 합) |
| `runtimeGrid` | `String` | 2.3절 값(`Placement`는 EditorOnly가 아닌 원형 순서 첫 Actor의 값 — 층도 같다). 저장과 쿠킹의 NamePool이 다를 수 있어 `Name`이 아니라 문자열이다 |
| `spatiallyLoaded` | `bool` | `spatiallyLoaded && CanBeSpatiallyLoaded()`(`Placement`는 펼친 Actor 모두의 AND) |
| `worldLayers` | `Array<AssetId>` | 2.3절 값의 에셋 id(정렬, 중복 없음) |
| `references` | `Array<Guid>` | 이 Actor와 그 Component가 강한·weak 객체 참조로 가리키는 같은 Level 다른 행의 `entity`(정렬, 중복 없음). `Placement`는 펼친 Actor들이 가리키는 바깥 행이다. 펼친 prefab 노드를 가리키는 weak 값(Prefab 14.8절 행으로 저장하는 것)도 넣는다 — 대상은 그 노드가 든 배치의 instanceGuid다. EditorOnly 필드를 통한 참조는 넣지 않는다 |

bounds 규칙:

1. Actor의 `SceneComponent` 가운데 `Bounds()`의 크기가 0이 아닌 것의 합집합이다. EditorOnly 클래스 Component(그 아래 포함)는 뺀다. `TryLocalBounds`로 고르지 않는다 — instanced mesh처럼 local 상자 하나로 답하지 못하는 Component가 빠진다. 크기 0인 Component(위치만 있는 것)는 상자를 넓히지 않는다.
2. 그런 Component가 없으면 root Component 위치의 크기 0 상자다.
3. root Component도 없거나 위치가 유한하지 않으면 `spatiallyLoaded`를 거짓으로 적는다(위치가 없다). 펼친 Actor가 없는 배치(원형을 못 찾음)나 펼친 Actor가 모두 EditorOnly인 배치도 같다. 저장마다 한 줄로 모아 알린다(Actor 수와 첫 Actor, 배치 수). 스트리밍을 켠 레벨은 Warning, 끈 레벨은 Info다.
4. 다른 Transform으로 편입한 레벨(편집 중인 레벨 인스턴스)은 Component의 월드 Transform에서 레벨 Transform을 뺀 값으로 `CalcBounds`를 부른다(회전한 월드 상자를 다시 돌려 넓어지지 않게). 지역 bounds만 답하는 Component(데칼, 스플라인, 편집 메시, 이펙트, 월드 위젯, 월드 글자)는 기본 `CalcBounds`가 그 상자를 옮긴다(엔진 런타임 23장).
5. bounds가 에셋에서 오는데 그 값이 아직 없는 Component(메시 정보가 오기 전)는 저장이 그 에셋을 직접 읽어 계산한다(WSD21, 2.5.1절). 로더가 없거나 아직 읽는 중이라고 점으로 적지 않는다. 저장은 프레임을 돌리며 로드를 기다리지 않는다.

`Standalone` 레벨 인스턴스의 `LevelInstanceActor`는 편집 World에서 안쪽 레벨이 다른 Level이라 자기 root 위치의 점만 가진다. `Embedded` 인스턴스는 쿠킹이 안쪽 행으로 바꾸므로(3.8절) 이 점을 쓰지 않는다. `Standalone` 인스턴스는 쿠킹이 이 행의 bounds를 안쪽 레벨 행 bounds의 합(인스턴스 Transform 적용)으로 바꾼다(3.10절).

펼친 Actor를 배치에 잇는 길은 `World::GetPlacementMember`(배치 hook `memberOf`)다. 참조는 `CollectActorReferences`(World — 저장 검사와 같은 수집기)가 모은다. Actor마다 그래프를 한 번 더 인코딩하므로 아주 큰 레벨의 저장 시간에 든다 — LevelBench로 재고(WS5 측정), 크면 저장 검사와 한 번에 모은다.

저장을 거치지 않은 새 레벨(`NewLevelAsset`·`FillNewLevelAsset`)도 WorldSettings 행 하나를 적는다(쿠킹 대조가 막지 않게).

레벨 사본 저장(자동 저장·Tryout)은 사본에만 새 표를 쓴다. 레벨 복제는 행의 `entity`·`references`를 본문과 같은 유도로 바꾸고(`Actor`는 `DuplicatedEntityDomain`, `Placement`는 `DuplicatedPlacementDomain`) 다시 정렬한다. 층을 함께 복제한 묶음이면 `worldLayers`도 사본 id로 바꾼다.

쿠킹은 표를 본문과 대조한다(3.1절). 표가 본문과 다르면(빠진 Actor·배치, 남는 행, 클래스나 참조 다름) 쿠킹은 `CorruptData`로 실패하고 "레벨을 다시 저장하라"는 진단을 낸다. 표를 쿠킹이 다시 계산하지 않는다(조용한 대체 금지 — 쿠킹 World에는 등록된 Component가 없다).

### 2.5.1 아직 읽지 않은 에셋의 bounds

메시 정보가 오지 않은 Component는 `Bounds()`의 크기가 0이라 규칙 1에서 빠지고, 행은 root 위치의 점이 된다. 로드가 끝나기 전의 저장·자동 저장·Tryout 사본과, 에셋 로더가 없는 World(명령·도구)의 저장에서 생긴다. 쿠킹은 이 행으로 셀을 정하므로 큰 메시가 작은 셀에 들고 늦게 올라온다. UE는 `AActor::GetStreamingBounds`가 `UStaticMeshComponent::CalcBounds`를 거쳐 메모리에 있는 `UStaticMesh::GetBounds`를 읽으므로 이 상태가 없다.

| 이름 | 모듈 | 하는 일 |
| --- | --- | --- |
| `ComponentAssetBoundsSource` | World | 인터페이스. `Find(AssetId, ComponentBounds&)`가 에셋의 지역 bounds를 준다. 모르면 거짓이다. `FindData(AssetId, TypeId)`는 크기를 셈할 값의 사본을 준다. 모르거나 에셋이 그 타입이 아니면 null이다(기본 구현도 null) |
| `AssetBoundsData` | ObjectRuntime | 그 사본의 기반 형이다. 에셋마다 상자 하나로 답할 수 없는 타입이 파생한다(글꼴은 놓는 글에 따라 크기가 다르다). 에셋 객체를 가리키지 않아 패키지를 닫은 뒤에도 쓴다. World가 AssetRuntime을 모르므로 `AssetId` 옆에 둔다 |
| `SceneComponent::TryBoundsFromAssets(world, source, bounds)` | World | virtual. 메시 정보를 기다리는 Component만 참이고, 지역 bounds를 source에 물어 `CalcBounds`와 같은 식으로 계산한다. 거짓이면 부르는 쪽이 `CalcBounds`를 쓴다. 기본 구현은 `TryLocalBoundsFromAssets`가 준 지역 bounds를 옮긴다 |
| `SceneComponent::TryWorldBoundsFromAssets(source, bounds)` | World | 지금 자리의 `Bounds()`에 대응한다. 지역 bounds가 있는 Component(`TryLocalBoundsFromAssets`)는 월드 행렬로 옮기고, 없으면 `TryBoundsFromAssets`를 부른다 |
| `AssetBoundsExtension` | AssetRuntime | 에셋 타입 확장(`AssetTypeHooks::extension`). 열린 편집용 대표 에셋에서 지역 bounds 상자를 구하는 함수다. `MeshTools`가 StaticMesh와 SkeletalMesh에 등록한다. 메시를 가리키는 에셋은 자기 모듈이 등록하고 `ReadStaticMeshSourceBounds`(`MeshTools`)로 그 메시의 상자를 답한다(식생 타입 — Foliage 8.8절) |
| `AssetBoundsDataExtension` | AssetRuntime | 에셋 타입 확장. 열린 대표 에셋에서 `AssetBoundsData` 사본을 만드는 함수다. `FontTools`가 Font에([글꼴](../Font/18-TextRender.ko.md) 18.5절), `CurveAssetTools`가 FloatCurveAsset에([머티리얼 빌보드](../EngineRuntime/48-MaterialBillboard.ko.md) 48.4절) 등록한다 |
| `AssetBoundsReader` | LevelAssetsEditor | 위 source의 구현. 물은 에셋을 모으고 `Read(packages, hooks)`가 한 번에 읽는다. 에셋의 타입이 건 확장을 모두 부르고, 하나라도 답하면 읽은 것이다. `FindMissing`이 읽지 못한 수와 첫 에셋을 준다. 레벨 저장과 가상 텍스처 볼륨의 범위 맞추기(VirtualTexture 9.1.1절)가 쓴다 |

- StaticMesh와 Skinned/SkeletalMesh Component가 `TryBoundsFromAssets`를 재정의하고 `CalcBounds`와 식을 나눠 갖는다. StaticMesh 파생은 메시의 지역 bounds를 받는 `TryLocalMeshBounds(mesh, local)`과 `CalcMeshBounds(world, mesh)`를 재정의하면 두 길이 함께 따른다(InstancedStaticMesh는 앞의 것이 거짓이고 뒤의 것이 인스턴스마다 합친다. SplineMesh는 앞의 것만 재정의해 휜 상자를 낸다 — EngineRuntime 46.5절). 같은 지역 bounds를 든 메시 정보를 넣은 뒤의 `CalcBounds`와 bit까지 같다.
- 편집용 패키지의 메시는 `renderData`가 비어 있다(쿠킹이 채운다). 그래서 확장은 원본 LOD 0(쿠킹이 고르는 원본과 같다)를 통째로 읽어(`MeshSource::Load`), 빌드 크기(`buildScale` — StaticMesh만, 스킨 메시 빌드는 쓰지 않는다)를 곱하고 `positiveBoundsExtension`·`negativeBoundsExtension`을 더한 상자를 낸다. 메시를 빌드하지 않는다.
- 쿠킹이 렌더 정점으로 남기는 위치만 센다: 퇴화하지 않은 삼각형이 쓰는 정점이다. 어느 삼각형도 쓰지 않는 정점은 상자를 넓히지 않는다. 스킨 메시는 원본 없는 LOD를 건너뛰고 남은 첫 LOD를 쓴다(쿠킹과 같다).
- 이 상자는 LOD 0을 줄이지 않는 메시에서 쿠킹한 메시의 상자와 같다. LOD 0을 줄이는 메시는 줄이기 전 모양의 상자라 조금 다를 수 있다. 저장할 때 메시 정보가 이미 있으면 쿠킹한 상자를 쓰므로, 이런 메시만 저장 시점에 따라 행이 조금 다르다. 저장마다 모든 메시의 원본을 읽지 않으려고 받아들인다.
- 로드 사본이 있는 Component는 사본을 쓴다. source에 묻지 않는다.
- leader를 따르는 skinned는 자기 메시가 있어도 leader가 메시를 기다리면 묻는다. leader의 메시도 같은 source로 풀린다.
- 저장은 먼저 레벨의 Component를 훑어 기다리는 에셋의 id만 모은다(정렬, 중복 없음). 이때 source는 답하지 않는다. EditorOnly Component에는 묻지 않는다(행에 들지 않는다).
- 모인 것이 있으면 World 객체를 빌린 범위를 나와 에셋마다 한 번 `EditorPackageSet::Open`하고 확장으로 읽는다. 그 값을 든 source로 표를 한 번 만든다. 새로 연 패키지는 에셋 16개마다 `CloseTemporary`로 닫는다(큰 레벨의 메시 원본을 한꺼번에 들고 있지 않는다). 저장은 그 뒤 의존 테이블을 만들며 레벨이 직접 쓰는 메시를 다시 열어 둔다(LevelPackage 2.4절). 이미 열린 패키지는 저장하지 않은 편집까지 든 그 객체를 읽는다(편집 World가 보여 줄 크기와 같다).
- 읽지 못한 에셋(색인에 없음, 손상, 확장 없는 타입, 원본 없는 메시)의 Component는 규칙 1처럼 빠진다. 저장마다 Warning 한 줄로 모아 알린다(에셋 수와 첫 에셋). 저장은 막지 않는다. 메시를 고르지 않은 Component는 알리지 않는다. 할당 실패는 저장 오류다.
- 다른 Transform으로 편입한 레벨의 shear 갈래(규칙 4)는 월드 상자를 옮긴다. 그 월드 상자는 `TryWorldBoundsFromAssets`로 구한다. 이때 지역 bounds가 있는 Component는 월드 행렬 그대로 옮겨 회전과 크기를 잃지 않고, 없는 Component(인스턴스, leader를 따르는 skinned)는 `Bounds`처럼 위치만 쓴다.
- Tryout은 스트리밍을 켜지 않은 레벨의 메시를 읽지 않는다(행을 만들지 않는다).
- 라이트맵 굽기가 쓰는 셀 번호(`ListLevelStreamingOwners`)도 `World` 행을 쓰면 같은 길이다. `SavedLevel`은 저장된 행을 그대로 쓰므로 메시를 읽지 않는다(Ignis 14.17.3절).
  - 결과에는 셀 표(`LevelStreamingOwners::cells`)와 맵 층 종류(`layerTypes`)도 있다. 표의 자리가 셀 번호다. 칸은 셀 id, 이름, 격자, 층, 상자, 든 행의 수와 해시다. HLOD 굽기가 쓴다(HLOD 3.2절의 3).
  - id와 행의 해시는 쿠킹과 같은 함수(`StreamingCellPlanId`, `HashHlodSourceRows`)로 낸다. 셀 번호는 볼륨의 벽돌만 든 셀 때문에 쿠킹과 어긋날 수 있으므로(Ignis 14.17.7절), 쿠킹과 견줄 때는 id를 쓴다.

## 2.6 스트리밍 소스

### 2.6.1 `StreamingSource`

`ROCKS_STRUCT`(Sparks가 읽을 수 있게)다. UE `FWorldPartitionStreamingSource`(1.2.4절)의 런타임 칸과 같다.

| 칸 | 형 | 기본 | 뜻 |
| --- | --- | --- | --- |
| `name` | `Name` | 빈 값 | 진단 이름. 비어도 된다 |
| `owner` | `ObjectHandle`(native) | null | 제공자의 주인. World가 모을 때 채우고 진단이 번호를 적는다 |
| `location` | `Vec3d` | 0 | 월드 위치 |
| `rotation` | `Quatd` | 항등 | 부채꼴 모양 방향 |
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
ROCKS_INTERFACE(NativeOnly)
class IStreamingSourceProvider {
public:
    // 이번 프레임의 소스를 out 끝에 더한다. 낼 것이 없으면 아무것도 더하지 않는다.
    // 오류: 할당 실패(OutOfMemory) — 정책이 이번 판정을 버리고 다음 프레임에 다시 한다.
    virtual Result<void> AppendStreamingSources(Array<StreamingSource>& out) const noexcept = 0;
    // 진단 이름의 주인이다(World가 `StreamingSource::owner`에 적는다).
    virtual ObjectHandle StreamingSourceOwner() const noexcept = 0;
    // 플레이어가 보는 자리를 내는 제공자인지다(PlayerController).
    virtual bool IsPlayerView() const noexcept { return false; }
    // 참인 동안 World는 플레이어 제공자를 부르지 않는다.
    virtual bool ReplacesPlayerViews() const noexcept { return false; }
protected:
    ~IStreamingSourceProvider() = default;
};
```

제공자는 리플렉션 interface다. 리플렉션 클래스인 PlayerController가 두 번째 base로 가질 수 있는 것은 리플렉션 interface뿐이다(UE도 UInterface).

편집기가 도는 게임을 제 카메라로 볼 때(Simulate와 조종 놓기 — RocksStrata 54장 STD397)는 그 카메라가 플레이어를 대신한다. `ReplacesPlayerViews`가 참인 제공자가 하나라도 있으면 World는 `IsPlayerView`인 제공자를 부르지 않는다. 컴포넌트와 스크립트의 소스는 그대로 모은다(UE `WorldPartitionSubsystem.cpp:1016-1045`의 `bAllowPlayerControllerStreamingSources`). 두 값은 모을 때마다 다시 묻는다(WSD22).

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

- 소스는 로컬 controller이거나 권한이 있을 때만 낸다(UE `:3733-3742`). 위치·회전은 view target Actor의 눈 시점(`ActorEyesViewPoint` — UE `:3705-3717`)이다. 카메라가 갱신되기 전에도 맞다(4.7.3절 — BeginPlay 앞 막고 기다리기). view target이 없으면 Pawn의 눈 시점, Pawn도 없으면 `StreamingOrigin`이다: 마지막으로 고른 시작 자리나 조종을 놓은 자리다. 클라이언트에는 서버가 보내고, 구경만 하는 플레이어도 시작 자리를 갖는다([게임 네트워킹](../GameNetworking/06g-ReplicationFramework.ko.md) 6.67절). 정한 적이 없으면 내지 않는다.
- `targetState`는 `streamingSourceShouldActivate`면 `Activated`, 아니면 `Loaded`다.
- 등록은 `OnFrameworkPostAwake`에서 World의 controller 목록에 든 뒤, 해제는 `OnFrameworkEndPlay`에서다(UE `OnAddedToPlayerControllerList` — `:3684-3691`).

### 2.6.4 `StreamingSourceComponent`(Components CM11)

`Component` 파생, tick 없음, 제공자(UE `WorldPartitionStreamingSourceComponent.h:56-90`, 기본값 `.cpp:11-23`). 모듈은 `WorldStreaming`이다. 완료 질의가 Subsystem을 부르고, 스트리밍을 쓰지 않는 게임은 이 컴포넌트도 쓰지 않는다.

| 칸 | 형 | 기본 |
| --- | --- | --- |
| `streamingSourceEnabled` | `bool` | 참 |
| `targetState` | `StreamingSourceTargetState` | `Activated` |
| `priority` | `uint8` | 128 |
| `targetBehavior` | `StreamingSourceTargetBehavior` | `Include` |
| `targetGrids` | `Array<Name>` | 빈 목록 |
| `shapes` | `Array<StreamingSourceShape>` | 빈 목록 |

- **자리**: 위치는 소유 Actor의 `ActorLocation()`, 회전은 뿌리 Component의 월드 회전이다. 뿌리가 없으면 원점과 항등 회전이다(UE `GetActorLocation`과 같다).
- **등록**: `OnRegister`에서 `World::AddStreamingSourceProvider`, `OnUnregister`에서 `RemoveStreamingSourceProvider`를 부른다. Game·Tryout World에서만 한다(UE `IsGameWorld`). 편집 World와 미리보기 World에서는 아무 일도 하지 않는다.
- **레벨에 놓기**: 소유 Actor의 `spatiallyLoaded`를 끈다. 켜져 있으면 Actor가 셀에 들어가, 다른 소스가 그 셀을 읽기 전에는 이 소스도 없다. 끄면 자기 셀과 함께 내려가 다시 켤 수도 없다(UE도 막지 않는다).
- **검사**: `SetTargetGrids`는 World 안에서 그 World의 이름 pool이 발급하지 않은 이름을, `SetShapes`는 비유한 수를 거부한다. 이름 없는 주 격자는 `DefaultStreamingGridName`으로 고른다.
- **진단**: 이름은 비워 둔다. World가 모을 때 `StreamingSource::owner`에 이 컴포넌트를 적고, 버린 소스 경고가 그 번호를 적는다(UE는 Actor 이름을 넣는다).
- **켜고 끄기**: `streamingSourceEnabled`만 본다. Component의 활성(`SetEnabled`)은 보지 않는다(UE와 같다).
- **편집**: 위의 여섯 칸은 모두 private이고 생성 setter와 통지가 있다([엔진 런타임](../EngineRuntime/README.ko.md) 24.3.10절). 소스를 모을 때 값을 읽으므로 Apply는 없다. 바꾼 값은 다음 판정부터 쓰인다. Sparks에서는 켜기·상태·우선순위와 `targetBehavior`를 바꿀 수 있다. `targetGrids`와 `shapes`는 아직 Sparks에서 읽거나 쓸 수 없다(UE는 `BlueprintReadWrite`).
- **없는 칸**: 층을 고르는 칸은 없다(UE 소스도 층이 아니라 격자를 고른다 — 층은 4.4절 상태 API가 켠다). UE `DebugColor`는 `StreamingSource`에 디버그 색이 없어 두지 않는다. `blockOnSlowLoading`과 `force2D`는 UE 컴포넌트에도 칸이 없어 기본값(거짓)이다.
- **완료 질의**: `Result<bool> IsStreamingCompleted()`는 4.7.1절 API를 이 소스 하나로 부른다. 지금 자리와 값으로 묻고 셀을 읽기 시작하지 않는다. 소스가 꺼졌거나 스트리밍하는 맵이 없으면 참이다(UE와 같다). Sparks에서도 부른다.
- **고른 범위 그리기**(UE `DrawVisualization`, 편집 데이터 빌드만): 편집 World에서 소유 Actor나 그 Component 가운데 하나를 고르면 범위를 흰 1픽셀 선으로 그린다. 물체에 가리고, 눌러서 고를 수 없다. 꺼진 소스도 그린다(UE와 같다).
  - **값**: 에디터 전용 칸 `defaultVisualizerLoadingRange`(`int32`, cm, 기본 10,000, 최소 1, 분류 `Debug`)를 격자 로드 범위로 쓴다. 게임 동작은 바꾸지 않고 쿠킹 본문에 없다. 에디터 전용이라 setter와 통지는 없다. UE는 `float`이지만 이 칸이 대신하는 `StreamingGrid::loadingRange`에 맞춰 정수로 한다.
  - **모양**: 4.4.2절 판정과 같은 식(`MakeStreamingVolume`)을 3D 격자와 이 칸의 값으로 부른다. 구와 360도 이상의 부채꼴은 `ShapeLineList::AddSphere`, 부채꼴은 `AddCappedCone`(반각 = 각 ÷ 2)이다. 반지름이나 각이 0 이하인 모양은 그리지 않는다. UE는 부채꼴을 17장의 호로 촘촘히 그리지만, 여기서는 다른 범위 그림(소리의 감쇠)과 같은 원뿔을 쓴다.
  - **실제 판정과 다른 것**(UE와 같다): 반지름은 격자의 값이 아니라 이 칸의 값이고 `targetGrids`를 보지 않는다. 기본 격자는 2D라 높이를 보지 않지만 그림은 3D다. 부채꼴의 각은 3D 격자에서도 XY 평면에서만 재므로, 위아래로 기울인 부채꼴의 그림은 판정과 어긋난다. 게임에서 실제 격자의 범위를 보려면 스트리밍 디버그 그리기를 쓴다.
  - **그리지 않는 때**: 등록되지 않았거나, 소유 Actor를 편집기에서 숨겼거나, 자리나 회전이 비유한 값일 때다. 비유한 선 하나가 있으면 렌더러가 그 프레임의 시각화를 모두 버린다.
  - **공용 길**: `HasEditorSelectionLines`와 `AppendEditorSelectionLines`를 `SceneComponent`에서 `Component`로 올린다. 지금의 재정의는 바뀌지 않는다. `RenderSceneSubsystem`은 선택 표시를 받을 때 SceneComponent가 아니면서 선을 그리는 것을 그 표시 항목에 적어 두고, 시각화 칸을 다 돈 뒤 그 항목만 그린다. 편집 World에서만 한다. SceneComponent는 지금처럼 자기 시각화 칸에서 그린다.
  - **다시 그리기**: 레벨 편집기는 문서가 바뀔 때마다, 고른 것이 있으면 다시 그리기를 청한다. Realtime을 꺼도 바꾼 값이 바로 보인다.
  - **시험**: 모양 없음, 배율·고정 반지름·옮기고 돌린 모양, 360도와 60도의 부채꼴, 각이 0인 모양, 뿌리 없는 Actor, 꺼진 소스, World 밖. 렌더 장면: SceneComponent가 아닌 Component를 고르면 선이 나오고, 표시만 바뀌면 한 번만 나오며, 풀거나 없애거나 Actor를 숨기면 사라짐. 고르기 번호가 없음. Tryout World에서는 그리지 않음.
- **시험**: 완료 질의(로드 전·뒤, 옮긴 뒤, 끈 뒤), 소유 Actor 자리의 셀을 편입하고 상태·켜기·파괴를 따라감, 칸이 소스에 그대로 옮겨짐, 뿌리 없는 Actor(처음부터·뿌리만 없앤 뒤), Component 활성과 무관, 다른 pool 이름과 비유한 범위 거부, World 종류마다 등록 여부, 칸마다 setter와 undo.

Rocks Strata는 이 모듈을 엔진 런타임 모듈로 싣는다(컴포넌트를 레벨에 놓으려고). 편집 World에는 `WorldStreamingSubsystem`이 없고, 셀 공급자 없이 연 Tryout은 4.1.2절대로 레벨 전체를 편입한 채 돈다.
