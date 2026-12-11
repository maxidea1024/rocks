# prefab 설계 — PF7 전파 구현 명세

[목차](README.ko.md)

## 16. PF7 구현 명세

기준일 2026-12-11(개정 1 — 상세 설계 초안). 5.2절 PF7 행과 3.7절(전파·충돌·Apply)을 구현 단위로 나눈다. 3.7절과 달라진 점은 16.4절 결정에 적는다.

### 16.1 범위

- 들어가는 것:
  - 고아·검토 항목 보존: 적용하지 못한 override가 다음 수집에서 사라지지 않는다(3.7절 충돌 표).
  - 재생성 전파: 편집기 원형 저장 뒤 열린 편집 World의 추적 인스턴스를 새 원형으로 다시 spawn한다(3.7절 "언제" 둘째·셋째 항목).
  - 제자리 갱신: 노드 구조가 같으면 다시 spawn하지 않고 바뀐 값만 쓴다(4절 D7 (a) — CU5 병합으로 가능해졌다).
  - Apply to source·Make variant·Unpack(3.7절·EIP 20.3절).
  - 복제 hook 본문 NodeGuid 다시 매기기(15.16절이 넘긴 것)와 복사·붙여넣기 frame 겹침 양성 시험(15.25절 작은 빈틈).
  - override 마이그레이션과 payload Soft 값 의존 수집(3.7절 마이그레이션, 14.7절 한계).
- 빠지는 것:
  - 실행 중(Tryout·게임) 원형 변경 — 원형은 바뀌지 않는다(3.7절). live patch는 EIP 20.3절 범위다.
  - 쿠킹의 고아 거부(PF8).
  - 편집기 표시·dirty 표시·undo 묶음·전파 진행 UI(ST — Strata).

### 16.2 지금 있는 것과 빈틈

이미 있는 것:

- **로드 = 전파**: 레벨 배치는 지금 원형 + 저장 override로 spawn한다(`SpawnPrefabPlacement` — 3.7절 원칙 "새 원형 + 같은 override = 전파 결과" 그대로). `baseRevision`이 다르면 Warning과 `PrefabPlacementStats::revisionChanged`(dirty 표시는 ST).
- **충돌 분류**: PF4 적용(13.6절)이 `PrefabOverrideOrphaned`·`PrefabOverrideTypeMismatch`·`PrefabOverrideNeedsReview`·`PrefabAddedNodeParentMissing`·`PrefabNodeNameConflict`·`PrefabReferenceToRemovedNode`를 내며 spawn은 멈추지 않는다. 버전이 다른 노드는 검토(P4-D4 — 마이그레이션 없음).
- **다시 spawn 기계**: PF6e3b(15.29.20–15.29.22절) — Capture → 본문 행 훑기 → 파괴 → spawn(실패면 되돌림) → 행 다시 잇기.
- **Actor 영속 Entity Guid**: `Actor::GetEntityGuid`(WD/Actor.h — 레벨 저장·로드가 유지) — Unpack 전제다.

빈틈(PF7이 메운다):

1. **고아가 사라진다**: 수집은 지금 원형 기준 차이라 적용하지 못한 항목을 다음 집합에 옮기지 않는다(`PrefabOverrideCollect.cpp` — 이전 집합을 읽지 않는다). prefab에서 노드를 지운 뒤 그 인스턴스를 둔 레벨을 한 번 저장하면 그 노드의 override가 진단 없이 없어진다 — 3.7절 "고아로 보존" 위반이다.
2. **열린 World가 옛 원형이다**: `SavePrefab` 뒤 같은 편집기의 다른 World(레벨 편집·다른 prefab 세션)의 추적 인스턴스는 다시 열 때까지 옛 원형 그대로다.
3. **클래스 migrate 자리가 없다**: 등록 마이그레이션은 struct만 있다(`RuntimeTypeOps` struct `migrate` — OR/RuntimeTypeOps.h, [레벨 패키지](../LevelPackage/03-SaveLoad.ko.md) 3장 "클래스 마이그레이션"). prefab 노드는 객체라 3.7절의 "타입 migrate를 부분 Record에 적용"을 지금은 할 수 없다.

### 16.3 UE 5.8 대조

UE 5.8.4(`C:\github\UnrealEngine`, commit `f45729c0b6f097038e72b52d366a62baeca3275b`):

- **Level Instance 커밋 뒤 갱신은 재생성이다**: `ULevelInstanceSubsystem::CommitLevelInstanceInternal`(ENG/Private/LevelInstance/LevelInstanceSubsystem.cpp:2627)이 저장 뒤 모든 `UWorld`(`TObjectIterator<UWorld>` :2733)에서 그 world asset의 Level Instance를 모으고(`GetLevelInstances(WorldAssetPackageStr)` :2741) 저마다 `UpdateLevelInstanceFromWorldAsset`(:2760)을 부른다. 그것은 `RequestLoadLevelInstance(this, bForceUpdate = true)`(LevelInstanceInterface.cpp:142-167) — 강제 다시 로드다. 바깥 Level Instance는 `OnCommitChild`(:2899)로 알린다.
- override가 있는 Level Instance의 커밋(`CommitLevelInstancePropertyOverridesInternal` :3133)도 `UpdateLevelInstanceFromWorldAsset`(:3155)로 다시 만든다.
- 값 전파는 두 갈래다(2.8절): 편집기 `FPropertyNode::PropagatePropertyChange`는 값 비교식 제자리 갱신, BP 재컴파일은 차이 재적용식 재생성이다.

Rocks는 UE Level Instance처럼 **재생성을 기본**으로 하고(PF7a), 노드 구조가 같을 때만 제자리 갱신을 최적화로 둔다(PF7b — D7 (a)). 갱신 범위를 "모든 열린 World"로 도는 쪽은 UE와 같되, 도는 주체는 편집기다(16.4절 P7-D5).

### 16.4 결정

- **P7-D1 전파 판정은 해석 키다**: 추적 항목 `resolvedRevision`과 지금 다시 해석한 원형의 `ResolvedRevision()`이 다르면 전파한다. 해석은 배치 공급(`PrefabLevelPlacements::Archetypes()`)이다. 편집기 공급은 키 메모 의존의 contentRevision 대조로 바뀐 기준·중첩·층을 알아챈다(15.13절). 해석 키가 기준 사슬·중첩·타입 지문을 품으므로(12.3·15.3절) 의존 목록을 따로 두지 않는다. 키가 같으면 아무것도 하지 않는다.
- **P7-D2 재생성은 PF6e3b 기계를 공용 부품으로 옮겨 쓴다**: `PrefabNestedEditAccess::Respawn`의 몸통(Capture 뒤 단계 — 본문 행 훑기, before, 파괴·Settle, spawn·되돌림, 행 다시 잇기)을 PrefabEditor Private 부품으로 옮기고, 세션 인스턴스와 레벨 배치 인스턴스가 같이 쓴다. 다른 점은 둘이다 — 세션은 id 바꾸기·`Forget`을, 레벨 인스턴스는 호출자에게 새 id만 돌려준다. 레벨 인스턴스의 본문은 그 Level의 Actor 가운데 추적 인스턴스 Actor가 아닌 것과 그 Inner다(15.29.22절 M1과 같은 규칙). 파생 Entity ID가 같으므로 `SoftEntityId`·세이브 참조는 그대로 맞고, 강한·weak 객체 참조는 행으로 다시 잇는다.
- **P7-D3 제자리 갱신은 같은 구조일 때의 최적화다**(PF7b): 같은 구조 = 옛·새 원형의 노드 목록(경로, NodeGuid, 타입 TypeId·스키마 버전)이 같고 다음 집합 적용의 추가·삭제 노드가 지금 인스턴스와 같다. 쓰기는 다음 상태(새 원형 + 지금 집합)를 임시 Registry에 staged로 만들고, 노드마다 단위 인코딩이 다른 단위만 World 쓰기 길(`PathWrite` — setter·변경 통지 CU5)로 쓴다. 객체 정체성·handle·선택·hook 상태가 유지된다. 구조가 다르면 재생성이다(같은 함수 안의 결정적 선택 — 호출자가 고르지 않는다). 3.7절 "현재 값이 옛 원형 값과 같은 단위만" 비교는 지금 집합이 이미 차이를 담으므로 필요 없다 — 지금 집합을 Capture로 새로 뽑기 때문이다.
- **P7-D4 적용하지 못한 항목은 수집이 옮긴다**(PF7a1): 추적 항목이 spawn 때 적용하지 못한 항목의 표(`unapplied`)를 쥐고, 수집이 그 항목과 거기에 매달린 항목을 옛 주소 그대로 다음 집합에 옮긴다. 상세는 16.6절.
- **P7-D5 원형 저장 뒤 갱신은 편집기가 World마다 부른다**(PF7a2): Prefab 모듈은 열린 World 목록을 모르므로, ST 저장 명령이 `SavePrefab` 성공 뒤 열린 편집 World마다 `RebasePrefabWorldInstances`를 부른다(UE 커밋이 모든 World를 도는 것과 같은 범위). 그 World의 모든 추적 인스턴스(레벨 배치, prefab 세션의 중첩·variant)의 키를 다시 보고 다른 것만 다시 spawn한다. 저장한 세션의 World 자신도 돈다(그 세션 안 다른 중첩이 저장한 prefab을 품을 수 있다).
- **P7-D6 undo는 ST가 묶는다**: 전파는 원형 저장 transaction의 일부다. 인스턴스마다 before(`PrefabInstanceEditState` — 옛 원형째)를 결과로 돌려주고, undo 묶음은 ST가 만든다.
- **P7-D7 Apply to source**(PF7c): 인스턴스 집합을 원형 편집 세션(별도 편집 World에 연 `OpenPrefabAssetForEditing`)에 적용하고 → `SavePrefab` → 원 World `RebasePrefabWorldInstances` → 올린 항목의 명시 override 열쇠 정리다. `EditScope = "Instance"` 필드 항목은 올리지 않고 남긴다(3.7절, UE `SkipInstanceOnlyProperties`). 적용 대상 handle은 세션 노드 대응(본문 노드 표·중첩 인스턴스 `FindPrefabNode`)이고, 쓰기는 PF4 적용 부품(staged 부분 Record)이다. 추가 노드는 세션 노드가 되며 NodeGuid를 지킨다. 세부는 PF7c 상세에서 정한다.
- **P7-D8 Make variant**(PF7d): 새 `PrefabAsset` V = {base = 인스턴스 prefab, overrides = 인스턴스 집합}을 저장하고, 배치를 V로 바꿔(남는 override는 `EditScope = "Instance"` 항목뿐) 다시 spawn한다. 추가 노드 NodeGuid가 V의 추가 노드 NodeGuid가 되므로 주소와 파생 Entity(`Derive(I, AddressEntity(경로, X))`)가 같다 — 레벨의 `SoftEntityId`·세이브 참조가 그대로 맞는다(P6-D3·P6-D4).
- **P7-D9 Unpack**(PF7e): 인스턴스 Actor를 평범한 Level 본문 Actor로 바꾼다 — Actor `entityGuid`는 지금 파생 값 그대로 굳고(영속 Entity Guid), 추적 항목·장부 칸·생성 출처(인스턴스 출처 표지)를 풀고, Level 배치 원소를 지운다. 행(`expandedReferences`)은 다음 저장에서 평범한 참조가 된다. World에 출처 표지를 바꾸는 API가 필요하다 — PF7e 상세에서 정한다.
- **P7-D10 마이그레이션의 선행은 클래스 migrate 등록 칸이다**(PF7g): ObjectRuntime `RuntimeTypeOps` 클래스 몫 + 생성기 연결(`static Migrate`) + graph 로드 기본 조회(패키지 로더·`LevelBody` 공용 — 레벨 패키지 3장이 "별도 단계"로 둔 것)를 PF7g0으로 둔다. 다른 계획이 맡지 않았고 3.7절 마이그레이션의 전제이기 때문이다. Core 변경이라 리플렉션·메타 세션에 공지한다. 그 뒤 3.7절 부분 Record 절차 그대로다. payload를 풀 때 payload 안 Soft 값 의존 수집(14.7절 한계)도 함께 한다.
- **P7-D11 복제 NodeGuid**(PF7f): 복제한 prefab이 NodeGuid를 그대로 지녀 생기는 frame 겹침 위험(15.16절 2)을 복제 hook이 본문 노드 NodeGuid를 다시 매겨 없앤다. 본문 Actor `entityGuid`·선언 subobject 파생·본문 안 `SoftEntityId`·`crossReferences`·자기 `overrides` 주소가 함께 바뀐다 — 세부는 PF7f 상세에서 정한다.

### 16.5 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| PF7a1 | 고아·검토 항목 보존(추적 항목 `unapplied`, 수집 옮기기, 명시 열쇠) | — |
| PF7a2 | 재생성 전파(공용 다시 spawn 부품, `RebasePrefabInstance`·`RebasePrefabWorldInstances`) | PF7a1 |
| PF7b | 제자리 갱신(같은 구조 판정, staged 다음 상태, 단위 차이 쓰기) | PF7a2, CU5 |
| PF7c | Apply to source | PF7a2 |
| PF7d | Make variant | PF7a2 |
| PF7e | Unpack | PF7a2 |
| PF7f | 복제 hook NodeGuid 다시 매기기, 복사·붙여넣기 frame 시험 | — |
| PF7g0 | 클래스 migrate 등록 칸(ObjectRuntime·생성기·graph 로드) | — |
| PF7g | override 마이그레이션, payload Soft 의존 수집 | PF7g0 |

순서는 표 순서다. 단계마다 상세 → 교차검증 → 구현 → 리뷰 반영이다(PF6과 같다).

### 16.6 PF7a1 상세 — 고아·검토 항목 보존

**추적 항목 표**: `PrefabInstanceRecord`에 `Array<PrefabOverrideEntryRef> unapplied`를 둔다(새 struct `PrefabOverrideEntryRef{PrefabOverrideEntryKind kind; uint32 entry;}` — 진단 `PrefabOverrideIssue`의 kind·entry와 같은 뜻, (kind, entry) 순 정렬·중복 없음). spawn(`SpawnPrefabArchetype` 추적)은 적용 진단 가운데 다음 코드의 항목을 넣는다:

| 코드 | 항목 | 까닭 |
|---|---|---|
| `PrefabOverrideOrphaned` | 값·key·추가·삭제 | 대상 노드·필드가 새 원형에 없다 |
| `PrefabOverrideTypeMismatch` | 값·key | wire가 필드 종류와 맞지 않는다 |
| `PrefabOverrideNeedsReview` | 값·key·추가 | 버전이 다르다(마이그레이션 전) |
| `PrefabAddedNodeParentMissing` | 추가 | 부모 노드가 없다 |

`PrefabReferenceToRemovedNode`(값은 적용하고 null로 씀)와 `PrefabNodeNameConflict`(번호 접미로 적용)는 넣지 않는다. 삭제 항목의 노드가 원형에 없으면 적용 진단이 없고(목적 달성 — 3.7절 표) 옮기지 않는다. 진단 칸이 없는 spawn(issues null)도 표는 채운다(적용 부품이 표지를 따로 낸다). Cooked 구성은 고아면 spawn이 실패하므로(P4-D12) 표가 빈다.

**수집이 옮긴다**: `CapturePrefabPlacement`가 추적 항목의 `overrides`와 `unapplied`를 수집 입력(`PrefabCollectInput::carried` — `{set, entries}`)으로 넘긴다. 수집은 평소 결과를 만든 뒤:

1. 옮길 항목 = `unapplied` 항목 + 그 추가 노드를 부모 사슬에 둔 추가 항목(자손 — 옛 집합 순서 그대로) + 옮길 추가 노드를 주소로 둔 값·key 항목.
2. 주소: 옮긴 항목의 주소(`instancePath`, node)를 다음 집합 주소 표에서 찾고, 없으면 원형 노드 부분 끝에 더한다(추가 노드 주소는 추가 부분 끝에). 주소 표 앞부분은 "수집 때 원형 노드"이므로 원형에 없는 주소가 있어도 형식이 맞다 — 로드한 옛 집합과 같은 모양이다.
3. 평소 결과에 같은 (주소, 경로)·(주소, 경로, key)·추가 NodeGuid가 이미 있으면 평소 결과가 이긴다(노드가 돌아와 다시 적용된 경우 — 사용자가 새로 쓴 값이 맞다). 옮긴 항목은 버린다.
4. 정렬 규칙(13.4절)은 결과 전체에 다시 적용한다 — 같은 상태면 같은 byte다.
5. `typeVersions`: 옮긴 값·key·추가가 쓰는 타입 행은 옛 집합 값 그대로 둔다(검토 판정이 그 버전으로 다시 난다). 지금 수집이 같은 타입을 다른 버전으로 쓰면 그 타입의 옮긴 항목은 계속 검토다(옛 버전 행이 이긴다 — 타입 행은 하나다). 이 충돌은 Warning(`... keeps carried entries for type {Type} at version {Old}`)을 남기고 평소 항목의 버전을 쓴다. 옮긴 항목은 다음 spawn에서 다시 검토 — 마이그레이션(PF7g)이 풀 때까지 남는다.

**명시 override 표**: 명시 열쇠(`PrefabNodeRef` — 주소 Entity)가 지금 원형에 없으면 지금처럼 묻지 않고, 표에서 지우지도 않는다(표 정리는 사용자 Revert — ST). 그러면 노드가 돌아왔을 때 명시 표지도 돌아온다.

**variant·중첩 저장**: 세션 저장(`SavePrefab` variant·중첩 입력)도 `CapturePrefabPlacement`를 거치므로 같은 규칙이다 — 원형에 고아가 남는다. 쿠킹은 고아를 거부한다(PF8).

**지우기**: 사용자가 고아를 지우는 길은 Revert(`PrefabOverrideRevert` — 그 항목 제거)다. Revert는 `unapplied` 항목도 찾을 수 있어야 한다: 대상 주소가 원형에 없을 때 항목 표지로 지우는 `RevertPrefabCarriedEntry(prefabs, instance, entryRef)`를 더한다(추적 항목 `overrides`·`unapplied`에서 그 항목과 매달린 항목을 빼고 — 다시 spawn 없이 — 다음 수집이 옮기지 않게 한다).

**오류·진단**: 옮기기는 새 진단을 내지 않는다(spawn 때 이미 냈다 — 시험은 집합을 직접 본다). 한도: 옮긴 뒤 집합이 `PrefabLimits` 한도를 넘으면 `CapacityExceeded`(평소 수집과 같다).

**시험**(5.3절 PF7 줄의 고아 몫 + 보강):

- `PrefabRebase_OrphanOverrideKeptAndReported`: 노드 X에 값 override를 둔 배치 → prefab에서 X를 지우고 다시 저장 → 레벨 다시 열기(고아 진단) → 레벨 저장 → 저장한 배치 집합에 X 항목이 옛 주소로 남음 → prefab에 X를 돌려놓고 다시 열면 값이 다시 적용됨.
- `PrefabRebase_OrphanAddedComponentKept`: 원형 Actor A에 추가 Component C(값 override 포함) → A를 지운 prefab → 저장한 집합에 C 추가 항목·그 값이 남고 `PrefabAddedNodeParentMissing`.
- `PrefabRebase_ReviewEntryKept`: 타입 버전이 다른 노드의 값 항목이 다시 저장해도 남음.
- `PrefabRebase_ReturnedNodeOverwritesCarried`: 노드가 돌아온 뒤 사용자가 새 값을 쓰고 저장하면 새 값 하나(옮긴 항목 버림).
- `PrefabRebase_CarriedEntryRevert`: `RevertPrefabCarriedEntry` 뒤 저장하면 항목이 없다.
- `PrefabRebase_CarriedDeterministic`: 같은 상태 두 번 저장 → 같은 byte.

### 16.7 PF7a2 상세 — 재생성 전파

**공용 부품**(PrefabEditor Private `PrefabInstanceRespawn.h/.cpp`): PF6e3b `Respawn`을 옮긴다. 입력은 {placements, id, 지금 상태 S(Capture 결과·numbers·Capture 진단), 다음 원형, 다음 기록, 다음 진단, 본문 Level, 제외 Actor(addedRoots), before, current, issues, 세션 갱신 콜백(id 바꾸기·옛 handle Forget — 레벨 인스턴스는 null)}이다. PF6e3b의 세 함수와 아래 두 함수가 부른다. 동작·오류·진단 규칙은 15.29.20–15.29.22절 그대로다.

**`RebasePrefabInstance(PrefabPlacementSync& sync, PrefabInstanceId instance, const PrefabRebaseOptions&, PrefabRebaseResult& out, AssetDiagnostic* failure)`**(새 헤더 `PrefabEditor/PrefabRebase.h`) — 레벨 배치 인스턴스 하나:

1. 검사: 편집 World·Editor 구성(아니면 `Unsupported`), `Settle`, 추적 항목(없으면 `StaleHandle`), 세션 인스턴스면 `InvalidArgument`(세션 인스턴스는 `RebasePrefabEditInstance` — 아래).
2. 다음 원형: `sync.Placements().Archetypes().resolve(asset)` 뒤 집합에 NestedInstance가 있으면 `MakePlacementLayeredArchetype`(층 재료도 다시 해석 — 갈아타는 것이 전파다). `SpawnPrefabPlacement`가 쓰는 길과 같은 함수를 쓴다(Private로 나눠 둘이 공유).
3. 키 비교: `next->ResolvedRevision() == record.resolvedRevision`이면 `out.rebased = false`, id 그대로 성공.
4. S Capture: `sync.FillCaptureInput` → `CapturePrefabPlacement`(PF7a1로 고아를 옮긴다).
5. 공용 부품으로 다시 spawn(다음 기록 = S 그대로, `baseRevision`만 다음 키 — 배치 원소는 다음 저장 sync가 다시 쓴다).
6. `out = {rebased, id(새·되돌린·무효), before}`.

**`RebasePrefabEditInstance(PrefabEditSession&, const PrefabInstanceEditInput&, ...)`**(같은 헤더) — 세션 인스턴스 하나: 다음 원형은 세션 인스턴스 기록으로 다시 해석한다 — variant는 V의 기준 사슬(`PrefabVariantEditGuid` 열쇠 그대로), 중첩은 그 중첩 prefab, 추가 중첩이 있으면 층 재료 전부 다시 해석한 층 원형. 이것이 PF6e3b "층 재료를 갈아타지 않음"(15.29.20 R1)의 반대 — 명시적 전파다. 나머지는 `RespawnPrefabEditInstance`와 같은 길이다.

**`RebasePrefabWorldInstances(PrefabPlacementSync* sync, Span<PrefabEditSession* const> sessions, const PrefabRebaseOptions&, Array<PrefabRebaseResult>& out, AssetDiagnostic* failure)`** — World 하나:

- 대상: `sync`가 있으면 그 World 모든 Level의 추적 인스턴스(`CollectInstances(level)` — 세션 인스턴스 제외), `sessions` 원소마다 `Variant()`·`Nested()` 원소. 순서는 Level 순(Level handle 순)·지역 instanceGuid 순 → 세션 순이다(결정적).
- 인스턴스마다 위 함수. 하나가 실패해도 나머지를 계속하고(전파는 멈추지 않는다 — 3.7절) 결과 원소에 그 오류를 담는다. 반환은 첫 실패 오류(모두 성공이면 성공), `failure`는 첫 실패 진단이다.
- 같은 prefab을 여러 인스턴스가 쓰면 해석은 캐시가 한 번만 한다(키 메모).
- `PrefabRebaseOptions`: `issues`(인스턴스마다 진단을 `PrefabRebaseResult::issues`에 담을지), `before`(undo 상태를 담을지).

**`PrefabRebaseResult`**: `{PrefabInstanceId old, current; bool rebased; ErrorCode error; PrefabInstanceEditState before; Array<PrefabOverrideIssue> issues}`.

**세션 인스턴스의 본문**: 레벨 인스턴스와 같은 Level 규칙(15.29.22절 M1). 세션 인스턴스의 addedRoots는 세션 fill(`PrefabEditSession`)에서 온다 — `RebasePrefabWorldInstances`는 세션마다 세션이 아는 fill(`session.Guids()`·세션이 더한 Actor 표)을 쓴다. 세션이 더한 Actor 표를 세션이 갖고 있지 않으면(지금 PF6e 세션은 호출자 fill) `sessions` 대신 `PrefabInstanceEditInput` 목록을 받는다 — 상세 교차검증에서 정한다.

**순서 문제**: 바깥·안쪽 인스턴스가 함께 바뀌는 경우는 없다 — 레벨 인스턴스의 중첩은 펼친 원형 안(추적 인스턴스 하나)이고, prefab 세션의 중첩·variant는 서로 다른 추적 인스턴스다. 그래서 인스턴스 사이 순서는 결과에 영향이 없다(행 다시 잇기는 인스턴스마다 본문을 다시 훑는다).

**로드 때**: 바꾸지 않는다 — 로드 spawn이 이미 전파다(16.2절). dirty 표시는 `revisionChanged`로 ST가 한다.

**오류**:

- `RebasePrefabInstance`: 상태 불변 — 편집 World·Editor 구성 아님 `Unsupported`, Settle 오류, 추적 항목 없음 `StaleHandle`, 세션 인스턴스 `InvalidArgument`, 해석 오류(공급 오류 그대로 — 지운 prefab `NotFound` 등), 층 원형 오류, Capture 오류, 행 훑기 오류. 파괴 뒤 — 공용 부품 규칙(되돌림 뒤 그 오류, 잃음).
- 해석이 실패한 인스턴스는 옛 원형 그대로 남는다(되돌릴 것이 없다). 결과 원소 오류와 Error 로그.

**시험**(5.3절 PF7 줄 + 보강):

- `PrefabRebase_NonOverriddenFollowsNewBase`·`PrefabRebase_OverriddenKept`: prefab 값 바꿔 저장 → `RebasePrefabWorldInstances` → override 안 한 값은 새 값, 한 값은 그대로.
- `PrefabRebase_StructuralChangeRecreatesWithSameIds`: 노드를 더한 prefab → 재생성, 파생 Entity·`SoftEntityId` 그대로, 레벨 본문 강한·weak 참조가 새 노드로 이어짐.
- `PrefabRebase_SameRevisionNoop`: 키 같음 → `rebased = false`, handle 그대로.
- `PrefabRebase_NestedChangeRebasesOuter`: 레벨 배치 P가 중첩한 Q만 다시 저장 → P 인스턴스 재생성.
- `PrefabRebase_SessionInstances`: prefab 세션의 중첩 N(Q)·variant 편집 인스턴스가 Q 저장 뒤 다시 spawn, 세션 id 갱신.
- `PrefabRebase_FailureKeepsOthers`: 한 인스턴스 다음 spawn 실패(Entity 충돌) → 그것은 되돌림·오류, 다른 인스턴스는 전파됨.
- `PrefabRebase_ResolveFailureLeavesInstance`: prefab 패키지를 지움 → 그 인스턴스 그대로·`NotFound`.
- `PrefabRebase_OrphanAfterRebase`: 노드를 지운 prefab으로 전파 → 고아 진단·`unapplied`, 레벨 저장에 항목 남음(PF7a1과 이어짐).

### 16.8 뒤 단계 메모

- PF7b: staged 다음 상태를 만드는 길은 PF6 펼치기의 임시 Registry 부품(15.16절 1단계)을 쓴다. 단위 비교는 `EncodeFieldUnit` byte 비교다. 추가·삭제 노드가 같아도 추가 노드의 타입이 바뀌면 다른 구조다.
- PF7c–PF7e·PF7f·PF7g0·PF7g: 단계마다 상세를 이 장에 이어 쓴다(500줄 넘으면 나눈다).
