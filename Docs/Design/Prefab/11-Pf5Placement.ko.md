# prefab 설계 — PF5 레벨 배치 구현 명세

[목차](README.ko.md)

## 14. PF5 구현 명세

기준일 2026-12-08(개정 1 — 단계 나누기·PF5a 세부). 5.2절 PF5 행과 3.3절 10항(생성 출처)·3.6절(배치 기록·펼친 노드 참조)·3.9절(추적 인스턴스 장부)·3.10절(앵커)을 구현 단위로 내린다. 3장·4장과 다르면 이 장이 정본이다. 근거 코드는 2026-12-08 `feature/engine-runtime`(0ea9b20e0)이다. 단계마다 세부는 착수 때 이 장에 먼저 쓴다(스펙 먼저).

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
| PF5g | 복제(편집기 복사)의 인스턴스 Guid 재발급과 파생 ID, Tryout의 ID 유지, 편집 World hook 없음 시험 | PF5f |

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

PF4e3·PF4f 리뷰가 넘긴 시험이다(동작은 바꾸지 않는다 — 실패하면 그 단계 규칙대로 고친다).

- `PrefabOverride_CollectSpawnCollectThirdRoundTrip`: 수집 → spawn → 수집 → spawn → 수집이 같은 byte(추가 노드·key·값 섞임 — 두 번째 왕복이 첫 번째와 같으면 고정점).
- `PrefabOverride_AddedDeepChainRoundTrip`: 추가 Actor 아래 추가 Component·그 아래 Object 노드 사슬(깊이 3 이상)의 수집 → spawn 왕복.
- `PrefabOverride_SoftEntityIdToRemovedAddedActor`: 추가 Actor를 가리키는 SoftEntityId 값이 있는데 그 추가 Actor를 지운 뒤 수집 — 값은 원형 노드가 아니므로 표에 없고 기록 규칙(13.7.2절 SoftEntityId 표)대로 나온다.
- 지운 원형 노드를 가리키는 원형 값의 수집 판정(PF4f 리뷰 4): 지금 수집은 원형 값의 참조 번호·NodeGuid가 지운 노드를 가리키면 인스턴스의 null·빈 값과 다르다고 보아 단위를 기록한다(`PrefabOverride_RevertReferenceToRemovedNodeIsNull`이 단위 둘로 고정). 되돌리기(지운 노드 → null·빈 값)와 맞춰 같음으로 본다 — 수집 비교에서 지운 노드 참조를 null로, 지운 Actor NodeGuid를 빈 Guid로 바꾼 뒤 비교하고 그 시험의 기대를 0으로 바꾼다.
