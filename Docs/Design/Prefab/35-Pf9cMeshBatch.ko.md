# prefab 설계 — 레벨 메시 묶기(PF9c)

[목차](README.ko.md)

### 16.43 PF9c 상세(개정 190)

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
| MB1 | 클래스는 LevelAssets 모듈의 `LevelMeshBatchActor`(Actor 파생, root는 선언 subobject `SceneComponent`, Mobility Static)다. `LevelInstanceActor`에서 파생하지 않는다. 필드는 둘이고 모두 EditorOnly다: `sourceLevel`(`SoftObjectRef<LevelAsset>`), `batchKey`(`Guid`, 읽기 전용). prefab의 의존 규칙은 EditorOnly 쓰임만 있는 `LevelAsset` 대상을 의존에서 뺀다(`WorldBodyReferenceRules`의 새 칸 `editorOnlyIgnored`). 중첩 배치나 variant의 override가 바꾼 `sourceLevel`도 같다([16.36.3절](28-Pf7gOverrideMigration.ko.md) N2a). | 저장은 `LevelInstanceActor`를 보고 안쪽 레벨을 셀에 굽거나 따로 읽을 레벨로 적는다(WorldStreaming 3.8·3.10절). 파생하면 묶은 메시와 원본이 함께 나온다. EditorOnly라 쿠킹 결과에 원본 레벨 참조가 없다. EditorOnly 쓰임은 `LazyLoad`를 붙여도 EditorOnly 의존이 되고, 편집기는 그 의존을 함께 연다(`EditorPackageSet` `OpensWith`). 그래서 의존 규칙을 고쳐, prefab을 열거나 저장할 때 원본 레벨이 열리지 않게 한다. 레벨처럼 `softRepresentatives`에 넣는 방법은 쓰지 않는다. 그러면 prefab 안 `LevelInstanceActor::level`이 Hard에서 Soft로 바뀌고, 안쪽 레벨이 쿠킹 대상에서 빠진다(WorldStreaming 3.10절 3이 Hard에 기댄다). |
| MB2 | 묶은 결과는 prefab 에셋이다. root Actor 하나와, 묶음마다 `InstancedStaticMeshComponent` 하나가 root에 항등으로 붙는다. 저장은 `SavePrefab`을 쓴다. 놓인 인스턴스 갱신은 기존 prefab 전파(PF7)가 한다. | UE Blueprint의 SCS 자리가 Rocks에서는 prefab이다. 저장·전파·쿠킹을 새로 만들지 않는다. |
| MB2a | 다시 묶을 때 root Actor는 저장된 prefab의 값을 이어받는다: NodeGuid(`entityGuid`)와 Actor 필드 record(소유 목록, `sourceLevel`, `batchKey` 제외), root 컴포넌트의 필드 record(부착 부모, 상대 변환, mobility 제외). 뺀 셋은 도구가 정한다: 부모 없음, 원점, Static. 움직이는 root 밑에서는 편입이 Static 묶음을 떼어 내기 때문이다. 저장된 본문이 비었으면 NodeGuid는 `DeriveGuid("Rocks.LevelMeshBatching.Root.v1", prefab AssetId)`다. 묶음 컴포넌트의 값은 매번 새로 쓰므로 prefab에서 직접 고친 값은 남지 않는다(UE와 같다). | root의 Guid가 바뀌면 놓인 인스턴스가 모두 새 Actor가 되고 override를 잃는다. 원형에서 정한 태그나 표시 이름도 남아야 한다. |
| MB3 | 레벨에 직접 놓은 `LevelMeshBatchActor`(prefab 아님)도 제자리에서 다시 묶을 수 있다(PF9c3). Unpack한 prefab과 도구로 만든 Actor가 이 경우다. | UE의 Blueprint 없는 Packed Level Actor와 같다. |
| MB4 | 원본은 묶기 전용 편집 World에 연다. 조명 굽기(`BakeLightingWorld`)처럼 `World(Editor)` + `PrefabWorld` + `PrefabLevelPlacements`를 만들어 prefab 배치까지 펼친다. 두 곳이 쓰는 World 준비는 공용 타입 `EditorLevelWorld`(PrefabEditor)로 옮긴다. | 저장된 레벨 내용이 기준이다. 사용자가 편집 중인 World를 건드리지 않는다. 같은 준비 코드를 둘 두지 않는다. |
| MB5 | 중첩 레벨은 `OpenLevelInstance`(LevelAssetsEditor, 새 함수)로 연다. 인자는 `OpenLevel`과 같고 `levelTransform`, `levelInstanceGuid`를 더 받는다. 주 Level로 열지 않고, WorldSettings를 수리하지 않으며, 패키지를 dirty나 읽기 전용으로 바꾸지 않는다. 그 상태는 결과로만 돌려준다. 최상위 원본도 이 함수로 연다(변환은 항등). 묶기 World에는 주 Level이 없고, 결과 Actor는 영속 Level에 편입한다(`AdoptActors`의 `level`이 null). 인스턴스 Guid는 최상위가 `DeriveGuid("Rocks.LevelMeshBatching.Source.v1", 레벨 AssetId)`, 안쪽이 `LevelInstanceSubsystem::DeriveLevelInstanceGuid(그 Actor의 World 안 Entity ID)`다. | 같은 레벨을 두 번 열려면 인스턴스 Guid가 있어야 한다. 읽기만 하는 도구가 편집기가 쥔 패키지의 상태를 바꾸면 안 된다. |
| MB6 | 들어갈 레벨은 `LevelInstanceActor::level`(두 동작 모두)과 `LevelMeshBatchActor::sourceLevel`이다. 후자는 이미 구워 둔 컴포넌트 대신 원본을 다시 읽는다. `LevelInstanceActor::level`이 비었으면 게임도 읽지 않으므로 건너뛴다. 두 Actor에 사람이 붙인 메시는 다른 Actor처럼 묶는다. 묶음 Actor의 숨김과 충돌 끔은 구운 메시에 걸리므로 다시 읽은 원본의 메시에도 건다. 묶음 Actor가 MB10의 소유 상태에 걸리면 원본을 읽지 않고 구운 컴포넌트마다 보고한다. 놓인 묶음의 구운 컴포넌트에 둔 override는 원본에 없으므로 따르지 않는다(UE와 같다). `sourceLevel`이 비었거나 그 레벨이 없으면 다시 읽을 원본이 없으므로 `DependencyFailed`다(Error 로그에 Actor 이름). 안쪽 레벨을 놓는 Actor의 root 변환이 레벨 변환으로 쓸 수 없으면(shear, 0 scale, 유한하지 않음) 쿠킹의 레벨 굽기와 같은 검사로 실패한다. 자기 조상 레벨을 다시 만나면 고리로 실패한다: `InvalidArgument`, Error 로그에 레벨 사슬. 깊이는 `MaxPrefabNestingDepth`까지다. | UE와 같다(`ShouldLoadForPacking`). 구워 둔 값을 쓰면 원본이 바뀐 뒤 옛 모양이 남는다. |
| MB7 | 원본이 온전히 열리지 않으면 묶지 않는다. 건너뛴 객체, 정리된 원소, 실패한 Actor, 펼치지 못한 배치, 되살리지 못한 참조(`orphanedReferences`), 보관하지 못한 배치(`unkeptPlacements`), 읽지 못한 componentData, 형이 바뀐 필드, 지금보다 새 스키마 중 하나라도 있으면 `DependencyFailed`와 Error 로그다. | 빠진 채로 구우면 게임에서만 메시가 사라지고 원인을 찾기 어렵다. |
| MB8 | 묶는 컴포넌트는 형이 정확히 `StaticMeshComponent` 또는 `InstancedStaticMeshComponent`인 것이다. 그 파생(예: spline mesh)은 묶지 않고 보고한다. **UE와 다르다**(UE는 파생도 묶는다). | 파생 클래스는 모양이나 동작이 다르다. 기본 형으로 바꾸면 조용히 다른 모양이 된다. |
| MB9 | 묶는 기준은 리플렉션 필드 전부다. 아래 16.43.3절의 제외 목록만 뺀다. **UE와 다르다**(UE는 고른 필드만 본다). | 새 필드가 생겨도 값이 조용히 사라지지 않는다. 기준이 더 엄격해 묶음이 UE보다 나뉠 수 있지만, 결과는 원본과 같다. HLOD처럼 충돌이 뜻이 없는 곳은 `ComponentRecordOptions`로 기본값을 적을 필드를 고르고, 다른 객체를 가리키는 값을 비운다. 메시 묶기는 쓰지 않는다. |
| MB10 | 다음 컴포넌트는 묶지 않고 이유와 함께 보고한다: 메시가 비었음, 월드 행렬에 shear가 있음, 물리 시뮬레이션이 켜짐, 다른 객체를 가리키는 참조 값이나 이벤트 바인딩이 있음, 변환이 유한하지 않거나 scale 축이 0, 인스턴스 custom data가 유한하지 않음, 소유 Actor가 그대로 남을 수 없는 상태(`enabled` 꺼짐, `initialLifeSpan` > 0, `savesWithWorld` 켜짐). 수명이 있는 `LevelInstanceActor`가 놓은 레벨은 통째로 빼고 Actor 이름으로 보고한다. 게임에서는 수명이 끝나면 그 레벨도 내려간다. 꺼진 것은 레벨이 그대로 있으므로 묶는다. | 인스턴스로는 같은 결과를 낼 수 없는 경우다. 인스턴스 body는 시뮬레이션하지 않고, 인스턴스 변환은 shear를 담지 못한다. 꺼진 Actor, 시간이 지나면 사라지는 Actor, 저장 게임에 드는 Actor는 묶으면 그 동작을 잃는다. UE는 shear를 버린다(컴포넌트도 원래 shear를 버리므로 UE에서는 차이가 없다). |
| MB11 | 묶지 않은 것은 셋으로 보고한다. (1) 묶지 못한 컴포넌트: Warning, 이유. (2) 메시를 묶었지만 Actor가 가진 것을 잃는 Actor: Warning. 이유는 셋이다: 클래스 동작(`Actor`·`StaticMeshActor`·`LevelInstanceActor`·`LevelMeshBatchActor`가 아닌 클래스), Actor `tags`, 스트리밍 값(`worldLayers`, `runtimeGrid`, `spatiallyLoaded`가 기본값과 다름). (3) 버려도 되는 것(WorldSettings, 레벨 스크립트, 빈 `SceneComponent`): 세지 않는다. 편집기 전용 클래스의 Actor와 컴포넌트는 게임에 없으므로 묶지 않고 세지도 않는다(UE는 `bIsEditorOnly`를 기준 필드로 둔다. Rocks에서는 클래스 단위 표시라 값으로 옮길 수 없다). 경고가 있어도 저장은 성공한다. | (1)은 UE와 같다. (2)는 UE가 알리지 않는 손실이다. 결과를 쓸지는 사용자가 정한다. |
| MB12 | HISM은 만들지 않는다. | Rocks에는 ISM 하나뿐이고, 인스턴스 컬링은 렌더러가 GPU에서 한다(EngineRuntime 43장). |
| MB13 | `batchKey`는 묶음 내용의 해시에서 유도한 Guid다. 저장된 값과 같고 원본 레벨도 같으면 prefab을 쓰지 않는다. 원본만 다르면 다시 쓴다(그러지 않으면 새 원본의 편집을 놓친다). 패키지가 저장되지 않은 상태면 같다고 보지 않는다. 묶는 규칙을 바꾸면 규칙 버전 상수를 올려 모든 key를 바꾼다. 저장된 의존 목록이 지금 저장할 때의 분류(`ClassifyWorldBodyReferences`)와 다르면 같은 내용이어도 다시 쓴다(개정 194). 묶을 때 없던 메시는 Soft 의존으로 남는데(AssetSystem 7.1절 33), 뒤에 그 메시가 생기면 Hard여야 한다. 그대로 두면 쿠킹이 다시 저장하라며 실패한다. 에셋은 있는데 안쪽 객체가 없으면 다시 저장해도 Soft이므로 같다고 본다. 묶은 prefab을 손으로 고친 것은 알아보지 못한다. `force`(명령은 `--force`)가 같아도 다시 쓴다. | 원본을 다시 저장만 해도 prefab 파일이 바뀌는 일을 막는다. UE `PackedHash`와 같은 목적이다. |
| MB14 | pivot은 원본 레벨의 원점이다. | `LevelInstancePivotOffset`에 해당하는 칸이 Rocks에 없다(16.42.3절 I8). |
| MB15 | 코드는 새 Developer 모듈 `LevelMeshBatching`에 둔다(의존: PrefabEditor, LevelAssetsEditor, WorldIntegration). 편집기 메뉴("Batch Level Meshes…", 다시 묶기)는 Strata가 이 API로 붙인다. 묶는 기준을 적는 `ComponentRecorder`와 나누는 `GroupMeshes`는 공개 헤더에 있다. HLOD의 인스턴스 빌더가 함께 쓴다([HLOD](../Hlod/README.ko.md) 4.2절). | PrefabEditor가 WorldIntegration에 기대지 않게 한다. |
| MB16 | 대상 prefab은 비었거나 이 도구가 만든 것이어야 한다: 본문이 `LevelMeshBatchActor` 하나와 그 root, `MeshBatch_` 이름의 ISM뿐이고, variant·중첩·별칭이 없으며, Actor와 root에 이벤트 바인딩이나 다른 객체를 가리키는 값이 없다. 아니면 `InvalidArgument`다. 대상 패키지가 dirty면 `Busy`다. 두 경우 모두 Error 로그를 남기고 아무것도 쓰지 않는다. | 다른 prefab이나 사용자가 더한 내용, 저장하지 않은 편집을 덮어쓰지 않는다. |

#### 16.43.3 묶는 기준과 값 옮기기

1. 컴포넌트마다 `EncodeObjectRecord`로 전체 값 record를 만든다. 제외 필드(`skipFields`)는 다음과 같다.
   - 자리: `relativeTransform`, `attachParent`, `attachSocket`, `absoluteLocation`·`absoluteRotation`·`absoluteScale`.
   - 표시 이름: `componentLabel`(편집기에만 있다).
   - 인스턴스 값: `perInstanceSmData`, `numCustomDataFloats`, `perInstanceSmCustomData`.
   - 이벤트 바인딩은 최종 record에 담지 않는다. 먼저 `events`를 켜고 한 번 encode해서, 참조 번호 콜백이 불리면(객체 참조나 바인딩 대상) MB10의 이유로 뺀다.
2. record는 언제나 `InstancedStaticMeshComponent` 형으로 만든다. `StaticMeshComponent`의 record는 그 형의 record로 다시 쓴다: ISM 스키마의 최상위 필드를 순서대로 돌며, SMC record에 같은 필드 ID가 있으면 그 payload를, 없으면(인스턴스 전용 필드) ISM 클래스 기본값의 payload를 넣는다. 비교, 해시, 적용이 모두 이 record 하나를 쓴다. `ApplyPartialRecord`는 형이나 버전이 다른 record를 받지 않으므로 이 단계가 꼭 필요하다. 그래서 두 형이 같은 값이면 한 묶음이 된다. `instancingRandomSeed`도 기준에 든다. seed가 다른 컴포넌트를 합치면 한쪽의 무작위 값이 바뀌기 때문이다. seed가 0이면 무작위 값은 Actor와 컴포넌트에서 나오므로, 묶은 뒤에는 원본과 달라진다(UE와 같다. MB9의 "결과는 원본과 같다"의 예외다).
3. 다음 보정을 record에 반영한 뒤 비교한다.
   - `hiddenInGame` = 컴포넌트 값 또는 소유 Actor의 숨김.
   - `disableCollision` = 컴포넌트 값 또는 소유 Actor의 `actorEnableCollision`이 거짓.
   - `multiBodyOverlap`은 `StaticMeshComponent` 입력이면 참으로 둔다. ISM의 기본값이 참이고(UE 생성자와 같다), 원본에서도 컴포넌트마다 겹침이 따로 났기 때문이다.
   - 그리기 거리는 `StaticMeshComponent` 입력이면 인스턴스 필드로 옮긴다: `minDrawDistance` → `instanceMinDrawDistance`, 실효 최대 거리(`EffectiveMaxDrawDistance`) → `instanceEndCullDistance`. 컴포넌트 필드 둘은 0으로 둔다. 컴포넌트 거리는 묶음 전체의 상자까지 재므로 그대로 두면 묶음이 통째로 사라진다. 인스턴스 필드는 정수 cm라 올림한다(양수가 0, 곧 끄기가 되지 않게).
   - `reverseCulling`은 바꾸지 않는다. **UE와 다르다**: UE는 월드 행렬의 행렬식이 음수면 뒤집지만, Rocks 렌더러는 음수 scale 인스턴스의 앞뒤를 인스턴스마다 바르게 그린다(Renderer 55장 MRD34). 뒤집으면 오히려 반대로 그려진다. 그래서 음수 scale 메시도 다른 것과 한 묶음이 된다.
   - 이미 인스턴스인 입력의 컴포넌트 거리(`minDrawDistance`나 실효 최대 거리)가 0이 아니면 그 컴포넌트는 다른 것과 합치지 않고 혼자 한 묶음이 된다. 상자가 달라지면 거리의 뜻이 달라지기 때문이다. 이때 비교 key에 원본의 Entity ID와 이름 경로를 더한다.
4. record byte가 같은 것끼리 한 묶음이다. 묶음 순서는 record byte의 해시 순이고, 해시가 같으면 byte 순이다.
5. 묶음 안 순서는 원본의 World 안 Entity ID, Actor 안 컴포넌트 이름 경로, 인스턴스 번호 순이다. 레벨에서 Actor 목록 순서만 바뀌면 결과가 같다.
6. 인스턴스 변환은 원본 레벨 좌표다(묶기 World에서 최상위 원본은 항등으로 연다). 컴포넌트는 root에 항등으로 붙는다.
7. custom data 수는 묶음 안의 최댓값이고 모자란 칸은 0이다(UE와 같다).
8. 값은 공개 전 `InstancedStaticMeshComponent`에 `ApplyPartialRecord`로 쓴다. 이어 `World::AdoptActors`로 편입한다. prefab spawn과 같은 길이라 World 코드를 고치지 않는다. 편입에는 0이 아닌 Entity ID를 준다. 인스턴스와 custom data는 편입한 뒤 공개 함수(`SetNumCustomDataFloats`, `AddInstances`, `SetCustomDataRange`)로 넣는다. 공개 전에는 배열 필드를 채우는 함수가 없고, 이 함수들이 변환과 개수를 검증하기 때문이다.

**이름과 NodeGuid.** 묶음 컴포넌트의 NodeGuid는 `DeriveGuid("Rocks.LevelMeshBatching.Batch.v1", record 해시)`다. 같은 기준의 묶음은 인스턴스가 늘거나 줄어도 같은 노드로 남는다. 그래서 전파가 노드를 지우고 다시 만들지 않는다. record 해시에서 나오므로 `StaticMeshComponent`의 필드나 스키마 버전이 바뀌거나 prefab을 복제한 뒤 처음 다시 묶으면 노드가 새로 만들어진다. 놓인 인스턴스가 묶음 컴포넌트에 직접 둔 override는 이때 떨어진다(알려진 한계). 이름은 `MeshBatch_<NodeGuid 앞 8자리>`이고, 겹치면 자리를 늘린다.

**조명.** 구운 조명은 컴포넌트마다라 원본의 라이트맵을 옮기지 않는다. 묶은 prefab을 놓은 레벨을 다시 굽는다(UE와 같다).

#### 16.43.4 API

```cpp
// 묶지 못한 컴포넌트의 이유다(MB8·MB10).
enum class MeshBatchSkipReason : uint8 {
    DerivedClass, NoMesh, Sheared, SimulatesPhysics, ObjectReference, InvalidTransform,
    InvalidCustomData, OwnerState
};

// 묶으면서 Actor가 잃는 것이다(MB11 (2) — bit).
enum class MeshBatchActorLoss : uint8 { ClassBehavior = 1, Tags = 2, Streaming = 4 };

struct MeshBatchReport {
    uint32 sourceComponents = 0;   // 본 정적 메시 컴포넌트 수
    uint32 batches = 0;
    uint32 instances = 0;
    Array<SkippedMeshComponent> skipped;   // actor Entity ID, "<Actor 표시 이름이나 클래스>.<컴포넌트 이름>", 이유
    Array<ReducedMeshActor> reduced;       // actor Entity ID, 이름, 잃은 것(MB11 (2))
    bool isUpToDate = false;               // batchKey가 같아 쓰지 않았다
};

// sourceLevel을 묶어 prefab에 저장한다. prefab 에셋은 미리 만들어 둔다.
Result<void> SaveLevelMeshBatch(Allocator&, EditorPackageSet&, const AssetDatabaseLock&,
                                const LevelMeshBatchInput&, MeshBatchReport& out,
                                AssetDiagnostic* failure) noexcept;
// 저장하지 않고 prefab이 원본과 맞는지만 본다.
Result<bool> IsLevelMeshBatchCurrent(...) noexcept;
// 레벨이나 prefab asset이 바뀌면 결과가 달라질 수 있는 묶음 prefab을 AssetId 순으로 모은다.
Result<void> CollectMeshBatchesOf(Allocator&, const AssetIndex&, AssetId asset,
                                  Array<AssetId>& out) noexcept;
// 반대 방향이다: asset을 묶을 때 읽는 레벨과 prefab을 asset부터 끝까지 모은다(RocksStrata 58.3절 —
// 묶기 전에 저장할 것이 있는지 본다).
Result<void> CollectMeshBatchInputs(Allocator&, const AssetIndex&, AssetId asset,
                                    Array<AssetId>& out) noexcept;
// 묶음 prefab의 원본 레벨이다(색인의 태그). 묶음이 아니면 null id다(PF9c2).
AssetId FindMeshBatchSource(const AssetIndex&, AssetId prefab) noexcept;
// edit World의 LevelMeshBatchActor를 제자리에서 다시 묶는 것은 16.43.9절이다(PF9c3).
```

- `sourceLevel`은 의존 표에 없으므로(MB1) 원본 레벨 id를 에셋 태그 `Prefab.MeshBatchSource`로 색인에 적는다. 태그 hook은 에셋 필드만 읽으므로 `PrefabAsset`에 EditorOnly 필드 `meshBatchSource`(`AssetId`)를 둔다. 저장(`SavePrefab`)은 본문 root가 `LevelMeshBatchActor` 하나일 때 그 값을 쓰고, 아니면 0으로 둔다. 그래서 편집 세션에서 다시 저장해도 남는다. 복제는 값을 그대로 옮기고, 묶음 복제에서 원본 레벨도 함께 복제하면 사본 레벨로 바꾼다.
- `CollectMeshBatchesOf`는 asset에서 시작해 참조하는 쪽으로 간다: 레벨과 prefab 사이의 Hard·Soft 의존, 그리고 태그. 바뀐 prefab을 쓰는 레벨을 원본으로 하는 묶음도 찾는다. 묶음은 안쪽 묶음의 결과가 아니라 원본을 읽으므로(MB6) 갱신 순서는 결과에 영향이 없다. 필요보다 넓게 찾아도 내용이 같으면 쓰지 않는다(MB13).
- 이 함수들은 열린 다른 World를 고치지 않는다. 저장 뒤 열린 World의 인스턴스를 바꾸는 것(`RebasePrefabWorldInstances`)은 호출자 몫이다(다른 prefab 저장과 같다).
- `SaveLevelMeshBatch`의 순서는 이렇다: 입력 검사 → 대상 패키지의 dirty 검사(아직 파일이 없는 새 prefab은 뺀다) → 묶기 World 열기 → 저장된 묶음 읽기(MB16을 레벨보다 먼저 본다) → 원본 모으기 → 나누기 → `batchKey` 비교 → Actor 만들기 → `SavePrefab`. World는 하나만 쓴다. 저장된 묶음은 읽은 뒤 바로 파괴해서 새 Actor가 같은 NodeGuid를 쓸 수 있게 한다.
- 보고의 Actor는 묶기 World 안의 Entity ID라 레벨에 저장된 값과 다르다. 그래서 이름을 함께 준다. Actor에는 객체 이름이 없으므로 표시 이름을 쓰고, 없으면 클래스 이름을 쓴다.
- 원본 레벨을 저장할 때 자동으로 다시 묶지 않는다. UE는 레벨 인스턴스 편집을 확정할 때 묻고, 그 밖에는 메뉴로 한다. Rocks에서는 Strata가 같은 자리에서 `CollectMeshBatchesOf`로 묻는다.
- 묶을 메시가 하나도 없으면 `InvalidArgument`와 Error 로그다.
- 인스턴스가 prefab 본문 한도(`MaxPrefabTotalFields` 등)를 넘으면 `CapacityExceeded`이고 저장하지 않는다.

#### 16.43.5 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| PF9c1a | prefab의 의존 규칙(`editorOnlyIgnored`), `LevelMeshBatchActor`, `PrefabAsset::meshBatchSource`와 태그, `OpenLevelInstance`, `EditorLevelWorld` | 없음 |
| PF9c1b | 묶기(`SaveLevelMeshBatch`, `IsLevelMeshBatchCurrent`, `CollectMeshBatchesOf`) | PF9c1a, CM6a2·CM6a4a push |
| PF9c2 | commandlet `level-mesh-batch`(16.43.8절): `--level`·`--prefab`으로 묶기, `--check`(맞지 않으면 종료 코드 1), `--update-of=<레벨이나 prefab>`(그 에셋을 쓰는 묶음을 모두 갱신) | PF9c1b |
| PF9c3 | 직접 놓은 Actor를 제자리에서 다시 묶기와 undo(16.43.9절) | PF9c1b |
| PF9c4 | 화면 확인: 원본 레벨과 묶은 prefab을 같은 카메라로 캡처해 견준다(16.43.10절) | CM6a4b(ISM 그리기) |

#### 16.43.6 시험

PF9c1a의 의존·태그 시험은 prefab 저장을 보므로 `PrefabEditor/Tests`에, 레벨 인스턴스 열기 시험은 `LevelAssetsEditor/Tests`와 `PrefabEditor/Tests`에 둔다. 나머지는 `LevelMeshBatching/Tests`에 둔다. 파생 컴포넌트와 이벤트 대상 함수는 시험용 모듈 `LevelMeshBatchingTestFixtures`에 둔다. 레벨 패키지는 기존 시험용 편집기 패키지 집합으로 만든다.

- 의존: 묶음 prefab을 저장하고 새 패키지 집합에서 그것만 열면 원본 레벨이 열리지 않는다. prefab 안 `LevelInstanceActor::level`은 그대로 Hard다. 값이 본문이 아니라 중첩 배치·variant의 override나 추가 노드에 있어도 같다. 태그는 저장, 세션 재저장, 복제, 묶음 복제 뒤에도 맞다.
- 묶기: 같은 메시 여럿 → 컴포넌트 하나, 메시·재질·mobility·collision profile·태그가 다르면 각각 나뉨. 결과 인스턴스의 월드 변환이 원본과 같다.
- **필드 전수**: `StaticMeshComponent`의 모든 override 단위를 리플렉션으로 돌며 하나씩 다르게 두고, 묶음이 나뉘며 그 값이 결과에 그대로 있는지 본다. 제외 목록의 필드는 묶음을 나누지 않는다. 필드가 늘어도 시험이 따라간다. 예외는 16.43.3절 3의 보정 필드(`multiBodyOverlap`, 그리기 거리 둘)이고, 따로 옮긴 값을 본다.
- 인스턴스 컴포넌트 입력: 인스턴스와 custom data가 순서대로 들어가고, 수가 다른 custom data는 0으로 채운다. seed가 다르면 나뉜다. 값이 같은 `StaticMeshComponent`와 `InstancedStaticMeshComponent`는 한 묶음이 된다. 컴포넌트 거리가 있는 인스턴스 컴포넌트는 혼자 남는다.
- 보정: 숨긴 Actor, 충돌을 끈 Actor(`actorEnableCollision`이 거짓), 그리기 거리(소수점 올림, `neverDistanceCull`), 음수 scale(묶음이 나뉘지 않고 `reverseCulling`이 그대로다). 편집기 전용 클래스의 Actor는 결과에 없다.
- 다시 묶기: root의 NodeGuid와 태그가 남는다. MB16의 거부(다른 내용의 prefab, variant, 사용자가 더한 컴포넌트, dirty 패키지)는 아무것도 쓰지 않는다.
- MB10의 이유마다 하나씩, 그리고 MB11 (2). 보고 값과 Warning을 함께 본다.
- 중첩: 레벨 인스턴스 두 번(자리가 다름), prefab 배치, 묶음 안의 묶음(구운 값이 낡아도 원본에서 읽음), 두 단계 고리 거부, 깊이 초과, 빈 `level`(건너뜀), 빈 `sourceLevel`과 지운 원본(실패), 안쪽 레벨을 놓는 Actor의 0 scale(실패).
- 갱신 대상: 레벨, 그 레벨을 담은 바깥 레벨, 레벨에 놓인 prefab, 그 prefab의 기준이 바뀔 때 찾는 묶음 목록.
- 결정성: Actor 목록 순서를 바꿔도 `batchKey`가 같고, 같은 레벨을 처음부터 다시 묶으면 본문도 같다. 내용이 같은 다른 원본으로 바꾸면 다시 쓴다. 두 번째 실행은 쓰지 않는다. 인스턴스 하나를 더하면 NodeGuid는 그대로고 key만 바뀐다.
- 실패 원자성: 온전히 열리지 않는 원본과 한도 초과에서 prefab 파일과 패키지 dirty 상태가 그대로다. 파일 쓰기에서 실패하면 파일은 그대로고 패키지는 다른 저장처럼 새 내용을 쥔 채 dirty로 남는다. 새 prefab은 그대로 다시 묶을 수 있고, 있던 prefab은 저장하거나 버리기 전에는 `Busy`다. 원본 패키지는 어느 경우에도 dirty나 읽기 전용이 되지 않는다.
- 쿠킹: 결과에 `sourceLevel`이 없고 원본 레벨이 딸려 쿠킹되지 않는다. 게임 World에 놓으면 인스턴스 body가 원본과 같은 자리에서 trace에 맞는다.
- 전파: 원본을 고쳐 다시 묶으면 레벨에 놓인 인스턴스가 바뀌고, 놓인 자리와 override는 남는다.

#### 16.43.7 다른 문서와 맞출 점

- 16.42.1절 표의 PF9c 행과 6장 대응표의 `APackedLevelActor` 행이 이 장을 가리킨다.
- LevelPackage 3.2절에 `OpenLevelInstance`를 더한다(PF9c1a 구현 때).
- 08장 11.4절에 prefab의 레벨 대상 규칙을 적는다(PF9c1a 구현 때).
- Ignis `BakeLightingWorld`를 `EditorLevelWorld`로 바꾸는 일은 Ignis 세션에 먼저 알린다.

#### 16.43.8 PF9c2 — 명령 `level-mesh-batch`

UE 5.8에는 이런 commandlet이 없다. 편집기 메뉴(`PackedLevelActorUtils`)와 레벨 인스턴스 편집을 확정할 때만 다시 묶는다. Rocks는 편집기 없이 묶고, 빌드에서 낡은 묶음을 찾을 수 있게 명령을 더한다.

```
level-mesh-batch --level=<레벨> --prefab=<prefab> [--check|--force] [--project=<dir>] [--wait=<초>]
level-mesh-batch --update-of=<레벨이나 prefab> [--check|--force] [--project=<dir>] [--wait=<초>]
```

1. **모듈**: Developer 모듈 `LevelMeshBatchingCommandlets`. `AssetCommandlets`에 넣으면 그 모듈이 `WorldIntegration`과 레벨 타입 모듈까지 끌고 오므로 나눈다(`IgnisCommandlets`와 같은 구조). `RocksCommandlet`이 등록하고 `EngineTests`가 같은 프로세스에서 부른다.
2. **인수**: 레벨과 prefab은 논리 경로나 AssetId다. `--level`과 `--prefab`은 짝이고 `--update-of`와 함께 쓰지 못한다. `--check`와 `--force`도 함께 쓰지 못한다. 같은 옵션 두 번, 빈 값, 모르는 옵션은 사용법 오류다.
3. **에셋 이름 풀기**: `level-data-drop`이 혼자 갖고 있던 풀이를 `AssetCommandletSupport`의 `ResolveAssetArgument`로 옮겨 함께 쓴다. 줄 문구와 종료 코드는 그대로다. 경로가 색인에 없으면 별칭으로 찾고 경고 줄 `AliasResolved`를 쓴다([AssetSystem 7.1-17](../AssetSystem/07-AssetIndex.ko.md) A2e1). 그래서 옮긴 에셋의 옛 경로도 된다. AssetId는 색인에 있는지 보지 않는다(여는 쪽이 `NotFound`를 낸다). `bake-lighting`에도 같은 풀이가 있고, 바꾸는 일은 Ignis 세션 몫이다.
4. **새 prefab**: `--prefab`이 비어 있는 경로면 `PrefabAsset`을 만들어 묶는다. 묶기에 실패하면 파일이 생기지 않는다(첫 저장이 파일을 만든다). `--check`에서는 만들지 않고 낡은 것으로 센다.
5. **잠금**: `--check`가 아니면 프로젝트 쓰기 잠금을 잡는다. `--check`는 읽기로만 연다.
6. **타입과 설정**: 레벨에 놓을 수 있지만 에셋 타입 모듈의 의존에 없는 모듈을 올린다. 목록과 함수(`StartLevelTypeModules`)는 `bake-lighting`과 함께 쓴다(Ignis 14.16.5절). 모르는 타입이 있는 레벨은 온전히 열리지 않아 묶이지 않는다(MB7). Sparks 프로그램은 올리지 않으므로 Sparks 클래스의 Actor가 있는 레벨도 이 명령으로는 묶지 못한다(`bake-lighting`과 같다). 편집기에서는 된다. 편집기와 같은 값을 읽도록 프로젝트의 `Engine.json5`도 적용한다.
7. **`--update-of`**: `CollectMeshBatchesOf`가 찾은 prefab마다 `FindMeshBatchSource`의 레벨로 묶는다. 하나가 실패해도 나머지를 계속하고, 하나라도 실패하면 종료 코드는 1이다. 메모리 부족은 바로 끝낸다. 찾은 것이 없으면 그렇다고 쓰고 0이다. 찾은 것이 없고 그 AssetId도 색인에 없으면 `NotFound`로 실패한다(잘못 적은 id가 빌드 확인을 지나가지 않게).
8. **출력**: prefab마다 표준 출력에 한 줄을 쓴다. 묶지 못한 컴포넌트와 Actor가 잃은 것은 묶기 함수가 Warning 로그로 이미 쓰므로 되풀이하지 않는다. 실패는 다른 에셋 명령처럼 표준 오류에 `level-mesh-batch: <코드>: <prefab>: <설명>` 한 줄이다.

| 경우 | 줄 |
|---|---|
| 저장함 | `<prefab>: <n> instances in <n> batches from <n> components, <n> left out` |
| 이미 같음 | `<prefab>: up to date` |
| `--check`에서 다름 | `<prefab>: out of date` |
| `--check`에서 prefab이 없음 | `<prefab>: not made yet` |
| `--update-of`가 찾은 것이 없음 | `no level mesh batches use <에셋>` |

9. **종료 코드**: 0은 저장했거나 이미 같음, 1은 실패이거나 `--check`에서 하나라도 낡음, 2는 사용법 오류다(AssetSystem 13절과 같다).
10. **시험**: `LevelMeshBatchingCommandlets/Tests`에서 디스크 프로젝트로 본다. 인수 표(양성과 음성), 새 prefab 만들기, 두 번째 실행이 파일을 바꾸지 않음, `--check`의 세 결과와 파일이 그대로임, `--update-of`가 레벨과 그 안에 놓인 레벨에서 묶음을 찾음(prefab은 `CollectMeshBatchesOf`의 시험이 본다), 하나가 실패해도 나머지를 갱신함, 묶을 메시가 없으면 파일이 생기지 않음, 없는 레벨과 잘못된 이름, 다른 내용의 prefab 거부, `--check`의 실패와 잠금 없이 되는 것, `--force`. `ResolveAssetArgument`는 `AssetCommandlets/Tests`에 시험을 더한다.

#### 16.43.9 PF9c3 — 놓인 Actor를 제자리에서 다시 묶기

prefab이 아니라 레벨에 직접 있는 `LevelMeshBatchActor`를 원본에서 다시 묶는다(MB3). UE의 `APackedLevelActor::UpdateLevelInstanceFromWorldAsset`(Blueprint 없는 Actor)과 같다: 구운 컴포넌트를 모두 지우고 새로 만든다. Actor와 root, 사람이 붙인 컴포넌트는 그대로다.

| ID | 결정 | 근거 |
|---|---|---|
| MR1 | 기능은 둘로 나눈다. `LevelMeshBatching`은 원본을 읽어 내용을 만들고(`ReadLevelMeshBatch`), 편집 World에 넣는 일은 `EditorBackend`의 `MeshBatchActions::Rebuild`가 한다. | 되돌리기 기록은 EditorBackend의 구조 편집(`AddComponentRecorded`, `DestroyComponentsRecorded`)에만 있다. Developer 모듈은 Editor 모듈에 기댈 수 없다. |
| MR2 | Transaction 하나다("Rebuild Mesh Batch"). 순서: 구운 컴포넌트 지우기 → 묶음마다 컴포넌트 더하기 → root에 붙이기 → 인스턴스 넣기 → `batchKey` 쓰기. 하나라도 실패하면 모두 취소한다. | undo 한 번에 옛 컴포넌트가 같은 handle로 돌아온다. |
| MR3 | 원본은 Transaction을 열기 전에 읽는다. 읽지 못하면 아무것도 바꾸지 않는다. | 레벨을 여는 일은 오래 걸리고 실패할 수 있다. |
| MR4 | 내용의 key가 `batchKey`와 같으면 바꾸지 않고 기록도 남기지 않는다. `force`면 같아도 다시 만든다. | MB13과 같다. 구운 컴포넌트를 손으로 고친 것은 key로 알 수 없다. |
| MR5 | prefab 인스턴스에 속한 Actor는 거부한다(`InvalidTarget`). | 그 값은 prefab이 정한다. prefab을 다시 묶으면 모든 인스턴스가 바뀐다(PF9c1b). UE도 Blueprint가 있으면 Blueprint를 갱신한다. |
| MR6 | Actor가 있는 레벨을 원본의 바깥 레벨로 본다. 원본이 그 레벨을 담으면 고리로 실패한다. | 레벨을 저장한 뒤에야 고리가 드러나면 그때는 어느 쪽도 다시 묶을 수 없다. |
| MR7 | `World::AddComponent`에 이름과 공개 전 채우기를 받는 함수를 더한다. 이름이 이미 쓰이면 `AlreadyExists`다. | 묶음 컴포넌트의 이름(`MeshBatch_`)은 도구가 만든 것을 알아보는 표시이고 prefab 경로의 열쇠다. record는 공개 전 객체에만 쓸 수 있다(`ApplyPartialRecord`). |
| MR8 | root가 Static이 아니면 거부한다(`InvalidTarget`). | 묶음은 Static이라 움직이는 부모에 붙일 수 없다(MB14). prefab 경로는 root를 되돌리지만, 놓인 Actor의 값은 사람이 정한 것이라 바꾸지 않는다. |
| MR9 | 만들다 실패하면 취소하기 전에 World를 정리하고 바로 회수한다(`CollectNow`). | 만들다 만 컴포넌트는 회수될 때까지 `MeshBatch_` 이름을 쥔다. 그대로 취소하면 같은 이름의 옛 컴포넌트를 되살리지 못한다. |
| MR10 | 읽기 전용 문서는 원본을 읽기 전에 거부한다(`ReadOnly`). 구운 컴포넌트가 없어도 같다. | Transaction을 여는 것만으로는 읽기 전용을 보지 않는다. |

```cpp
// LevelMeshBatching: 원본을 읽어 나눈 내용이다. 컴포넌트마다 이름과 record, 인스턴스를 쥔다.
struct LevelMeshBatchSource { AssetId sourceLevel; AssetId containingLevel; /* types·names·settings·context */ };
class LevelMeshBatchContents;   // Key(), Count(), Name(i), Stage(ConstructionContext&, staged, i), Fill(World&, component, i)
Result<void> ReadLevelMeshBatch(Allocator&, EditorPackageSet&, const LevelMeshBatchSource&,
                                LevelMeshBatchContents& out, MeshBatchReport&, AssetDiagnostic*) noexcept;
// 구운 묶음 컴포넌트인지다(형과 이름).
Result<bool> IsBakedMeshBatchComponent(Allocator&, World&, ObjectHandle component) noexcept;

// World
struct ComponentCreateOptions {
    StringView name;   // 비면 자동 이름
    Result<void> (*prepare)(ConstructionContext&, ObjectHandle staged, void* user) noexcept;   // null 가능
    void* user;
};
Result<ObjectHandle> AddComponent(ObjectHandle actor, TypeId type, const ComponentCreateOptions&) noexcept;

// EditorBackend
Result<ObjectHandle> AddComponentRecorded(TransactionHistory&, World&, ObjectHandle actor, TypeId type,
                                          const ComponentCreateOptions&) noexcept;
CommandResult MeshBatchActions::Rebuild(const ComponentEditTarget&, uint64 revision, ObjectHandle actor,
                                        const MeshBatchRebuildInput&, MeshBatchReport& out,
                                        AssetDiagnostic* failure) noexcept;
```

- `prepare`는 생성 트랜잭션 안에서 불린다. 게임 hook을 부르기 전이고, 실패하면 컴포넌트가 생기지 않는다.
- `SaveLevelMeshBatch`도 같은 내용 형을 쓴다. prefab 저장과 제자리 다시 묶기가 다른 값을 만들지 않는다.
- 생성 기록은 undo 직전에 값을 찍으므로 인스턴스 넣기를 따로 기록하지 않는다(EditorBackend `StructuralEdits.h`). 붙이기는 `AttachRecorded`, `batchKey`는 `EditObjects`(출처 Tool)로 기록한다.
- 이름은 지운 컴포넌트의 회수가 끝나야 다시 쓸 수 있다. `DestroyComponentsRecorded`가 회수까지 마치므로 지우기를 먼저 한다.
- 메뉴와 "낡은 묶음 모두 다시 묶기"는 Strata가 붙인다.

시험(`EditorBackend/Tests`, World 쪽은 `World/Tests`): 이름과 채우기를 준 `AddComponent`(쓰인 이름, 실패한 채우기, 자동 이름), 다시 묶은 결과가 같은 원본의 prefab 묶음과 같음, undo와 redo 뒤 컴포넌트 handle·이름·인스턴스·부착, 사람이 붙인 컴포넌트와 Actor 값이 남음, 같은 내용이면 기록 없음, 원본 읽기 실패와 중간 실패(할당 실패 주입)에서 그대로, prefab 인스턴스 거부, 고리 거부, 저장하고 다시 연 뒤에도 같음.

#### 16.43.10 PF9c4 — 화면 확인

앞의 시험은 묶은 값이 원본과 같은지를 본다. 여기서는 쿠킹한 게임이 두 레벨을 같은 그림으로 그리는지를 본다. 렌더러가 묶음과 낱개 메시를 같게 그리는지는 렌더러의 장면 IG가 따로 본다(Renderer 55.8절).

**레벨.** Sandbox TestContent에 둘을 둔다. 광원과 PlayerStart는 자리와 값이 같고, 메시만 다르다. 두 그림의 차이는 묶기에서만 온다.

| 에셋 | 내용 |
|---|---|
| `/Game/Maps/MeshBatchYard` | 원본. 메시 Actor들, directional 광원, PlayerStart |
| `/Game/Prefabs/P_MeshBatchYard` | 원본을 `level-mesh-batch`로 묶은 prefab |
| `/Game/Maps/MeshBatchYardBatched` | 이 prefab을 원점에 놓은 레벨. 광원과 PlayerStart는 원본과 같다 |

메시와 머티리얼은 TestContent의 Cornell box 것(`SM_CornellCube`, `M_White`, `M_Red`, `M_Green`)을 쓴다. 원본은 묶을 때 값을 옮기는 경우를 하나씩 담는다.

| 놓은 것 | 보는 것 |
|---|---|
| 바닥과 뒷벽, 네 줄 여섯 칸의 상자(머티리얼 셋, 자리마다 다른 회전과 높이) | 머티리얼로 나뉜 묶음과 인스턴스 변환 |
| 그 가운데 다섯 번째마다 음수 scale | 앞뒤가 뒤집히지 않음(16.43.3절 3) |
| 숨긴 Actor의 큰 상자 | `hiddenInGame` 보정. 놓치면 화면 앞쪽을 가린다 |
| 최대 그리기 거리가 카메라까지의 거리보다 짧은 큰 상자 | `instanceEndCullDistance` 보정. 놓치면 화면 가운데에 나온다 |
| 인스턴스 다섯을 가진 `InstancedStaticMeshComponent` | 인스턴스 입력 |

**도구.** 시험 `MeshBatchYardContent_SavesLevels`가 레벨을 저장하고 명령으로 묶는다. 환경 변수 `ROCKS_MESH_BATCH_PROJECT`가 있으면 그 프로젝트에 쓴다. 셋 가운데 하나라도 이미 있으면 그 경로를 적고 실패한다. 다시 만들 때는 사람이 먼저 지운다. 변수가 없으면 임시 프로젝트에 써서 묶은 수와 놓인 prefab을 확인한다. Actor와 배치의 Guid는 고정이라 다시 만들어도 내용이 같다.

**비교.** `Sandbox --self-test`의 "engine host: mesh batch"가 D3D12에서 두 레벨을 같은 프레임에 찍는다. TestContent 쿠킹이 없으면 NOT RUN이다.

1. 원본 화면에 빨강과 초록 화소(그 채널이 나머지 둘의 1.5배보다 밝다)가 각각 1% 이상 있다. 빈 화면끼리 같다고 통과하지 않게 한다.
2. 어긋난 화소가 전체의 2% 이하다(채널 ±8, 다른 화면 시험과 같은 기준).
3. 화면을 16×16 화소 칸으로 나눠, 절반 넘게 어긋난 칸이 없다. 변환을 float로 다시 곱해 생기는 차이는 물체 경계의 가는 선이라 칸의 절반을 채우지 못한다. 상자 하나가 빠지면 화면의 0.3%쯤이라 2번만으로는 잡지 못한다.

두 캡처(`MeshBatch-original.png`, `MeshBatch-batched.png`)는 사람이 볼 수 있게 남긴다.
