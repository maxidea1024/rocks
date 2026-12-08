# prefab 설계 — PF5 레벨 배치 구현 명세

[목차](README.ko.md)

## 14. PF5 구현 명세

기준일 2026-12-08(개정 16 — 14.7절 PF5e3 세부: 상주 lease `AcquireResidentLease`, 원형 공급 결과 `PrefabPlacementSource`·lease spawn, Cooked 구성은 revision 비교 안 함, `GetLeasedPrefabArchetype`·`MakeResidentPrefabArchetypes`, Game World `PrefabSubsystem`, 레벨 인스턴스 둘 로드 시험. 개정 15 — 14.7절 PF5e2 리뷰 반영: sync 몫 소유(SetSync AlreadyExists·ClearSync(user)), 서비스 소멸 시 남은 sync Fatal, 기본 sync 전부 아니면 무, resolve 진단, revision 계수, 시험 보강. 개정 14 — 14.7절 PF5e2 세부(설계 교차검증 반영): Prefab 배치 서비스(spawn·sync 함께 묶음)·SpawnPrefabPlacement·추적 인스턴스 Level 목록, 항목 overrides는 spawn 때 집합 그대로, 편집기 원형 공급·sync·CapturePrefabPlacement·NodeGuid 출처 하나, 펼친 노드 weak 참조 저장 거부(PF5f 전), undo는 Settle 뒤, 레벨 인스턴스 둘 열기 시험은 PF5e3. 개정 13 — 14.7절 PF5e1 리뷰 반영: 배치 hook 안 배치 API Busy, SetLevelPlacements는 Level allocator로 복제·참조 원소 거부, 되살릴 삭제 거부는 장부 칸 있는 Actor만, LevelLoader 배치 실패 수, 빈 원소 진단 `LevelPlacementEmptyDropped`. 개정 12 — 14.7절 PF5e1 구현 반영: `GetLevelInstanceGuid`, `SetLevelPlacements` 모르는 Level StaleHandle, `baseRevision`은 ContentHash, sync hook 인자 순서, 묶음 편입 저장 값 entityGuid는 지역 값. 개정 11 — 14.7절 설계 교차검증 반영: 레벨 인스턴스 안 파생 ID·추적 열쇠, 배치 인스턴스 삭제 undo는 인스턴스 단위, 편입 뒤 spawn 오류는 편입 성공, 원소 타입별 hook 표, prefab Required 뺌, 크기 한도, 복제·Tryout은 PF5g, PF5e3 상주 lease. 개정 10 — 14.7절 PF5e 레벨 배치 기록 설계(e1–e3 나누기). 개정 9 — 14.6절 PF5d3 리뷰 반영: 원형에서 붙어 있던 root를 떼고 앵커가 없으면 기록하지 않고 진단, DropAnchor는 표지 전 항목도 지움. 개정 8 — 14.6절 PF5d3 세부(P4-D10 해제: spawn 적용·수집·되돌리기·명시 집합). 개정 7 — 14.6절 PF5d2 리뷰 반영: `SetComponentAnchors` 검사 뒤 바꾸기, 같은 부모 AttachTo는 UE처럼 아무것도 하지 않음, 파괴 대기 root 건너뜀. 개정 6 — 14.6절 PF5d2 배치 이동·PF5d1 리뷰 반영(앵커 표 삽입 순서, 한계). 개정 5 — 14.6절 PF5d 앵커(d1–d3 나누기). 개정 4 — 14.5절 PF5c 추적 인스턴스 장부. 개정 3 — 14.4절 PF5b 생성 출처 InstanceAdded·Runtime. 개정 2 — 14.3절 시험 빈틈 끝, 지운 노드를 가리키는 원형 값의 수집 판정. 개정 1 — 단계 나누기·PF5a 세부). 5.2절 PF5 행과 3.3절 10항(생성 출처)·3.6절(배치 기록·펼친 노드 참조)·3.9절(추적 인스턴스 장부)·3.10절(앵커)을 구현 단위로 내린다. 3장·4장과 다르면 이 장이 정본이다. 근거 코드는 2026-12-08 `feature/engine-runtime`(0ea9b20e0)이다. 단계마다 세부는 착수 때 이 장에 먼저 쓴다(스펙 먼저).

### 14.1 범위와 단계

- 들어가는 것: 생성 출처의 보존(되살리기)과 `InstanceAdded`·`Runtime` 표지, 추적 인스턴스 장부(`PrefabInstanceRecord`·`PrefabInstanceId`·`FindPrefabNode` — 명시 집합·override 집합 사본 보관), 앵커 행렬(최상위 root의 부모 행렬 — World), Level 배치 기록 `PrefabPlacement`과 레벨 저장·로드 spawn, 펼친 노드 참조 표 `placementNodeReferences`(D22), 복제 재발급·Tryout ID 유지, 편집 World 시험, PF4가 넘긴 시험 빈틈.
- 빠지는 것: 로드 때 전파·override 마이그레이션·제자리 갱신(PF7 — 배치의 `baseRevision`은 PF5가 쓰고 비교만 한다: 다르면 지금 원형으로 spawn하고 편집기는 dirty 진단), 중첩·variant(PF6), 쿠킹 형태(PF8 — D9 1차는 배치 기록 유지), Unpack(PF7 — Actor 영속 Entity Guid).

| 단계 | 내용 | 선행 |
|---|---|---|
| PF5a | 생성 출처 보존 — 구조 되살리기(`ObjectSlotHold`·`ReviveFrom`)가 옛 출처를 되살린다, graph 복원 경로(붙여넣기·Tryout 복제)의 출처 규칙(14.2절). PF4 시험 빈틈(14.3절) | — |
| PF5b | 출처 `InstanceAdded`·`Runtime`: 편집 중 인스턴스에 더한 노드와 게임 hook·실행 중 생성의 표지, 원형·레벨 저장이 `Runtime` 노드를 넣지 않음(`CreationOrigin_RuntimeComponentsNotSaved`), 수집이 출처로 추가 노드를 고름 | PF5a |
| PF5c | 추적 인스턴스 장부: `tracked` spawn, `PrefabInstanceRecord{instanceGuid, resolvedRevision, 앵커, override 집합 사본, 명시 집합, 노드 대응표(지연)}`, `PrefabInstanceId`(slot + generation), `FindPrefabNode`, Actor 칸의 인스턴스 번호 | PF5b |
| PF5d | 앵커 행렬: SceneComponent 부모 행렬 출처 "부모 SceneComponent 또는 앵커"(World), 배치 이동 = 앵커 갱신 + dirty, 최상위 root 배치 override 허용(P4-D10 해제 — 수집·spawn·되돌리기) | PF5c |
| PF5e | Level `PrefabPlacement{instanceGuid, prefab, baseRevision, transform, overrides}`: 레벨 저장(배치 기록 — 펼친 Actor는 `spawnedActors`라 빠진다), 레벨 로드 spawn(LevelAssets의 배치 hook — Prefab이 등록), 파생 ID 안정 | PF5d, 레벨 패키지(LP) |
| PF5f | 펼친 노드 참조 표 `placementNodeReferences`(D22) — 저장은 null + 표, 로드는 Commit 전 staged 경로 쓰기, 없으면 `PrefabPlacementReferenceOrphaned` | PF5e |
| PF5g | 복제(편집기 복사·레벨 복제)의 인스턴스 Guid 재발급과 파생 ID(배치 원소 복제 hook — 14.7절), Tryout의 ID 유지(복제 전 sync·Tryout World 배치 hook — 14.7절), 편집 World hook 없음 시험 | PF5f |

시험(5.3절 PF5 행): `PrefabPlacement_LevelSavesPlacementNotExpandedObjects`·`PrefabPlacement_LevelSaveSucceedsWithExpandedActors`·`PrefabPlacement_DerivedIdsStableAcrossSaveLoad`(PF5e), `PrefabPlacement_DuplicateReissuesInstanceAndDerivedIds`·`PrefabPlacement_PieKeepsIds`·`EditWorld_NoGameHooksRun`(PF5g), `PrefabAnchor_RootRelativeStaysByteEqual`·`PrefabAnchor_NonUniformScaleWithRotatedRoots`(PF5d), `CreationOrigin_RuntimeComponentsNotSaved`(PF5b), 그리고 아래 단계별 시험.

### 14.2 PF5a 생성 출처 보존

**문제**(12.3절 한계): 생성 출처는 Registry 슬롯 표지(`SlotCold::origin`)이고 생성 때 정해진다. 구조 되살리기(편집기 삭제의 undo — Strata 17.4절)는 같은 handle로 새 객체를 만들되 출처는 그 트랜잭션의 생성 출처(`ConstructionContext::SetCreationOrigin` — 보통 `Default`)를 받는다. 그래서 prefab 원형 노드(`PrefabNode`)를 지웠다가 되돌리면 `Default`가 된다. PF5b가 출처로 원형 노드와 인스턴스 추가 노드를 구분하므로 그 전에 고친다.

**결정**:

- **되살리기는 옛 출처를 되살린다.** 붙잡힌 슬롯(Held)은 회수 때 출처 표지를 지우지 않는다(지금도 지우지 않는다 — 이 계약을 명시한다). `CreatePending`이 되살릴 슬롯에 만들 때 출처는 그 슬롯의 옛 출처다. 예외: 호출 출처가 `ClassSubobject`(선언 subobject 생성)이거나 옛 출처가 `ClassSubobject`면 호출 출처를 쓴다 — 선언 subobject 여부는 소유 클래스 구조가 정하고 슬롯 이력이 바꾸지 않는다(옛 선언 subobject 슬롯이 일반 생성으로 되살아나는 일은 (Outer, 이름) 열쇠가 같아야 해 클래스 구조가 바뀐 경우뿐이다). 되살린 생성이 Rollback되면 슬롯은 다시 붙잡히고 출처 표지는 되살린 값(= 옛 출처)이라 다음 되살리기도 같다. 일반 생성(빈 슬롯)은 지금처럼 호출 출처다.
- 출처를 hold 항목(`ObjectSlotHold::Entry`)에 따로 복사하지 않는다 — 슬롯 표지가 정본이고 붙잡힌 동안 그 슬롯을 다른 객체가 쓰지 않는다(놓으면 generation이 올라 빈 목록으로 간다).
- **graph 복원 경로**: graph v2 형식에는 출처를 넣지 않는다.
  - 붙여넣기·복제(편집기 복사, 에셋 복제)는 새 객체를 만든다 — 출처는 그 트랜잭션의 생성 출처(`Default`)다. 복사본은 원형 노드가 아니다(인스턴스 안에 붙여넣은 노드를 `InstanceAdded`로 표시하는 것은 PF5b가 붙여넣기 대상으로 정한다).
  - 스냅샷 복원(undo의 구조 되살리기)은 위 되살리기 규칙으로 옛 출처를 얻는다(graph 복원이 `ReviveFrom` 트랜잭션에서 돈다 — GraphStage).
  - Tryout 복제: 배치 인스턴스의 펼친 Actor는 Transient 목록(`spawnedActors`)이라 복제 graph에 들어가지 않고 Tryout World가 배치 기록에서 다시 spawn한다(PF5e·PF5g) — spawn이 `PrefabNode` 출처를 준다. 그래서 graph에 출처가 없어도 잃지 않는다.
- `ObjectOrigin.h`·`ObjectSlotHold.h`·`ConstructionContext::ReviveFrom` 주석을 이 규칙으로 고친다. 12.3절 한계 문단은 "PF5a에서 해소"로 바꾼다.

**시험**(Core ObjectSlotHoldTests): `ObjectSlotHold_ReviveRestoresCreationOrigin` — `SetCreationOrigin(PrefabNode)`로 만든 객체를 붙잡고 Discard·Collect 뒤 `Default` 트랜잭션에서 되살리면 `GetOrigin`이 `PrefabNode`, 되살린 생성을 Rollback한 뒤 다시 되살려도 `PrefabNode`, 열쇠 없는 되살리기(Outer·이름 없는 객체)도 같다, 묶음에 없는 새 생성은 트랜잭션 출처(`Default`). 선언 subobject 예외(`ClassSubobject` 유지)는 생성 경로(`CreateDeclaredSubobjects`)가 늘 `ClassSubobject`를 넘기는 코드 규칙이다 — 선언 subobject를 가진 Actor의 삭제 undo 출처 시험은 PF5b(출처로 추가 노드를 고를 때)에 둔다(지금 빈틈).

### 14.3 PF4 시험 빈틈(PF5a와 함께)

PF4e3·PF4f 리뷰가 넘긴 시험이다(동작은 바꾸지 않는다 — 실패하면 그 단계 규칙대로 고친다). 시험은 PrefabEditor `Tests/PrefabOverrideRoundTripTests.cpp`다(개정 2 — 끝).

- `PrefabOverride_CollectSpawnCollectThirdRoundTrip`: 수집 → spawn → 수집 → spawn → 수집이 같은 byte(추가 노드·key·값 섞임 — 두 번째 왕복이 첫 번째와 같으면 고정점).
- `PrefabOverride_AddedDeepChainRoundTrip`: 추가 Actor 아래 추가 Component·그 아래 Object 노드·그 아래 Object 노드(깊이 4) 사슬의 수집(부모 주소 = 앞 노드 주소) → spawn 왕복(Outer·값 같음, 다시 수집하면 같은 집합).
- `PrefabOverride_SoftEntityIdToRemovedAddedActor`: 추가 Actor를 가리키는 SoftEntityId 값이 있는데 그 추가 Actor를 지운 뒤 수집 — 값은 원형 노드가 아니므로 표에 없고 기록 규칙(13.7.2절 SoftEntityId 표)대로 나온다 — 지운 추가 Actor의 entityGuid가 그대로 기록되고(원형 밖 Entity 값과 같다) 다시 spawn해도 바뀌지 않는다. 있을 때는 NodeGuid로 기록한다.
- 지운 원형 노드를 가리키는 원형 값의 수집 판정(PF4f 리뷰 4 — 동작을 바꾼다): 수집은 원형 값의 참조 번호·NodeGuid가 지운 노드를 가리키고 인스턴스 값이 null·빈 값이면 같다고 본다(되돌리기·spawn이 쓰는 값). `Collector::RemovedTargetCleared` — 단위 바이트가 다르고 wire가 같을 때만 본다: 단위 끝 필드(struct 멤버 단계는 그 struct 타입 표)가 단일 참조(강한·weak)이고 원형 번호가 지운 노드·인스턴스 번호 0, 또는 단위 끝이 `SoftEntityId::entity`이고 원형 값이 지운 Actor 노드의 NodeGuid·인스턴스 값이 빈 Guid. 참조 원소 컨테이너는 보지 않는다(되돌리기도 다루지 않는다 — PF4 한계). 명시 단위는 같아도 기록한다. 지운 노드를 아직 가리키는 인스턴스 참조(같은 프레임 파괴 요청)는 인코딩이 0으로 쓰고 `PrefabReferenceToRemovedNode`를 남기며 값은 같다. 시험 `PrefabOverride_RemovedTargetEqualsNull`(null로 바꿈·아직 가리킴·빈 SoftEntityId는 기록 안 함, 다른 살아 있는 노드·임의 Entity는 기록), `PrefabOverride_RevertReferenceToRemovedNodeIsNull`의 뒤 수집 기대 0(삭제만 남음). 참조 번호 읽기는 `PrefabNodeJudge.h` `ReadReferenceNumber`로 되돌리기와 공유한다.

### 14.4 PF5b 생성 출처 InstanceAdded·Runtime

**문제**: 3.3절 10항은 출처 넷(`ClassSubobject`·`PrefabNode`·`InstanceAdded`·`Runtime`)과 "원형 본문·레벨 저장은 Runtime 출처를 넣지 않는다"를 정했지만 지금 출처는 셋이고 저장 제외는 전부 타입 기준이다(GraphSave `WriteUnsaveable`·저장 집합 검사, PackageWriter export 집합, LevelSaveChecks `AddSubtree`, PrefabBody `CheckSaveable`, 수집 `excluded_`). 그래서 게임 hook·실행 중 코드가 `AddComponent`로 더한 component가 저장되고, 수집은 다른 인스턴스의 원형 노드를 추가 노드로 잘못 모을 수 있다.

**결정**:

- **출처 값**: `ObjectOrigin`에 `InstanceAdded`(인스턴스 override의 추가 노드로 만든 객체)와 `Runtime`(게임 실행 중 `SpawnActor`·`AddComponent`로 만든 객체)을 더한다. `ConstructionContext::SetCreationOrigin`은 `ClassSubobject`만 거부한다(선언 subobject는 생성 경로가 정한다). 되살리기 규칙(14.2절)은 그대로다.
- **Runtime 표지(World)**: `World::SpawnActor`·`AddComponent`의 트랜잭션은 게임 hook을 부르는 World(`RunsGameplayHooks` — 편집 World는 아니다)에서 게임 실행 중일 때 `SetCreationOrigin(Runtime)`을 부른다. 게임 실행 중 = hook 안(`hookDepth_ != 0`)이거나 Tick 안(`inTick_`)이거나 상태가 `Playing`·`EndingPlay`다(`World::CreatesRuntimeObjects`). 그 밖(Initialized 상태의 바깥 코드 — 시험·도구가 레벨을 짜는 경로)은 `Default`다. Runtime Actor는 Level의 영속 목록 `actors`가 아니라 실행 중 생성 목록 `spawnedActors`(Transient — 3.3절 9항·D15, 펼친 prefab Actor와 같은 목록, ActorRecord `spawnedList`)에 넣는다 — `actors`는 Required 목록이라 저장 불가 원소를 null로 쓸 수 없다. 선언 subobject는 `ClassSubobject`, 레벨 로드·prefab spawn(바깥 생성 허가)은 각자 출처(`Default`·`PrefabNode`)다 — 실행 중 prefab spawn의 저장 여부는 배치 기록(PF5e)이 정한다. 편집 World는 hook을 부르지 않으므로 Runtime이 생기지 않는 것이 정상이다(3.13절 — 이 표지는 방어선).
- **저장 제외(Core 공용 판정)**: `IsUnsaveableObject(registry, access, object, type, mask)`(ObjectSerialization `ObjectGraph.h`) = 클래스가 저장 불가(`IsUnsaveableType`)이거나 출처가 `Runtime`. 부분 트리 규칙은 지금과 같다(Outer 사슬에 저장 불가 객체가 있으면 뺀다). 쓰는 곳:
  - GraphSave: Exclude 저장 집합 검사(집합에 있으면 InvalidArgument)와 `WriteUnsaveable`(대상·Outer 사슬). 대상이 Runtime 출처로 빠지면 ExternalReference 진단 value 6(Runtime 출처)이다(클래스 이유가 있으면 그 값 3·4·5가 앞선다).
  - PackageWriter export 집합, LevelSaveChecks `AddSubtree`(소속 노드에서 Runtime 객체와 그 아래를 뺀다), PrefabBody `CheckSaveable`(원형 본문 — Runtime 노드는 `PrefabUnsaveableNode`, 3.11절 표 그대로).
  - 레벨 저장: Runtime Actor는 `spawnedActors`라 본문에 들지 않고 그 아래 component도 함께 빠진다. 저장되는 객체가 Runtime 객체를 가리키는 참조는 null + 진단 6이다.
  - **한계(소유 목록)**: 배치 Actor(`actors`)에 게임 실행 중 더한 Runtime component는 Actor의 Required 소유 목록 `components`에 들어 있어 레벨 본문 인코딩이 그 원소를 null로 쓰다 Required 규칙으로 InvalidArgument다 — 저장 불가 클래스(Transient) component와 같은 기존 빈틈이다. 레벨 저장은 편집 World에서만 하고 편집 World에는 Runtime이 생기지 않으므로 실사용 경로는 없다. 고치려면 graph 저장이 소유 목록(`subobjectListField`)의 저장 불가 원소를 null 대신 생략해야 한다(codec이 원소 수를 먼저 쓰므로 세기 단계 필요 — LevelStrip의 쿠킹 EditorOnly 제거와 같은 결과). 이 생략은 Transient 클래스 component와 함께 후속으로 둔다(LevelPackage·ObjectSerialization 개정 요청 대상).
  - Keep 정책(스냅샷·undo·Tryout 복제)은 Runtime 객체도 보존한다(클래스 기준과 같다).
  - **한계(표지 경로)**: Runtime 표지는 `World::SpawnActor`·`AddComponent`만 붙인다. 게임 실행 중 코드(Sparks·모듈)가 Registry·`ConstructionContext`로 직접 만든 일반 Object가 배치 Actor 아래에 생기면 `Default`라 저장 대상이다 — 그런 생성 경로가 생기면 그 경로가 `World::CreatesRuntimeObjects`로 출처를 정한다. 판정은 게시된 객체만 받는다(출처는 published 조회 — 저장 경로는 게시된 객체만 넘긴다).
  - 비용: Exclude 저장은 노드마다·참조 대상 Outer 사슬 단계마다 `GetOrigin` 잠금 하나가 는다(1M 객체 레벨 저장 측정은 BT 측정 때 함께 본다).
- **InstanceAdded 표지(spawn)**: override 적용의 추가 노드 생성(`OverrideApply::CreateAdded`)은 그 동안 트랜잭션 출처를 `InstanceAdded`로 바꾸고 끝나면(성공·실패 모두) 앞 값(`PrefabNode`)으로 되돌린다 — 같은 트랜잭션의 다음 인스턴스 Stage가 `PrefabNode`를 받는다. 추가 노드의 선언 subobject는 `ClassSubobject`다. 편집기에서 인스턴스에 더한 노드(편집 World `AddComponent`·붙여넣기)는 지금 `Default`이고 수집은 `Default`·`InstanceAdded`를 똑같이 추가 노드로 본다 — 인스턴스 Actor 판정이 필요한 `InstanceAdded` 표시는 장부(PF5c — Actor 칸의 인스턴스 번호) 뒤에 편집기 경로에 붙인다.
- **수집이 출처로 고름**(`CollectPrefabOverrides` 2단계·추가 루트·대응 항목):
  - `Runtime` 출처 객체와 그 부분 트리는 저장 불가 클래스와 같이 뺀다(`excluded_`).
  - 이 인스턴스의 노드 표(원형 노드·추가 노드 대응)에 없는 `PrefabNode` 출처 객체가 원형 노드·추가 노드 아래에 있거나 추가 루트·대응 항목(`input.added`)으로 오면 InvalidArgument(로그 — 다른 인스턴스의 노드를 옮겨 붙인 호출 오류, 기록하면 두 인스턴스가 한 노드를 나눈다).
  - `Default`·`InstanceAdded`는 지금처럼 추가 노드다.
- `ObjectOrigin.h`·`ConstructionContext::SetCreationOrigin` 주석, 3.3절 10항의 "1차는 ClassSubobject·Runtime만"(PF1 기록)은 그대로 두고 이 절이 정본이다. `ObjectGraph.h` Exclude 설명에 value 6을 더한다.

**시험**:

- LevelAssets(`Tests/LevelCreationOriginTests.cpp`): `CreationOrigin_RuntimeComponentsNotSaved` — Game World의 hook(`OnAwake`) 안 `AddComponent`·`SpawnActor`와 BeginPlay 뒤 `SpawnActor`·`AddComponent`가 `Runtime`, Initialized 상태 바깥 `SpawnActor`·`AddComponent`는 `Default`, Runtime Actor는 `spawnedActors`, 레벨 본문(`EncodeLevelBody` → 다시 읽기)에 Runtime Actor·component가 없고 그것을 가리키는 참조는 null. `CreationOrigin_EditorWorldNeverRuntime` — 편집 World는 hook을 부르지 않고 `AddComponent`는 `Default`, BeginPlay 거부.
- Core(ObjectSerialization `ClassFlagGraph_RuntimeOriginExcluded`): Exclude 저장 집합에 Runtime 객체가 있으면 InvalidArgument, Runtime 대상 참조·Runtime Outer 아래 대상 참조는 null + value 6, Keep은 노드로 보존, `SetCreationOrigin(ClassSubobject)` InvalidArgument. `DefaultSubobject_ReviveKeepsOrigins`(ObjectRuntime — `PrefabNode` 소유 객체와 선언 subobject를 붙잡아 되살리면 소유는 `PrefabNode`, subobject는 `ClassSubobject` — 14.2절 빈틈).
- Prefab: spawn의 추가 노드는 `InstanceAdded`, 추가 노드의 선언 subobject는 `ClassSubobject`, 원형 노드는 `PrefabNode`(`PrefabOverride_AddAndRemoveNodes`), 같은 묶음의 다음 인스턴스 원형 노드도 `PrefabNode`(`PrefabOverride_BatchChunksCountAddedNodes`). `EncodePrefabBody`는 Runtime 노드(Component Inner·Actor root)를 `PrefabUnsaveableNode`로 거부(`PrefabAsset_RejectsRuntimeOriginNodes`).
- PrefabEditor(`PrefabOverride_CollectChoosesByOrigin`): 수집은 인스턴스 Actor 아래 Runtime component와 Runtime 추가 루트를 기록하지 않고, 다른 인스턴스의 원형 노드를 추가 루트로 주거나 인스턴스 노드 아래에 PrefabNode 출처 객체가 있으면 InvalidArgument.

### 14.5 PF5c 추적 인스턴스 장부

**문제**: 3.9절 장부는 원형별 항목(`PrefabUsage`)과 Actor 칸 하나(그 번호)뿐이다. 편집기·레벨 배치(PF5e)는 인스턴스 단위로 "이 Actor가 어느 인스턴스인가", "인스턴스의 노드 g는 어느 객체인가", "그 인스턴스의 override 집합·원점은 무엇인가"를 물어야 한다. 지금 `tracked = true`는 Unsupported다.

**결정**:

- **World 칸 둘째**: Actor 외부 장부 칸을 둘로 넓힌다 — `ActorAdoptGroup::ledgerInstance`·ActorRecord `ledgerInstance`(불투명 u32, 0 = 없음). 통지 `ActorLedgerRelease(ObjectHandle actor, uint32 entry, uint32 instance, void* user)`는 레코드를 지울 때 두 값을 함께 넘긴다(entry가 0이 아닐 때만 부른다 — instance만 있는 Actor는 없다). 조회 `World::GetActorLedgerInstance(actor)`, `UnbindActorLedger`는 두 칸 모두 0으로. Actor 레코드가 4 byte 는다(3.9절 표 "추적이면 인스턴스 번호 u32" — 모든 Actor 고정비).
- **`PrefabInstanceId{uint32 slot; uint32 generation}`**(Prefab `PrefabInstance.h`): slot = 인스턴스 표 자리 + 1(0 = 없음 — `IsValid`), generation은 자리를 다시 쓸 때마다 오른다(낡은 id는 찾지 못한다). Actor 칸 `ledgerInstance` = slot.
- **`PrefabInstanceRecord`**(읽기 전용 — `PrefabWorld::FindInstance`): `instanceGuid`, `asset`, `resolvedRevision`, `archetype`(`SharedPtr<const PrefabArchetype>` — 노드 표 조회, 원형은 불변이고 캐시와 공유), `level`, `transform`·`attachParent`(인스턴스 원점 — 앵커 행렬은 PF5d), `overrides`(spawn에 준 집합의 사본 — 없으면 빈 집합, `CopyPrefabOverrideSet`), `nodes`(원형 노드 순서 handle — 지운 노드·그 자손·만들지 않은 노드는 null), `added`(추가 노드 대응 `PrefabSpawnedNode` — set.added 순서), `actors`(실효 루트), `liveActors`.
  - **노드 대응표는 spawn 때 담는다**(3.9절의 지연 생성과 다르다): spawn은 이미 실효 노드 목록을 갖고 있고, 지연 재구성은 소유 목록을 따라 노드를 맞추는 규칙을 graph와 따로 두어야 한다. 추적 인스턴스는 편집기·배치뿐이라 노드당 8 byte가 감당된다. 추적하지 않는 spawn은 여전히 아무것도 남기지 않는다.
  - **명시 집합은 담지 않는다**(14.1절 표와 다르다): 명시 집합은 PrefabEditor 타입이고 편집 세션이 인스턴스마다 쥔다(13.8.1절) — 편집 세션이 `PrefabInstanceId`를 열쇠로 쥔다. 런타임 모듈은 편집기 타입을 모른다.
- **spawn**: `tracked`면 묶음의 그 인스턴스에 항목을 만든다. 항목 자리·사본·대응표 용량은 편입 전에 확보하고(편입 뒤 실패할 곳이 없다 — 12.5절 규칙) 편입하며 Actor 칸에 slot을 쓴다. `PrefabSpawnResult::instance`가 id다(추적하지 않으면 무효). 같은 instanceGuid의 추적 인스턴스가 살아 있으면 AlreadyExists(파생 Entity ID 충돌과 같은 규칙 — 미리 본다). 편집 열기(placed)는 추적하지 않는다(PF5e가 배치 로드와 함께 정한다). 원점: PF5c의 추적 spawn은 추적하지 않는 spawn과 같이 최상위 root에 Transform을 굽는다 — 앵커로 바꾸는 것은 PF5d다.
- **수명**: Actor 레코드 제거 통지마다 그 인스턴스 `liveActors`를 내리고 0이면 항목을 지운다(generation 올림, Guid 색인에서 뺌 — 사본·대응표 해제). 일괄 spawn에서 hook 구간이 실패한 인스턴스는 Actor가 정리되며 같은 길로 항목이 사라진다 — 레코드 제거는 파괴 정리(`FlushDestroys` — 프레임 끝 등) 때라 그때까지 항목이 남는다(그 사이 `FindInstanceByGuid`·`InstanceCount`가 본다, 결과 id는 무효). `PrefabWorld`를 없애면 남은 항목을 모두 버린다.
  - **한계(편집 undo)**: 편집 World에서 인스턴스 Actor를 지웠다 되살리면(`RestoreActor`) 레코드의 장부 두 칸이 0이라 추적·원형별 계수가 되살아나지 않는다(PF3부터의 원형별 장부와 같다) — 배치 인스턴스의 undo는 인스턴스 단위다(14.7절 — 펼친 Actor 하나의 되살릴 삭제는 World가 거부한다).
- **조회**(Game 스레드 — `PrefabWorld::InstanceCount`는 살아 있는 항목 수):
  - `PrefabWorld::FindInstance(PrefabInstanceId) const → const PrefabInstanceRecord*`(낡거나 무효면 null — 포인터는 다음 spawn·Actor 정리까지 유효).
  - `PrefabWorld::FindInstanceByGuid(const Guid&) const → PrefabInstanceId`(없으면 무효).
  - `PrefabWorld::InstanceOf(ObjectHandle actor) const → PrefabInstanceId`(추적 인스턴스의 Actor가 아니면 무효 — Actor 칸과 표 자리의 지금 generation).
  - `FindPrefabNode(const PrefabWorld&, PrefabInstanceId, const Guid& node) → Result<ObjectHandle>`: 원형 노드는 `archetype->FindNode`, 추가 노드는 `added`의 NodeGuid로 찾는다. 오류: 추적하지 않은 spawn의 id(무효) Unsupported·`PrefabNodeLookupUntracked`(로그 — 3.11절 표), 낡은 id StaleHandle, 모르는 NodeGuid·지운 노드·만들지 않은 노드 NotFound, 그 객체가 회수됐거나 파괴됨 StaleHandle·Destroyed, 파괴 대기 Actor·Component Destroyed(World 상태 — Inner 객체의 파괴 요청은 보지 않는다, 수집 `IsLive`와 같다). 항목 `level`은 실제로 들어간 Level이다(인자가 null이면 PersistentLevel).
- `CopyPrefabOverrideSet(const PrefabOverrideSet&, PrefabOverrideSet& out) → Result<void>`(Prefab `PrefabOverride.h` — 깊은 사본, out은 비우고 채운다, 할당 실패 OutOfMemory이며 out은 빈다).

**시험**:

- World(`WorldActorAdoptionTests`): 편입 구간의 `ledgerInstance`가 Actor 칸에 쓰이고 레코드 제거 통지가 (entry, instance)를 넘긴다, `UnbindActorLedger` 뒤 둘 다 0.
- Prefab(`PrefabInstanceTests` 새 파일): `PrefabInstance_TrackedRecordAndFindNode` — 추적 spawn(추가 노드·삭제 노드 override)의 id, 항목 필드(Guid·asset·revision·원점·override 사본이 원본과 같은 내용·대응표), `FindPrefabNode`(원형 노드·추가 노드·지운 노드 NotFound·모르는 Guid NotFound), `InstanceOf(Actor)`, 추적하지 않는 spawn은 항목 없음·`InstanceOf` 무효, 같은 instanceGuid 추적 spawn AlreadyExists. `PrefabInstance_RecordRemovedWithLastActor` — 마지막 Actor 정리 뒤 `FindInstance` null·`FindPrefabNode` StaleHandle, 새 추적 spawn이 자리를 다시 써도 옛 id는 낡음, 노드 하나만 파괴 요청하면 Destroyed. `PrefabInstance_HookFailureDropsRecord` — hook 구간이 실패한 추적 spawn은 항목이 사라진다. `PrefabInstance_CopyOverrideSetIsDeep` — 깊은 사본(원본을 바꿔도 사본 그대로).
- PrefabEditor(`PrefabSpawnLeaseTests` — 일괄 spawn은 lease 길): `PrefabInstance_BatchTrackedAndHookFailure` — 일괄 spawn의 추적·비추적 섞임, hook 구간이 실패한 추적 인스턴스는 결과 id 무효·항목이 사라진다.

### 14.6 PF5d 앵커

**문제**: 추적 spawn도 지금은 최상위 root `relativeTransform`에 인스턴스 Transform을 굽는다(14.5절). 구우면 byte 비교 override 판정이 늘 "다름"이 되고 shear 제약이 남는다(3.10절). 그래서 최상위 root 배치는 override 단위가 아니다(P4-D10 — spawn이 정하는 단위).

**결정**:

- **앵커는 부모 frame 앞의 TRS 하나다**: SceneComponent의 월드 행렬 = 상대 TRS 행렬 × **앵커 TRS 행렬** × 부모 frame 행렬(부모 없으면 단위). 3.10절의 앵커 행렬(인스턴스 TRS × 부모 월드)을 곱 순서 그대로 나눠 둔 것이다 — 부모가 움직이면 지금의 dirty 사슬이 그대로 전한다(앵커를 다시 계산할 일이 없다). 행렬 곱이라 비균일 scale 인스턴스 아래 회전한 최상위 root도 shear 그대로 정확하다.
  - `WorldQuaternion`(UE TRS 합성)은 부모 frame 회전 × 앵커 회전 × 상대 회전, `WorldScale3D`는 상대 scale × 앵커 scale × 부모 frame scale이다.
  - 절대 성분(`absoluteLocation`·`absoluteRotation`·`absoluteScale`)은 앵커도 무시한다(앵커는 부모 frame 몫 — 3.10절, UE와 같다). 절대 성분 분기의 "부모 있음" 조건은 "부모 또는 앵커 있음"이 된다.
  - `SetWorldLocationAndRotation`은 앵커를 포함한 부모 frame의 역으로 상대 값을 구한다.
  - 앵커는 그때의 부모 frame 앞 값이라(표지가 아직 서지 않은 항목도 `DropAnchor`가 지운다) 부착을 바꾸는 `AttachTo`(이미 같은 부모·socket이면 UE "already attached"처럼 규칙을 적용하지 않고 곧바로 성공 — 앵커도 지킨다)·부모 있는 `Detach`가 지운다(KeepWorld 상대 값은 앵커를 포함한 지금 월드 값에서 앵커 없는 새 frame으로 구한다 — 월드 값이 지켜진다). `RestoreAttachment`(undo 원상 복구)는 건드리지 않는다 — 편집 트랜잭션이 앵커를 따로 되돌린다. 부모가 파괴되어 떨어진 root(`DetachForDestroy`)는 앵커를 지킨다(UE처럼 상대 값을 지키는 것과 같다 — 월드 위치는 부모 frame만큼 바뀐다).
  - **한계**: 부모 frame을 직접 조립하는 두 경로는 앵커를 모른다 — `World::ApplySpawnTransform`(지연 spawn의 Spawn Transform — 앵커는 편입·SetComponentAnchor만 두므로 지연 spawn root에는 생기지 않는다)과 SpringArm의 상속하지 않는 축(상대 회전을 월드 회전으로 쓴다 — 앵커 있는 root SpringArm은 그 축이 앵커 회전을 잃는다). 앵커가 그 경로에 생기면 그때 반영한다. 앵커는 NATIVE라 Tryout 복제·스냅샷 되살리기(새 객체 decode)에서 사라진다 — 편집 World 추적 인스턴스의 Tryout·undo가 앵커를 다시 세우는 일은 PF5e(배치 기록 `transform`으로)다.
- **저장 위치**: World `componentAnchors_`(Component 슬롯 → Transform)와 SceneComponent `anchored_`(NATIVE bool — 월드 행렬 계산이 표를 볼지)다. 앵커를 가진 Component만 표 항목이 있다(모든 Component 고정비는 bool 하나). 저장하지 않는다(NATIVE — 저장은 배치 기록 `transform`, PF5e). Component 레코드가 지워질 때(정리·편입 되돌리기·회수) 항목도 지운다.
- **World API**(Game 스레드):
  - `SetComponentAnchor(ObjectHandle component, const Transform& anchor) → Result<void>`: 이 World 레코드의 SceneComponent에 앵커를 두거나 바꾼다. 월드 행렬 dirty·Transform 통지(상대 Transform 변경과 같은 효과). 오류: 무효 Transform·레코드 없음·SceneComponent 아님 InvalidArgument, 파괴 대기 Destroyed, Mobility 위반(이동과 같은 검사 — 시작한 게임 World의 Static·Stationary) InvalidArgument, 할당 실패 OutOfMemory(바뀌지 않음 — 새 키 삽입은 삭제 칸 정리로도 할당하므로 표를 먼저 바꾸고 객체 표지를 뒤에 세운다).
  - `SetComponentAnchors(Span<const ObjectHandle>, const Transform&) → Result<void>`: 여러 component에 같은 앵커. 먼저 모두 검사하고(레코드·파괴 대기·SceneComponent·Mobility) 표를 바꾼 뒤(새 키 삽입 실패면 앞 항목을 거꾸로 되돌림 — 덮어쓰기·지우기는 할당 없음) 표지·통지를 낸다 — 실패하면 아무것도 바뀌지 않고 통지도 없다. 통지가 부른 코드가 뒤 component의 앵커를 지웠으면 그 표지는 세우지 않는다. `SetComponentAnchor`는 원소 하나인 이 호출이다.
  - `ClearComponentAnchor(ObjectHandle) → Result<void>`(없으면 그대로 성공), `GetComponentAnchor(ObjectHandle) const → Result<Transform>`(없으면 NotFound).
- **편입**: `ActorAdoptGroup::hasTransform`을 `ActorAdoptTransform transformMode{None, Bake, Anchor}`로 바꾼다(하위호환 없음). Anchor면 최상위 root(구간 밖 부모 없음 — Bake와 같은 판정)에 굽지 않고 앵커 = `transform`을 둔다(표 항목은 목록에 붙이기 전 되돌릴 수 있는 단계에서 넣고 뒤 실패면 지운다 — 편입 뒤 실패할 곳이 없다). shear 실패가 없다. `attachParent`가 있으면 root를 붙이고 앵커는 그 부모 frame 앞이다(3.10절 "앵커 = 인스턴스 TRS × 부모 월드"와 같다). 구간 실패의 Actor 정리가 표 항목을 지운다.
- **Prefab**: 추적 spawn은 Anchor, 추적하지 않는 spawn은 Bake(D10 그대로), 편집 열기는 None이다. 항목 `transform`은 앵커 값이다.
  - `SetPrefabInstanceTransform(PrefabWorld&, PrefabInstanceId, const Transform&) → Result<void>`(배치 이동): 살아 있는 인스턴스 Actor의 앵커 있는 root component마다 앵커를 바꾸고 항목 `transform`을 갱신한다. 살아 있고 파괴 대기가 아닌 Actor의 앵커 있는 root(부착을 바꿔 앵커가 지워진 root·파괴 대기 root component는 건너뛴다)를 모아 `SetComponentAnchors` 한 번으로 바꾼다 — 실패하면 아무 root도 바뀌지 않고 통지도 없다(바꿨다 되돌리는 방식은 그 사이 통지·overlap 사건이 밖에 보여 쓰지 않는다). 오류: 무효 Transform InvalidArgument, 추적하지 않은 id Unsupported, 낡은 id StaleHandle, root의 Mobility 위반 InvalidArgument(아무것도 바뀌지 않음).
- **P4-D10 해제(PF5d3)**: 최상위 root(원형 root·추가 루트 Actor의 root)의 `relativeTransform`을 override 단위로 받는다. 최상위 root의 `attachParent`는 여전히 spawn이 정한다(10장 13절 P4-D10은 이만큼 좁아진다 — 이 절이 정본).
  - **spawn 적용(13.6절)**: 값 항목·추가 루트 Actor root component Record의 `relativeTransform`을 받는다(`SpawnOwnedUnit`·추가 루트 Record 검사에서 뺀다). 적용은 편입 전 staged 객체라 prefab 공간 값이고, 그 뒤 편입이 추적이면 앵커를 두고(값 그대로) 추적하지 않으면 구운다(바뀐 값 × 인스턴스 Transform — shear 판정도 바뀐 값 기준). `attachParent` 항목·Record는 그대로 InvalidArgument·`PrefabOverridePathInvalid`. 최상위 root 판정(값 항목 전 staged 기준 — 13.6.1절)은 바뀌지 않는다.
  - **수집(13.7.1절·13.7.2절)**: 최상위 root(원형 기준 판정 그대로)와 추가 루트 Actor root component는 인스턴스 handle에 앵커가 있을 때(`World::GetComponentAnchor` 성공)만 `relativeTransform`을 원형 값과 단위(멤버)마다 byte로 비교·기록한다(추가 루트는 Record에 넣는다). 앵커가 없으면 지금처럼 건너뛴다 — 추적하지 않은 spawn(구운 값이 인스턴스 Transform을 품는다), 부착을 바꿔 앵커가 지워진 root(값이 다른 부모 기준), 편집 중 새로 더한 추가 루트(앵커 없이 놓인 월드 값 — 편집기가 만들 때 인스턴스 앵커를 두면 기록된다, ST 몫). `attachParent`는 늘 건너뛴다. 원형에서 붙어 있던(최상위가 아닌) Actor root를 인스턴스에서 떼었고 앵커가 없으면 그 relative는 월드 값이라(다시 spawn하면 편입이 부모 없는 root로 보고 인스턴스 원점을 한 번 더 곱한다) 그 root의 `attachParent`·`relativeTransform`을 기록하지 않고 `{PrefabOverridePathInvalid, Value, PrefabOverrideBodyEntry, 그 root NodeGuid}` 진단이다(PF4의 "뗀 root는 값 항목으로 기록"을 바꾼다 — 구움 왕복도 원점을 두 번 곱했다). 편집기가 뗄 때 인스턴스 앵커(`SetComponentAnchor(root, 인스턴스 Transform)`)를 두고 relative를 prefab 공간 값으로 두면 기록·왕복한다(ST 몫 — 추가 루트와 같다). 명시 단위 `relativeTransform`은 앵커가 있으면 같아도 기록하고, 없으면 지금처럼 쓰지 못한 명시 단위 진단이다.
  - **되돌리기(13.8.2절)**: 최상위 root `relativeTransform`은 인스턴스 node에 앵커가 있으면 원형 값으로 되돌린다(앵커는 그대로 — 월드 = 원형 relative × 앵커 × 부모 frame). 앵커가 없거나 `attachParent`면 지금처럼 Unsupported·`PrefabOverridePathInvalid`.
  - **명시 집합(13.8.1절)**: 바뀌지 않는다(최상위 root 단위를 막지 않는다 — 수집이 앵커로 가른다).

**나누기**:

| 단계 | 내용 |
|---|---|
| PF5d1 | World 앵커: `componentAnchors_`·`anchored_`, 월드 행렬·회전·scale·SetWorldLocationAndRotation, `Set/Clear/GetComponentAnchor`, 레코드 제거 때 정리, 편입 `transformMode` |
| PF5d2 | Prefab: 추적 spawn Anchor, `SetPrefabInstanceTransform`, 3.10절 시험 둘 |
| PF5d3 | P4-D10 해제(spawn·수집·되돌리기·명시 집합) |

**시험**:

- PF5d1 World(`WorldComponentAnchorTests` 새 파일): 앵커만 있는 root·부모와 앵커가 함께인 root의 월드 행렬(상대 × 앵커 × 부모 frame), 자식이 따라옴(dirty 전파), `WorldQuaternion`·`WorldScale3D`, 절대 성분은 앵커 무시, `SetWorldLocationAndRotation` 왕복, Clear 뒤 원래 행렬, Static Mobility 거부, Component 파괴 뒤 표 항목 없음, 편입 Anchor(구움 없음·shear 없음·구간 실패 정리)·Bake 그대로.
- PF5d3 PrefabEditor(`PrefabAnchorOverrideTests` 새 파일): `PrefabAnchor_TopRootRelativeOverrideRoundTrip`(추적 spawn 뒤 최상위 root relative 이동 → 수집이 `relativeTransform` 멤버 값 항목 → 다른 Transform으로 추적 다시 spawn하면 relative가 같은 값·앵커는 새 Transform, 추적하지 않은 spawn은 바뀐 값을 굽는다), `PrefabAnchor_UnanchoredTopRootSkipped`(추적하지 않은 spawn·부착을 바꿔 앵커가 지워진 root는 수집하지 않고 되돌리기 Unsupported), `PrefabAnchor_TopRootRelativeRevert`(앵커 있는 root는 원형 값으로 되돌아가고 앵커는 그대로, `attachParent`는 Unsupported), `PrefabAnchor_AddedRootRelativeRoundTrip`(추가 루트 Actor root의 relative가 Record로 왕복), `PrefabOverride_TopRootAttachJudgedFromArchetype`(앵커 없이 뗀 root는 진단·기록 안 함, 앵커를 두고 뗀 root는 기록·추적 왕복). Prefab: `PrefabOverride_EntryRulesRejected`에서 최상위 root relativeTransform 사례를 받기로 옮기고 `attachParent`만 거부, `PrefabOverride_AddedRootPlacementInRecordRejected`는 Record의 `attachParent`만 거부.
- PF5d2 Prefab: `PrefabAnchor_RootRelativeStaysByteEqual`(추적 spawn 뒤 최상위 root `relativeTransform`이 원형 byte 그대로, 월드 위치는 인스턴스 Transform 반영, 이동 뒤 자손 월드 위치 갱신), `PrefabAnchor_NonUniformScaleWithRotatedRoots`(추적은 성공·월드 행렬 = 상대 × TRS 행렬, 추적하지 않으면 PrefabTransformShear), `PrefabAnchor_SetTransformErrorsAndRollback`(`SetPrefabInstanceTransform` 오류 — 둘째 root Static이면 첫 root도 되돌아감, 항목이 사라진 id StaleHandle). World: `ComponentAnchor_ParentAbsoluteAndAttachment`에 같은 부모 다시 붙이기(앵커 유지).

### 14.7 PF5e 레벨 배치 기록

**문제**: 추적 인스턴스(14.5절)는 World 안에만 있다. 펼친 Actor는 `spawnedActors`(Transient)라 레벨 저장에 들어가지 않으므로(12.2.1절) 지금은 레벨에 놓은 prefab이 저장·로드에서 사라진다. 3.6절의 배치 기록 `PrefabPlacement{instanceGuid, prefab, baseRevision, transform, overrides}`를 Level에 두고, 저장은 추적 인스턴스에서 기록을 만들고 로드는 기록에서 추적 spawn한다.

**결정**:

- **형식(Prefab)**: `ROCKS_STRUCT PrefabPlacement { Guid instanceGuid; SoftObjectRef<PrefabAsset> prefab; ContentHash baseRevision; Transform transform; PrefabOverrideSet overrides; }`(Prefab/PrefabPlacement.h — InstancedStruct 내용 규칙상 Required 멤버를 둘 수 없다). `baseRevision`은 저장 때 인스턴스 항목의 `resolvedRevision`이다(PF7 전파 전까지는 비교만 한다 — 로드 때 다르면 지금 원형으로 spawn하고 Warning `PrefabPlacementRevisionChanged` 로그, 편집기는 그 레벨을 dirty로 둔다). 배치의 `attachParent`는 1차에 없다(레벨 배치는 Level 루트 — 부착 부모가 있는 추적 인스턴스는 동기화가 거부한다, 아래).
  - `prefab`은 Required가 아니다: 지운 prefab의 배치가 레벨 저장 전체를 막지 않게(의존 분류의 Required 대상 없음은 오류다 — WorldBodyReferences) 대상 없음은 분류 경고·로드 때 배치 실패(`failedPlacements`)다(UE 5.8 Level Instance가 없는 world asset을 경고로 두는 것과 같다). 빈 `prefab`·빈 `instanceGuid`는 spawn이 그 배치를 실패로 센다.
- **저장 위치(World)**: Level의 영속 필드 `placements`(`Array<InstancedStruct<>>`, ReadOnly, `MaxElements = MaxLevelPlacements`(65536 — 3.8절 `MaxPrefabPlacementsPerLevel`과 같은 값)). World는 Prefab 타입을 모르므로 원소는 InstancedStruct다 — 원소 타입은 hook 표가 본다(아래). 순서는 원소 타입 TypeId 순, 같은 타입 안은 그 hook의 순서다(Prefab은 `instanceGuid` byte 순 — 같은 상태면 같은 저장 byte).
  - **의존**: `prefab`은 본문 Soft 값이라 본문 Soft 쓰임 → Hard 의존(`assetReferences` — LevelPackage 2.4절 1행)이 되어 레벨보다 먼저 상주한다(Soft 수집은 값 쓰기 공통 경로라 InstancedStruct 안에서도 불린다 — FieldValueWire `EncodeStructRecord`; 레벨 규칙의 `softRepresentatives`는 LevelAsset뿐이다).
  - **원소 타입 등록**: InstancedStruct 디코드의 기본은 모르는 타입 거부(`UnknownStructTypePolicy::Reject`)라, 배치가 든 레벨을 읽는 실행은 원소 타입 모듈(Prefab)을 등록해야 한다(아니면 레벨 로드 전체가 NotFound다 — 조용히 배치를 버리지 않는다).
  - **크기**: 배치 기록 전체가 Level 레코드 하나라 레벨 값 한도 `MaxLevelValueBytes`(64MB — LevelBody)를 함께 쓴다. override 없는 배치 하나는 약 100byte(Guid 16·AssetId 16·revision·Transform 80과 레코드 머리)라 65536 배치는 약 7MB로 들어가고, 한도는 override payload(항목마다 최대 1MB)가 큰 레벨에서 먼저 닿는다 — 넘으면 레벨 저장이 기존 크기 검사의 CapacityExceeded로 실패한다(쪼개기는 PF8 쿠킹·World Partition 때).
  - **한계**: override payload 안의 Soft 값·`SoftEntityId`는 byte라 의존 수집·Entity 다시 매기기(LP7)에 보이지 않는다 — PF7(마이그레이션)·PF8(쿠킹)이 payload를 풀어 다룬다. 그 전까지 배치 override로 바꾼 Soft 값의 대상은 의존 표에 없을 수 있다(로드 뒤 요청으로 읽힌다 — LevelLoader의 바깥 Soft 경고).
- **레벨 인스턴스 안 ID(World)**: 레벨 인스턴스로 편입한 Level(`LevelAdoptOptions::levelInstanceGuid` — 같은 패키지를 여러 번 편입)에서도 배치가 부딪치지 않게, 펼친 Actor의 ID는 본문 Actor와 같은 두 층이다(UE 5.8 `FLevelInstanceID`가 조상 Level Instance Guid로 ID를 만드는 것과 같다).
  - 레벨 지역 값: `DerivePrefabEntityId(instanceGuid, NodeGuid)`(펼친 Actor의 `entityGuid` — 레벨 본문 EntityRef가 저장하는 값).
  - World 안 값: Level 레코드에 `instanceGuid`가 있으면 `DeriveGuid(LevelInstanceEntityDomain, 그 Guid, 지역 값)`, 없으면 지역 값. `AdoptActors`(묶음 편입)가 `entityIds`를 지역 값으로 받아 이 유도를 하고 저장 값 `entityGuid`는 지역 값으로 둔다(본문 편입과 같은 식 — 그래서 본문 Actor가 펼친 Actor를 가리키는 EntityRef가 "같은 레벨이면 그 인스턴스 안으로" 풀린다).
  - `World::GetLevelInstanceGuid(ObjectHandle level) → Result<Guid>`(빈 Guid = 단독 편입·CreateLevel; 모르는 Level StaleHandle). PrefabWorld 추적 색인의 열쇠는 World 안 인스턴스 열쇠 `PrefabInstanceKey(levelInstanceGuid, instanceGuid)`(빈 레벨 인스턴스면 `instanceGuid` 그대로, 아니면 `DeriveGuid(LevelInstanceEntityDomain, …)`)이고, 항목은 지역 `instanceGuid`를 따로 둔다(sync가 저장하는 값). 인스턴스 API(`SetPrefabInstanceTransform` 등)의 id는 World 안 열쇠다.
- **World API**(Game 스레드):
  - `Level::Placements() → Span<const InstancedStruct<>>`.
  - `SetLevelPlacements(ObjectHandle level, Array<InstancedStruct<>>&& placements) → Result<void>`: 통째로 바꾼다(동기화 전용 — 편집 Transaction 밖, undo 대상이 아니다: 배치 기록은 추적 인스턴스 상태의 사본이고 저장 직전마다 다시 만든다). 변경 통지(CU5)를 내지 않고 dirty를 켜지 않는다(저장 직전 갱신이 저장 뒤 dirty로 남지 않게). 오류: 이 World의 Level이 아님 StaleHandle, 파괴 대기 Destroyed, 수가 `MaxLevelPlacements` 초과 CapacityExceeded, 빈 원소 InvalidArgument(World 진단 없이 오류만 — 실패하면 아무것도 바꾸지 않는다). 배열·원소 allocator는 World registry보다 오래 산다.
  - **hook 표(원소 타입별)**: `BindLevelPlacementHooks(TypeId elementType, LevelPlacementHooks hooks)`(같은 타입 이미 묶임 AlreadyExists, 표 한도 `MaxLevelPlacementHookTypes`(16) 초과 CapacityExceeded)·`UnbindLevelPlacementHooks(TypeId)`(없음 NotFound). `LevelPlacementHooks{spawn, sync, user}`: `spawn(World&, ObjectHandle level, Span<const uint32> elements, void* user) → Result<uint32>`(그 타입 원소 위치들을 펼치고 펼치지 못한 수), `sync(World&, ObjectHandle level, Array<InstancedStruct<>>& out, void* user) → Result<void>`(그 타입의 새 원소를 out에 더한다 — null 가능: 게임 World).
  - `SpawnLevelPlacements(ObjectHandle level) → Result<uint32>`: 원소를 타입별로 나눠 묶인 hook에 넘긴다. 묶인 hook이 없는 타입의 원소는 Warning(`Level {Level} has {Count} placements of type {Type} but no placement hook is bound; they are not expanded`, `LevelPlacementHookMissing`) 뒤 실패로 센다. 결과는 실패 수의 합이다.
  - `SyncLevelPlacements(ObjectHandle level) → Result<void>`: sync가 묶인 타입마다 새 원소를 받고, sync 없는 타입의 원소는 그대로 둔 채 타입 TypeId 순으로 이어(같은 타입 안 순서는 sync 결과 순, sync 없는 타입은 앞 순서 그대로) `SetLevelPlacements`한다. 묶인 sync가 하나도 없으면 아무것도 하지 않는다(배치 기록은 로드한 값 그대로).
- **편집 undo(World)**: 편집 World에서 `spawnedActors`의 Actor(펼친 prefab 인스턴스)를 되살릴 삭제(`DestroyActor(actor, hold)`)는 Unsupported다(Error `Actor {Actor} belongs to an expanded prefab instance; delete the instance instead`) — `RestoreActor`는 영속 목록 `actors`에 되살리고 장부 칸·앵커를 되살리지 못해 저장 본문에 섞이고 다음 열기에서 배치 spawn과 ID가 부딪친다. 배치 인스턴스 삭제는 인스턴스 단위 명령이다(UE 5.8 Level Instance가 액터 하나라 선택·삭제·undo가 그 단위인 것과 같다): PrefabEditor `CapturePrefabPlacement(인스턴스) → PrefabPlacement`(sync의 한 인스턴스 몫)로 기록한 뒤 `DestroyPrefabInstance`, undo는 `SpawnPrefabPlacement(기록)`(spawn hook의 한 배치 몫)다. 편집 명령·transaction 연결은 ST 몫이다.
- **부르는 곳(LevelAssets·LevelAssetsEditor)**: `AdoptLevelBody`가 편입(허가를 놓은 뒤) 다음에 `SpawnLevelPlacements`를 부르고 결과를 `LevelAdoption::failedPlacements`(새 칸)에 둔다 — 배치 하나의 실패는 레벨 편입 실패가 아니다(Actor `failedActors`와 같다). `SpawnLevelPlacements`가 오류(할당 실패·종료 중 등)를 돌려주면 Error 로그(`Level {Level} placements could not be expanded`, `{Error}`) 뒤 placements 수 전부를 `failedPlacements`로 세고 편입은 성공이다(Level은 이미 World에 있다 — 호출자가 실패로 알면 handle을 잃는다). 편집기 열기는 `failedPlacements`가 0이 아니면 패키지를 읽기 전용으로 둔다(LP-W9 — 저장이 펼치지 못한 배치를 지우지 않게). `SaveLevel`·`SaveLevelCopy`가 안전 지점 검사 뒤·저장 검증 앞에 `SyncLevelPlacements`를 부른다(실패하면 저장 실패 — 그 오류). 두 저장 종류는 sync가 같다(항목 `overrides` 갱신 포함 — 수집 집합은 지금 상태의 함수라 자동 저장이 갱신해도 기준이 달라지지 않는다).
- **Prefab 배치 서비스**: `PrefabLevelPlacements`(Prefab — 게임·편집 공용 뼈대)가 `PrefabWorld`와 원형 공급 콜백 `PrefabPlacementArchetypes{resolve(AssetId, PrefabResolvedRevision, user) → Result<PrefabPlacementSource>}`(`SharedPtr<const PrefabArchetype>`와 선택 lease)을 받아 `PrefabPlacement` 타입의 hook을 묶는다(소멸이 푼다).
  - spawn: 원소마다 `PrefabPlacement`를 읽어 원형을 공급받고 추적 spawn(`instanceGuid`, `transform`, `overrides`, `level`, `tracked = true` — 앵커, 14.6절)한다. 실패한 배치는 `{Prefab, Instance, Error}` Error 로그 뒤 센다(진단 `PrefabPlacementSpawnFailed` — 고아 override 등 spawn 진단은 그대로 `issues`).
  - sync(편집기 — PrefabEditor `BindPrefabPlacementSync`가 spawn 뼈대에 더한다): `record.level == level`인 추적 인스턴스마다 override를 수집하고(`CollectPrefabOverrides` — 인스턴스의 `nodes`·`added`, 편집 세션 입력 콜백이 `addedRoots`·`guids`·`explicitOverrides`를 준다) `PrefabPlacement{지역 instanceGuid, record.asset, record.resolvedRevision, record.transform, 수집 집합}`을 만들어 `instanceGuid` 순으로 낸다. 부착 부모가 있는 추적 인스턴스는 InvalidArgument(`Prefab {Prefab} instance {Instance} is attached to a parent; level placements cannot store an attachment yet`)로 저장 실패다 — 마지막 방어선이고, 편집기가 배치 인스턴스 root의 부착 명령을 편집 때 막는다(ST 몫 — 자동 저장이 계속 실패하지 않게. 자동 저장 실패는 사용자에게 한 번 알린다 — ST). 수집 실패는 그 오류로 저장 실패다(집합을 조용히 비우지 않는다).
  - 항목 `overrides`도 수집 집합으로 바꾼다(다음 sync의 기준 — 되돌리기·명시 집합과 같은 수명).
- **PF5g로 넘기는 것**:
  - 복제: `DuplicateLevel`(LP7)은 Actor Entity ID만 다시 매기고 배치 `instanceGuid`는 그대로라 원본과 사본을 한 World에 열면 배치가 부딪친다. hook 표에 원소 복제 칸(`duplicate` — `EntityRemapCallbacks::issue`로 `instanceGuid`를 다시 발급하고 `deriveExpanded`가 펼친 노드 파생 값 대응을 더한다, 본문 SoftEntityId가 새 값을 따른다)을 더한다.
  - Tryout: 배치 기록은 저장 직전 sync 때만 갱신되고 앵커는 NATIVE라 복제되지 않는다. Tryout 복제 전에 `SyncLevelPlacements`를 부르고, Tryout World에 편집 구성 원형을 다시 쓰는 배치 hook을 묶는다.
- **PF5e1 구현**(World `WorldLevelPlacements.cpp`): hook 표는 묶은 순서의 배열이고 spawn·sync는 표를 직접 돈다(hook 안 Bind·Unbind는 Busy — 개정 13). spawn hook이 원소 수보다 큰 실패 수를 내면 Error 로그 뒤 그 타입 원소 전부를 실패로 센다. sync에서 빈 원소는 Warning(`LevelPlacementEmptyDropped`) 뒤 버리고, sync 없는 타입 원소는 `TryClone`으로 옮긴다. 펼친 Actor의 되살릴 삭제 거부는 진단 `ExpandedActorHoldRejected`다. 시험: World `WorldLevelPlacementTests`(필드 왕복·Set 오류·hook 표·타입별 펼치기·다시 만들기·레벨 인스턴스 ID 유도·되살릴 삭제 거부), LevelAssetsEditor `LevelPlacementEditingTests`(저장 sync·sync 실패·배열 원소 Soft Hard 의존·열기 펼치기·hook 오류·hook 없음 읽기 전용), fixture `SavePlacement`(WorldTestFixtures).
- **PF5e1 리뷰 반영**(개정 13):
  - **재진입**: 배치 hook 실행 중(spawn·sync — 깊이 계수)에는 `SetLevelPlacements`·`Bind`·`Unbind`·`SpawnLevelPlacements`·`SyncLevelPlacements`가 Busy다. 표·원소 위치·hook 수명이 호출 사이에 바뀌지 않는다. sync는 hook 구간이 끝난 뒤 내부 대입(깊이 검사 없음)으로 기록을 바꾼다.
  - **Level 파괴**: spawn 중 앞 hook이 Level을 파괴 요청하면 남은 타입은 부르지 않고 Warning 뒤 실패로 센다. sync에서는 Destroyed다.
  - **hook 안 레벨 편입**: 배치 hook 안에서 동기로 다른 레벨을 편입하면 그 레벨의 `SpawnLevelPlacements`가 Busy라 `AdoptLevelBody`는 Error 로그 뒤 배치 전부를 실패로 센다(편집기 열기면 읽기 전용). 1차 배치 hook은 레벨을 편입하지 않는다. 필요해지면 hook 구간이 끝난 뒤 펼치는 지연 목록을 더한다.
  - **hook 소유자 수명**: hook을 묶은 쪽(PF5e2 `PrefabLevelPlacements`)의 소멸이 `UnbindLevelPlacementHooks`에서 Busy를 받으면 계약 위반이다(Error 로그 뒤 `platform::Fatal` — 결과를 버리면 해제된 user가 표에 남는다).
  - **소유 allocator**: `SetLevelPlacements`는 원소를 Level 배열의 allocator(Registry 객체 allocator)로 복제해 넣고 넘긴 배열을 비운다. 호출자 allocator는 Level 수명에 끼지 않는다.
  - **참조 원소 거부**: 강한·weak 참조를 담은 원소는 InvalidArgument다. 직접 대입은 Registry 참조 기록을 지나지 않으므로 기록에 둘 수 없는 참조다. Soft 참조는 된다(의존 수집 대상).
  - **되살릴 삭제 거부 범위**: 외부 장부 칸(`ledgerEntry`)이 있는 실행 중 생성 Actor만 Unsupported다. 장부 칸 없는 실행 중 spawn Actor는 막지 않는다.
  - **LevelLoader**: 편입 결과의 배치 실패 수를 `LoadedLevel::FailedPlacements()`와 누적 통계 `LevelLoaderStats::failedPlacements`로 낸다. 배치 실패는 로드 실패가 아니다.
  - **시험 추가**: `LevelPlacement_HookReentryIsBusy`(spawn hook 안 Busy·Level 파괴), `LevelPlacement_SyncHookReentryIsBusy`(sync hook 안 Busy·Level 파괴 Destroyed), `LevelPlacement_SetClonesIntoLevelAllocator`(복제·weak 거부 — fixture `SaveWeakPlacement`), 되살릴 삭제 거부의 장부 칸 없는 Actor 허용, `LevelLoader_PlacementsSurviveCookAndCountFailures`(쿠킹·로드 보존, hook 없음 실패 수, hook 있음 펼치기).
- **PF5e2 세부**(개정 14 — 설계 교차검증 반영):
  - **Prefab 배치 서비스** `Prefab/PrefabLevelPlacements.h`:
    - `PrefabPlacementArchetypes{resolve(AssetId, void* user) → Result<SharedPtr<const PrefabArchetype>>, user}`: 편집기 형태 원형 공급이다(PrefabWorld와 같은 구성). 위 결정 문단의 `resolve(AssetId, PrefabResolvedRevision, user) → PrefabPlacementSource`(lease 포함)는 PF5e3이 게임 형태 lease 공급을 더할 때의 모양이다 — e2는 revision 비교를 서비스가 하므로 revision 인자가 없다.
    - `PrefabPlacementSyncHook{sync(PrefabLevelPlacements&, ObjectHandle level, Array<InstancedStruct<>>& out, void* user) → Result<void>, user}`: 편집기가 더하는 sync 몫이다(Prefab은 수집을 모른다).
    - `class PrefabLevelPlacements`: `Create(Allocator&, PrefabWorld&, const PrefabPlacementArchetypes&) → Result<UniquePtr<…>>`는 World에 `PrefabPlacement` 타입(`GeneratedType<PrefabPlacement>::Id()`)의 hook을 **spawn과 sync 함께** 묶는다(오류: resolve null InvalidArgument, World Bind 오류 그대로 — 이미 묶임 AlreadyExists·종료 뒤 ShuttingDown 등). sync 몫(`SetSync`)이 없으면 sync는 지금 PrefabPlacement 원소를 그대로 옮겨 적는다(게임 World — 기록을 바꾸지 않는다). 그래서 sync 몫을 바꿔도 World 묶음을 다시 하지 않는다(풀고 다시 묶기는 종료 뒤 Bind가 ShuttingDown이라 묶음을 잃는다).
    - `SetSync(hook)`(sync null InvalidArgument)·`ClearSync()`는 칸만 바꾼다. sync 몫 실행 중에는 SetSync가 Busy이고 ClearSync는 계약 위반이다(Error 로그 뒤 `platform::Fatal` — 실행 중인 몫의 user가 사라진다).
    - 소멸은 Unbind이고 실패(배치 hook 안 Busy·남이 푼 NotFound)는 계약 위반이다(Error 로그 뒤 `platform::Fatal` — World 종료는 표를 비우지 않아 종료 뒤 Unbind도 성공한다). 수명: PrefabWorld·World보다 먼저, `PrefabPlacementSync`보다 나중에 없앤다.
    - `Stats() → PrefabPlacementStats{spawned, failed, revisionChanged}`(누적 — 시험·진단).
    - spawn hook: 원소 위치마다 `With<Level>` 안에서 `PrefabPlacement`를 지역 사본으로 옮겨 적고(Level 읽기 범위 밖에서 spawn — 편입이 Level을 바꾼다, `SetLevelPlacements`는 hook 안 Busy라 원소는 그대로다. override payload가 큰 배치의 사본 비용은 PF8 쿠킹 형식에서 다시 본다) `SpawnPrefabPlacement`한다. 실패한 배치마다 Error `Prefab {Prefab} placement {Instance} in level slot {Level} was not expanded ({Error}, PrefabPlacementSpawnFailed)` 뒤 센다. hook 결과는 실패 수다(hook 자체 오류는 내지 않는다 — 한 배치 실패가 나머지를 막지 않는다).
    - `SpawnPrefabPlacement(PrefabLevelPlacements&, ObjectHandle level, const PrefabPlacement&, Array<PrefabOverrideIssue>* issues = nullptr, AssetDiagnostic* failure = nullptr) → Result<PrefabInstanceId>`: 배치 하나를 추적 spawn한다(spawn hook과 편집 undo 공용). 빈 `instanceGuid`·빈 `prefab`·resolve가 null 원형으로 성공 InvalidArgument, resolve 오류 그대로, 원형 `ResolvedRevision() != baseRevision`이면 Warning `Prefab {Prefab} placement {Instance} was saved against another revision; expanding the current revision (PrefabPlacementRevisionChanged)` 뒤 지금 원형으로 계속(`revisionChanged` 계수 — 편집기의 레벨 dirty 표시는 ST 몫), `SpawnPrefabArchetype(tracked = true, instanceGuid, transform, level, overrides = 빈 집합이면 null)`의 오류 그대로(같은 열쇠 AlreadyExists 등), 인스턴스 hook 구간 실패(무효 id) InvalidArgument.
  - **PrefabWorld 추가**(Prefab): `CollectInstances(ObjectHandle level, Array<PrefabInstanceId>& out) const → Result<void>`(out을 비우고 그 Level의 살아 있는 추적 인스턴스를 지역 `instanceGuid`의 `GuidLess` 순으로 — 같은 Level 안 지역 Guid는 추적 열쇠 유일성으로 겹치지 않아 전순서다).
  - **항목 overrides는 spawn 때 집합 그대로다**(위 결정 "항목 `overrides`도 수집 집합으로 바꾼다"를 바꾼다): 수집은 지금 인스턴스 상태와 원형의 함수라 기준 집합이 필요 없고, 바꾸면 `record.added`(spawn 때 추가 노드 대응 — overrides.added 순서)와 어긋나며, sync 뒤 저장이 실패하면 항목만 바뀐 채 남는다. 그래서 sync는 추적 항목을 바꾸지 않는다(sync 실패의 원자성 문제도 없다).
  - **편집기 원형 공급** `PrefabEditor/PrefabEditorArchetypes.h`: `PrefabEditorArchetypes{EditorPackageSet* set; PrefabArchetypeCache* cache; TypeRegistry* types; Allocator* allocator}`와 `MakePrefabPlacementArchetypes(PrefabEditorArchetypes&) → PrefabPlacementArchetypes`. resolve는 `set->Open(asset)`(이미 열렸으면 handle만 — 저장된 배치의 prefab은 레벨의 Hard 의존이라 레벨 열기가 이미 열었다) → 대표 객체가 `PrefabAsset`(아니면 TypeMismatch, Error 로그) → `GetPrefabArchetype(Editor 구성)`이다. 연 패키지 수명은 EditorPackageSet이 갖는다(닫기 정리는 ST). `OpenLevel`은 편입(배치 hook이 `Open`을 부를 수 있다) 뒤에 앞서 얻은 `EditorPackageInfo` 포인터를 쓰지 않는다(주석으로 남긴다).
  - **편집기 sync** `PrefabEditor/PrefabPlacementSync.h`:
    - `PrefabPlacementCaptureInput{addedRoots, guids, explicitOverrides}`(수집 입력 중 세션이 주는 몫 — nodes·added·instanceGuid는 항목에서 온다).
    - `CapturePrefabPlacement(PrefabWorld&, PrefabInstanceId, const PrefabPlacementCaptureInput&, PrefabPlacement& out, Array<PrefabOverrideIssue>* issues = nullptr, AssetDiagnostic* failure = nullptr) → Result<void>`: 항목에서 `{지역 instanceGuid, asset(경로 빈 Soft 값 — 대표 객체), resolvedRevision, transform}`과 `CollectPrefabOverrides` 집합을 out에 채운다(out의 앞 값은 버린다, 실패하면 out은 정해지지 않는다). 오류: 무효 id Unsupported, 낡은 id StaleHandle, 부착 부모 있음 InvalidArgument(위 Error 로그), Soft 값 대입 오류, 수집 오류 그대로.
    - `class PrefabPlacementSync`: `Create(Allocator&, PrefabLevelPlacements&, const PrefabPlacementInputs& inputs = {})`가 `SetSync`로 두고 소멸이 `ClearSync`한다. `PrefabPlacementInputs{fill(PrefabInstanceId, const PrefabInstanceRecord&, PrefabPlacementCaptureInput&, void*) → Result<void>, user}`는 편집 세션 입력이다(null이면 addedRoots·explicitOverrides 없음). input은 guids가 sync 객체의 기본 대응표(handle → 무작위 NodeGuid를 처음 물을 때 발급해 기억 — `PrefabEditSession`과 같은 규칙, `NodeGuid()`·`Guids()`로 공개)인 채로 fill에 들어간다.
    - **NodeGuid 출처는 하나다**: 명시 override는 추가 노드를 NodeGuid로 찾으므로, 세션은 추가 노드 NodeGuid를 sync 객체 표(`PrefabPlacementSync::NodeGuid`)에서 받거나 fill에서 guids를 자기 표로 바꾼다. 편집 undo의 `CapturePrefabPlacement`도 같은 guids를 쓴다(다르면 명시 항목이 주소 표 밖 NodeGuid로 빠진다 — 수집 진단 PrefabOverridePathInvalid).
    - sync는 `CollectInstances(level)` 순으로 인스턴스마다 fill → Capture해 `InstancedStruct<PrefabPlacement>` 원소를 지역 목록에 만들고, 모두 성공하면 out 끝에 옮긴다. 한 인스턴스라도 실패하면 그 오류로 sync 실패다(저장 실패 — 집합을 조용히 비우지 않는다, out은 그대로).
    - sync는 안전 지점(settled) 전제다: 저장(`PrepareLevelSave`)은 `IsSettled` 뒤에 부른다. PF5g Tryout이 Settle 전에 부르면 파괴 대기 인스턴스가 수집 실패(실효 루트 0)를 낸다 — 그때 Settle을 먼저 한다.
    - 한계: 기본 대응표는 handle 열쇠로 자란다(닫은 레벨의 handle이 남는다 — 레벨 닫기 정리는 ST).
  - **펼친 노드를 가리키는 weak 참조**(World LevelSaveChecks): 배치 참조 행(D22 `placementNodeReferences`)은 PF5f다. 그 전에 저장하면 레벨 본문 인코더가 집합 밖 weak를 0으로 써 조용히 잃으므로, PF5e2부터 PF5f 전까지 편집기 저장 검증이 `ExpandedPrefab` 대상 weak 참조를 새 위반 `ExpandedPrefabReference`(World `LevelDiagnosticCode`·`AssetDiagnosticCode` 같은 이름 — 오류)로 거부한다(강한 참조는 지금처럼 `CrossLevelReference`). PF5f가 행을 쓰면서 이 위반을 행 쓰기로 바꾼다.
  - **편집 undo 짝**: 배치 인스턴스 삭제 명령은 `CapturePrefabPlacement` → 인스턴스 Actor 파괴(`DestroyActor` — 되살릴 삭제가 아님, 장부 칸 Actor의 되살릴 삭제는 Unsupported) → undo는 `Settle` 뒤 `SpawnPrefabPlacement(기록)`이다(추적 항목은 마지막 Actor가 레코드에서 지워질 때 사라지므로 Settle 전에는 같은 열쇠 AlreadyExists). 같은 기록이라 같은 파생 ID·값이다(명령·transaction 연결은 ST — 명령이 Settle을 보장한다). 위 결정 문단의 `DestroyPrefabInstance`는 이 "인스턴스 Actor 파괴"다(별도 API를 두지 않는다).
  - **PF5f로 넘기는 것**: 레벨 본문 인코딩의 같은 Level 판정(`EncodeLevelBody` own)이 영속 actors만 모아 같은 Level 펼친 Actor의 파생 ID를 다른 Level 행(`entityLevels` 자기 행)으로 적는다 — 실행 해석은 referrer Level 기준이라 지금은 무해하고, 배치 참조 행과 함께 own에 spawnedActors를 더한다.
  - **레벨 인스턴스 둘로 열기 시험은 PF5e3으로 옮긴다**: 편집기 열기(`OpenLevel`)에는 레벨 인스턴스 Guid가 없다(편집 World는 레벨 패키지를 한 번 연다). 게임 로드(`LevelLoader` 요청의 instance)가 그 경로다.
- **PF5e2 리뷰 반영**(개정 15):
  - **sync 몫 소유**: `SetSync`는 몫이 이미 있으면 AlreadyExists다(Error 로그 — 앞 몫을 조용히 덮지 않는다). `ClearSync(const void* user)`는 지금 몫의 user가 user일 때만 지운다 — 다른 user·빈 칸은 계약 위반(Error 로그 뒤 `platform::Fatal`, 남의 몫을 지우면 새 배치가 조용히 저장에서 빠진다). `PrefabPlacementSync`는 `SetSync`가 성공했을 때만 소멸에서 `ClearSync(this)`한다(Create 실패 경로 — sync 몫 안 Busy·이미 있음 AlreadyExists — 가 남의 칸을 지우지 않는다). `Create` 오류에 Busy·AlreadyExists를 적는다.
  - **서비스 소멸**: `~PrefabLevelPlacements`가 sync 몫이 남아 있으면 계약 위반이다(Error 로그 뒤 `platform::Fatal` — 수명 규칙 "PrefabPlacementSync보다 나중에"를 어기면 sync 객체가 해제된 서비스에 ClearSync한다).
  - **기본 sync도 전부 아니면 무**: sync 몫이 없을 때의 옮겨 적기도 지역 목록을 다 만든 뒤 out에 옮긴다(실패하면 out 그대로).
  - **원형 공급 진단**: `resolve(AssetId, AssetDiagnostic* failure, void* user)`로 진단을 받는다(편집기 공급은 `EditorPackageSet::Open`·`GetPrefabArchetype` 진단을 넘긴다). spawn hook의 실패 로그에 진단 코드 이름을 더한다(`… ({Error}, {Code}, PrefabPlacementSpawnFailed)`).
  - **revision 계수**: Warning은 spawn 전에 남기고 `revisionChanged`는 spawn이 성공한 배치만 센다.
  - **참조만 저장의 청구**(LevelPackage 02장 2.6절): 선언 subobject 가리기를 건너뛰어도 노드 수만큼 같은 양을 청구한다. 이 모드는 ClassSubobject 이름 정합성 검사를 하지 않는다(보통 저장이 본다).
  - **시험 추가**: graph `DefaultSubobject_ReferencesOnlySavesWithoutNodeTable`(소유 객체·선언 subobject 집합 — 보통 저장은 NodeTable 없이 InvalidArgument, 참조만 저장은 성공·같은 노드 목록), PrefabEditor `PrefabPlacement_SyncFillSessionInputs`(fill이 guids를 세션 표로 바꾸고 명시 override를 줌 — 추가 노드 NodeGuid가 세션 값, 원형과 같은 명시 값도 기록), `PrefabPlacement_SyncAllOrNothing`(두 번째 인스턴스 Capture 실패 → 저장 실패·Level 배치 기록 그대로), `PrefabPlacement_SpawnOpensClosedPrefab`(닫힌 prefab 패키지를 원형 공급이 열기 — 레벨 열기는 저장된 배치의 prefab을 Hard 의존으로 함께 열므로 이 길은 아직 레벨이 참조하지 않는 prefab의 배치에서 탄다), `OpenWarnsOnRevisionAndSkipsFailedPlacement`에 대표 객체가 PrefabAsset이 아닌 배치(TypeMismatch → 실패 수·읽기 전용), 다시 열기 → 다시 저장 본문이 첫 본문과 같음(LevelSaveRoundTrip), `PrefabPlacement_SyncOwnershipRules`에 sync 둘 AlreadyExists·sync 몫 안 Create Busy(Fatal 없음).
  - **재확인 반영**: `SpawnPrefabPlacement`는 failure를 들어올 때 비우고 진단 없는 실패(빈 instanceGuid·빈 prefab·null 원형)도 `error`·`asset`을 채운다. 편집기 공급의 대표 객체 TypeMismatch는 진단 코드 `TypeMismatch`다. `PrefabPlacementSync::Collect(level, out)`(sync 몫 한 번 — 저장 없이 미리 보기·PF5g Tryout 복제 전)를 공개해 편집기 sync 자체의 전부 아니면 무를 직접 시험한다(`SyncAllOrNothing` — 미리 채운 out이 그대로).
  - **한계**: `addedRoots`(인스턴스에 더한 최상위 Actor)는 편집 명령(ST)이 생기기 전에는 시험 장면이 없다 — 영속 Actor를 addedRoots로 넘기면 본문과 배치 기록에 함께 들어가므로 ST가 그 Actor를 실행 중 생성(InstanceAdded)으로 만든다.
- **PF5e3 세부**(개정 16):
  - **나누기**: e3a(AssetRuntime 상주 lease API·Prefab 게임 형태 원형 공급), e3b(Prefab `PrefabSubsystem`·레벨 인스턴스 둘 로드 시험).
  - **상주 lease**(AssetRuntime — [AssetSystem](../AssetSystem/11-RuntimeLoading.ko.md) 11.7절 16): `AssetManager::AcquireResidentLease(AssetId) → Result<AssetLease>`. 이미 상주(Resident·Closing)인 에셋의 scope 없는 lease를 만든다(로드를 시작하지 않는다). 상주가 아니면 NotReady다. 레벨 편입은 레벨 lease의 Hard 의존이 상주한 뒤라 배치 prefab은 상주다(`prefab` Soft 값 → Hard 의존 — 위 결정 "의존").
  - **원형 공급 결과**: `PrefabPlacementArchetypes::resolve(AssetId, AssetDiagnostic* failure, void* user) → Result<PrefabPlacementSource>`. `PrefabPlacementSource{SharedPtr<const PrefabArchetype> archetype; AssetLease lease;}`이고 lease는 편집기 형태에서 비어 있다(위 결정 문단의 revision 인자는 두지 않는다 — 비교는 서비스가 한다).
  - **lease spawn**: `SpawnPrefabPlacement`는 결과 lease가 유효하면 `lease.Asset()`과 원형 `Asset()`이 배치 `prefab.asset`과 같은지 보고(아니면 InvalidArgument — 공급 계약 위반) `SpawnPrefab(prefabs, lease, params)`로 spawn한다. 그래서 장부가 lease 사본을 쥐고(PF3c) 상주가 펼친 Actor 수명을 따른다. lease가 비면 지금처럼 `SpawnPrefabArchetype`이다. 결과 lease는 spawn 뒤 놓는다.
  - **revision 비교는 편집기 구성만**: `baseRevision`은 편집기가 저장한 Editor 구성 resolved revision이고 Cooked 구성 원형의 resolved revision은 늘 다르다(구성이 열쇠에 든다 — 12.3절). 그래서 PrefabWorld 구성이 Cooked면 비교·Warning·`revisionChanged` 계수를 하지 않는다. 쿠킹 레벨의 원형 갱신 판정은 PF8 쿠킹(배치 평탄화)이 맡는다.
  - **lease 원형 조회**(Prefab `PrefabSpawn.h`): `GetLeasedPrefabArchetype(PrefabWorld&, const AssetLease&, AssetDiagnostic* failure = nullptr) → Result<SharedPtr<const PrefabArchetype>>`. `SpawnPrefab`과 같은 조회(대표 객체 PrefabAsset 확인 → 캐시 `GetPrefabArchetype`)와 구성 검사다. 오류: 편집기 형태(AssetManager 없음) Unsupported, 대표 객체가 PrefabAsset 아님 TypeMismatch, 회수된 lease StaleHandle, 구성 다름 InvalidArgument, 해석 오류 그대로.
  - **게임 형태 공급**(Prefab `PrefabLevelPlacements.h`): `MakeResidentPrefabArchetypes(PrefabWorld&) → PrefabPlacementArchetypes`. resolve는 `AcquireResidentLease(asset)` → `GetLeasedPrefabArchetype`다. 오류: 편집기 형태 Unsupported, NotReady면 Error `Prefab {Prefab} is not resident; level placements expand only prefabs that the level holds as hard dependencies (PrefabPlacementNotResident)`, 매니페스트에 없음 NotFound, 조회 오류 그대로. failure는 `error`·`asset`을 채운다.
  - **World Subsystem**(Prefab `PrefabSubsystem.h` — Prefab은 EngineAssets를 private 의존으로 둔다, LevelAssets와 같다): `class PrefabSubsystem : public WorldSubsystem`.
    - `Type()`의 생성 판정은 Game World만이다. 편집 World는 편집기가 `PrefabEditorArchetypes`로 묶고, Tryout은 PF5g다.
    - `Initialize`: Engine Subsystem `EngineAssetsSubsystem`이 있으면 그 AssetManager로 붙는다(LevelLoader와 같다). 없으면 `BindManager(AssetManager&)`를 기다린다. 같은 manager면 무동작, 다른 manager AlreadyExists, Deinitialize 뒤 ShuttingDown이다.
    - 붙기: 원형 캐시 `AttachDiscardObserver(manager)` → `PrefabWorld::Create({world, cache, manager, Cooked})` → `PrefabLevelPlacements::Create(MakeResidentPrefabArchetypes)` 순이다. 실패하면 만든 것을 거꾸로 없애고 그 오류다(World 장부를 다른 PrefabWorld가 이미 묶음 AlreadyExists 등). Initialize 안의 실패는 World 초기화 실패다.
    - `Deinitialize`: 배치 서비스 → PrefabWorld(남은 lease 반납) → 캐시 Clear·Detach 순이다.
    - `Prefabs()`·`Placements()`(붙기 전 null)·`Cache()`.
    - 붙기 전에 편입한 레벨의 배치는 hook이 없어 실패로 센다(LevelLoader `failedPlacements` — 조용히 버리지 않는다).
  - **시험**:
    - AssetRuntime `AssetManager_AcquireResidentLease`: 상주 에셋 lease(대표 객체 같음·lease 계수), 매니페스트에 있으나 상주 아님 NotReady(로드 시작 없음), 없는 id NotFound, 마지막 lease를 놓아 Closing인 단위에서 얻으면 다음 Pump가 되살림(Discard 통지 없음), Shutdown 뒤 ShuttingDown.
    - Prefab `PrefabPlacement_GameSupplyHoldsLease`(PrefabSpawnLeaseTests 장면): 게임 형태 공급으로 배치 spawn → 호출자 lease를 놓아도 장부가 단위를 남김 → 인스턴스 Actor 파괴·Settle 뒤 Pump가 Discard. 상주 아님 NotReady 실패 수, 편집기 형태 PrefabWorld Unsupported, 공급 lease와 배치 에셋 다름 InvalidArgument.
    - PrefabEditor `PrefabSubsystem_LoadsTwoLevelInstances`: 편집기에서 배치와 펼친 Actor를 가리키는 `SoftEntityId` 값을 가진 본문 Actor를 저장한 레벨을 쿠킹하고(프리팹 쿠킹 패키지는 PF8 전까지 시험이 Cooked 표로 직접 쓴다), Game World의 `PrefabSubsystem`·`LevelLoader`로 레벨 인스턴스 둘(서로 다른 `levelInstanceGuid`)을 로드한다. 둘 다 펼침, 펼친 Actor Entity ID가 서로 다름, 본문 Actor의 값이 `World::Resolve(EntityRef, referrerLevel)`로 자기 인스턴스의 펼친 Actor로 풀림, `failedPlacements` 0, 로드 해제 뒤 Pump가 prefab 단위를 Discard함을 본다. Editor World에는 `PrefabSubsystem`이 생기지 않고, `BindManager`의 다른 manager는 AlreadyExists다.
  - **설계 교차검증 반영**:
    - **Subsystem Initialize 안 장부 묶기**(World — 09-Pf3Spawn 12.2.3절): World는 Subsystem Initialize를 HookScope 안에서 부르므로 `BindActorLedger`가 Busy라 `PrefabWorld::Create`가 실패했다. World가 Subsystem Initialize 구간의 hook 깊이를 기억하고(`subsystemInitHookDepth_`), 그 깊이에서는 묶기를 허용한다. 그 안에서 더 깊은 hook(Initialize가 spawn한 Actor의 hook 등)은 그대로 Busy다. `UnbindActorLedger`는 이미 hook 안에서 된다.
    - **상주 판정**: 상주는 "매니페스트 항목의 지금 패키지(`entryPackage`)가 있음"이다(Resident·Closing — Discarding이 되면 지워진다). 단위 상태로 판정하지 않는다. 그래서 Discard 관찰자 안에서 같은 Pump에 Discarding이 된 에셋은 NotReady다.
    - **Closing 되살리기가 안전한 이유**: Pump는 (6) Closing 판정 → (7) Closing·Discarding 처리 → Discard 통지 순이고 (6)과 (7) 사이에 사용자 코드가 돌지 않는다. Closing 판정은 보유 계수로 다시 계산하므로 Closing 단위에 lease가 붙으면 다음 판정에서 Resident다.
    - **원형 두 번 조회는 의도다**: resolve가 얻은 원형은 에셋 일치 검사와 Editor 구성 revision 비교에 쓰고, `SpawnPrefab`이 같은 캐시 항목을 다시 찾는다(공개 API 재사용 — 두 조회 사이에 다른 일이 없어 캐시가 바뀌지 않는다, 비용은 캐시 조회 한 번).
    - **revision 비교 판정은 원형 구성으로 한다**(`archetype->Configuration() == Editor`). `PrefabPlacement::baseRevision` 주석에 "Editor 구성 값 — Cooked spawn은 비교하지 않음(PF8)"을 적는다.
    - **수명**: PrefabSubsystem의 PrefabWorld는 lease를 쥐므로 AssetManager(EngineAssetsSubsystem)가 World보다 오래 산다는 전제다(LevelLoader와 같다). `BindManager`의 manager도 World Deinitialize까지 산다.
    - **시험 추가**: `AssetManager_AcquireResidentLease`에 Discard 관찰자 안 호출(같은 Pump에 Discarding이 된 에셋 NotReady). `PrefabPlacement_GameSupplyHoldsLease`에 `GetLeasedPrefabArchetype` 오류(프리팹 아닌 lease TypeMismatch·빈 lease StaleHandle·편집기 형태 Unsupported). `PrefabSubsystem_LoadsTwoLevelInstances`에 Cooked 구성은 `baseRevision`이 달라도 `revisionChanged` 0, 인스턴스 하나만 내리면 prefab 단위가 남고 둘 다 내리면 Discard, Subsystem 순서 LevelLoader → PrefabSubsystem. `PrefabSubsystem_BindsInsideSubsystemInitialize`: PrefabSubsystem에 의존하는 시험 Subsystem의 Initialize 안에서 `BindManager`(EngineAssetsSubsystem이 있을 때 Initialize가 붙는 것과 같은 HookScope 경로)가 성공한다. World `World_SubsystemInitializeBindsActorLedger`(Initialize 깊이 허용·더 깊은 hook Busy).
  - **시험 지원 이동**: PF5e2 시험의 장면(`PlacementScene`·`EditorSide`)은 e3b 시험과 함께 쓰므로 PrefabEditor 시험 지원 헤더로 옮긴다(이동 커밋).
  - **PF5e3 구현**: e3a(31727d589)는 `AssetManager::AcquireResidentLease`, `GetLeasedPrefabArchetype`, `MakeResidentPrefabArchetypes`, World `subsystemInitHookDepth_`다. e3b는 Prefab `PrefabSubsystem`(Prefab이 EngineAssets를 private 의존으로 둔다)과 시험 `PrefabSubsystemTests.cpp`(`PrefabSubsystem_LoadsTwoLevelInstances`·`PrefabSubsystem_GameWorldOnly`)다. 시험 장면은 `PrefabPlacementTestScene.h`로 옮겼다(fd1207a90). 저장 값 `entityGuid`는 두 인스턴스 모두 지역 값이고, World 안 ID(`World::GetEntityId`)만 다르다.
- **나누기**:

| 단계 | 내용 |
|---|---|
| PF5e1 | World: Level `placements`, `SetLevelPlacements`, 타입별 hook 표·`SpawnLevelPlacements`·`SyncLevelPlacements`, `LevelAdoption::failedPlacements`, `AdoptActors`의 레벨 인스턴스 유도·`LevelInstanceGuid`, 펼친 Actor 되살릴 삭제 거부. LevelAssets: `AdoptLevelBody`가 spawn, LevelAssetsEditor: 저장이 sync·열기 읽기 전용. Prefab: `PrefabPlacement` 형식, 추적 열쇠 `PrefabInstanceKey` |
| PF5e2 | Prefab `PrefabLevelPlacements`(spawn)·`SpawnPrefabPlacement`, PrefabEditor sync·`CapturePrefabPlacement`·편집 세션 입력, 편집기 저장·열기 왕복 시험 |
| PF5e3 | 게임 로드: 쿠킹 레벨의 배치 원형 공급과 `PrefabWorld` 게임 형태를 만드는 World Subsystem. 원형 lease는 AssetRuntime 일반 API `AssetManager::AcquireResidentLease(AssetId) → Result<AssetLease>`(상주가 아니면 NotReady, Game 스레드 — 레벨 lease의 Hard 의존은 상주다)로 얻는다. 큰 레벨의 배치별 준비 spawn(`RunWhenReady` — UE Level Instance 스트리밍 로드)은 나중 선택지다 |

**시험**:

- PF5e1 World·LevelAssets: placements 필드가 레벨 본문 인코딩·열기로 왕복(InstancedStruct 원소 타입 그대로), 배열 원소 InstancedStruct 안 Soft 값이 softUses에 Hard로 잡힘, `SetLevelPlacements` 오류(편입 안 함·파괴 대기·한도)·통지 없음, hook 표 오류(겹침·한도·없음), hook 없는 타입 Warning·실패 수, hook 결과·오류가 `failedPlacements`(오류면 전부·편입 성공), 저장 전 sync 호출·실패면 저장 실패, `failedPlacements`면 읽기 전용, 레벨 인스턴스 Level의 묶음 편입 ID 유도(같은 지역 ID 두 인스턴스 공존), 펼친 Actor 되살릴 삭제 Unsupported.
- PF5e2 PrefabEditor: `PrefabPlacement_LevelSavesPlacementNotExpandedObjects`(저장 본문에 펼친 Actor 없음·배치 기록 있음), `PrefabPlacement_LevelSaveSucceedsWithExpandedActors`(펼친 Actor가 있어도 저장 검증 통과), `PrefabPlacement_DerivedIdsStableAcrossSaveLoad`(저장 → 새 편집 World로 열기 → 펼친 Actor Entity ID·앵커·override 값 같음), 부착 부모 인스턴스 저장 거부, `baseRevision` 다름 Warning, 원형 공급 실패 배치 하나는 건너뛰고 나머지는 펼침, `CapturePrefabPlacement` → 삭제 → Settle → `SpawnPrefabPlacement` 왕복(같은 ID·값, Settle 전 AlreadyExists), sync 저장 byte 결정성(같은 상태 두 번 저장 → 같은 본문), 세션 추가 노드가 있는 인스턴스의 저장 → 다시 열기(NodeGuid 같음), 실패한 sync가 out·기록을 바꾸지 않음, sync 몫 실행 중 SetSync Busy, 소유자 소멸이 hook을 품(World 종료 뒤 포함), 펼친 노드 weak 참조 저장 거부(`ExpandedPrefabReference`).
- PF5e3: 배치가 든 레벨을 레벨 인스턴스 둘로 로드(둘 다 펼침·서로 다른 World 안 ID·본문 EntityRef가 자기 인스턴스로 풀림).
