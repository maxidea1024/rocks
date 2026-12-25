# prefab 설계 — 레벨 메시 묶기(PF9c)

[목차](README.ko.md)

### 16.43 PF9c 상세(개정 188)

PF9c는 레벨 하나에 놓인 정적 메시들을 모아, 같은 메시끼리 인스턴스로 묶은 Actor 하나로 굽는 편집기 도구다. UE의 Packed Level Actor(`APackedLevelActor`·`FPackedLevelActorBuilder`)에 해당한다. 묶은 결과는 prefab 에셋으로 저장하고, 게임에서는 원본 레벨을 읽지 않는다.

예: 집 레벨에 같은 벽 메시 40개와 창문 메시 12개가 있으면, 묶은 prefab은 Actor 하나에 `InstancedStaticMeshComponent` 둘(인스턴스 40개와 12개)을 가진다.

#### 16.43.1 UE 동작(5.8.4 원본 확인)

경로는 `ENG/Private/PackedLevelActor/` 기준이다.

- **입력.** 레벨 인스턴스를 임시로 읽어(`CreateTransientLevelInstanceForPacking`) 안쪽 Actor를 모두 본다. 중첩 레벨 인스턴스와 중첩 Packed Level Actor도 되풀이로 들어간다(`PackedLevelActorRecursiveBuilder.cpp`). WorldSettings, 기본 brush, 주 World 전용 Actor는 뺀다.
- **묶는 기준.** `UStaticMeshComponent`마다 `FISMComponentDescriptor`를 만들고 값이 모두 같은 것끼리 묶는다(`PackedLevelActorISMBuilder.cpp`). 기준 필드는 손으로 적은 목록이다(`ENG/Private/ISMPartition/ISMComponentDescriptor.cpp`). 목록에 없는 필드(예: `ForcedLodModel`, 컴포넌트 태그)는 비교하지 않고 결과에서 기본값이 된다.
- **보정 둘.** 소유 Actor가 숨겨졌으면 `bHiddenInGame`을 켠다. 월드 행렬의 행렬식이 음수면 `bReverseCulling`을 뒤집는다.
- **인스턴스 값.** 월드 변환과 custom data를 모은다. 이미 인스턴스인 컴포넌트는 인스턴스마다 하나씩 더한다(`ISMComponentBatcher.cpp`). 원본은 경로 이름 순으로 정렬해 결과가 늘 같다.
- **결과.** non-Nanite이고 인스턴스가 둘 이상이면 HISM, 아니면 ISM을 만든다. 결과 컴포넌트를 Blueprint의 SCS 노드로 저장한다. 묶음 해시가 저장된 값과 같으면 아무것도 쓰지 않는다. Blueprint 없이 레벨에 직접 놓은 Packed Level Actor도 있고, 그때는 컴포넌트가 Actor에 남는다.
- **게임.** 원본 레벨은 읽지 않고(`IsLoadingEnabled`가 에디터 밖에서 거짓) 쿠킹도 하지 않는다(`ShouldCookWorldAsset` 거짓).
- **보고.** 묶지 못한 컴포넌트는 경고로 남긴다. Actor 클래스의 동작이 사라지는 것은 알리지 않는다.
- **다시 묶기.** 원본 레벨을 고쳐 저장하면 편집기가 그 레벨을 쓰는 Blueprint를 찾아 다시 묶는다(`PackedLevelActorUtils.cpp` `GetPackedBlueprintsForWorldAsset`).

#### 16.43.2 결정

| ID | 결정 | 근거 |
|---|---|---|
| MB1 | 클래스는 LevelAssets 모듈의 `LevelMeshBatchActor`(Actor 파생, root는 선언 subobject `SceneComponent`, Mobility Static)다. `LevelInstanceActor`에서 파생하지 않는다. 필드는 둘이고 모두 EditorOnly다: `sourceLevel`(`SoftObjectRef<LevelAsset>`, `LazyLoad`), `batchKey`(`Guid`, 읽기 전용). | 저장은 `LevelInstanceActor`를 보고 안쪽 레벨을 셀에 굽거나 따로 읽을 레벨로 적는다(WorldStreaming 3.8·3.10절). 파생하면 묶은 메시와 원본이 함께 나온다. EditorOnly라 쿠킹 결과에 원본 레벨 참조가 없다. `LazyLoad`라 prefab을 열 때 원본 레벨이 딸려 열리지 않고, 원본 레벨 안에 이 prefab이 놓여도 의존 고리가 Hard로 생기지 않는다. |
| MB2 | 묶은 결과는 prefab 에셋이다. root Actor 하나와, 묶음마다 `InstancedStaticMeshComponent` 하나가 root에 항등으로 붙는다. 저장은 `SavePrefab`을 쓴다. 놓인 인스턴스 갱신은 기존 prefab 전파(PF7)가 한다. | UE Blueprint의 SCS 자리가 Rocks에서는 prefab이다. 저장·전파·쿠킹을 새로 만들지 않는다. |
| MB3 | 레벨에 직접 놓은 `LevelMeshBatchActor`(prefab 아님)도 제자리에서 다시 묶을 수 있다(PF9c3). Unpack한 prefab과 도구로 만든 Actor가 이 경우다. | UE의 Blueprint 없는 Packed Level Actor와 같다. |
| MB4 | 원본은 묶기 전용 편집 World에 연다. 조명 굽기(`BakeLightingWorld`)처럼 `World(Editor)` + `PrefabWorld` + `PrefabLevelPlacements`를 만들어 prefab 배치까지 펼친다. 두 곳이 쓰는 World 준비는 공용 타입 `EditorLevelWorld`(PrefabEditor)로 옮긴다. | 저장된 레벨 내용이 기준이다. 사용자가 편집 중인 World를 건드리지 않는다. 같은 준비 코드를 둘 두지 않는다. |
| MB5 | 중첩 레벨은 `OpenLevelInstance`(LevelAssetsEditor, 새 함수)로 연다. 인자는 `OpenLevel`과 같고 `levelTransform`, `levelInstanceGuid`를 더 받는다. 주 Level로 열지 않고, WorldSettings를 수리하지 않으며, 패키지를 dirty나 읽기 전용으로 바꾸지 않는다. 그 상태는 결과로만 돌려준다. | 같은 레벨을 두 번 열려면 인스턴스 Guid가 있어야 한다. 읽기만 하는 도구가 편집기가 쥔 패키지의 상태를 바꾸면 안 된다. |
| MB6 | 들어갈 레벨은 `LevelInstanceActor::level`(두 동작 모두)과 `LevelMeshBatchActor::sourceLevel`이다. 후자는 이미 구워 둔 컴포넌트 대신 원본을 다시 읽는다. 자기 조상 레벨을 다시 만나면 고리로 실패한다: `InvalidArgument`, Error 로그에 레벨 사슬. 깊이는 `MaxPrefabNestingDepth`까지다. | UE와 같다(`ShouldLoadForPacking`). 구워 둔 값을 쓰면 원본이 바뀐 뒤 옛 모양이 남는다. |
| MB7 | 원본이 온전히 열리지 않으면 묶지 않는다. 건너뛴 객체, 정리된 원소, 실패한 Actor, 펼치지 못한 배치, 읽지 못한 componentData, 형이 바뀐 필드 중 하나라도 있으면 `DependencyFailed`와 Error 로그다. | 빠진 채로 구우면 게임에서만 메시가 사라지고 원인을 찾기 어렵다. |
| MB8 | 묶는 컴포넌트는 형이 정확히 `StaticMeshComponent` 또는 `InstancedStaticMeshComponent`인 것이다. 그 파생(예: spline mesh)은 묶지 않고 보고한다. **UE와 다르다**(UE는 파생도 묶는다). | 파생 클래스는 모양이나 동작이 다르다. 기본 형으로 바꾸면 조용히 다른 모양이 된다. |
| MB9 | 묶는 기준은 리플렉션 필드 전부다. 아래 16.43.3절의 제외 목록만 뺀다. **UE와 다르다**(UE는 고른 필드만 본다). | 새 필드가 생겨도 값이 조용히 사라지지 않는다. 기준이 더 엄격해 묶음이 UE보다 나뉠 수 있지만, 결과는 원본과 같다. |
| MB10 | 다음 컴포넌트는 묶지 않고 이유와 함께 보고한다: 메시가 비었음, 월드 행렬에 shear가 있음, 물리 시뮬레이션이 켜짐, 다른 객체를 가리키는 참조 값이 있음, 변환이 유한하지 않거나 scale 축이 0. | 인스턴스로는 같은 결과를 낼 수 없는 경우다. 인스턴스 body는 시뮬레이션하지 않고, 인스턴스 변환은 shear를 담지 못한다. UE는 shear를 버린다(컴포넌트도 원래 shear를 버리므로 UE에서는 차이가 없다). |
| MB11 | 묶지 않은 것은 셋으로 보고한다. (1) 묶지 못한 컴포넌트: Warning, 이유. (2) 메시를 묶었지만 클래스 동작이 사라지는 Actor(`Actor`·`StaticMeshActor`·`LevelMeshBatchActor`가 아닌 클래스): Warning. (3) 버려도 되는 것(WorldSettings, 레벨 스크립트, 빈 `SceneComponent`): 세지 않는다. 편집기 전용 클래스의 Actor와 컴포넌트는 게임에 없으므로 묶지 않고 세지도 않는다(UE는 `bIsEditorOnly`를 기준 필드로 둔다. Rocks에서는 클래스 단위 표시라 값으로 옮길 수 없다). 경고가 있어도 저장은 성공한다. | (1)은 UE와 같다. (2)는 UE가 알리지 않는 손실이다. 결과를 쓸지는 사용자가 정한다. |
| MB12 | HISM은 만들지 않는다. | Rocks에는 ISM 하나뿐이고, 인스턴스 컬링은 렌더러가 GPU에서 한다(EngineRuntime 43장). |
| MB13 | `batchKey`는 묶음 내용의 해시에서 유도한 Guid다. 저장된 값과 같으면 prefab을 쓰지 않는다. 묶는 규칙을 바꾸면 규칙 버전 상수를 올려 모든 key를 바꾼다. | 원본을 다시 저장만 해도 prefab 파일이 바뀌는 일을 막는다. UE `PackedHash`와 같은 목적이다. |
| MB14 | pivot은 원본 레벨의 원점이다. | `LevelInstancePivotOffset`에 해당하는 칸이 Rocks에 없다(16.42.3절 I8). |
| MB15 | 코드는 새 Developer 모듈 `LevelMeshBatching`에 둔다(의존: PrefabEditor, LevelAssetsEditor, WorldIntegration). 편집기 메뉴("Batch Level Meshes…", 다시 묶기)는 Strata가 이 API로 붙인다. | PrefabEditor가 WorldIntegration에 기대지 않게 한다. |

#### 16.43.3 묶는 기준과 값 옮기기

1. 컴포넌트마다 `EncodeObjectRecord`로 전체 값 record를 만든다. 제외 필드(`skipFields`)는 다음과 같다.
   - 자리: `relativeTransform`, `attachParent`, `attachSocket`, `absoluteLocation`·`absoluteRotation`·`absoluteScale`.
   - 표시 이름: `componentLabel`(편집기에만 있다).
   - 인스턴스 값: `perInstanceSmData`, `numCustomDataFloats`, `perInstanceSmCustomData`.
   - 이벤트 바인딩은 담지 않는다. 바인딩이 있는 컴포넌트는 MB10의 "다른 객체를 가리키는 참조"로 본다.
2. `StaticMeshComponent`에는 인스턴스 전용 필드가 없다. 그 자리는 `InstancedStaticMeshComponent` 클래스 기본값으로 채운다. 그래서 두 형이 같은 값이면 한 묶음이 된다. `instancingRandomSeed`도 기준에 든다. seed가 다른 컴포넌트를 합치면 한쪽의 무작위 값이 바뀌기 때문이다.
3. 보정 둘을 record에 반영한 뒤 비교한다.
   - `hiddenInGame` = 컴포넌트 값 또는 소유 Actor의 숨김.
   - `reverseCulling` = 컴포넌트 값 ≠ (월드 행렬의 행렬식이 음수). 이미 인스턴스인 컴포넌트는 컴포넌트 행렬로 판정하고, 인스턴스마다의 음수는 렌더러가 다룬다.
4. record byte가 같은 것끼리 한 묶음이다. 묶음 순서는 record byte의 해시 순이고, 해시가 같으면 byte 순이다.
5. 묶음 안 순서는 원본의 World 안 Entity ID, Actor 안 컴포넌트 이름 경로, 인스턴스 번호 순이다. 레벨에서 Actor 목록 순서만 바뀌면 결과가 같다.
6. 인스턴스 변환은 원본 레벨 좌표다(묶기 World에서 최상위 원본은 항등으로 연다). 컴포넌트는 root에 항등으로 붙는다.
7. custom data 수는 묶음 안의 최댓값이고 모자란 칸은 0이다(UE와 같다).
8. 값은 공개 전 `InstancedStaticMeshComponent`에 `ApplyPartialRecord`로 쓴다. 이어 `AddInstances`와 같은 검증을 지난 인스턴스 배열을 넣고 `World::AdoptActors`로 편입한다. prefab spawn과 같은 길이라 World 코드를 고치지 않는다.

**이름과 NodeGuid.** 묶음 컴포넌트의 NodeGuid는 `DeriveGuid("Rocks.LevelMeshBatching.Batch.v1", record 해시)`다. 같은 기준의 묶음은 인스턴스가 늘거나 줄어도 같은 노드로 남는다. 그래서 전파가 노드를 지우고 다시 만들지 않는다. 이름은 `MeshBatch_<NodeGuid 앞 8자리>`이고, 겹치면 자리를 늘린다.

**조명.** 구운 조명은 컴포넌트마다라 원본의 라이트맵을 옮기지 않는다. 묶은 prefab을 놓은 레벨을 다시 굽는다(UE와 같다).

#### 16.43.4 API

```cpp
// 묶지 못한 컴포넌트의 이유다(MB8·MB10).
enum class MeshBatchSkipReason : uint8 {
    DerivedClass, NoMesh, Sheared, SimulatesPhysics, ObjectReference, InvalidTransform
};

struct MeshBatchReport {
    uint32 sourceComponents = 0;   // 본 정적 메시 컴포넌트 수
    uint32 batches = 0;
    uint32 instances = 0;
    Array<SkippedMeshComponent> skipped;   // actor Entity ID, 이름 경로, 이유
    Array<Guid> droppedBehavior;           // MB11 (2)의 Actor
    bool isUpToDate = false;               // batchKey가 같아 쓰지 않았다
};

// sourceLevel을 묶어 prefab에 저장한다. prefab 에셋은 미리 만들어 둔다.
Result<void> SaveLevelMeshBatch(Allocator&, EditorPackageSet&, const AssetDatabaseLock&,
                                const LevelMeshBatchInput&, MeshBatchReport& out,
                                AssetDiagnostic* failure) noexcept;
// 저장하지 않고 prefab이 원본과 맞는지만 본다.
Result<bool> IsLevelMeshBatchCurrent(...) noexcept;
// level을 원본으로 하는(중첩 포함) 묶음 prefab을 안쪽부터 순서대로 모은다.
Result<void> CollectMeshBatchesOf(Allocator&, const AssetIndex&, AssetId level,
                                  Array<AssetId>& out) noexcept;
// edit World의 LevelMeshBatchActor를 제자리에서 다시 묶는다(PF9c3, undo 하나).
Result<void> RebuildLevelMeshBatch(...) noexcept;
```

- `CollectMeshBatchesOf`는 prefab 저장이 색인에 적는 태그 `Prefab.MeshBatchSource`(원본 레벨 id)를 쓴다. `LazyLoad`·EditorOnly 참조만으로는 "원본이라서 가리킨다"를 구별할 수 없다.
- prefab에 이미 `LevelMeshBatchActor`가 아닌 내용이 있으면 `InvalidArgument`다. 다른 prefab을 덮어쓰지 않는다.
- 묶을 메시가 하나도 없으면 `InvalidArgument`와 Error 로그다.
- 인스턴스가 prefab 본문 한도(`MaxPrefabTotalFields` 등)를 넘으면 `CapacityExceeded`이고 저장하지 않는다.

#### 16.43.5 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| PF9c1 | `LevelMeshBatchActor`, `EditorLevelWorld`, `OpenLevelInstance`, 묶기(`SaveLevelMeshBatch`)와 태그 | CM6a2·CM6a4a push |
| PF9c2 | commandlet `level-mesh-batch`: `--level`·`--prefab`으로 묶기, `--check`(맞지 않으면 종료 코드 1), `--update-of=<level>`(그 레벨을 쓰는 묶음을 모두 갱신) | PF9c1 |
| PF9c3 | `RebuildLevelMeshBatch`(직접 놓은 Actor, undo) | PF9c1 |
| PF9c4 | 화면 확인: 원본 레벨과 묶은 prefab을 같은 카메라로 캡처해 견준다 | CM6a4b(ISM 그리기) |

#### 16.43.6 시험

모두 `LevelMeshBatching/Tests`에 둔다. 레벨 패키지는 기존 시험용 편집기 패키지 집합으로 만든다.

- 묶기: 같은 메시 여럿 → 컴포넌트 하나, 메시·재질·mobility·collision profile·태그가 다르면 각각 나뉨. 결과 인스턴스의 월드 변환이 원본과 같다.
- **필드 전수**: `StaticMeshComponent`의 모든 override 단위를 리플렉션으로 돌며 하나씩 다르게 두고, 묶음이 나뉘며 그 값이 결과에 그대로 있는지 본다. 제외 목록의 필드는 묶음을 나누지 않는다. 필드가 늘어도 시험이 따라간다.
- 인스턴스 컴포넌트 입력: 인스턴스와 custom data가 순서대로 들어가고, 수가 다른 custom data는 0으로 채운다. seed가 다르면 나뉜다.
- 보정: 숨긴 Actor, 음수 scale. 편집기 전용 클래스의 Actor는 결과에 없다.
- MB10의 이유마다 하나씩, 그리고 MB11 (2). 보고 값과 Warning을 함께 본다.
- 중첩: 레벨 인스턴스 두 번(자리가 다름), prefab 배치, 묶음 안의 묶음(구운 값이 낡아도 원본에서 읽음), 두 단계 고리 거부, 깊이 초과.
- 결정성: Actor 목록 순서를 바꿔도 `batchKey`와 prefab byte가 같다. 두 번째 실행은 쓰지 않는다. 인스턴스 하나를 더하면 NodeGuid는 그대로고 key만 바뀐다.
- 실패 원자성: 온전히 열리지 않는 원본, 한도 초과, 저장 실패에서 prefab 파일과 패키지 dirty 상태가 그대로다. 원본 패키지는 어느 경우에도 dirty나 읽기 전용이 되지 않는다.
- 쿠킹: 결과에 `sourceLevel`이 없고 원본 레벨이 딸려 쿠킹되지 않는다. 게임 World에 놓으면 인스턴스 body가 원본과 같은 자리에서 trace에 맞는다.
- 전파: 원본을 고쳐 다시 묶으면 레벨에 놓인 인스턴스가 바뀌고, 놓인 자리와 override는 남는다.

#### 16.43.7 다른 문서와 맞출 점

- 16.42.1절 표의 PF9c 행과 6장 대응표의 `APackedLevelActor` 행이 이 장을 가리킨다.
- LevelPackage 3.2절에 `OpenLevelInstance`를 더한다(PF9c1 구현 때).
- Ignis `BakeLightingWorld`를 `EditorLevelWorld`로 바꾸는 일은 Ignis 세션에 먼저 알린다.
