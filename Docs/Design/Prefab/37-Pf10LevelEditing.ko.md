# prefab 설계 — PF10 레벨에서 prefab 편집

[목차](README.ko.md)

### 16.45 PF10 레벨에서 prefab 편집(개정 198)

상태: PF10-0을 구현했다(16.45.13절). 나머지는 설계이고, 교차 검증 셋을 반영했다(16.45.12절).

Strata에서 레벨에 prefab을 놓고, 옮기고, 지우고, 복제하는 일과 그 undo·redo다. 기록은 EditorBackend가 만들고 화면(끌어 놓기, 메뉴, Outliner)은 Strata가 붙인다.

#### 16.45.1 지금 상태

트렁크 4d4b44ce5e의 코드를 읽어 확인했다. 실행해 보지는 않았다.

| 사실 | 근거 |
|---|---|
| Strata 편집 World에는 배치 hook이 묶이지 않는다. 배치가 든 레벨을 열면 펼치지 않고 Warning만 남는다. 기록은 저장 때 그대로 지켜진다. 본문 값이 펼치지 못한 인스턴스를 가리키면 레벨이 읽기 전용으로 열린다 | `EditorLevelSession::Open`, `World::SpawnLevelPlacements`, `LevelEditing.cpp` |
| Tryout World도 같다. `PrefabSubsystem`은 Game World에만 있다 | `PrefabSubsystem.cpp` `WantsPrefabs` |
| 펼친 Actor를 되살릴 수 있게 지우는 일은 `Unsupported`다 | `World::DestroyActor(actor, hold)` |
| 구조 기록은 지울 Actor를 `Level::Actors()`에서만 찾고, 없으면 `Fatal`이다. 펼친 Actor는 `spawnedActors`에 있다 | `SubtreeRecord::Describe` |
| 복제는 `Unsupported`다. 명령이 먼저 부르는 검사도 거부한다 | [RocksStrata 59장](../RocksStrata/59-ActorDuplicate.ko.md) STD425, `CheckActorDuplicate` |
| 인스턴스의 강한·weak 참조가 인스턴스 밖 객체를 가리키면 저장 수집이 실패한다. 레벨 저장 전체가 멈춘다 | `PrefabOverrideCollect.cpp` `Collector::Number` |
| 인스턴스 루트를 다른 Component에 붙이면 저장은 성공하고 부착과 자리를 잃는다. 저장은 spawn 때의 부모만 본다 | `CapturePrefabPlacement`, `SceneComponent` 앵커 |
| 인스턴스 안의 Component에 레벨 Actor를 붙이면 저장이 거부한다 | `LevelSaveChecks.cpp`, 14.8절 |
| 원형과 같은 값으로 고정한 override는 명시 표지가 있어야 저장에 남는다. 표지를 주는 곳은 시험뿐이다 | `PrefabPlacementInputs.fill`, P4-D6 |
| 옮겨 놓은 Level(Level Transform)의 인스턴스를 다시 펼치면 자리가 틀린다. 기록은 레벨 좌표인데 World 좌표로 쓴다. PF10-0이 고쳤다 | `PrefabInstanceRespawn.cpp` `SpawnState` |
| prefab 에셋을 만들거나 여는 화면이 없다 | 호출자 검색 |

#### 16.45.2 UE 5.8 근거

로컬 클론 f45729c0b6이다. 경로는 `Engine/Source` 아래다.

| 사실 | 근거 |
|---|---|
| Level Instance는 undo 뒤의 상태를 보고 안쪽 레벨을 올리거나 내린다 | `Runtime/Engine/Private/LevelInstance/LevelInstanceActorImpl.cpp:138–211` |
| 편집 중인 Level Instance와 그 바깥 인스턴스는 지울 수 없다 | 같은 파일 `:260` |
| 안쪽 Actor를 고르면 바깥 것(`GetRootSelectionParent`)이 골라진다. 안쪽 선택을 허락한 경우는 예외다 | `Editor/LevelEditor/Private/Elements/Actor/ActorElementLevelEditorSelectionCustomization.cpp:227` |
| Level Instance 편집을 시작하거나 풀면 undo 기록을 비운다 | `LevelInstanceSubsystem.cpp:2567`, `:1844` |
| 객체가 새것으로 바뀌면 undo 기록의 참조를 새 객체로 잇는다 | `Editor/UnrealEd/Private/EditorTransaction.cpp:1187`, `:1220` |

Rocks의 목표는 더 좁다. 원형을 저장하거나 인스턴스를 지워도 undo 기록을 비우지 않는다. 지금 코드는 그렇지 못하다(E6).

#### 16.45.3 결정

**E1 — 삭제의 undo는 같은 handle로 되살린다.** 14.7절의 "편집 undo 짝"(`CapturePrefabPlacement` → 파괴 → `SpawnPrefabPlacement`)을 버린다.
- 다시 펼치면 handle이 바뀐다. 그 앞에 남긴 값 기록, 선택, 다른 Actor의 weak 참조가 모두 끊긴다. 값을 고치고 인스턴스를 지운 뒤 undo를 두 번 하면 두 번째가 갈 곳이 없다.
- 대신 장부에서 떼고(`DetachInstance`) 보통 삭제처럼 스냅샷을 찍어 없앤다. undo는 되살리고 장부에 다시 넣는다(`AttachInstance`).
- 놓기는 같은 기록의 반대 방향이다. 기록 형식은 하나다.

**E2 — 펼치기는 `PrefabSubsystem`, 편집은 World 서비스가 맡는다.**
- `PrefabSubsystem`을 편집 World와 Tryout World에도 만든다. 원형 공급을 묶을 때까지 아무것도 하지 않는다. 새 subsystem을 만들지 않는 까닭은 Tryout에서 도는 게임 코드(Sparks, 세이브, 네트워킹)가 `GetSubsystem<PrefabSubsystem>`을 찾기 때문이다.
- `EditorLevelSession::Open`은 레벨을 열기 전에, Tryout은 Level이나 스트리밍 셀을 넣기 전에 편집기 원형 공급을 묶는다. `TryoutStartArgs`에 패키지 집합을 더한다. 미리보기 World와 commandlet은 묶지 않으므로 지금과 같다.
- 저장 동기화(`PrefabPlacementSync`), 명시 표지, 전파 대기열은 편집 World에만 있는 `PrefabEditService`(EditorBackend, `EditorWorldService`)가 쥔다. 기록부와 Tick이 필요하기 때문이다.
- 부수는 차례는 기록부 → 서비스 → World다. 기록이 떼어 둔 추적 항목을 쥔다.
- `EditorBackend.Build.cs`에 Prefab과 PrefabEditor를 직접 의존으로 더한다. 지금도 LevelMeshBatching을 거쳐 의존하므로 순환은 없다. "EditorBackend는 PrefabEditor를 모른다"고 적은 곳(`WorldInheritedTextHook.h`, 현지화 06장)을 고친다.

**E3 — 편집의 단위는 인스턴스다.** 인스턴스의 Actor 하나를 지우거나 복제하라고 하면 인스턴스 전체를 지우거나 복제한다. 같은 인스턴스의 Actor가 목록에 여럿이면 한 번만 한다. 기록하지 않는 길(열린 Transaction이 없을 때)도 같다.
- 안쪽 Actor 하나만 지우는 것은 구조 override다. 이 장의 범위가 아니다.
- 인스턴스 안의 값 편집과 Component 더하기·빼기는 저장 때 수집이 override로 적는다.

**E4 — 옮기기는 배치 Transform을 바꾼다.** 루트의 `relativeTransform`을 쓰면 루트 수만큼 override가 생기고, 원형의 루트 위치를 고쳐도 따라오지 않는다. 그래서 `SetPrefabInstanceTransform`(앵커)을 쓴다.
- gizmo만이 아니라 Details, Outliner, 명령, 여러 개 선택, "Keep simulation changes"도 이 길로 보낸다.
- 루트의 `relativeTransform`을 바로 쓰는 편집은 `CanEdit`가 거부한다. 거부하지 않으면 조용히 override가 된다.

**E5 — 섞인 목록도 한 기록이다.** 보통 Actor와 인스턴스를 함께 지우거나 복제하면 구조 단계 하나다. 서로의 참조를 함께 끊고 함께 잇는다.

**E6 — 원형을 저장하면 펼친 인스턴스를 맞추고 기록을 새 객체에 잇는다.**
- 시작은 저장이다(P7-D5). `SavePrefab`에 성공한 쪽이 열린 편집 World의 서비스마다 `QueueRebase(prefab)`를 부른다. `packagesChanged`는 저장이 아니라 편집과 undo마다 오므로 쓰지 않는다. 저장하지 않은 prefab 편집은 퍼지지 않는다.
- 일은 서비스 Tick이 한다. Tryout 동안은 쉬고 끝난 뒤 한다. 사용자가 여는 Transaction이나 끌기가 있으면 다음 Tick으로 미룬다.
- 제자리로 갱신한 인스턴스는 handle이 그대로라 할 일이 없다.
- 다시 펼치는 인스턴스는 `BeginObjectReplace`를 먼저 연다. 열리지 않으면 아무것도 부수지 않고 대기열에 둔다. 부순 뒤에 거부되면 기록이 죽은 handle을 쥔다.
- 짝은 노드 주소(중첩 경로 + NodeGuid)로 짓는다. 같은 prefab을 두 번 중첩하면 NodeGuid가 겹친다. 사용자가 더한 노드도 짝에 넣는다. `PrefabRebaseResult`에 옛 handle → 새 handle 표를 더한다.
- 짝이 없는 옛 노드는 끝난 객체다. 지금 `SubtreeRecord::RemapObjects`는 이때 기록부 전체를 비우게 한다. 이것을 고친다. 끝난 참조는 null로 바꾸고, 끝난 부착 부모는 부착하지 않는 것으로 바꾸고, Warning을 한 번 낸다. 기록부를 비우는 것은 되살릴 자리(Level)가 사라졌을 때뿐이다.
- 임시로 숨긴 상태(`hiddenInEditor`)도 짝을 따라 옮긴다.
- 전파는 undo 대상이 아니다. 에셋 저장을 레벨의 undo로 되돌리지 않기 때문이다. P7-D6("undo는 ST가 묶는다")을 이 결정이 바꾼다.
- 전파한 레벨은 dirty다(3장, 14장, 15장의 결정 그대로). 배치의 `baseRevision`이 달라졌고, 저장하지 않으면 열 때마다 Warning이 난다.

**E7 — 지운 동안 바뀐 원형은 되살린 뒤 맞춘다.** 되살린 인스턴스는 지울 때의 원형을 쥔다. undo 적용 안에서 다시 펼치면 뒤 단계의 handle이 낡는다. 그래서 단계는 `QueueRebase`만 부르고 다음 Tick이 E6과 같은 길로 맞춘다. prefab을 열 수 없으면 옛 원형으로 두고 Warning을 내며, 다음에 그 prefab이 저장될 때 다시 한다.

**E8 — 저장할 수 없는 편집은 편집할 때 막는다.** 저장이 멈추거나 조용히 잃는 것보다 낫다.

| 편집 | 지금 저장의 결과 | 막는 곳 |
|---|---|---|
| 인스턴스 루트를 밖의 Component에 붙이기 | 조용히 잃음 | `AttachRecorded`·`DetachRecorded`가 거부한다. 화면의 `CheckAttachActor`는 같은 함수로 먼저 알린다 |
| 레벨 Actor를 인스턴스 안의 Component에 붙이기 | 저장 거부 | 같다 |
| 인스턴스 안쪽 루트의 부착을 바꾸기 | 조용히 잃음 | 같다 |
| 인스턴스의 객체 참조가 밖을 가리키기 | 저장 거부 | 값 편집의 `CanEdit`와 쓰기 검사. `SoftEntityId`는 된다 |
| 인스턴스의 이벤트 바인딩 | 진단만 남기고 잃음 | 같다 |

UE는 놓은 Blueprint 인스턴스가 레벨의 다른 Actor를 참조하고 다른 Actor에 붙을 수 있다. 그래서 막는 것은 중간 단계다. PF10f가 이 다섯을 저장할 수 있게 하고 막기를 푼다.

**E9 — 명시 표지는 서비스가 인스턴스마다 쥐고 기록과 함께 움직인다.** 표지가 없으면 열고 저장하기만 해도 원형과 같은 값으로 고정한 override가 사라진다.
- 펼친 뒤 저장된 override 집합으로 표지를 채운다.
- 값 편집이 커밋되면 그 단위의 표지를 더한다. 같은 Transaction에 표지 단계를 넣어 undo가 표지도 되돌린다.
- 되돌리기(Revert)는 표지를 지운다.

**E10 — 인스턴스의 이름과 폴더는 배치가 갖는다.** `label`은 보통 필드라 루트 Actor에 쓰면 놓을 때마다 override가 생기고 원형의 이름 변경이 따라오지 않는다. `PrefabPlacement`에 EditorOnly `label`과 `folderId`를 더한다. Outliner는 인스턴스를 한 줄로 보이고 이 이름을 쓴다. 비어 있으면 에셋 이름이다. 복제는 `ActorDuplicator`의 이름 규칙을 이 값에 쓴다.

#### 16.45.4 Strata가 부르는 API

`EditorBackend/WorldEditing/PlacedPrefabs.h`. 모두 게임 스레드에서 부르고, Transaction은 부르는 쪽이 연다.

```cpp
// prefab 배치 편집을 할 수 없는 까닭이다. 화면은 이것으로 알림 글을 고른다.
enum class PlacedPrefabRefusal : uint8 {
    None,
    NoService,        // 이 World에 prefab 편집 서비스가 없다
    NotPrefab,        // 에셋이 prefab이 아니다
    MissingPrefab,    // 에셋이 없거나 열 수 없다
    BrokenPrefab,     // 원형을 만들 수 없다(기준·중첩 prefab이 없음, 순환, 한도)
    ReadOnlyLevel,    // 레벨이 읽기 전용이다
    BeingEdited,      // 그 인스턴스를 편집 세션이 열고 있다
    OutsideReference, // 인스턴스가 밖의 객체를 가리킨다(E8)
    Attachment        // 저장할 수 없는 부착이다(E8)
};

struct PrefabPlace {
    AssetId prefab{};
    Transform transform{};   // World 좌표(cm)
};

// 실패한 항목과 까닭이다.
struct PlacedPrefabFailure {
    usize index = 0;
    PlacedPrefabRefusal refusal = PlacedPrefabRefusal::None;
};

// prefab들을 level에 놓고 구조 단계 하나로 기록한다. placed는 places와 크기가 같고 같은 자리에
// 인스턴스의 열쇠를 받는다. 하나라도 실패하면 아무것도 놓지 않는다.
Result<void> PlacePrefabsRecorded(TransactionHistory& history, World& world, ObjectHandle level,
                                  Span<const PrefabPlace> places, Span<Guid> placed,
                                  PlacedPrefabFailure* failure = nullptr) noexcept;

// prefab을 놓을 수 있는지다. 에셋을 열지 않고 색인만 본다(끌고 있는 동안 부른다). 원형까지 봐야
// 아는 까닭(BrokenPrefab)은 놓을 때 나온다.
PlacedPrefabRefusal CheckPrefabPlace(World& world, ObjectHandle level, AssetId prefab) noexcept;

struct PlacedPrefab {
    Guid key;
    AssetId prefab{};
    Transform transform{};   // World 좌표
    bool expanded = true;    // 거짓이면 펼치지 못한 배치다(prefab이 없거나 깨짐)
};

// actor가 속한 인스턴스다. 인스턴스의 Actor가 아니면 key가 빈다.
PlacedPrefab FindPlacedPrefab(const World& world, ObjectHandle actor) noexcept;

// level의 모든 배치다. 펼치지 못한 배치도 들어 있다(Actor가 없어 화면에서 고를 다른 길이 없다).
Result<void> ListPlacedPrefabs(const World& world, ObjectHandle level,
                               Array<PlacedPrefab>& out) noexcept;

// key 인스턴스의 살아 있는 루트 Actor를 out 끝에 더한다(선택과 Outliner가 쓴다).
Result<void> AppendPlacedActors(const World& world, const Guid& key,
                                Array<ObjectHandle>& out) noexcept;

// 인스턴스들을 옮기고 기록한다. transforms는 keys와 크기가 같다(World 좌표).
Result<void> MovePlacedPrefabsRecorded(TransactionHistory& history, World& world,
                                       Span<const Guid> keys,
                                       Span<const Transform> transforms) noexcept;

// 배치를 열쇠로 지우고 기록한다. 펼치지 못한 배치도 지운다.
Result<void> RemovePlacedPrefabsRecorded(TransactionHistory& history, World& world,
                                         Span<const Guid> keys) noexcept;

// 저장을 막거나 저장이 버린 것을 인스턴스마다 알린다(저장 결과 창이 쓴다).
struct PlacedPrefabIssue {
    Guid key;
    ObjectHandle node{};
    AssetDiagnosticCode code = AssetDiagnosticCode::None;
};
Span<const PlacedPrefabIssue> LastPlacedPrefabIssues(const World& world) noexcept;
```

- 인스턴스는 `PrefabInstanceId`가 아니라 열쇠(`PrefabInstanceRecord::key`)로 주고받는다. id는 되살릴 때마다 바뀌고 열쇠는 그대로다.
- `DestroyActorsRecorded`와 `DuplicateActorsRecorded`는 인스턴스의 Actor도 받는다. 섞인 선택은 이 둘로 한다.
- 삭제 명령은 고치지 않아도 된다. 복제는 명령이 먼저 부르는 `CheckActorDuplicate`·`PlanActorDuplicate`도 고친다. `copies`는 지금처럼 소스 자리마다 사본 하나이고, 인스턴스의 Actor는 노드 주소가 같은 사본 Actor다.
- 끄는 동안의 이동은 `PlacedPrefabMove`가 맡는다. `Begin(keys)`, `Update(transforms)`, `Commit(history)`, `Cancel()`이고 기록은 `Commit`에서 하나만 남는다.
  - 인스턴스를 열쇠로 찾으므로 끄는 동안 다시 펼쳐도 낡은 handle을 쥐지 않는다.
  - 끄는 동안 구조 편집, undo·redo, 저장은 `Busy`다. 자동 저장과 전파는 미룬다.

#### 16.45.5 기록

구조 단계는 지금의 `SubtreeRecord`에 인스턴스 표를 더한다. 표의 원소는 다음을 쥔다.

| 값 | 쓰임 |
|---|---|
| 열쇠 | 적용할 때 추적 항목을 찾는다 |
| `PrefabDetachedInstance` | 없는 동안의 추적 항목(원형, override 기록, 노드 표, 원점)과 lease |
| 앵커 표(Component, 앵커, frame) | 되살릴 때 다시 둔다 |
| 명시 표지 | 되살릴 때 서비스에 돌려준다 |
| 그래프 하나 | 인스턴스의 모든 루트를 함께 담는다 |

- **그래프 하나**인 까닭은 루트 둘 사이의 필수 강한 참조다. 루트마다 따로 담으면 그런 prefab은 놓기도 지우기도 실패한다(`CheckRootLinks`).
- **루트 목록은 적용할 때마다 추적 항목에서 다시 얻는다.** 기록한 뒤 원형이 바뀌어 루트가 늘거나 줄 수 있다. 늘어난 루트를 빠뜨리면 본문 Actor로 남아 저장된다.
- **자리는 인스턴스의 것으로 적는다.** `Describe`가 펼친 Actor를 `Level::Actors()`에서 찾지 않게 한다. 기록부는 적용 전에 모든 단계의 `Prepare`를 부르므로, 놓기의 undo와 삭제의 redo에서 `Prepare`는 아직 펼쳐진 Actor를 본다.
- 기록 크기(`SnapshotBytes`)에 추적 항목과 override 집합을 더한다. 원형은 공유하므로 세지 않는다.

없애기(삭제, 놓기의 undo):
1. 앵커 표와 명시 표지를 읽고, 되돌릴 때 쓸 메모리를 먼저 잡는다.
2. 모든 인스턴스를 `DetachInstance`로 뗀다. Actor가 영속 목록으로 옮겨지지만 앵커는 남아 자리가 바뀌지 않는다.
3. 지금의 없애기를 한다(들어오는 강한 참조 끊기 → 부착 떼기 → 스냅샷 → `DestroyActor(hold)` → 정리 → 회수).

떼기가 참조 끊기보다 앞선다. `Level.spawnedActors`는 강한 참조 배열이라 나중에 떼면 참조 끊기가 이 장부까지 null로 만든다. 장부 필드 목록(`context.ledger`)에도 `spawnedActors`를 더한다.

되살리기(삭제의 undo, 놓기의 redo):
1. 지금의 되살리기를 한다. 앵커는 편입 전에 함께 넘긴다.
2. 인스턴스마다 `AttachInstance`를 부르고 명시 표지를 돌려준다.
3. 선택과 Outliner 알림은 2 뒤에 낸다. 앞에 내면 보통 Actor로 보인다.
4. 원형이 그 사이 바뀌었으면 `QueueRebase`를 부른다(E7).

인스턴스는 전부 있거나 전부 없다. 중간에 실패하면 이렇게 한다.

| 실패 | 처리 |
|---|---|
| 몇 번째 인스턴스를 떼다가 | 앞서 뗀 것을 다시 넣는다. 단계는 바뀐 것이 없다 |
| 참조 끊기, 스냅샷, 기록 자리 잡기 | 끊은 것을 되쓰고 모두 다시 넣는다 |
| 루트 몇 개만 없앴다 | 없앤 루트를 스냅샷으로 되살리고 다시 넣는다. 되살리지 못하면 남은 루트도 없애고 "없음"으로 적는다 |
| 루트 몇 개만 되살렸다 | 되살린 것을 없애고 "없음"으로 남는다 |
| 되살린 뒤 다시 넣기 | 같다. 추적 항목 없는 Actor를 본문에 남기지 않는다 |
| 같은 열쇠의 인스턴스가 이미 있다 | 그 인스턴스는 되살리지 않고 Warning을 낸 뒤 단계를 마친 것으로 본다. 실패로 두면 undo가 그 자리에서 계속 막힌다 |

다시 넣기가 할당 때문에 실패하지 않도록 `DetachInstance`가 자리를 남겨 두고 `AttachInstance`가 그것을 쓴다.

**World의 추가.** `WorldRestoreLoaded`에 앵커 목록을 더한다. 앵커 없이 등록하면 물리, 렌더, 길찾기가 틀린 자리에서 한 번 갱신된다. `SetComponentAnchor`는 등록한 Component만 받으므로 `WorldActorAdoption`처럼 앵커 표에 바로 쓴다. 실패하면 쓴 항목을 지운다.

**참조.**

| 참조 | 지우기 | undo |
|---|---|---|
| 다른 Actor의 강한 참조 | null로 끊고 기록한다(지금 규칙) | 되쓴다 |
| 다른 Actor의 weak 참조 | 손대지 않는다. 없는 동안 풀리지 않는다 | 같은 handle이라 다시 풀린다 |
| `SoftEntityId` | 손대지 않는다. 저장하면 지금처럼 풀리지 않는 Entity Warning이 난다 | `entityGuid`가 같아 다시 풀린다 |
| 인스턴스가 밖을 가리키는 참조 | 객체 참조는 E8이 막는다. `SoftEntityId`는 스냅샷에 남는다 | 같다 |
| 지운 채 저장한 레벨 | 파일의 weak는 null, `SoftEntityId`는 그대로다 | 저장 뒤 undo해도 메모리의 값이 남아 있어 다시 풀린다 |

**handle 바꾸기(`RemapObjects`).** 인스턴스 표의 handle(노드 표, 추가 노드, Actor, Level, 앵커)도 함께 바꾼다. Sparks를 다시 올려 없는 동안의 원형이 옛 타입을 쓰게 되면 그 원형을 버리고, 되살릴 때 다시 해석한다. 기록부를 비우지 않는다.

#### 16.45.6 복제(AD2)

59장 STD425의 `Unsupported`를 없앤다. 복제는 한 Transaction에서 구조 단계 하나다.

1. 목록을 보통 Actor와 인스턴스로 나눈다. 인스턴스마다 새 `instanceGuid`를, 보통 Actor마다 새 `entityGuid`를 먼저 낸다.
2. 인스턴스마다 `DuplicatePrefabPlacement`(PF5g2)로 사본을 놓는다. 지금 상태를 뜨고, `entityFrame`을 비우고, 새 `instanceGuid`로 놓는다. 뜬 Transform은 레벨 좌표라 옮김 값은 World 좌표로 바꾼 뒤 더한다.
3. Entity 대응표를 만든다. 본문은 옛 `entityGuid` → 새 값이고, 인스턴스는 노드마다 `PrefabInstanceEntity(옛 instanceGuid, 옛 entityFrame, e)` → `DerivePrefabEntityId(새 instanceGuid, e)`다. 더한 노드와 중첩 인스턴스의 노드도 넣는다.
4. 놓기 전에 override 안의 `SoftEntityId`를 대응표로 고친다. 길은 공개 `PrefabPlacementRemapHook`이다.
5. 노드 주소로 옛 handle → 새 handle 표를 만든다.
6. 보통 Actor를 지금의 복제 순서로 만든다. 집합 밖 import가 5의 표에 있으면 새 handle을 준다.
7. 명시 표지를 옮기고 모두 한 기록에 넣는다.

- 사본끼리의 참조는 사본을 가리킨다(STD421). 본문 → 인스턴스는 객체 참조와 `SoftEntityId` 둘 다, 인스턴스 → 본문과 인스턴스 → 인스턴스는 `SoftEntityId`다. 객체 참조는 E8이 풀릴 때(PF10f) 함께 된다.
- 11장 14.7절의 "편집 undo 짝"은 E1이 바꾼다. 14.7절의 복제(PF5g2)는 2가 그대로 쓴다.
- PF7f([26장](26-Pf7fDuplicate.ko.md))는 prefab **에셋**을 복제할 때 NodeGuid를 새로 매기는 규칙이다. 인스턴스 복제는 같은 에셋의 배치를 하나 더 만드는 일이라 NodeGuid가 그대로다. 두 규칙은 겹치지 않는다.
- 사본은 소스와 같은 Level에 든다(STD422).

#### 16.45.7 다른 편집과의 만남

| 편집 | 결과 |
|---|---|
| 값 편집 → 삭제 → undo → undo | 되살린 뒤 값 기록이 같은 handle에 적용된다 |
| 놓기 → 값 편집 → undo 둘 → redo 둘 | 없애기 직전에 스냅샷을 찍으므로 값이 남는다 |
| 놓기 → 루트가 늘어난 원형 저장 → undo | 지금의 모든 루트가 사라진다 |
| 삭제 → 원형 저장 → undo | 옛 원형으로 되살린 뒤 다음 Tick에 새 원형으로 맞춘다(E7) |
| 값 편집 → 원형 저장(다시 펼침) → undo | 기록이 새 객체로 이어져 적용된다(E6) |
| 본문 Actor 삭제 → 그 Actor가 가리키던 노드를 뺀 원형 저장 → undo | 되살아나고 그 참조만 null이다. 기록부는 남는다 |
| 통째 되돌리기(B9n7) → 삭제 → undo → undo | 되돌리기 기록은 보통 값 기록이라 첫 줄과 같다. B9n7은 아직 구현 전이다 |
| 제자리 갱신 → 그 앞의 값 편집 undo | 옛 값을 쓴다. 저장 때 override로 잡힌다 |
| 풀기(16.32절) → 삭제 | 풀린 Actor는 보통 Actor다 |
| 삭제 → Tryout | 지운 인스턴스는 sync에 없어 Tryout에도 없다 |
| Tryout에서 움직인 인스턴스 → Keep simulation changes | 배치 Transform을 바꾼다(E4) |

#### 16.45.8 오류

| 경우 | 오류 |
|---|---|
| 서비스가 없는 World | `Unsupported`, `NoService` |
| 에셋이 없음, prefab이 아님 | `NotFound`, `TypeMismatch` |
| 읽기 전용 레벨의 놓기·지우기·복제·옮기기 | `Unsupported`, `ReadOnlyLevel` |
| 빈 목록, 크기가 다른 결과, 유한하지 않은 Transform | `InvalidArgument` |
| 레벨 좌표로 바꾼 Transform이 shear | `Unsupported`. 성분마다 계산하는 지금의 역변환은 shear를 알리지 않으므로 되곱해 견주는 검사를 더한다 |
| Tick이나 hook 안, 다른 편집 진행 중 | `Busy` |
| 한 레벨의 배치 수 한도 | `CapacityExceeded`. 저장이 아니라 놓을 때 거부한다 |
| 할당 실패 | `OutOfMemory` |

실패하면 놓은 것을 모두 없애고 World를 부르기 전으로 되돌린다.

#### 16.45.9 단계

| 단계 | 내용 | 끝났다고 보는 기준 |
|---|---|---|
| PF10-0 | 옮겨 놓은 Level에서 다시 펼치기의 자리(지금 있는 결함) | 고치기 전 코드에서 실패하는 시험이 통과한다 |
| PF10a | 보기. 편집 World와 Tryout의 펼치기(E2). 저장 동기화는 켜지 않는다. 인스턴스의 값 편집, 지우기, 부착, 옮기기는 EditorBackend가 거부한다 | 배치가 든 레벨이 펼쳐 보이고, 고치지 않은 배치 기록의 저장 byte가 그대로다 |
| PF10b | 편집. 동기화, 명시 표지(E9), 막기(E8), 물려받은 글 hook(`FindPrefabInheritedTextId`), 놓기와 지우기(E1, E3, E5), 옮기기(E4), 이름과 폴더(E10). 이 모두가 된 뒤에 PF10a의 거부를 푼다 | 16.45.7절에서 원형 저장이 없는 줄이 모두 통과한다 |
| PF10c | 원형 저장 뒤 전파와 기록 잇기(E6, E7). 그때까지 원형을 저장하면 인스턴스에 "낡음"을 적고 레벨을 다시 열 때 맞춘다 | 16.45.7절의 원형 저장 줄이 통과한다 |
| PF10d | 복제(AD2) | 섞인 목록의 참조가 사본을 가리킨다 |
| PF10e | Strata 화면: 끌어 놓기, 선택, Outliner, 메뉴 | Strata가 맡는다 |
| PF10f | 저장할 수 있는 부착, 밖을 가리키는 객체 참조, 이벤트 바인딩(E8을 푼다). 배치 형식이 바뀌므로 따로 설계하고 교차 검증한다 | E8 표의 다섯 줄이 저장하고 다시 열어도 남는다 |

- PF10a만 먼저 넣어도 쓸모가 있다. 지금은 배치가 든 레벨을 Strata에서 볼 수 없다.
- PF10b는 안에서 나눠 구현하되 트렁크에는 함께 들어간다. 동기화만 켜고 E8이나 E9가 없으면 저장이 막히거나 값을 잃고, 옮기기가 없으면 옮길 때마다 override가 생긴다.
- PF10a부터 펼치기가 성공해도 고아 참조가 있으면 레벨을 읽기 전용으로 연다. 지금 규칙은 펼치지 못한 배치가 함께 있을 때만이라, 그대로 두면 저장이 고아 참조를 지운다.

이 장 밖의 일이다.
- 선택한 Actor를 prefab으로 만들기와 prefab 편집 창. 이것이 없으면 놓을 prefab을 Strata에서 만들 수 없다.
- 안쪽 Actor의 구조 override(지우기, 더하기)와 Apply·Revert 화면.
- 다른 Level로 복사.

#### 16.45.10 시험

EditorTests `PlacedPrefab_*`. 먼저 지금 코드에서 실패하는 것을 확인한다: 배치가 든 레벨을 세션으로 열면 펼친 Actor가 없다.

| 시험 | 보는 것 |
|---|---|
| 열기 | 세션과 Tryout에서 펼친 Actor의 수와 자리, 고치지 않은 배치 기록의 저장 byte, Tryout에서 `PrefabSubsystem` 조회, 고아 참조가 있으면 읽기 전용 |
| 거부(PF10a) | 값 편집, 지우기, 부착, 옮기기가 거부되고 Fatal이 나지 않음 |
| 동기화 | 원형과 같은 값의 override가 열고 저장한 뒤에도 남고, 원형을 바꿔도 그 값이다. 편집의 undo가 표지도 되돌린다 |
| 놓기 | 자리, 열쇠, undo와 redo 뒤 같은 handle, 저장하고 다시 열기, 루트가 여럿이고 서로 강하게 참조하는 prefab, 중첩과 variant |
| 지우기 | undo 뒤 같은 handle·값·출처·앵커·추적 항목, 뜻이 같은 저장 결과, Actor 하나만 준 경우, 인스턴스 둘, 기록하지 않는 길, 지운 노드와 더한 노드가 있는 인스턴스, 펼치지 못한 배치 |
| 중간 실패 | 16.45.5절 실패 표의 줄마다 하나, 할당 실패를 자리마다 |
| 참조 | 16.45.5절 참조 표의 줄마다 하나 |
| 만남 | 16.45.7절 표의 줄마다 하나 |
| 등록 자리 | 되살릴 때 등록 hook이 앵커를 넣은 World 자리를 본다 |
| 전파 | 제자리와 다시 펼침, 같은 prefab을 두 번 중첩, 사용자가 더한 노드, 기록과 선택이 이어짐, Transaction이 열린 동안 미룸, Tryout 동안 미룸, 사라진 노드를 참조하는 기록 |
| 옮기기 | 기록 하나, 취소, 끄는 동안의 저장과 undo, override가 생기지 않음, 옮겨 놓은 Level, shear |
| 복제 | 사본끼리의 참조, 명시 표지, 섞인 목록의 undo와 redo, `entityFrame`이 있는 인스턴스, 옮겨 놓은 Level |
| 막기 | E8 표의 줄마다 거부와 까닭 |
| Sparks 다시 올리기 | 지운 인스턴스가 기록에 있어도 undo가 된다 |

#### 16.45.11 함께 고칠 문서

구현과 같은 커밋에서 고친다.
- 11장 14.7절("편집 undo 짝"은 E1이 바꿈), 15장 P7-D6(E6).
- RocksStrata 59장 STD425와 AD2.
- 현지화 06장, `WorldInheritedTextHook.h` 주석의 모듈 의존.

#### 16.45.12 교차 검증(2027-01-01)

독립 설계, 반례 찾기, 사실 확인을 따로 돌렸다. 셋 모두 코드를 읽기만 했고 시험은 돌리지 않았다. 같은 handle로 되살리기, 배치 Transform으로 옮기기, 섞인 목록의 한 기록은 독립 설계와 같았다. 처음 안에서 바꾼 것이다.

| 지적 | 반영 |
|---|---|
| 기록과 `Prepare`가 펼친 Actor에서 Fatal이다 | 16.45.5 자리 |
| 참조 끊기가 World의 장부를 null로 만든다 | 떼기를 먼저 한다 |
| 원형이 바뀌면 기록한 루트 목록이 낡는다 | 적용마다 다시 얻는다 |
| 중간 실패에 반쪽 인스턴스가 본문에 남는다 | 실패 표 |
| 동기화를 켜면 원형과 같은 override를 잃는다 | E9 |
| 밖을 가리키는 객체 참조 하나가 레벨 저장을 막는다 | E8, PF10f |
| 루트 부착은 저장이 거부하는 것이 아니라 조용히 잃는다 | E8 |
| `packagesChanged`는 저장 알림이 아니다 | `QueueRebase` |
| 기록 잇기가 기록부를 통째로 비울 수 있다 | E6, `RemapObjects` 규칙 |
| 전파가 dirty가 아니라는 결정이 앞선 문서와 어긋난다 | 앞선 결정을 따른다 |
| Tryout의 게임 코드는 `PrefabSubsystem`을 찾는다 | E2 |
| 이름을 루트에 쓰면 놓을 때마다 override가 된다 | E10 |
| PF10a를 처음 안대로 먼저 내면 값을 잃는다 | 단계를 다시 나눴다 |
| 옮겨 놓은 Level에서 다시 펼치면 자리가 틀린다 | PF10-0 |

#### 16.45.13 PF10-0 구현(2027-01-01)

상태: 구현했다. 문법 검사만 했고, 빌드와 시험은 묶음 빌드에서 한다.

배치 기록(`PrefabPlacement`)의 Transform은 레벨 좌표이고 추적 항목(`PrefabInstanceRecord`)의 Transform은 World 좌표다(16.42절 T4). 다시 펼치는 길 두 곳이 둘을 섞었다.

| 자리 | 잘못 | 고침 |
|---|---|---|
| `PrefabInstanceRespawn.cpp` `SpawnState` | 배치 기록의 값을 World 좌표로 썼다 | 펼치기(`SpawnPrefabPlacement`)처럼 레벨 Transform을 곱한다 |
| `PrefabNestedEdit.cpp` 추가 중첩 빼기 | 추적 항목의 World 값을 배치 기록에 넣었다 | 바꾸기 전 상태(Capture)의 레벨 좌표를 쓴다 |

- 빼기에서는 두 잘못이 서로 상쇄돼 자리가 맞았다. 하나만 고치면 빼기가 틀리므로 한 커밋에서 함께 고쳤다.
- 다시 펼친 Actor가 "레벨이 준 Actor"라는 표시(`World::IsActorFromLevel`)를 잃던 것도 고쳤다. 옛 인스턴스의 값을 그대로 잇는다. 편집 세션의 인스턴스도 마찬가지로 옛 값을 잇는다.
- 같은 좌표를 쓰는 다른 길은 맞았다: `CapturePrefabPlacement`, `DuplicatePrefabPlacement`, 한 층 풀기(`PrefabUnpackLayers`), 전파가 흡수한 층(`PrefabRebase`).

이미 저장된 레벨에는 잘못된 자리가 없다. 옮긴 Level에서 다시 펼친 뒤 저장하면 틀린 레벨 좌표가 파일에 남을 수 있지만, 제품에는 그 길이 없다.
- 다시 펼치기를 부르는 공개 함수(전파, 추가 중첩 편집, 풀기, 적용)를 `PrefabEditor` 밖에서 부르는 것은 시험뿐이다.
- `PrefabPlacementSync`를 만드는 것도 시험뿐이다. 이것이 없으면 저장은 읽은 배치 기록을 그대로 쓴다.
- 배치를 펼치는 도구 World(`EditorLevelWorld`)는 조명 굽기와 메시 묶기가 쓰는데, 둘 다 다시 펼치지 않는다.

그래서 저장된 레벨을 고치는 일은 하지 않는다. PF10c가 전파를 켜기 전에 이 고침이 트렁크에 있어야 한다.

시험은 `PrefabRespawnLevelTransformTests.cpp`의 `PrefabRespawn_LevelTransform*` 셋이다. Level은 이동만, 이동과 회전, 이동·회전·scale이고, 배치는 원점이 아니며 회전과 scale이 있다. 전파와 그 undo, 실패한 전파의 되돌림, 추가 중첩 더하기와 빼기 뒤의 자리를 보고, 저장한 레벨을 다시 열어 배치 기록이 처음 값인지 본다. 고치기 전 코드에서는 셋 모두 실패해야 한다.
