# prefab 설계 — PF3 실행 중 생성 구현 명세

[목차](README.ko.md)

## 12. PF3 구현 명세

기준일 2026-12-08(개정 6, PF3e 벤치 결과 — 12.9.1절). 5.2절 PF3 행과 3.3·3.9·3.10절을 구현 단위로 내린다. 3.3·3.9·3.10절과 다르면 이 장이 정본이다(12.9절). 근거 코드는 2026-12-07 `feature/engine-runtime`(5f7c7226c)이다.

### 12.1 범위

- 들어가는 것: World의 Actor 묶음 편입 `AdoptActors`(spawn 목록 `spawnedActors`·묶음 hook·Level 클러스터 준비·외부 장부 칸), WorldBody 해석 보강(`skippedFlags`·판정 끝난 표·여러 본문 한 Commit), 생성 출처 `PrefabNode`, Prefab 모듈의 World별 상태 `PrefabWorld`(원형별 장부 `PrefabUsage`·lease)·`SpawnPrefab`·`SpawnPrefabBatch`·`SpawnPrefabArchetype`, 파생 Entity ID, 구움 Transform·부착 부모, 편집 World로 열기(`PrefabEditSession`), 벤치.
- 빠지는 것(뒤 단계): 추적 인스턴스(`tracked = true` — 장부 `PrefabInstanceRecord`·앵커·`FindPrefabNode`는 PF5, PF3에서는 `Unsupported`·`PrefabNodeLookupUntracked`), override(`overrides` 칸 — PF4, PF3에서는 null이 아니면 `Unsupported`), 그래프 사이 참조·중첩(PF6), 해석의 worker 이전(PF6 — PF3은 Game에서 Validate까지 한다).
- 3.3절의 `SpawnPrefab(World&, const AssetLease&, ...)` 모양은 12.5절로 바꾼다(캐시·AssetManager·장부를 World 밖 Prefab 상태가 쥔다 — P3-D1).

### 12.2 World 묶음 편입 `AdoptActors`(PF3a)

**문제.** 레벨 편입(`AdoptLevel`)과 구조 복원(`RestoreActor`)은 이미 Actor 묶음 공용 단계(`detail::ActorBatch` — Collect → Record → Finish)를 쓴다. prefab spawn은 같은 단계로 **기존 Level에 여러 Actor를 한 번에** 넣어야 하는데, 지금 그 단계는 Level 배열 `actors`(영속)에만 넣고, hook은 Actor마다 따로 실패하며, 게임 코드의 hook 안에서 부를 수 없다(`AdoptLevel`·`RestoreActor`는 hook 안 `Busy`).

**결정(P3-D2).** World에 공개 API 둘을 더한다.

```cpp
// 묶음 하나의 인스턴스 단위다(prefab 인스턴스 하나 — actors의 연속 구간).
struct ActorAdoptGroup {
    uint32 actorCount = 0;          // 이 구간의 Actor 수(0이면 InvalidArgument)
    bool hasTransform = false;      // 참이면 transform을 최상위 root에 굽는다(12.6절)
    Transform transform;
    ObjectHandle attachParent;      // 선택 — 최상위 root를 붙일 이 World의 SceneComponent
    ObjectHandle owner;             // 선택 — 구간의 모든 Actor의 owner(SpawnParams와 같은 검사)
    ObjectHandle instigator;        // 선택 — 구간의 모든 Actor의 instigator
    uint32 ledgerEntry = 0;         // 외부 장부 칸(12.2.3) — 0이면 없음
};

enum class ActorAdoptList : uint8 {
    Spawned,   // Level::spawnedActors(Transient — 실행 중 생성, 저장 안 함)
    Placed     // Level::actors(영속 — 편집 World의 프리팹 편집 열기)
};

struct ActorAdoptOptions {
    ObjectHandle level;                 // null이면 영구 Level
    ActorAdoptList list = ActorAdoptList::Spawned;
    Span<const Guid> entityIds;         // Actor마다 Entity ID(0이 아님·유일 — 저장 값 entityGuid도 이 값)
    Span<const ActorAdoptGroup> groups; // 구간 합 = Actor 수
    ActorAdoptFailure* failureCause = nullptr;  // 선택 — 실패 세부 원인(BakeNotRepresentable = 구움 shear)
};

struct ActorAdoption {
    uint32 actors = 0;        // 장부에 넣은 Actor 수
    uint32 failedGroups = 0;  // hook 실패로 통째 파괴된 구간 수(12.2.2)
};

// Commit된 Actor root 묶음을 Level에 넣는다. actors는 늘 소비한다 — 실패하면 모두 파괴 요청한다.
Result<ActorAdoption> AdoptActors(Span<RootRef<Object>> actors, const ActorAdoptOptions& options,
                                  Span<uint8> groupFailed = {}) noexcept;

// 열린 생성 문맥(바깥 생성 허가 키)의 노드를 level 클러스터에 가입시킨다(Commit 전 prepare에서 —
// Outer 없는 Actor 노드와 그 Outer 자손. Level이 클러스터가 아니면 아무것도 하지 않는다).
Result<void> PrepareActorCluster(ConstructionContext& transaction, ObjectHandle level,
                                 Span<const ObjectHandle> nodes) const noexcept;
```

- **소비**: actors는 늘 소비한다. 오류면 장부에 넣지 않은 채 부분 트리 노드마다 파괴 요청한다(`DiscardRestored`와 같은 규칙 — 클러스터 소속은 루트가 살아 있으면 함께 살아 남으므로 root만 놓으면 Component가 Level이 내려갈 때까지 남는다).
- **조건**: SpawnActor와 같다 — Initialized·Playing·EndingPlay, **hook 안도 된다**(게임 코드가 OnStart·OnTick에서 spawn한다). Created `InvalidArgument`, 종료 이후 `ShuttingDown`, 모르는 Level `StaleHandle`, 파괴 대기 Level `Destroyed`. `Placed`는 편집 World만이다(아니면 `Unsupported` — 영속 목록은 레벨 저장 대상이고 실행 중 생성은 저장하지 않는다, 3.3절 9항).
- **검사(바꾸지 않음 — Collect)**: 지금 Collect 규칙(장부 밖 Actor·Component, Component Outer = Actor, 유효한 `relativeTransform`, 부착 순환·깊이, 중복)에 더해: `entityIds` 길이 = Actor 수·0 아님·묶음과 World에서 유일(아니면 `InvalidArgument`·`AlreadyExists` — 레벨 편입과 같은 판정), Actor가 아닌 root `TypeMismatch`(Collect 전에 본다 — Collect는 그 밖의 읽기 오류를 `InvalidArgument`로 바꾼다), 구간 합 = Actor 수, owner·instigator는 이 World의 살아 있는 Actor(아니면 `StaleHandle`·파괴 대기 `Destroyed`), `attachParent`는 이 World의 파괴 대기 아닌 SceneComponent(아니면 `StaleHandle`), `ledgerEntry ≠ 0`인데 장부가 묶이지 않음 `InvalidArgument`. 구간 안 부착 부모가 묶음 밖이면 지금처럼 끊는다(외부 부모는 `attachParent`로만 준다). 부착 부모가 묶음의 **다른 구간** Component면 `InvalidArgument`다(구간이 원자 단위라 한 구간의 실패가 다른 구간의 계층을 깨뜨리면 안 된다 — prefab 인스턴스는 graph가 따로라 생기지 않는다).
- **구움 계산**(12.6절)도 검사 단계에서 한다 — shear면 `Unsupported`, Static root를 Static 아닌 `attachParent`에 붙이면 `InvalidArgument`(UE AttachToComponent의 Mobility 규칙 — 끊지 않고 거부한다. 레벨 편입의 끊기는 저장물 손상 처리다).
- **목록과 위치**: Collect 뒤·Record 전에 목록 끝에 붙인다(`AddReference` — 실패하면 붙인 것을 끝에서 떼고 소비 규칙대로 정리, Record 실패도 같이 뗀다). `firstPosition`은 그 목록의 크기다. `Spawned`는 `spawnedActors` 끝에 붙인다. `ActorRecord`에 `spawnedList`를 두어 `levelPosition`이 어느 배열의 자리인지 적는다. 떼기(`DetachFromLevel`)는 `spawnedActors`면 World 종류와 무관하게 끝 원소와 바꿔 뗀다(순서는 저장 값이 아니다). `Placed`는 `actors` 끝에 붙인다(편집 World — 순서를 지켜 뗀다).
- **Level 소속 유도**: `GetActorLevel`은 레코드의 Level만 읽으므로 바뀌지 않는다. `actorCount`도 레코드 수라 그대로다. `DestroyLevel`이 도는 목록과 `ReleaseLevel`의 간선 비우기(Level 정리 중에는 Actor 떼기를 건너뛴다)에 `spawnedActors`를 더한다. `LevelMembershipMap::Build`는 `spawnedActors`도 색인해 그 Actor와 아래 객체를 `ExpandedPrefab`으로 판정한다(편집 World의 배치 Actor가 펼친 Actor를 가리키는 경우 — 저장 검사는 강한 참조만 위반, D22). `AdoptLevel`은 받은 Level의 `spawnedActors`가 비어 있지 않으면 `InvalidArgument`다(저장되지 않는 목록이라 로드한 Level에는 없다 — 코드로 채운 Level의 Actor가 장부 밖으로 남지 않게).
- **Entity ID와 저장 값**: 편입은 Actor의 저장 값 `entityGuid`를 `entityIds`의 값으로 쓴다(SpawnActorDeferred의 `entityGuid = entityId` 불변식 — `MakeEntityRef`는 같은 Level이면 저장 값을 쓴다). 레벨 편입과 다르다(그쪽은 저장 값을 지키고 인스턴스 Guid로 결합한다).
- **클러스터**: Level이 클러스터면 호출자가 `PrepareActorCluster`를 prepare에서 불러 가입시킨다 — Outer 없는 Actor 노드(완전한 필드 배치만 소속)와 소속 Actor를 outermost로 가진 **Component** 노드만(SpawnActor·AddComponent 규칙. Component가 아닌 Inner는 실행 중 파괴가 놓지 않으므로 소속이 되면 Level이 내려갈 때까지 쌓인다). Record는 Actor마다 실제 소속(`InspectClusterMembership`)을 레코드에 적는다 — prepare를 부르지 않았으면 클러스터 밖 일반 객체로 남을 뿐 장부와 어긋나지 않는다(그래서 계약 검사가 필요 없다).
- **레벨 편입과의 차이**: `AdoptLevel`은 Actor마다 hook 실패를 세고 나머지를 살린다(저장물 편입). `AdoptActors`는 구간 단위로 원자적이다(12.2.2).

#### 12.2.1 Level `spawnedActors`

`ROCKS_PROPERTY(Transient, ReadOnly, Name = "spawnedActors", MaxElements = 1048576) ObjectRefArray<Actor> spawnedActors_`와 접근자 `SpawnedActors()`. Transient라 저장되지 않고 생성 Trace가 방문해 GC 소유 간선이 된다(3.3절 9항). stable ID는 `ids add --field`로 등록한다.

#### 12.2.2 구간 단위 hook

- 구간마다: Actor마다 **깨우기 단계**(지금 `FinishSpawning`의 1–5: 이미 있는 root의 Spawn Transform → 등록 → PreAwake → OnAwake → `OnAwake`가 만든 root의 Spawn Transform → Component 진행 → PostAwake)를 노드 순서로 한다. 하나라도 실패하면(그 Actor는 지금처럼 정리) 구간의 나머지 Actor를 모두 `DestroyActor`로 파괴 요청하고(깨운 Actor는 OnDestroy를 받는다 — 공개된 객체는 정상 파괴 경로, EIP 5.3절) 구간을 실패로 센다. 모두 성공하면 노드 순서로 **켜기 단계**(Initialized → 활성이면 OnEnable → 시작 큐)를 한다. OnStart는 기존 규칙(다음 프레임 시작)이다.
- **중간 상태**: 깨운 Actor는 켜기 전까지 `Constructed`이고 `finishing`을 켠 채 둔다 — 그 틈에 다른 hook이 `FinishSpawning(A)`를 부르면 `Busy`, `SetActorEnabled`는 Initialized 전이라 값만 남기고 켜기가 반영한다(지금 규칙). 구간 실패 정리는 `finishing`을 끄고 파괴 요청한다.
- **구간 실패**: 깨우기 단계가 실패를 돌려준 경우 모두다 — OnAwake·PreAwake·PostAwake 실패, Tick 설정 거부, Spawn Transform 실패, OnRegister 안에서 스스로 파괴(`Destroyed`), 편집 World의 등록 단계 실패.
- 앞 Actor의 hook이 뒤 Actor를 파괴했으면(파괴 대기) 실패가 아니다 — 깨우기를 건너뛰고, 켜기에서도 건너뛴다(레벨 편입과 같다). OnAwake 안에서 스스로 파괴를 요청한 Actor도 성공이다(SpawnActor와 같다).
- 편집 World(게임 hook 없음)는 등록 단계만 하고 같은 원자 규칙을 따른다.
- `FinishSpawning`은 두 단계를 이어 부르는 꼴로 나눈다(동작 그대로 — SpawnActor 시험이 지킨다).
- `groupFailed`(길이 = 구간 수, 주면)에 구간마다 실패 1을 쓴다. 구간 실패는 오류가 아니다(`ActorAdoption::failedGroups`) — SpawnPrefab이 자기 구간 결과로 오류를 만든다(12.5절).

#### 12.2.3 외부 장부 칸

World는 prefab 타입을 모른다(3.9절). Actor마다 불투명 u32 칸 하나와 레코드 제거 통지를 내준다.

```cpp
using ActorLedgerRelease = void (*)(ObjectHandle actor, uint32 entry, void* user) noexcept;
Result<void> BindActorLedger(ActorLedgerRelease release, void* user) noexcept;  // 하나만 — 두 번째 AlreadyExists
void UnbindActorLedger() noexcept;   // 모든 레코드의 칸을 0으로(통지 없음)
uint32 GetActorLedgerEntry(ObjectHandle actor) const noexcept;  // 없으면 0
```

- 통지는 칸이 0이 아닌 Actor의 **레코드를 지울 때** 한 번이다(정리 단계 — 파괴 요청 때가 아니다. Spawn 실패 정리·구간 실패 파괴·World Shutdown의 전체 파괴 포함). Component는 소유 Actor와 함께 죽으므로 세지 않는다(3.9절).
- 통지 안에서는 World 구조를 바꾸지 않는다(계수만 — AssetLease 반납은 된다). 칸은 Record가 성공한 뒤에 쓰므로 Record 실패의 되돌리기(`ForgetActorBatch`)는 통지하지 않는다(그때 칸이 0이다).
- 묶기는 Game 스레드, hook 밖이다(hook 안 `Busy`, 종료 이후 `ShuttingDown`, null 함수 `InvalidArgument`). 예외로 WorldSubsystem `Initialize` 구간(그 HookScope 깊이)에서는 된다 — Subsystem이 PrefabWorld를 쥐는 자리다(11-Pf5Placement 14.7절 PF5e3). 그 안의 더 깊은 hook은 Busy다. 풀기(void)는 hook 안·Shutdown 뒤(WorldSubsystem `Deinitialize`는 Shutdown의 HookScope 안이다)에도 되고, 통지 콜백 안에서만 부르지 않는다(호출자 계약).
- 이름은 게임플레이 태그(`WorldTags`)와 겹치지 않게 "장부 칸(ledger entry)"이라 한다.

### 12.3 WorldBody·Core 보강(PF3b)

- `WorldBodyLoadOptions::skippedFlags`(uint32, 기본 0) — graph decode 정책 `skippedFlags`로 넘긴다(11.3절). spawn은 `DuplicateTransient | NonTryoutDuplicateTransient`다(3.3절 7항). EditorOnly 제외(Cooked)와 겹치면 Begin이 진단 없이 `InvalidArgument`다(graph Validate에 맡기면 본문 손상으로 바뀐다).
- `WorldBodyLoadOptions::judged`(`const WorldBodyTableCheck*`, 기본 null) — null이 아니면 Begin이 `CheckWorldBodyTables`를 부르지 않고 그 결과(`changedDefaults`·`readOnly`)를 쓴다. 원형은 해석 때 판정했고(11.5절) TypeLease를 쥐므로 spawn마다 기본값 레코드 지문을 다시 셀 필요가 없다(3.9절 "spawn 경로에서 하지 않는 일"). PF3b에서 `PrefabArchetype`이 판정 결과 사본을 보관하고 `Judged()`로 내주게 바꾼다(지금은 `ChangedDefaults()` bool만 있다). `readOnly`인 판정은 받지 않는다(`InvalidArgument` — 원형 해석이 새 스키마를 거부한다). `WorldBodyTableCheck`는 판정 구성(`configuration`)을 담고 Begin은 해석 구성과 다르거나 `skipUnknownTypes`와 함께면 `InvalidArgument`다(판정은 건너뛰기 없이 계산한다). 판정은 구성에 묶이므로 spawn은 `archetype.Configuration()`이 `PrefabWorld` 구성과 다르면 `InvalidArgument`다(Begin의 EditorOnly 제외도 구성으로 정한다).
- **여러 본문 한 Commit**: `CommitWorldBody`를 셋으로 나눈다 — `StageWorldBodyObjects(stage, transaction) → Span<const ObjectHandle>`(root 검사 없이 생성·적용·Required, 실패면 transaction 고정), 호출자의 prepare·`transaction.Commit(roots, out)`, `FinishWorldBodyCommit(stage)`(이벤트 바인딩·건너뛴 노드 Warning — 표지는 성공 뒤에 켠다). `CommitWorldBody`는 셋을 잇는 편의 함수로 남는다(레벨 경로 그대로). Stage의 모든 실패(graph 사전 확인 실패 포함)와 Commit 경로의 prepare 실패는 transaction을 고정한다(본문 하나가 빠진 채 나머지가 공개되지 않게). 실패한 Stage는 다시 쓰지 않는다(새 Stage). 장부 밖 정리 `World::DiscardUnadopted`는 장부에 든 Actor·Component와 편입된 Level을 파괴하지 않는다(Log Error). SpawnPrefabBatch가 인스턴스마다 Stage 하나를 한 transaction에 올리고 한 번 Commit한다.
- **생성 출처 `PrefabNode`**: `ObjectOrigin::PrefabNode`(값 2)를 더하고 `ConstructionContext::SetCreationOrigin(ObjectOrigin)`(그 트랜잭션의 일반 `Create`가 쓸 출처, 기본 `Default` — `ClassSubobject`는 `InvalidArgument`)으로 정한다. spawn이 생성 문맥에 정하고 graph 복원의 객체 노드 생성(종류 0)이 그대로 받는다 — graph·WorldBody 옵션을 늘리지 않는다(리뷰 반영으로 처음 적은 `objectOrigin` 옵션 둘을 바꾼다). 선언 subobject 노드는 지금처럼 `ClassSubobject`다. graph 저장은 `ClassSubobject`만 따로 다루므로(종류 1) `PrefabNode` 객체는 일반 객체 노드로 저장된다 — 편집 World의 프리팹 편집 열기도 `PrefabNode`로 만들고 저장이 그대로 받는다. `InstanceAdded`·`Runtime`은 PF4·PF5다. **한계(PF5a에서 해소 — 14.2절)**: graph v2 형식에 출처가 없어 구조 복원(undo — `ReviveFrom`)·Tryout 복제·붙여넣기가 출처를 잃었다(`PrefabNode` → 트랜잭션 출처). PF5a가 되살리기는 붙잡힌 슬롯의 옛 출처를 되살리게 하고, 붙여넣기는 새 객체라 트랜잭션 출처, Tryout은 배치 기록에서 다시 spawn하므로 graph에 출처를 넣지 않는다고 정했다.

### 12.4 파생 Entity ID

- spawn한 Actor의 Entity ID = `DerivePrefabEntityId(instanceGuid, NodeGuid)` = `DeriveGuid("Rocks.Prefab.NodeId.v1", parts)`. parts는 **두 입력**이다(DeriveGuid가 입력마다 길이 접두를 붙이므로 경계를 고정한다): ① `GuidBytes(instanceGuid)` 16 byte, ② 주소 = 경로 원소 수 u32 LE(PF3은 0) + 원소마다 `GuidBytes` + `GuidBytes(NodeGuid)`(3.4절 — 중첩 경로는 PF6에서 원소가 생긴다). 해시는 엔진 콘텐츠 해시(BLAKE3 — 3.4절의 SHA-256 표기를 고친다). Actor의 저장 값 `entityGuid`도 이 값이 된다(12.2절 — 08장 11.4절 "spawn은 entityGuid에 파생 Entity ID를 쓴다").
- **원형 안 `SoftEntityId`**: 본문 값은 원형 Actor의 NodeGuid를 가리킨다(11.4절). spawn은 편입 전에 그 값을 같은 식의 파생 ID로 다시 매긴다(`RemapEntities` — EntityRemap.h, 발급 콜백 = `DerivePrefabEntityId(instanceGuid, ·)`). 원형 밖을 가리키는 값은 저장이 거부하므로 없다. 원형이 `SoftEntityId` 필드를 가졌는지 해석 때 기록해 없는 원형은 이 단계를 건너뛴다(PF3c).
- `instanceGuid`가 비면 새로 발급한다(`TryNewGuid`). 같은 instanceGuid로 두 번 spawn하면 Entity ID가 겹쳐 `AlreadyExists`다(조용히 다시 발급하지 않는다 — WE-D3과 같은 이유).
- 공개 함수 `DerivePrefabEntityId(const Guid& instance, const Guid& node)`는 Prefab 모듈에 둔다(PF5 배치·네트워크가 같은 값을 만든다).

### 12.5 Prefab 모듈 spawn(PF3c)

```cpp
struct PrefabWorldDesc {
    World* world = nullptr;
    PrefabArchetypeCache* cache = nullptr;
    AssetManager* assets = nullptr;   // null이면 편집기 형태(lease 없는 spawn만)
    ClassDefaultsConfiguration configuration = ClassDefaultsConfiguration::Cooked;
};

// World 하나의 prefab 상태(원형별 장부 PrefabUsage — 3.9절). World의 장부 칸을 묶는다.
class PrefabWorld {
public:
    static Result<UniquePtr<PrefabWorld>> Create(Allocator&, const PrefabWorldDesc&) noexcept;
    ~PrefabWorld();                       // 장부를 풀고 남은 lease를 반납한다
    usize UsageCount() const noexcept;    // 살아 있는 원형별 항목 수
    uint32 LiveActors(AssetId) const noexcept;
};

struct SpawnPrefabParams {
    ObjectHandle level;
    Transform transform;        // 인스턴스 원점(부착 부모가 있으면 그 기준)
    ObjectHandle attachParent;
    ObjectHandle owner;
    ObjectHandle instigator;
    Guid instanceGuid;          // 비면 발급
    bool tracked = false;       // PF5 — PF3은 참이면 Unsupported
    const PrefabOverrideSet* overrides = nullptr;  // PF4 — PF3은 null이 아니면 Unsupported
};

struct PrefabSpawnResult {
    Guid instanceGuid;
    Array<ObjectHandle> actors;   // 인스턴스의 Actor, 노드 순서(lease를 쥐지 않는다)
};

Result<PrefabSpawnResult> SpawnPrefab(PrefabWorld&, const AssetLease&, const SpawnPrefabParams&,
                                      AssetDiagnostic* failure = nullptr) noexcept;
Result<void> SpawnPrefabBatch(PrefabWorld&, const AssetLease&, Span<const SpawnPrefabParams>,
                              Array<PrefabSpawnResult>& out, AssetDiagnostic* failure = nullptr) noexcept;
Result<PrefabSpawnResult> SpawnPrefabArchetype(PrefabWorld&, const SharedPtr<const PrefabArchetype>&,
                                               const SpawnPrefabParams&, Span<ObjectHandle> nodes = {},
                                               AssetDiagnostic* failure = nullptr) noexcept;
```

- **P3-D1 — World 밖 상태.** 3.3절은 `SpawnPrefab(World&, lease, params)`였다. 그런데 spawn은 캐시(AssetManager 단위)·AssetManager(`With`·`DuplicateLease`)·World별 장부가 필요하고 World는 Prefab을 모른다. 그래서 World마다 `PrefabWorld`를 만들고 spawn 함수가 그것을 받는다. 소유자는 정하지 않는다 — 게임 모드·편집기 세션이 직접 쥐거나, WorldSubsystem이 `Initialize(World&)`에서 바깥 Subsystem 조회(OuterSubsystemLookup)로 캐시·AssetManager를 찾아 만들어 쥔다(Deinitialize에서 없애도 된다 — 장부 풀기는 hook 안·Shutdown 뒤에도 된다, 12.2.3절). 수명: World보다 먼저 없앤다(Shutdown 뒤도 된다), 캐시·AssetManager보다 먼저 없앤다. 캐시와 `PrefabWorld`는 같은 구성 하나에만 쓴다.
- **원형의 일부만 만들기**(`SpawnPrefabParams::partial` — `PrefabPartialSpawn`). 서버가 prefab으로 만든 Actor 하나를 클라이언트가 같은 원형에서 만들 때 쓴다. 고르지 않은 루트와 뺀 component의 객체 노드를 graph의 건너뛸 노드로 표지하고, 표지만 남은 부분 그래프는 열지 않는다(`PrefabGraphStage`). 만든 것은 언제나 `SpawnActorDeferred`의 상태이고 저장 접점에 알리지 않는다. 규칙과 배치 번호는 [게임 네트워킹 6.59절](../GameNetworking/06f-ReplicationLevels.ko.md)이다. 원형은 여기에 쓰는 표를 해석할 때 한 번 만든다: `NodeRoot(node)`(속한 루트), `RootComponents(root)`(그 루트의 component 노드 — 자리 + 1이 배치 번호), `NetLayout()`(노드의 타입과 소유의 해시). 소유 객체가 뒤에 오는 노드 표는 `InvalidArgument`다.
- **원형별 장부 `PrefabUsage`**: `{AssetId, AssetLease(게임 — DuplicateLease 사본, 편집기 형태는 빈 lease), 살아 있는 Actor 수}`. AssetId마다 하나(HashMap → `SlotArray` 자리). 장부 칸 값 = 자리 번호 + 1. spawn은 **편입 전에** 계수를 Actor 수만큼 미리 올린다(구간 실패로 파괴된 Actor도 레코드 제거 통지에서 내려가므로 똑같이 센다). `AdoptActors`가 실패를 돌려주면 레코드가 하나도 없다(소비 규칙)이므로 미리 올린 만큼 내리고 0이면 자리를 지운다. 통지가 내리며 0이 되면 lease를 반납하고 자리를 지운다. 미리 올리지 않으면, 바깥 spawn의 hook 안에서 같은 원형의 안쪽 spawn이 실패할 때 계수 0인 공유 항목을 지워 바깥 레코드가 지운(또는 다른 AssetId가 다시 쓴) 자리를 세게 된다. 추적하지 않는 spawn은 이것 말고 아무것도 남기지 않는다(3.9절 표 — Actor당 장부 비용은 `ActorRecord` 칸 4 byte).
- `SpawnPrefabArchetype`은 lease 없는 길이다(편집기 열기·시험). 장부 항목은 원형의 AssetId로 같은 규칙이고 lease 칸이 비었다. `nodes`(주면 길이 = 원형 노드 수)에 노드 번호마다 만든 handle을 쓴다(편집 세션의 노드 대응표 — 12.7절. 건너뛴 노드는 없다 — spawn은 `skipUnknownTypes`를 끈다).
- **SpawnPrefab 순서**(실패하면 아무것도 남기지 않는다 — 3.3절 11항):
  1. 인자: `tracked`·`overrides`(PF3 밖 `Unsupported`·진단 없음), `transform.IsValid()`(아니면 `InvalidArgument`), 게임 형태 아님(lease 길 — `assets` null이면 `Unsupported`), 원형 구성 ≠ `PrefabWorld` 구성 `InvalidArgument`. 첫 파생 ID가 이미 World에 있으면(같은 instanceGuid) Begin 전에 `AlreadyExists`다(Commit 뒤 실패를 줄인다 — 최종 판정은 편입이 한다).
  2. 원형: `assets->With(lease, …)` 안에서 대표 `PrefabAsset`과 `Package`를 빌려 `GetPrefabArchetype`(캐시 — 11.5절). 실패는 그 오류·진단.
  3. 생성: `world.BeginExternalCreation()` → `CreateContext` → `SetCreationOrigin(PrefabNode)`. `BeginWorldBody(world.Objects(), …, archetype.Body(), tables, {limits = MakePrefabGraphLimits(), configuration, skippedFlags, judged = &archetype.Judged(), label = "Prefab body"})` → `ValidateWorldBody` → `StageWorldBodyObjects` → prepare(`world.PrepareActorCluster(level)`) → `Commit(archetype.Roots(), held)` → `FinishWorldBodyCommit`. Commit 전 실패는 transaction Rollback(공개 없음)이다. Commit 뒤 `FinishWorldBodyCommit`(이벤트 바인딩) 실패는 Commit한 root마다 부분 트리를 파괴 요청하고(편입 전 — `AdoptActors`의 소비 규칙과 같은 정리를 Prefab이 `World::DiscardUnadopted`(공개 — `DiscardRestored` 공개판)로 한다) 그 오류다. 원형 안 `SoftEntityId`를 다시 매긴다(12.4절).
  4. 편입: Entity ID(12.4절)를 root 순서로 만들고 장부 계수를 미리 올린 뒤 `world.AdoptActors(held, {level, Spawned, entityIds, group{transform, attachParent, owner, instigator, ledgerEntry}})`. 장부 항목은 2와 3 사이에 확보하고(새 항목이면 lease 사본) 편입 실패면 미리 올린 계수를 내린다.
  5. 결과: 구간 실패면 `InvalidArgument`(SpawnActor의 OnAwake 실패처럼 원인은 hook 로그에 있다). 성공이면 `PrefabSpawnResult`.
- root는 원형 `Roots()`(Outer 없는 노드 — 모두 Actor다. Actor가 아닌 root가 있으면 편입이 `TypeMismatch` — 원형은 저장이 Actor root만 받으므로 손상이다).
- **SpawnPrefabBatch**: 인스턴스마다 Stage 하나(같은 원형 byte)를 한 transaction에 올린다(인스턴스마다 Validate한다 — PF3e 단건 spawn 측정에서 Validate가 prefab spawn 시간의 약 40%였다. 묶음도 인스턴스마다 Validate하고 묶음이 줄이는 것은 Commit(단건 측정에서 인스턴스당 1.4 µs)뿐이라 비중은 비슷할 것으로 본다 — 묶음은 lease가 있는 게임 형태라 벤치가 재지 않았다. 원형당 한 번 검증은 Core `ObjectGraphStage`에 검증한 노드 상태로 여러 번 만드는 API가 필요해 후속 PF3f로 둔다 — 12.9.1절). 노드 합이 `MaxPrefabInstanceNodes`(65536 — PF3c에서 `PrefabLimits.h`에 정의)를 넘지 않게 묶음을 나눠 묶음마다 Commit 한 번이다(GC 정지 구간 상한 — 3.9절). 편입(`AdoptActors`)은 인스턴스마다 한 번이다(인스턴스 하나가 hook 구간 하나 — 장부 계수는 묶음 전체를 편입 전에 올린다). `out`은 비운 뒤 인스턴스 순서로 채운다. 한 묶음의 Validate·Commit 실패는 그 묶음까지 만든 앞 묶음을 남기고 오류를 돌려준다(앞 묶음은 이미 공개됐다 — `out`에 남는다). 구간 실패는 오류가 아니라 그 인스턴스의 결과가 빈 `actors`다(일괄 생성 하나의 OnAwake 실패가 나머지를 지우지 않게). 인자 검사(1)는 모든 인스턴스를 먼저 본다(params 안 instanceGuid 중복도 `InvalidArgument`). 앞 인스턴스의 hook이 뒤 인스턴스(같은 묶음이든 뒤 묶음이든)의 전제(Level·owner·attachParent)를 파괴할 수 있다 — 그러면 그 인스턴스의 편입이 `StaleHandle`·`Destroyed`로 실패하고, 그 인스턴스와 같은 묶음의 남은 인스턴스는 편입 전 정리(`DiscardUnadopted`)·계수 되돌리기를 거쳐, 앞 인스턴스 결과를 `out`에 둔 채 그 오류를 돌려준다(부분 성공 — 호출자는 `out` 크기로 안다). `params`가 비면 성공·빈 `out`.

### 12.6 Transform·부착(구움 — 추적하지 않는 spawn)

- 최상위 root = 구간 Actor의 root component 중 부착 부모가 구간 안에 없는 것(3.10절 "최상위 root"). Actor root가 없으면 그 Actor는 구움이 없다(SpawnActor의 Spawn Transform과 같다).
- `hasTransform`이면 최상위 root마다 `relative = TryMultiply(원형 relative, transform)`(UE `Child * Parent`). shear면 `Unsupported` — SpawnPrefab은 진단 `PrefabTransformShear`(12.8절)를 낸다. 검사 단계에서 모두 계산하고 Record 뒤에 쓴다(값만 — 아직 등록 전이라 hook이 없다).
- `attachParent`가 있으면 최상위 root를 그 SceneComponent에 붙인다(부착 재구성이 묶음 밖 부모로 잇는다 — 구조 복원의 묶음 밖 부모와 같은 길). relative는 위 합성값 그대로 부모 기준이다(3.10절). 깊이 한도는 부모 사슬 길이를 더해 본다(넘으면 `InvalidArgument`).
- SpawnPrefab은 언제나 `hasTransform = true`다(기본 `Transform` = 항등이라 원형 원점에 놓인다).
- 절대 성분(`absoluteLocation` 등)은 구움에도 지금 규칙을 따른다 — 구움은 relative 값만 바꾸므로 절대 성분은 relative가 곧 월드라 인스턴스 Transform이 곱해진다. 그래서 `attachParent`와 절대 성분이 함께면 그 성분은 부모 기준이 아니라 월드 기준 인스턴스 Transform으로 놓인다(UE 절대 성분과 같은 뜻 — 부모 행렬을 무시한다). 앵커(PF5)는 3.10절처럼 그 성분에 적용하지 않는다(구움과 다르다 — 구움은 값 자체를 바꾸는 실행 중 경로다).
- 구운 값과 바깥 부착 필드(`attachParent` weak·socket 비움)는 Record 뒤, 부착 재구성·`MarkDirty`(FinishActorBatch) 전에 쓴다.

### 12.7 편집 World로 열기(PF3d)

```cpp
// Prefab 모듈 — 편집 열기 길(SpawnPrefabArchetype과 같은 해석·편입, 아래 차이).
Result<PrefabSpawnResult> PlacePrefabArchetype(PrefabWorld&, const SharedPtr<const PrefabArchetype>&,
                                               ObjectHandle level, Span<ObjectHandle> nodes,
                                               AssetDiagnostic* failure = nullptr) noexcept;

// PrefabEditor 모듈.
class PrefabEditSession {
public:
    explicit PrefabEditSession(Allocator&) noexcept;
    AssetId Asset() const noexcept;
    Span<const ObjectHandle> Actors() const noexcept;      // 연 Actor(원형 root 순서) — SavePrefab의 roots
    Result<Guid> NodeGuid(ObjectHandle node) noexcept;     // 대응표 조회, 없으면 발급해 기억
    PrefabNodeGuids Guids() noexcept;                      // SavePrefab에 넘긴다(NodeGuid 콜백)
    void Forget(ObjectHandle node) noexcept;
    usize NodeCount() const noexcept;                      // 대응표 항목 수
    void Clear() noexcept;                                 // 비운다(열기 전 상태)
};
// retypedField: 16.41절 PF7h H6(형이 바뀐 저장 필드 정책 — 호출자가 고른다)
Result<void> OpenPrefabForEditing(PrefabWorld&, const SharedPtr<const PrefabArchetype>&,
                                  ObjectHandle level, RetypedFieldPolicy retypedField,
                                  PrefabEditSession& out,
                                  AssetDiagnostic* failure = nullptr) noexcept;
```

- `PlacePrefabArchetype`(Prefab 모듈 — 편입 옵션이 World 쪽이라 Prefab이 연다): 편집 World(`WorldKind::Editor`)에 `SpawnPrefabArchetype`과 같은 길로 펼치되 다음이 다르다. 목록 `ActorAdoptList::Placed`(영속 actors — 저장되는 편집 대상), Transform·부착·owner 없음, **Entity ID = 저장 값 `entityGuid`**(= Actor NodeGuid — 편집 World의 프리팹 열기는 원형 하나만 담으므로 겹치지 않고, 저장이 entityGuid를 NodeGuid로 다시 쓴다 — 11.4절), 원형 안 `SoftEntityId`를 다시 매기지 않는다(이미 NodeGuid = entityGuid라 그대로 맞다), `skippedFlags` 0(열기는 복제가 아니라 로드다 — 복제 제외 필드도 저장 값을 되살려 다시 저장해도 잃지 않는다), `keepUnresolvedEventBindings` 켬(함수를 못 찾은 이벤트 바인딩을 남겨 다시 저장해도 잃지 않는다 — ObjectGraph ED24, 레벨·프리팹 편집기 열기와 같다), 결과 instanceGuid는 비었다. 편집 World 하나에 프리팹 하나를 연다는 전제다(Entity ID가 원형 NodeGuid라 같은 원형이나 NodeGuid를 복사한 원형을 함께 열 수 없다 — 둘째는 `AlreadyExists`). 생성 출처는 `PrefabNode`(12.3절). 장부는 편집기 형태 `PrefabWorld`의 원형 항목이다(lease 빈 칸). 편집 World는 게임 hook을 부르지 않는다(`AdoptActors`의 편집 World 모드 — 3.13절). 오류: 원형 없음·nodes 길이 다름 InvalidArgument, 편집 World가 아니거나 `PrefabWorld` 구성이 Editor가 아님 Unsupported(해석 전 — Cooked 해석은 EditorOnly 필드를 빼서 다시 저장하면 잃는다), 같은 Entity ID가 이미 World에 있음 AlreadyExists, 그 밖은 `SpawnPrefabArchetype`과 같다. 한계: 저장 스키마가 지금보다 새 원형은 해석이 읽기 전용을 거부하므로 열 수 없다(레벨 편집 열기의 읽기 전용 열기와 다르다 — 필요해지면 해석 없는 열기 길을 따로 정한다).
- `OpenPrefabForEditing`(PrefabEditor): `out`을 비우고 `PlacePrefabArchetype`(nodes = 원형 노드 수)으로 연 뒤, 선언 subobject가 아니고 root가 아닌 노드(`PrefabNodeKind::Object`이고 원형 root가 아님 — World 본문에서 root ⇔ Actor라 저장이 NodeGuid를 묻는 노드와 같다)의 handle → 원형 `NodeInfo()[i].node`를 대응표에 넣고 Actor handle(원형 root 순서)과 AssetId를 기억한다. 대응표·Actor 목록 용량은 펼치기 전에 확보한다(편입 뒤 실패 경로가 없다). 실패하면 `out`은 빈 채고 World에 남는 것이 없다. `Actors()`는 열 때 값으로 고정된다(PF3d 한계 — 편집 중 Actor를 더하거나 지웠으면 저장할 때 Level 영속 actors에서 roots를 다시 모은다).
- `PrefabEditSession`: 노드 대응표(handle → NodeGuid — Actor·선언 subobject는 넣지 않는다: Actor는 entityGuid, 선언 subobject는 소유 노드에서 파생되므로 저장이 묻지 않는다). 대응표에 없는 노드(편집 중 더한 Component)는 처음 물을 때 무작위 NodeGuid를 발급해 기억한다(결정적 — 같은 노드에 같은 값, 11.4절 콜백 계약). `Forget(handle)`은 지운 노드를 뺀다(필수는 아니다 — handle은 재사용될 때 generation이 다르다). undo할 수 있는 삭제에서는 부르지 않는다(구조 복원이 같은 handle로 되살리므로 지우면 undo 뒤 새 NodeGuid가 붙는다). 세션은 World·PrefabWorld와 수명이 묶이지 않는다(handle만 쥔다 — 닫기는 호출자가 Actor를 파괴하고 세션을 버린다).

### 12.8 오류·진단

| 경우 | ErrorCode | 진단 |
|---|---|---|
| `tracked = true` | Unsupported | 없음(PF5 전 — `PrefabNodeLookupUntracked`는 3.11절대로 추적하지 않는 인스턴스의 노드 조회 몫이다) |
| `overrides` null 아님 | Unsupported | 없음(PF4 전) |
| 구움 shear | Unsupported | `PrefabTransformShear`(편입의 세부 원인 `ActorAdoptFailure::BakeNotRepresentable`로만 — 같은 `Unsupported`인 EditorOnly Component 거부 등은 진단 없음) |
| 같은 instanceGuid 두 번 | AlreadyExists | 없음 |
| 원형 조회 실패 | 그 오류 | 그 진단(11.5절) |
| 본문 해석·Commit 실패 | 그 오류 | `CorruptPackage`(본문 손상)·없음 |
| 구간 hook 실패 | InvalidArgument | 없음(hook 로그) |
| 대표 에셋이 PrefabAsset 아님 | TypeMismatch | 없음 |
| lease 회수·다른 AssetManager | StaleHandle | 없음 |
| Game 스레드 밖 | WrongThread | 없음 |
| 원형 구성 ≠ PrefabWorld 구성 | InvalidArgument | 없음 |
| World 종료 이후(바깥 생성 허가) | ShuttingDown | 없음 |
| Commit 뒤 이벤트 바인딩 실패 | 그 오류 | 없음(만든 객체는 파괴 요청) |
| lease 사본·장부 할당 실패 | 그 오류(OutOfMemory 등) | 없음 |

- 새 진단 코드는 `AssetDiagnosticCode`에 `PrefabTransformShear`를 더한다(이름은 3.11절 그대로 — `PrefabNodeLookupUntracked`는 PF5).
- 로그는 영어다. spawn 실패는 오류를 돌려주는 API라 호출자가 판단하지만, 오류 코드만으로 원인을 찾기 어려운 실패(같은 instanceGuid 두 번, 원형 구성 ≠ `PrefabWorld` 구성, 구움 shear)는 Error 로그를 하나 남긴다(조용한 실패 금지). 장부 계약 위반(센 것보다 많이 내림·세지 않는 칸 통지)은 Error 로그, 장부 묶기 해제 실패와 spawn 중(hook 안 포함) `PrefabWorld` 소멸은 Fatal이다.

### 12.9 단계·시험

| 단계 | 내용 | 시험 |
|---|---|---|
| PF3a | Level `spawnedActors`, `ActorRecord::spawnedList`·장부 칸, `AdoptActors`·`ActorAdoptGroup`·구간 hook·구움·외부 부착, `PrepareActorCluster`, 장부 묶기·통지, `FinishSpawning` 두 단계, `DestroyLevel`·`ReleaseLevel`·`LevelMembershipMap`·`AdoptLevel` 검사 | `World_AdoptActorsIntoSpawnedList`(목록·위치·떼기·저장 값 entityGuid·`MakeEntityRef` 왕복), `World_AdoptActorsCrossGroupAttachRejected`, `World_LevelMembershipClassifiesExpandedPrefab`, `World_ActorLedgerUnbindClearsEntries`, `World_AdoptActorsGroupAwakeFailureDestroysGroup`, `World_AdoptActorsInsideHook`, `World_AdoptActorsRejectsWithoutChange`(Entity ID 겹침·0, 장부 미묶음, 잘못된 부모·owner, shear, Static 부모 규칙), `World_AdoptActorsBakesTransformAndAttaches`, `World_AdoptActorsJoinsLevelCluster`, `World_ActorLedgerReleasedOnRecordRemoval`(Spawn 실패·구간 실패·Shutdown 포함), `World_DestroyLevelDestroysSpawnedActors`, `World_AdoptActorsPlacedOnlyInEditor` |
| PF3b | `skippedFlags`·`judged`(원형의 판정 사본 `Judged()`), CommitWorldBody 나누기, `ObjectOrigin::PrefabNode`·`SetCreationOrigin`, `World::DiscardUnadopted` | `WorldBody_StagesSeveralBodiesInOneCommit`, `WorldBody_JudgedSkipsTableCheck`, `WorldBody_SkippedFlagsKeepConstructorValues`, `ConstructionContext_CreationOriginMarksCreatedObjects` |
| PF3c | `PrefabWorld`·`PrefabUsage`, `SpawnPrefab`·`SpawnPrefabBatch`·`SpawnPrefabArchetype`, `DerivePrefabEntityId`, 진단 둘 | 5.3절 PF3 목록(아래 대응) |
| PF3d | `OpenPrefabForEditing`·`PrefabEditSession` | `PrefabEditSession_OpenSaveRoundTripKeepsNodeGuids`(열고 Component 하나 더해 저장 — Actor·Component NodeGuid 유지, 새 Component만 새 NodeGuid, 다시 열면 같은 대응), `PrefabEditSession_NoGameHooks`(두 번 열기 `AlreadyExists`·게임 World `Unsupported` 포함), `PrefabEditSession_KeepsDuplicateTransientValues`(열기는 로드 — `PrefabEditor/Tests/PrefabEditingTests.cpp`) |
| PF3e | 벤치(3.9절 비용 목표) | `PrefabBench`(Programs — 노드 16개 1만 회, 노드 4096개 1회, 같은 수 직접 SpawnActor·AddComponent 대조, 1M 객체 누적 뒤 증분 GC 한 cycle 표식 시간, 살아 있는 할당 byte/Actor). 결과는 12.9.1절 |
| PF3f(후속) | 원형당 Validate 한 번(12.9.1절) | PF3 완료 조건 아님 — 순서는 PF8 뒤 또는 성능 요청 때 |

5.3절 PF3 시험 대응(PF3c — lease 없는 길 `Engine/Source/Runtime/Prefab/Tests/PrefabSpawnTests.cpp`, lease 길 `Engine/Source/Developer/PrefabEditor/Tests/PrefabSpawnLeaseTests.cpp`. 프리팹 쿠킹은 PF8 전까지 `Unsupported`라 lease 길 시험은 PrefabAsset 쿠킹 패키지를 직접 쓴다 — `LoaderNode.cookedPackage`, 편집기 구성):

- `SpawnPrefab_GraphMatchesArchetype`(노드 수·생성 출처·Outer·선언 subobject·내부 참조 — 5.3절 `SpawnPrefab_InternalReferencesPointToNewObjects`를 합쳤다), `SpawnPrefab_TwoInstancesShareNoObjects`(`SpawnPrefab_TwiceHasNoNameConflict`를 합쳤다 — 같은 Level에 두 번), `SpawnPrefab_ExpandedActorsInTransientList`(`actors` 아님), `SpawnPrefab_BakedRootTransformChildTimesParent`, `SpawnPrefab_ShearFailsWithoutLeftovers`(장부 항목·Level 목록·World 장부·노드 대응표가 비어 있음 — 5.3절 밖 `SpawnPrefab_FailureLeavesNoClusterMembers`를 대신한다: 편입 전 정리 `DiscardUnadopted`가 만든 객체를 회수함은 `World_DiscardUnadoptedReleasesSubtree`가 본다), `SpawnPrefab_EditorOnlyRejectionIsNotShear`(같은 `Unsupported`인 EditorOnly 거부는 shear 진단 아님), `SpawnPrefab_AttachParentComposition`, `SpawnPrefab_AwakeFailureDestroysWholeBatch`, `SpawnPrefab_LeaseReleasedWhenLastActorDies`(`SpawnPrefab_CacheHoldsNoLeaseAndDropsOnDiscard`를 합쳤다 — 호출자 lease를 놓아도 장부 lease가 상주를 붙잡고, 마지막 Actor가 사라진 뒤 Pump가 Discard하며 통지가 캐시 항목을 버림), `SpawnPrefab_UntrackedLeavesNoInstanceRecord`(장부 항목 하나·Actor 칸만), `SpawnPrefab_JoinsLevelCluster`, `SpawnPrefabBatch_HookInvalidatesLaterChunk`(5.3절 `SpawnPrefabBatch_OneCommitPerBatch`를 합쳤다 — 노드 4096개 원형 17개가 묶음 둘(16+1)로 나뉨을 첫 깨우기의 장부 계수로 확인하고, 첫 묶음 마지막 hook이 owner를 파괴하면 앞 묶음 결과 16개를 둔 채 실패).
- 5.3절에 없던 것: `SpawnPrefab_DuplicateTransientFieldsKeepConstructorValues`(3.3절 7항), `SpawnPrefab_DerivedEntityIdsAreDeterministic`(결정적 값·저장 값 entityGuid, 같은 World 두 번 `AlreadyExists`, 빈 instanceGuid 발급), `SpawnPrefab_InternalSoftEntityIdResolves`(`MakeEntityRef` 왕복을 합쳤다), `SpawnPrefab_NestedSameArchetypeFailureKeepsLedger`, `SpawnPrefab_ConfigurationMismatchRejected`, `SpawnPrefab_RejectsTrackedAndOverrides`(무효 Transform·빈 원형·nodes 길이·편집기 형태 lease spawn·두 번째 `PrefabWorld::Create` 포함), `SpawnPrefab_InsideHook`, `PrefabWorld_DestroyedBeforeActorsReleasesLedger`(lease 없는 길 — 뒤 레코드 제거에 통지 없음), `PrefabWorld_DestroyedBeforeActorsReleasesLeases`(lease 길 — 단위 Discard), `PrefabWorld_DestroyedAfterWorldShutdown`(WorldSubsystem 소유 순서 — 5.3절 밖 `PrefabWorld_OwnedBySubsystemShutsDown`을 대신한다: Subsystem은 Deinitialize에서 없애므로 같은 순서다), `SpawnPrefab_NonPrefabLeaseTypeMismatch`, `SpawnPrefabBatch_SpawnsEachInstance`, `SpawnPrefabBatch_HookFailureEmptiesThatInstance`, `SpawnPrefab_FillsLeaseOfArchetypeEntry`(lease 없는 spawn이 만든 항목에 lease 사본을 채움).
- 시험 대상 `PrefabHookActor`(WorldTestFixtures): 건 hook을 OnAwake마다 먼저 부르고 `failAwake`면 실패한다(hook 안 spawn·인스턴스 하나만 실패).
- `SpawnPrefab_CrossGraphStrongAndWeakReferences`는 그래프 사이 참조(PF6)라 PF6으로 옮긴다(PF3 원형은 부분 그래프 하나다).

#### 12.9.1 PF3e 측정 결과

`PrefabBench`(Development, Windows x64, 한 스레드, 2026-12-08). 원형은 엔진 `Actor` 하나 + `SceneComponent`(노드 수 − 1)이고 direct는 같은 그래프를 `SpawnActor<Actor>` + `AddComponent<SceneComponent>`로 만든다(원형을 direct 결과에서 인코딩한다). prefab은 단건 `SpawnPrefabArchetype`(lease 없는 편집기 형태 `PrefabWorld`·Editor 구성 — 원형 해석은 측정 밖)이다. 경우마다 3회 돌리며 길 순서를 번갈았고(앞 길이 데운 heap의 이득을 나눈다) 시간은 중앙값이다. 다른 빌드가 돌던 기계라 회마다 한 값이 튀기도 했다(노드 16 × 1만 회 prefab 63.6·64.3·83.4 µs).

| 경우 | direct | prefab | prefab/direct |
|---|---|---|---|
| 노드 16 × 1만 회 | 42.2 µs/인스턴스 | 64.3 µs | 1.52 |
| 노드 16 × 62,500회(1M 객체) | 48.6 µs | 71.8 µs | 1.48 |
| 노드 4096 × 1회 | 870 ms | 15.9 ms | 0.02 |

- **잰 경로**: 편집기 형태·Editor 구성(EditorOnly 필드도 해석한다)이다. 출시 경로(Cooked 구성의 lease `SpawnPrefab`·`SpawnPrefabBatch`)는 재지 않았다 — Cooked는 EditorOnly 필드를 읽지 않고 묶음은 Commit을 묶으므로 이 값보다 크지 않을 것으로 본다(측정 아님).
- **GC**(1M 객체 누적 뒤 증분 cycle 하나, 기본 예산 — slice 2): 표식 중앙값 direct 0.8 µs·prefab 1.0 µs, cycle 전체 약 0.11–0.15 ms, examined·marked 1,000,001(두 길 같음). 1M 객체에 이 시간이면 객체마다 trace하지 않은 것이다 — 표식이 Level 클러스터 단위라(3.9절 — spawn한 객체도 대상 Level 클러스터에 가입한다) 객체 수와 거의 무관하다. 그래서 이 측정은 객체별 표식 비용을 가려내지 못하고 두 길이 같을 수밖에 없다(클러스터 가입이 같은 경로이기 때문 — 판정은 "같은 차수"로 충분하다).
- **메모리**(노드 16, 살아 있는 할당 byte/Actor): direct 21,769, prefab 21,339 — prefab이 430 byte 적다. 원인은 재지 않았다(추정: Stage가 노드 수만큼 용량을 미리 잡아 `AddComponent`의 배열 늘림 여유가 없다). 장부: Actor 칸(`ActorRecord::ledgerEntry` u32)은 모든 Actor 레코드에 있는 고정비라 prefab spawn이 Actor당 더 쓰는 장부 byte는 0이다(벤치로 볼 수 없다). prefab 추가분은 원형마다 `Usage` 항목·색인 항목 하나뿐이다(원형 수에 비례, Actor 수와 무관).
- **prefab 구간 내역**(노드 16, 인스턴스당 µs — `SpawnChunk`에 단계 경계마다 `MonotonicNanoseconds` 누적을 둔 임시 계측, 커밋하지 않음. 경계: Entity ID 계산 끝, `Acquire` 끝, 생성 허가·context·`SetCreationOrigin` 끝, 인스턴스 고리의 `BeginWorldBody`·`ValidateWorldBody`·`StageWorldBodyObjects`·`PrepareActorCluster` 끝, `Commit` 끝, `FinishWorldBodyCommit` 고리 끝, 편입 고리 끝): Entity ID 0.4, 장부 0.03, 생성 허가·context 0.1, Begin 0.25, **Validate 28.3**, Stage 12.3, 클러스터 2.6, Commit 1.4, Finish 0.07, 편입 20.4(합 65.9 — 같은 실행의 전체 67.1). Validate(graph 1단계 — Record·값 해석과 노드 상태 작성, 노드당 약 1.8 µs)가 prefab에만 있는 비용의 대부분이다. Stage·편입(약 33 µs)은 direct의 객체 생성·편입과 같은 일이다.
- **판정**: 3.9절 목표(같은 수의 직접 생성과 같은 차수)를 충족한다. 넓은 원형 0.02는 prefab이 빨라서가 아니라 direct `AddComponent`가 O(n^2)라서다(아래 World 후속).
- **후속 PF3f — 원형당 Validate 한 번**: 원형 해석 때 graph 1단계 결과(노드 상태)를 원형에 두고 spawn은 그 상태로 2a–2d(CreateObjects·ApplyFields·CheckRequired·BindEvents)만 한다. Core `ObjectGraphStage`에 검증한 상태로 여러 번 만드는 길(검증 상태 복제 또는 2단계 반복)이 필요하다(asset·레벨 로드와 같이 쓰는 Core API라 별도 명세로 한다). 기대 효과는 prefab 인스턴스당 최대 약 40% 감소다(상태 복제·재사용 비용이 새로 생기므로 상한).
- **World 후속**(코드 읽기 추정 — 구간 계측은 하지 않았다): `AddComponent` 하나가 Actor의 기존 Component 전부에 규칙 후보 읽기·대조를 한다(`World::CheckComponentRules` — WorldComponents.cpp). Component 4096개를 하나씩 더하면 평균 2048회 대조 × 약 95 ns ≈ 회당 195 µs로 측정 870 ms와 차수가 맞는다. 묶음 편입은 PF3c에서 Actor마다 한 번으로 줄였다(12.10절 개정 4). 처방: Actor마다 규칙 있는 Component 목록(또는 수)을 두고, 더하는 Component와 기존 Component 양쪽에 다 규칙이 없으면 대조를 건너뛴다(excluded 규칙은 양방향이라 더하는 쪽만 보면 안 된다). World 몫이다.

### 12.10 개정 기록

- 개정 6(2026-12-08): PF3e 벤치 결과(12.9.1절) — 3.9절 목표 충족, 인스턴스마다 Validate의 비용(약 40%)과 후속 PF3f(원형당 Validate 한 번), 직접 `AddComponent`의 O(n) 규칙 검사(World 후속). GC 측정은 증분 cycle 하나다. 리뷰 반영: 3회 반복·길 순서 교대·중앙값, 잰 경로(편집기 형태·단건)와 묶음 미측정 명시, 장부 추가분 0, 추정과 측정 구분, 계측 경계, PF3f 상한, World 처방(양방향 규칙).
- 개정 5(2026-12-08): PF3d 구현 단위 — 편집 열기 길 `PlacePrefabArchetype`(Prefab 모듈 — Placed·Entity ID = 저장 값 entityGuid·다시 매기기 없음·`skippedFlags` 0), `PrefabEditSession` API(`Actors`·`NodeGuid`·`Guids`·`Forget`·`NodeCount`·`Clear`), `OpenPrefabForEditing`의 대응표 규칙(Object 종류이고 root가 아닌 노드 — root ⇔ Actor). 리뷰 반영: `keepUnresolvedEventBindings`, 편집 World·Editor 구성 검사를 해석 전에, 용량을 편입 전에 확보, 중립 로그 문구, `Actors()` 고정 한계, 읽기 전용 한계.
- 개정 4(2026-12-08): PF3c 구현 반영과 코드 리뷰 반영(결과 목록 용량을 편입 전에 확보해 편입 뒤 실패 경로 없앰, lease 없는 spawn이 만든 장부 항목에 뒤 lease spawn이 사본을 채움, shear 진단은 `ActorAdoptOptions::failureCause`로만, 노드 대응표는 편입 성공 뒤, spawn 중 소멸 Fatal, 로그 규칙 12.8절) — 일괄 spawn은 묶음마다 Commit 한 번·인스턴스마다 편입(부분 성공은 같은 묶음 안 뒤 인스턴스에도 적용), 시험 대응표(합친 시험·lease 길 파일·손으로 쓴 쿠킹 패키지), 묶음 편입의 Component 타입 규칙 검사를 Actor마다 한 번으로(World `CheckActorComponentRules` — Component마다 `CheckComponentRules`를 부르던 O(n^2)가 Component 4096개 Actor 편입에 인스턴스당 약 10초였다, 측정 뒤 수 ms).
- 개정 3(2026-12-07): PF3b 코드 리뷰 반영 — Stage·prepare 실패의 transaction 고정, `skippedFlags` 겹침은 Begin `InvalidArgument`, 판정 구성 대조·건너뛰기와 함께 거부, Finish 표지 순서, `DiscardUnadopted` 방어, 출처 한계와 해소 단계(PF5).
- 개정 2(2026-12-07): 명세 리뷰 반영 — 저장 값 `entityGuid` = 파생 ID와 원형 안 `SoftEntityId` 다시 매기기, 장부 계수 미리 올리기·되돌리기 무통지, 깨우기·켜기 사이 `finishing` 유지·구간 실패 정의, 장부 풀기는 hook 안·Shutdown 뒤 허용, 소비 규칙은 부분 트리 파괴 요청, 클러스터는 Actor·Component만 가입하고 실제 소속을 적음(계약 검사 없음), 목록 붙이기 시점·되돌리기·`ReleaseLevel`, 다른 구간 부착 거부, `LevelMembershipMap`의 `ExpandedPrefab`, `AdoptLevel`의 빈 `spawnedActors` 검사, 원형 판정 사본·구성 일치, 생성 출처는 `ConstructionContext::SetCreationOrigin`, 일괄 spawn 부분 성공 의미·instanceGuid 중복, `DeriveGuid` 입력 경계·BLAKE3, 오류표 보강, P3-D1 근거 정정(WorldSubsystem 소유도 된다), `tracked` 진단 없음.
- 개정 1(2026-12-07): 첫 작성. 결정 P3-D1(World 밖 `PrefabWorld`), P3-D2(`AdoptActors` — 구간 원자 hook·spawn 목록·장부 칸), owner·instigator는 인스턴스의 모든 Actor(3.3절의 "최상위 Actor"를 고친다 — prefab 인스턴스는 한 게임플레이 단위라 안쪽 Actor만 owner가 비면 피해 귀속·관련성 판정이 갈린다), `PrefabSpawnResult.actors`는 모든 Actor(노드 순서), 원형 판정 결과 재사용(`judged`), 여러 본문 한 Commit, `ObjectOrigin::PrefabNode`, `SpawnPrefab_CrossGraphStrongAndWeakReferences`는 PF6으로.
