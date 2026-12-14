# prefab 설계 — PF7 전파 구현 명세

[목차](README.ko.md)

## 16. PF7 구현 명세

기준일 2026-12-11(개정 36 — PF7c3 구현 전 확인, 16.29.13절은 [20-Pf7c3Inner](20-Pf7c3Inner.ko.md). 개정 35 — PF7c2c2 SoftEntityId 결정, 16.29.12절은 [19-Pf7c2Apply](19-Pf7c2Apply.ko.md). 개정 34 — PF7c2c1 Apply 마무리 구현, 16.29.12절은 [19-Pf7c2Apply](19-Pf7c2Apply.ko.md). 개정 33 — PF7c2b 열기 apply 입력 구현, 16.29.12절은 [19-Pf7c2Apply](19-Pf7c2Apply.ko.md). 개정 32 — PF7c2a 놓기 override 구현, 16.29.12절. 개정 31 — PF7c2 구현 전 확인, 16.29.12절. 개정 30 — PF7c1 층 나누기·주소 옮기기, 16.29.11절. 개정 29 — PF7c1 분류·고르기 닫힘, 16.29.10절은 [18-Pf7c1Plan](18-Pf7c1Plan.ko.md). 개정 28 — PF7c1 병합 구현, 16.29.9절. 개정 27 — PF7c1 흡수 규칙 리뷰 반영, 16.29.8절. 개정 26 — PF7c1 병합 구현 전 확인, 16.29.7절. 개정 25 — PF7c1 흡수 규칙 구현, 16.29.6절. 개정 24 — PF7c0 구현 전 확인, 16.29.5절. 개정 23 — PF7c 교차검증 반영, 16.29절. 개정 22 — PF7c 상세, 16.28절은 [17-Pf7cApply](17-Pf7cApply.ko.md). 개정 21 — PF7b 리뷰 반영, 16.27절. 개정 20 — PF7b 구현, 16.26절. 개정 19 — PF7b 상세 교차검증 반영, 16.25절. 개정 18 — PF7b 상세, 16.24절은 [16-Pf7bInPlace](16-Pf7bInPlace.ko.md)로 나눔. 개정 17 — PF7a2 재리뷰 반영, 16.23절. 개정 16 — PF7a2a·PF7a2b 리뷰 반영, 16.22절. 개정 15 — PF7a2b 구현, 16.21절. 개정 14 — PF7a2b 구현 전 확인, 16.20절. 개정 13 — PF7a2a 구현, 16.19절. 개정 12 — PF7a2 구현 전 확인, 16.18절. 개정 11 — PF7a1b 리뷰 반영, 16.17절. 개정 10 — PF7a1b 구현, 16.16절. 개정 9 — PF7a1b 구현 전 확인, 16.15절. 개정 8 — PF7a1a 재리뷰 반영, 16.14절. 개정 7 — PF7a1a 리뷰 반영, 16.14절. 개정 6 — PF7a1a 구현, 16.13절. 개정 5 — PF7a1 구현 전 확인: 참조 번호 다시 쓰기 부품 신설·PF7a1a/b 나누기, 16.12절. 개정 4 — PF7a0 리뷰 반영, 16.11절. 개정 3 — PF7a0 구현, 16.10절. 개정 2 — 교차검증 반영, 16.9절). 5.2절 PF7 행과 3.7절(전파·충돌·Apply)을 구현 단위로 나눈다. 3.7절과 달라진 점은 16.4절 결정에 적는다.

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
3. **클래스 migrate 등록 칸과 기본 조회가 없다**: 그래프 로드 옵션 수준의 객체 migrate 콜백은 있지만(`ObjectGraphLoadOptions::migrate` — ObjectGraph.h:466), 타입이 등록하는 마이그레이션은 struct만 있다(`RuntimeStructOps::migrate` — OR/RuntimeTypeOps.h:679-691, [레벨 패키지](../LevelPackage/03-SaveLoad.ko.md) 3장 "클래스 마이그레이션"). prefab 노드는 객체라 3.7절의 "타입 migrate를 부분 Record에 적용"을 지금은 할 수 없다.
4. **spawn에 실패한 배치가 저장 때 사라진다**: 배치 spawn hook(`PrefabLevelPlacements.cpp` OnSpawn)은 실패(prefab 없음·해석 오류 등)를 Error 로그로만 남기고 추적하지 않는다. sync(`PrefabPlacementSync::Collect`)는 추적 인스턴스만 내고 World `SyncLevelPlacements`는 hook 출력으로 배치 표를 통째로 바꾼다 — 다음 레벨 저장에서 그 배치가 진단 없이 지워진다(UE는 에셋 참조가 깨진 Actor를 그대로 둔다).

### 16.3 UE 5.8 대조

UE 5.8.4(`C:\github\UnrealEngine`, commit `f45729c0b6f097038e72b52d366a62baeca3275b`):

- **Level Instance 커밋 뒤 갱신은 재생성이다**: `ULevelInstanceSubsystem::CommitLevelInstanceInternal`(ENG/Private/LevelInstance/LevelInstanceSubsystem.cpp:2627)이 저장 뒤 모든 `UWorld`(`TObjectIterator<UWorld>` :2734)에서 그 world asset의 Level Instance를 모으고(`GetLevelInstances(WorldAssetPackageStr)` :2741) 저마다 `UpdateLevelInstanceFromWorldAsset`(:2760)을 부른다. 그것은 `RequestLoadLevelInstance(this, bForceUpdate = true)`(LevelInstanceInterface.cpp:142-167) — 강제 다시 로드다. 바깥 Level Instance는 `OnCommitChild`(:2899)로 알린다.
- override가 있는 Level Instance의 커밋(`CommitLevelInstancePropertyOverridesInternal` :3133)도 `UpdateLevelInstanceFromWorldAsset`(:3155)로 다시 만든다.
- 값 전파는 두 갈래다(2.8절): 편집기 `FPropertyNode::PropagatePropertyChange`는 값 비교식 제자리 갱신, BP 재컴파일은 차이 재적용식 재생성이다.

Rocks는 UE Level Instance처럼 **재생성을 기본**으로 하고(PF7a), 노드 구조가 같을 때만 제자리 갱신을 최적화로 둔다(PF7b — D7 (a)). 갱신 범위를 "모든 열린 World"로 도는 쪽은 UE와 같되, 도는 주체는 편집기다(16.4절 P7-D5).

### 16.4 결정

- **P7-D1 전파 판정은 해석 키다**: 추적 항목 `resolvedRevision`과 지금 다시 해석한 원형의 `ResolvedRevision()`이 다르면 전파한다. 해석은 배치 공급(`PrefabLevelPlacements::Archetypes()`)이다. 편집기 공급은 키 메모 의존의 contentRevision 대조로 바뀐 기준·중첩·층을 알아챈다(15.13절). 해석 키가 기준 사슬·중첩·타입 지문을 품으므로(12.3·15.3절) 의존 목록을 따로 두지 않는다. 키가 같으면 아무것도 하지 않는다. **층 원형**(추가 중첩이 있는 인스턴스)은 추적 항목 `resolvedRevision`이 기준 키라 G prefab만 바뀌면 놓친다 — 기준 키와 함께 층마다 `LayeredNested()[i].archetype->ResolvedRevision()`을 지금 해석한 그 층 prefab 키와 비교하고, 하나라도 다르면 전파한다.
- **P7-D2 재생성은 PF6e3b 기계를 공용 부품으로 옮겨 쓴다**: `PrefabNestedEditAccess::Respawn`의 몸통(Capture 뒤 단계 — 본문 행 훑기, before, 파괴·Settle, spawn·되돌림, 행 다시 잇기)을 PrefabEditor Private 부품으로 옮기고, 세션 인스턴스와 레벨 배치 인스턴스가 같이 쓴다. 다른 점은 둘이다 — 세션은 id 바꾸기·`Forget`을, 레벨 인스턴스는 호출자에게 새 id만 돌려준다. 레벨 인스턴스의 본문은 그 Level의 Actor 가운데 추적 인스턴스 Actor가 아닌 것과 그 Inner다(15.29.22절 M1과 같은 규칙). 파생 Entity ID가 같으므로 `SoftEntityId`·세이브 참조는 그대로 맞고, 강한·weak 객체 참조는 행으로 다시 잇는다.
- **P7-D3 제자리 갱신은 같은 구조일 때의 최적화다**(PF7b — 16.24절이 고쳤다: 원형 대 원형 차이에서 집합 단위를 빼서 쓰고, 강제 다시 spawn 옵션을 둔다): 같은 구조 = 옛·새 원형의 노드 목록(경로, NodeGuid, 타입 TypeId·스키마 버전)이 같고 다음 집합 적용의 추가·삭제 노드가 지금 인스턴스와 같다. 쓰기는 다음 상태(새 원형 + 지금 집합)를 임시 Registry에 staged로 만들고, 노드마다 단위 인코딩이 다른 단위만 World 쓰기 길(`PathWrite` — setter·변경 통지 CU5)로 쓴다. 객체 정체성·handle·선택·hook 상태가 유지된다. 구조가 다르면 재생성이다(같은 함수 안의 결정적 선택 — 호출자가 고르지 않는다). 3.7절 "현재 값이 옛 원형 값과 같은 단위만" 비교는 지금 집합이 이미 차이를 담으므로 필요 없다 — 지금 집합을 Capture로 새로 뽑기 때문이다.
- **P7-D4 적용하지 못한 항목은 수집이 옮긴다**(PF7a1): 추적 항목이 spawn 때 적용하지 못한 항목의 표(`unapplied`)를 쥐고, 수집이 그 항목과 거기에 매달린 항목을 옛 주소 그대로 다음 집합에 옮긴다. 상세는 16.6절.
- **P7-D5 원형 저장 뒤 갱신은 편집기가 World마다 부른다**(PF7a2): Prefab 모듈은 열린 World 목록을 모르므로, ST 저장 명령이 `SavePrefab` 성공 뒤 열린 편집 World마다 `RebasePrefabWorldInstances`를 부른다(UE 커밋이 모든 World를 도는 것과 같은 범위). 그 World의 모든 추적 인스턴스(레벨 배치, prefab 세션의 중첩·variant)의 키를 다시 보고 다른 것만 다시 spawn한다. 저장한 세션의 World 자신도 돈다(그 세션 안 다른 중첩이 저장한 prefab을 품을 수 있다).
- **P7-D6 undo는 ST가 묶는다**: 전파는 원형 저장 transaction의 일부다. 인스턴스마다 before(`PrefabInstanceEditState` — 옛 원형째)를 결과로 돌려주고, undo 묶음은 ST가 만든다.
- **P7-D7 Apply to source**(PF7c — 16.28절이 길을 고쳤다: 적용 전용 편집 세션을 합친 입력으로 열어 저장): 인스턴스 집합을 원형 편집 세션(별도 편집 World에 연 `OpenPrefabAssetForEditing`)에 적용하고 → `SavePrefab` → 원 World `RebasePrefabWorldInstances` → 올린 항목의 명시 override 열쇠 정리다. `EditScope = "Instance"` 필드 항목은 올리지 않고 남긴다(3.7절, UE `SkipInstanceOnlyProperties`). 적용 대상 handle은 세션 노드 대응(본문 노드 표·중첩 인스턴스 `FindPrefabNode`)이고, 쓰기는 PF4 적용 부품(staged 부분 Record)이다. 추가 노드는 세션 노드가 되며 NodeGuid를 지킨다. 세부는 PF7c 상세에서 정한다.
- **P7-D8 Make variant**(PF7d): 새 `PrefabAsset` V = {base = 인스턴스 prefab, overrides = 인스턴스 집합}을 저장하고, 배치를 V로 바꿔(남는 override는 `EditScope = "Instance"` 항목뿐) 다시 spawn한다. 추가 노드 NodeGuid가 V의 추가 노드 NodeGuid가 되므로 주소와 파생 Entity(`Derive(I, AddressEntity(경로, X))`)가 같다 — 레벨의 `SoftEntityId`·세이브 참조가 그대로 맞는다(P6-D3·P6-D4).
- **P7-D9 Unpack**(PF7e): 인스턴스 Actor를 평범한 Level 본문 Actor로 바꾼다 — Actor `entityGuid`는 지금 파생 값 그대로 굳고(영속 Entity Guid), 추적 항목·장부 칸·생성 출처(인스턴스 출처 표지)를 풀고, Level 배치 원소를 지운다. 행(`expandedReferences`)은 다음 저장에서 평범한 참조가 된다. World에 출처 표지를 바꾸는 API가 필요하다 — PF7e 상세에서 정한다.
- **P7-D10 마이그레이션의 선행은 클래스 migrate 등록 칸이다**(PF7g): ObjectRuntime `RuntimeTypeOps` 클래스 몫 + 생성기 연결(`static Migrate`) + graph 로드 기본 조회(패키지 로더·`LevelBody` 공용 — 레벨 패키지 3장이 "별도 단계"로 둔 것)를 PF7g0으로 둔다. 다른 계획이 맡지 않았고 3.7절 마이그레이션의 전제이기 때문이다. Core 변경이라 리플렉션·메타 세션에 공지한다. 그 뒤 3.7절 부분 Record 절차 그대로다. payload를 풀 때 payload 안 Soft 값 의존 수집(14.7절 한계)도 함께 한다.
- **P7-D11 복제 NodeGuid**(PF7f): 복제한 prefab이 NodeGuid를 그대로 지녀 생기는 frame 겹침 위험(15.16절 2)을 복제 hook이 본문 노드 NodeGuid를 다시 매겨 없앤다. 본문 Actor `entityGuid`·선언 subobject 파생·본문 안 `SoftEntityId`·`crossReferences`·자기 `overrides` 주소가 함께 바뀐다 — 세부는 PF7f 상세에서 정한다(16.34절이 범위를 고쳤다 — 본문 NodeGuid는 다시 매기고, 중첩 배치는 `instanceGuid`·주소를 두고 Entity 틀 머리만 사본에서 파생한다. `crossReferences`는 referrer 번호만, 본문·중첩 집합 `SoftEntityId`는 새 Entity로 바뀐다).

### 16.5 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| PF7a0 | spawn 실패 배치 보존(기록을 들고 sync가 그대로 냄, 다시 시도) | — |
| PF7a1a | 고아·검토 항목 보존 1: Core 참조 번호 다시 쓰기 부품, spawn이 추적 항목 `unapplied`를 채움 | — |
| PF7a1b | 고아·검토 항목 보존 2: 수집 옮기기·번호 다시 매기기, `RevertPrefabCarriedEntry`, 명시 열쇠 | PF7a1a |
| PF7a2 | 재생성 전파(공용 다시 spawn 부품, `RebasePrefabInstance`·`RebasePrefabWorldInstances`) | PF7a1 |
| PF7b | 제자리 갱신(같은 구조 판정, staged 다음 상태, 단위 차이 쓰기) | PF7a2, CU5 |
| PF7c | Apply to source(PF7c0–PF7c3 — 16.28.12절) | PF7a2 |
| PF7d | Make variant | PF7a2 |
| PF7e0 | ObjectRegistry 생성 출처 바꾸기 API(Core) | — |
| PF7e | Unpack | PF7a2, PF7e0 |
| PF7f | 복제 hook NodeGuid 다시 매기기, 복사·붙여넣기 frame 시험 | — |
| PF7g0 | 클래스 migrate 등록 칸(ObjectRuntime·생성기·graph 로드 — 상세 [16.35절](27-Pf7g0ClassMigrate.ko.md)) | — |
| PF7g | override 마이그레이션, payload Soft 의존 수집(상세 [16.36절](28-Pf7gOverrideMigration.ko.md) — g1·g2) | PF7g0 |

순서는 표 순서다. 단계마다 상세 → 교차검증 → 구현 → 리뷰 반영이다(PF6과 같다).

### 16.6 PF7a1 상세 — 고아·검토 항목 보존

**추적 항목 표**: `PrefabInstanceRecord`에 `Array<PrefabOverrideEntryRef> unapplied`를 둔다(새 struct `PrefabOverrideEntryRef{PrefabOverrideEntryKind kind; uint32 entry;}` — 진단 `PrefabOverrideIssue`의 kind·entry와 같은 뜻, (kind, entry) 순 정렬·중복 없음). spawn(`SpawnPrefabArchetype` 추적)은 적용 진단 가운데 다음 코드의 항목을 넣는다:

| 코드 | 항목 | 까닭 |
|---|---|---|
| `PrefabOverrideOrphaned` | 값·key·추가 | 대상 노드·필드가 새 원형에 없다 |
| `PrefabOverrideTypeMismatch` | 값·key | wire가 필드 종류와 맞지 않는다 |
| `PrefabOverrideNeedsReview` | 값·key·추가 | 버전이 다르다(마이그레이션 전) |
| `PrefabAddedNodeParentMissing` | 추가 | 부모 노드가 없다 |

추가 항목은 노드를 만들지 않았을 때만 넣는다. 노드를 만든 뒤 그 Record 적용이 실패한 추가 항목(형식 불일치 진단 — 모르는 멤버는 decode가 건너뛴다)은 넣지 않는다: 노드가 있어 수집이 그 노드를 다시 찍으므로 옮길 대상이 아니고, 실패한 멤버 값은 잃는다(값 항목은 사라진 필드도 옮기는 것과 다르다 — 결정, 16.14절).

`PrefabReferenceToRemovedNode`(값은 적용하고 null로 씀)와 `PrefabNodeNameConflict`(번호 접미로 적용)는 넣지 않는다. 삭제 항목의 노드가 원형에 없으면 적용 진단이 없고(목적 달성 — 3.7절 표) 옮기지 않는다 — 그 노드가 원형에 돌아오면 삭제도 사라진다(의도 — 지운 노드를 지우던 기록은 목적을 다했다, 시험으로 단언). 부모가 빠진 추가 노드의 자손은 저마다 `PrefabAddedNodeParentMissing`을 받고(적용 부품 — 부모 없음은 자손에 이어진다), 검토 노드의 자손도 같다 — 표는 집합(정렬·중복 없음)이라 같은 항목이 두 번 들어가지 않는다. Cooked 구성에서 spawn을 거부하는 코드 묶음(`PrefabOverrideApply.cpp`의 rejected 판정)과 이 표의 코드는 같다. 진단 칸이 없는 spawn(issues null)도 표는 채운다(적용 부품이 표지를 따로 낸다). Cooked 구성은 고아면 spawn이 실패하므로(P4-D12) 표가 빈다.

**수집이 옮긴다**: `CapturePrefabPlacement`가 추적 항목의 `overrides`와 `unapplied`를 수집 입력(`PrefabCollectInput::carried` — `{set, entries}`)으로 넘긴다. 수집은 평소 결과를 만든 뒤:

1. 옮길 항목 = `unapplied` 항목(표가 자손과, 만들지 않은 추가 노드를 주소로 둔 값·key를 이미 품는다). 표에 없는 값·key는 옮기지 않는다 — 사용자가 `RevertPrefabCarriedEntry`로 뺀 항목이다(개정 11, 16.17절).
2. **합치는 시점**: 옮긴 항목은 편집 범위 검사(`ReportEditScope` — 원형 노드 값만 보고 "주소 k = 원형 노드 k-1"을 가정한다)가 끝난 뒤에 합친다. 옮긴 항목의 편집 범위는 처음 수집 때 이미 판정했다. 옮긴 추가 노드의 값·key는 그 검사를 지나지 않는다(지나면 범위 밖 색인·Fatal).
3. **주소와 번호 다시 매기기**: 옮긴 원형 주소(지금 원형에 없는 (`instancePath`, node))는 추가 노드에 번호를 매기기(`CollectAdded`) **전에** 원형 노드 부분 끝에 넣는다 — 뒤에 넣으면 추가 부분 번호가 밀려 평소 항목과 옮긴 항목의 payload 참조(주소 번호로 인코딩)가 다른 노드를 가리킨다. 옮긴 추가 노드는 추가 부분 끝에 둔다. 그 뒤 옛 번호 → 새 번호 표를 만들어 옮긴 항목의 주소 번호, 추가 노드 `parent`, `removed`, payload 안 노드 참조 번호를 모두 고친다(payload는 아래 "참조 번호 다시 쓰기" 부품으로 — 표가 항등이면 payload는 byte 그대로 옮긴다). 주소 표 앞부분은 "수집 때 원형 노드"라 원형에 없는 주소가 있어도 검증(`PrefabOverride.cpp` — 정렬·유일·removed ≤ archetypeNodes)을 지난다.
4. **평소 결과가 이기는 단위**: 값은 (주소, 단위 경로), key는 (주소, 단위 경로, keyKind, key), 추가는 NodeGuid다. 같은 단위가 평소 결과에 있으면 옮긴 그 항목만 버린다(노드가 돌아와 사용자가 새로 쓴 값). 같은 노드의 다른 단위 항목은 옮긴다.
5. 정렬 규칙(13.4절)은 결과 전체에 다시 적용한다 — 같은 상태면 같은 byte다.
6. **`typeVersions` 충돌은 옮긴 항목을 버리고 크게 알린다**: 타입 행은 타입마다 하나라 항목마다 버전을 둘 수 없다. 옮긴 항목이 쓰는 타입 행은 옛 집합 값으로 둔다. 지금 수집이 같은 타입을 다른 버전으로 쓰면(타입이 바뀐 뒤 사용자가 같은 타입 노드를 새로 고침) 그 타입의 옮긴 항목을 버린다 — 옛 버전을 쓰면 새 항목이 모두 검토가 되고, 새 버전을 쓰면 옛 payload를 새 버전으로 적용하는 조용한 오적용이다. 버릴 때 Error 로그(`Prefab {Prefab} instance {Instance} drops {Count} carried entries of type {Type} at version {Old}; current entries use version {New}`)와 항목마다 `PrefabOverrideNeedsReview` 진단(entry `PrefabOverrideBodyEntry`, path `PrefabIssueNoPath`, node = 대상)을 남긴다. 마이그레이션(PF7g)이 들어오면 검토 항목이 spawn 때 마이그레이션되어 이 충돌이 생기지 않는다.

**참조 번호 다시 쓰기**(PF7a1a, 구현 전 확인으로 고침): 처음 상세가 기댄 "공용 wire 참조 다시 쓰기 부품"은 없다. 참조 wire는 U32 번호뿐이라 wire만으로는 참조와 `uint32` 값을 가를 수 없다(`RewriteRecordGuids`가 wire만 보는 것은 struct schema id가 wire에 있는 Guid 멤버라서다). 그래서 Core ObjectSerialization에 스키마를 따라 걷는 부품을 새로 둔다:

- `RewriteUnitReferences(scratch, types, lease, path, slot, wireType, payload, map, user)` — 값 항목 단위(`slot` = `Whole`, `MakeUnitRecord`와 같은 경로 풀이: 최상위 필드, 그 뒤 비Atomic struct 멤버)와 Map 값 칸 하나(`slot` = `MapValue`, path 끝이 Map 필드면 그 값 종류)를 받는다. 지금 key 항목 값은 참조를 담지 않는다(`IsPrefabKeyedMapValueKind`에 참조·struct가 없다) — PF7a1b는 key 항목 payload를 다시 쓰지 않고, `MapValue` 칸은 일반 부품으로 둔다. `RewriteRecordReferences(scratch, types, record, map, user)` — 추가 노드 Record 전체(헤더 schema의 타입). 둘 다 `ObjectRecord.cpp` `RewriteRecordGuids` 걷기를 본떠 FieldSchema `ValueKind`로 내려간다: `ObjectReference`·`WeakObjectReference`(U32 — 0은 null이라 map을 부르지 않는다), `Array`·`StaticArray`(원소 종류 — ValueArray U32 또는 RecordList), `Optional` 안, `Map` 값(참조는 Map 키·Set 원소가 될 수 없다 — `ValueKindTableEntry`), struct Record 멤버, `InstancedStruct`(wire의 타입으로). 길이가 바뀌지 않는 제자리 덮어쓰기다. map은 `Result<uint32>(uint32 wire, void* user)`이고 같은 값을 돌려주면 바꾸지 않는다.
- 결과 `{changed, unknownMembers, versionMismatches, changedInMismatched}`: Record 멤버 필드 ID가 지금 스키마에 없으면 건드리지 않고 센다(옛 스키마 payload — 검토 항목). 객체·struct Record 머리 버전이 지금 스키마 버전과 다르면 `versionMismatches`로 센다(지금 스키마로 걸으므로 같은 필드 ID가 정수 ↔ 참조로 바뀌었으면 wire가 같은 U32라 잘못 바꿀 수 있다). 단위 입구는 payload에 버전이 없어 세지 않는다 — 수집이 단위 타입의 `typeVersions` 행과 지금 버전을 비교해 같은 규칙으로 판단한다. 단계의 wire(Map은 키·값 모두)가 스키마와 다르면 `TypeMismatch`, InstancedStruct 내용 머리가 struct가 아닌 타입이면 `CorruptData`. 바꿀 자리를 모두 걷은 뒤 한 번에 쓰므로 어느 오류든 버퍼는 그대로다.
- 수집의 쓰임: 표가 항등이 아니고 다시 쓰기가 실패하거나 `unknownMembers ≠ 0`이거나 버전이 다른 자리에서 실제로 참조를 바꿨으면(Record 입구 `changedInMismatched ≠ 0` — 버전이 다른 Record 안에서 바꾼 참조 수, 단위 입구는 `typeVersions` 행 ≠ 지금 버전이고 `changed ≠ 0`; 버전만 다르고 바꾼 참조가 없는 검토 항목은 옮긴다)(모르는 멤버 안 번호가 다른 노드를 가리키게 된다 — 조용한 오적용) 그 옮긴 항목을 버리고 Error 로그(`Prefab {Prefab} instance {Instance} drops a carried entry whose node references cannot be renumbered ({Error})`)와 `PrefabOverrideNeedsReview` 진단(규칙 6과 같은 모양)을 남긴다. 옛 번호가 새 표에 없으면(가리키던 노드가 옮겨지지도 않음) 0(null)으로 쓰고 `PrefabReferenceToRemovedNode` 진단이다. 버리기 전에 wire만 보는 판정을 한 번 더 한다 — 바뀔 번호가 없으면 byte 그대로 옮긴다(개정 11, 16.17절).
- 단위 스키마: 지금 원형에 있는 노드면 그 노드 타입, 지금 원형에 없는 원형 주소면 옛 집합 `typeVersions` 행 타입 가운데 (상속 포함) 필드에 `path[0]`이 있는 타입(필드 ID는 전역 유일 — 리플렉션 stable ID), 추가 노드 Record는 헤더 schema다. 타입을 찾지 못하면(등록 해제된 타입) 표가 항등이 아닐 때만 위처럼 판정한다(wire 판정 — 16.17절).

**명시 override 표**: 명시 열쇠(`PrefabNodeRef` — 주소 Entity)가 지금 원형에 없으면 지금처럼 묻지 않고, 표에서 지우지도 않는다(표 정리는 사용자 Revert — ST). 그러면 노드가 돌아왔을 때 명시 표지도 돌아온다.

**variant·중첩 저장**: 세션 저장(`SavePrefab` variant·중첩 입력)도 `CapturePrefabPlacement`를 거치므로 같은 규칙이다 — 원형에 고아가 남는다. 쿠킹은 고아를 거부한다(PF8).

**지우기**: 사용자가 고아를 지우는 길은 Revert다. 대상 주소가 원형에 없어 지금 Revert가 찾지 못하므로 `RevertPrefabCarriedEntry(prefabs, instance, entryRef)`를 더한다 — 추적 항목 `unapplied`에서만 그 항목(추가 항목이면 그 자손·그 노드 주소 값·key 표지까지)을 뺀다. `overrides`는 바꾸지 않는다(`record.added`와 `overrides.added`의 평행, "overrides = spawn한 집합" 불변, `FindAddedSubobject`가 그것에 기댄다). 다음 수집이 옮기지 않으므로 사라진다. `PrefabWorld`에 `unapplied`를 고치는 좁은 API(`ForgetUnappliedEntry`)를 둔다.

**오류·진단**: 옮기기는 새 진단을 내지 않는다(spawn 때 이미 냈다 — 시험은 집합을 직접 본다). 예외는 버리는 경우다(규칙 6 버전 충돌, 번호를 다시 쓸 수 없는 payload — 위 참조 번호 다시 쓰기). 한도: 옮긴 뒤 집합이 `PrefabLimits` 한도를 넘으면 `CapacityExceeded`(평소 수집과 같다).

**시험**(5.3절 PF7 줄의 고아 몫 + 보강). PF7a1a:

- `ObjectRecord_RewriteReferencesAllPositions`(Core): 필드·ReadOnly·weak 필드·struct 멤버·정적 배열·StructRefArray 원소·ObjectRefArray·ObjectRefMap 값·중첩 struct 안 참조가 모두 바뀌고 정수 값은 그대로, 바꾼 수, 항등 표는 byte 그대로(두 번호 매기기로 encode한 Record의 byte 대조).
- `ObjectRecord_RewriteReferencesEventBindings`(Core): 이벤트 바인딩 기록(events 참 encode)의 대상 번호.
- `ObjectRecord_RewriteReferencesNestedWeak`(Core): 강한 참조를 담을 수 없는 자리(Optional 내부·Map 값 struct·InstancedStruct 내용·그 배열·struct 정적 배열)의 weak 참조, 단위 입구도 같음(fixture `WeakNestHolder`), `MapValue` struct 값, InstancedStruct 내용 머리가 등록되지 않은 타입(풀 수 없는 자리)·클래스(`CorruptData`), 옛 버전 Record의 `versionMismatches`, map이 0을 돌려주면 null.
- `ObjectRecord_RewriteReferencesSkipsNonReferences`(Core): 빈 Optional·InstancedStruct·Map·배열, 바이트 배열 안 U32처럼 보이는 byte는 map을 부르지 않음.
- `ObjectRecord_RewriteReferencesUnitPath`(Core): 단위 경로(최상위·컨테이너 필드·struct 멤버 끝·Map 필드 값 칸) 입구가 Record 입구와 같은 결과, null 값은 map을 부르지 않음.
- `ObjectRecord_RewriteReferencesUnknownAndMismatch`(Core): 모르는 멤버는 건드리지 않고 `unknownMembers`로 셈, 스키마와 다른 wire(Map 키 포함)는 `TypeMismatch`, 손상 Record·잘린 값 `CorruptData`, map 오류 전파와 그 뒤 버퍼 그대로(둘째 호출에서 실패해도), 등록되지 않은 헤더 타입 `NotFound`, 인자·경로 오류.
- `PrefabRebase_UnappliedRecorded`: 고아 값·key·추가, 타입 불일치, 검토, 부모 없는 추가(자손 포함) 항목이 추적 항목 `unapplied`에 (kind, entry) 순·중복 없이 들고, `PrefabReferenceToRemovedNode`·이름 충돌·원형 노드 삭제는 들지 않음, issues null spawn도 같음, 추적 안 함 spawn은 표 없음, override 없는 추적 spawn은 빈 표, 만들지 않은 추가 노드를 겨눈 값 항목은 들고 노드를 만든 추가 항목의 Record 형식 불일치는 들지 않음.

PF7a1b:

- `PrefabRebase_OrphanOverrideKeptAndReported`: 노드 X에 값 override를 둔 배치 → prefab에서 X를 지우고 다시 저장 → 레벨 다시 열기(고아 진단) → 레벨 저장 → 저장한 배치 집합에 X 항목이 옛 주소로 남음 → prefab에 X를 돌려놓고 다시 열면 값이 다시 적용됨.
- `PrefabRebase_OrphanAddedComponentKept`: 원형 Actor A에 추가 Component C(값 override 포함) → A를 지운 prefab → 저장한 집합에 C 추가 항목·그 값이 남고 `PrefabAddedNodeParentMissing`.
- `PrefabRebase_ReviewEntryKept`: 타입 버전이 다른 노드의 값 항목이 다시 저장해도 남음.
- `PrefabRebase_ReviewEntryRenumbered`: 사라진 노드 주소를 옮겨 넣어 번호 표가 항등이 아닐 때, 정수만 담은 검토 값 항목은 남고, 다시 매길 참조를 담은 검토 항목(값 단위·추가 노드 Record)은 Error 로그·검토 진단과 함께 버려짐.
- `PrefabRebase_UnappliedLayered`: 층 원형(추가 중첩 G) spawn에서 [G, 사라진 노드]를 겨눈 고아 항목이 표에 들고, 저장이 그 주소째 옮기며, 그 집합으로 다시 놓아도 표에 듦.
- `PrefabRebase_UnappliedBatch`: 한 번에 여러 인스턴스를 추적 spawn(`SpawnPrefabBatch`)할 때 인스턴스별 `unapplied` 표가 섞이지 않음(깨끗한·검토·고아 집합).
- `PrefabRebase_CarriedInputContract`: set 없는 항목·범위 밖 번호·삭제 종류는 `InvalidArgument`이고 out이 빔, 빈 항목은 옮기지 않음.
- `PrefabRebase_ReturnedNodeOverwritesCarried`: 노드가 돌아온 뒤 사용자가 새 값을 쓰고 저장하면 새 값 하나(옮긴 항목 버림).
- `PrefabRebase_CarriedEntryRevert`: `RevertPrefabCarriedEntry` 뒤 저장하면 항목이 없다.
- `PrefabRebase_CarriedDeterministic`: 같은 상태 두 번 저장 → 같은 byte.
- `PrefabRebase_CarriedRenumbersPayload`: 옮긴 원형 주소를 넣은 뒤 평소 추가 노드를 가리키는 payload 참조·옮긴 추가 노드 `parent`·옮긴 값의 참조가 새 번호로 맞는 노드를 가리킴(다시 spawn해 대상 대조).
- `PrefabRebase_CarriedAddedValuesNoFatal`: 옮긴 추가 노드에 값·key 항목이 있어도 수집이 편집 범위 검사 없이 지나감.
- `PrefabRebase_CarriedVersionConflictDropped`: 같은 타입의 옛 버전 옮긴 항목과 새 버전 평소 항목 → 옮긴 항목 버림·Error 로그·검토 진단.
- `PrefabRebase_RevertCarriedKeepsRecord`: `RevertPrefabCarriedEntry` 뒤 `record.added`·`overrides.added` 평행과 `FindAddedSubobject` 유지.
- `PrefabRebase_RemovedEntryForgottenWhenNodeReturns`: 원형에서 사라진 노드의 삭제 항목은 옮기지 않아, 노드가 돌아오면 삭제도 없음.
- `PrefabRebase_CarriedFieldUnitWins`: 같은 노드의 두 필드를 옮긴 뒤 노드가 돌아와 한 필드만 새로 쓰면 그 필드는 새 값, 다른 필드는 옮긴 값.

### 16.6a PF7a0 상세 — spawn 실패 배치 보존

- **지금 동작 정정**(구현 전 확인): 16.2 빈틈 4의 "저장 때 사라진다"는 실제로는 막혀 있다 — `OpenLevel`(LevelAssetsEditor `LevelEditing.cpp`)이 `failedPlacements ≠ 0`이면 패키지를 읽기 전용으로 둔다(6.6절 LP-W9). 그래서 진짜 빈틈은 "깨진 prefab 참조 하나가 레벨 전체를 저장 못 하게 잠근다"이다(UE는 깨진 참조 Actor를 둔 채 저장한다). PF7a0은 보관으로 손실을 막고 그 잠금을 푼다.
- **보관**: `PrefabLevelPlacements`가 spawn hook(`OnSpawn`)이 펼치지 못한 원소의 사본(`InstancedStruct` — 원래 원소 byte 그대로)을 Level handle과 함께 쥔다(`failed_` — instanceGuid GuidLess 순, 새 항목은 같은 Guid 뒤(upper bound)에 넣어 비었거나 같은 Guid인 서로 다른 원소도 따로 남고 같은 Guid끼리는 원래 원소 순서다). 편집 undo 등 `SpawnPrefabPlacement` 직접 호출의 실패는 넣지 않는다(호출자가 기록을 쥐고 오류를 받는다 — 넣으면 되돌린 인스턴스와 겹친다). 사본을 만들거나 보관 표에 넣지 못하면(할당 실패) Error 로그 뒤 나머지 원소를 펼치고 spawn hook이 그 오류를 돌려준다 — World가 그 Level에 보관 못 한 표지(아래 `unkeptPlacements`)를 두어 열기가 읽기 전용이고 Save 목적 sync가 거부된다(저장이 배치를 조용히 지우지 않게, 레벨을 다시 열면 풀린다). 표지를 Prefab 쪽 배열에 두면 그 배열 할당도 실패할 수 있어 World Level 레코드 칸(할당 없음)에 둔다. 이때 World는 그 타입 원소를 모두 실패로 센다(펼친 것도 — 보수적).
- **빈 원소**: 로드는 모르는 struct 원소를 거부하고(`UnknownStructTypePolicy::Reject` 기본 — 시험 밖에서 바꾸는 곳이 없다) `SetLevelPlacements`·저장은 빈 원소를 받지 않으므로, 빈 원소는 손으로 고친 파일에서만 온다. 그래서 World sync가 Warning(`LevelPlacementEmptyDropped`) 뒤 버리는 지금 규칙을 둔다(결정 — 보관하지 않는다).
- **정리**: World에는 Level 파괴 통지가 없다. 보관 항목은 Level 레코드가 없어지면(`World::GetLevelAsset` StaleHandle) 다음 보관·다시 시도 때 지운다(조회는 없어진 Level을 0으로 본다). handle은 세대가 있어 새 Level과 섞이지 않는다.
- **sync**: `PrefabPlacementSync::Collect`가 추적 인스턴스 기록과 그 Level의 보관 사본(`PrefabLevelPlacements::CollectFailed`)을 지역 instanceGuid GuidLess 순으로 섞어 낸다(같은 Guid면 추적 먼저 — 같은 상태면 같은 byte). Save 목적이어도 보관 사본의 NestedInstance 검사는 하지 않는다(레벨에서 읽은 원소라 이미 규칙을 지났다). sync 몫이 없는 World(게임)는 지금처럼 원소를 그대로 옮겨 적는다(보관 사본을 더하지 않는다 — 겹친다).
- **읽기 전용 판정**: `OpenLevel`은 `failedPlacements`만으로 읽기 전용을 정하지 않는다(Warning 로그만). World 배치 hook 계약에 넣는다: sync를 묶은 hook은 spawn이 펼치지 못한 원소를 sync에서 원래 byte 그대로 다시 내거나 Save sync를 거부한다. sync 없는 타입·hook 없는 타입은 World가 원소를 그대로 둔다(지금 규칙). sync가 묶인 타입의 spawn hook이 통째로 실패하면(오류·원소 수보다 큰 실패 수·hook 중 Level이 사라짐) hook이 어느 원소를 보관했는지 알 수 없으므로 World가 그 Level 레코드에 보관 못 한 수(`unkeptPlacements`)를 두고 Save 목적 sync를 `DependencyFailed`(Error 로그)로 거부한다 — `World::GetUnkeptLevelPlacements`로 읽고 `OpenLevel`은 그 수가 0이 아니면 처음부터 읽기 전용이다(`LevelOpenResult::unkeptPlacements` — 편집한 뒤 저장에서야 막히지 않게, 6.6절 LP-W9). Tryout 목적은 받는다 — 그 sync가 편집 World의 메모리 배치 기록을 hook 출력으로 바꿔 보관 못 한 원소가 메모리에서 빠지지만 표지가 남아 저장은 계속 거부되므로 파일은 잃지 않는다(다시 열면 맞는다, 의도). `SetLevelPlacements`가 기록을 통째로 정하면 풀리며, 다음 `SpawnLevelPlacements`가 다시 매긴다(원소가 없으면 0). 다만 `failedPlacements`와 `orphanedReferences`가 함께 0이 아니면 읽기 전용이다 — 고아 행이 펼치지 못한 배치의 노드를 가리켰을 수 있고(편입이 어느 배치 몫인지 세지 않는다) 저장하면 그 weak가 null로 남는다. 고아가 다른 까닭(지운 Actor 등)일 수도 있는 보수적 근사다. 기존 시험 기대값(`LevelPlacementEditing_SaveSyncsAndOpenExpands` 끝 둘, `PrefabPlacement_OpenWarnsOnRevisionAndSkipsFailedPlacement`)을 읽기 전용 아님으로 고친다(`PrefabPlacement_ExpandedReferencesRoundTrip`의 hook 없는 열기는 고아가 있어 읽기 전용 그대로).
- **다시 시도**: `RetryFailedPrefabPlacements(placements, level)` → 아직 펼치지 못한 보관 수. 보관 사본마다(GuidLess 순) `SpawnPrefabPlacement`를 다시 부르고 성공한 것은 보관에서 뺀다. 실패는 Error 로그(`PrefabPlacementSpawnFailed`) 뒤 보관 유지. 보관하지 못한 원소는 다시 시도할 수 없다(레벨을 다시 연다). 다시 시도 동안 보관 표는 바뀌지 않는다(`SpawnPrefabPlacement`는 배치 hook을 부르지 않는다 — 안에서 `KeepFailed`가 불리면 Fatal). 오류: 이 World의 Level이 아님 StaleHandle, 파괴 대기 Level Destroyed(`World::CheckPlacementLevel` — 배치 API와 같은 검사). `RebasePrefabWorldInstances`가 처음에 부른다(prefab을 되살린 저장 뒤 자동으로 돌아옴).
- **한계**: 다시 시도로 펼친 배치는 열 때 고아가 된 weak 참조 행을 되살리지 않는다(행은 편입 때 이미 null — 레벨을 다시 열어야 이어진다). 근본 해결(weak가 SoftEntityId를 쥐고 늦게 이어짐)은 뒤 항목이다.
- **버리기(계획)**: 보관 배치를 사용자가 지우는 `DiscardFailedPrefabPlacement(placements, level, instanceGuid)`와 그 undo는 Strata 배치 편집(Level 배치 목록 UI)과 함께 넣는다 — 지금은 레벨 파일을 고치거나 prefab을 되살리는 길만 있다.
- **진단**: 보관할 때 지금 Error 로그(`PrefabPlacementSpawnFailed`) 그대로, `PrefabPlacementStats::failed`도 그대로다(다시 시도 실패도 센다). 보관 수 `PrefabLevelPlacements::FailedCount(level)`(uint32, 보관하지 못한 원소 제외).
- **시험**: `PrefabPlacement_FailedSpawnKeptOnSave`(없는 prefab 배치 → 읽기 전용 아님 → 레벨 저장·다시 읽기 → 원소가 byte 그대로 남음), `PrefabPlacement_FailedSpawnRetried`(prefab을 만든 뒤 다시 시도 → 추적 인스턴스, 보관 빔, 없어진 Level은 StaleHandle·보관 지움, 파괴 대기 Level은 Destroyed), `PrefabPlacement_FailedSpawnOrderDeterministic`(추적·보관 섞인 저장 순서가 instanceGuid 순, 두 번 저장 같은 byte), `PrefabPlacement_FailedSpawnDuplicateGuidsKept`(빈 Guid 둘·같은 Guid 둘이 모두 남고 다시 열어 저장해도 같은 byte), `PrefabPlacement_FailedSpawnUnkeptRefusesSave`(원형 공급이 allocator를 실패로 돌려 보관 사본 할당 실패 → 열기 읽기 전용·`unkeptPlacements` 1·보관 0·Save sync DependencyFailed·메모리 원소 그대로), `LevelPlacementEditing_SaveSyncsAndOpenExpands`의 sync 묶인 hook 오류 블록(열기 읽기 전용, Save sync DependencyFailed, 레벨 저장 거부, Tryout 받음, SetLevelPlacements로 풀림).

### 16.7 PF7a2 상세 — 재생성 전파

**공용 부품**(PrefabEditor Private `PrefabInstanceRespawn.h/.cpp`): PF6e3b `Respawn`을 옮긴다. 입력은 {placements, id, 지금 상태 S(Capture 결과·numbers·Capture 진단), 다음 원형, 다음 기록, 다음 진단, 본문 Level, 제외 Actor(addedRoots), before, current, issues, 세션 갱신 콜백(id 바꾸기·옛 handle Forget — 레벨 인스턴스는 null)}이다. PF6e3b의 세 함수와 아래 두 함수가 부른다. 동작·오류·진단 규칙은 15.29.20–15.29.22절 그대로다.

**`RebasePrefabInstance(PrefabPlacementSync& sync, Span<PrefabEditSession* const> sessions, PrefabInstanceId instance, const PrefabRebaseOptions&, PrefabRebaseResult& out, AssetDiagnostic* failure)`**(새 헤더 `PrefabEditor/PrefabRebase.h`) — 레벨 배치 인스턴스 하나:

1. 검사: 편집 World·Editor 구성(아니면 `Unsupported`), `Settle`, 추적 항목(없으면 `StaleHandle`), `sessions` 가운데 하나의 `Variant()`·`Nested()` 원소면 `InvalidArgument`(세션 인스턴스는 `RebasePrefabEditInstance` — 아래. 추적 항목에는 세션 표지가 없으므로 호출자가 세션 목록을 준다).
2. 다음 원형: `SpawnPrefabPlacement`가 쓰는 해석 길(배치 공급 resolve + 집합에 NestedInstance가 있으면 층 재료 전부 다시 해석한 `MakePlacementLayeredArchetype`)을 Private 함수로 나눠 그대로 쓴다 — 갈아타는 것이 전파다.
3. 키 비교(P7-D1): 기준 키와 층마다 키가 모두 같으면 `out.rebased = false`, id 그대로 성공.
4. S Capture: `sync.FillCaptureInput` → `CapturePrefabPlacement`(PF7a1로 고아를 옮긴다).
5. 공용 부품으로 다시 spawn(다음 기록 = S 그대로, `baseRevision`만 다음 키 — 배치 원소는 다음 저장 sync가 다시 쓴다).
6. `out = {rebased, id(새·되돌린·무효), before}`.

**`RebasePrefabEditInstance(PrefabEditSession&, const PrefabInstanceEditInput&, ...)`**(같은 헤더) — 세션 인스턴스 하나: 다음 원형은 세션 인스턴스 기록으로 다시 해석한다 — variant는 V의 기준 사슬(`PrefabVariantEditGuid` 열쇠 그대로), 중첩은 그 중첩 prefab, 추가 중첩이 있으면 층 재료 전부 다시 해석한 층 원형. 해석은 레벨 인스턴스와 같은 Private 길이다. 이것이 PF6e3b "층 재료를 갈아타지 않음"(15.29.20 R1)의 반대 — 명시적 전파다. 나머지는 `RespawnPrefabEditInstance`와 같은 길이다.

**세션 fill**: 세션은 자기가 더한 최상위 Actor(addedRoots)를 모른다(PF6e — 호출자 fill). 그래서 `PrefabPlacementInputs::fill`과 대칭인 세션 입력 콜백 `PrefabSessionInputs{fill(PrefabEditSession&, PrefabInstanceId, PrefabInstanceEditInput&, user), user}`를 받는다. fill이 없으면 addedRoots 없이(세션 guids만) Capture한다.

**`RebasePrefabWorldInstances(PrefabPlacementSync* sync, Span<PrefabEditSession* const> sessions, const PrefabSessionInputs& sessionInputs, const PrefabRebaseOptions&, Array<PrefabRebaseResult>& out, AssetDiagnostic* failure)`** — World 하나:

- 먼저 `sync`가 있으면 Level마다 `RetryFailedPrefabPlacements`(PF7a0).
- 대상: `sync`가 있으면 그 World 모든 Level의 추적 인스턴스(`CollectInstances(level)` — 세션 인스턴스 제외), `sessions` 원소마다 `Variant()`·`Nested()` 원소.
- **순서**(결정적): Level은 Level 에셋 AssetId 순(handle 순은 실행마다 같다는 보장이 없다), 그 안은 지역 instanceGuid 순, 그다음 세션 순(인자 순)·세션 안 Variant → Nested 순.
- **키 먼저**: 대상마다 다음 원형을 해석하고 키를 비교해 바뀐 것만 남긴다. 같은 prefab은 캐시가 한 번 해석한다(키 메모).
- **본문 훑기는 Level마다 한 번**: 바뀐 인스턴스가 있는 Level마다 본문(그 Level Actor 가운데 추적 인스턴스 Actor도 바뀐 인스턴스들의 addedRoots도 아닌 것)을 한 번 훑고, 행을 대상 인스턴스별로 나눈다(대상 handle → (인스턴스, 주소 번호) 표). 인스턴스마다 다시 spawn하고 자기 행을 다시 잇는다. 같은 Level 밖 본문의 weak handle(다른 Level 객체가 쥔 weak)은 훑지 않는다 — 다른 Level은 Entity로 가리킨다(`SoftEntityId`)는 레벨 규칙이 전제다.
- 인스턴스 하나가 실패해도 나머지를 계속하고(전파는 멈추지 않는다 — 3.7절) 결과 원소에 그 오류를 담는다. 반환은 첫 실패 오류(모두 성공이면 성공), `failure`는 첫 실패 진단이다.
- `PrefabRebaseOptions`: `issues`(인스턴스마다 진단을 `PrefabRebaseResult::issues`에 담을지), `before`(undo 상태를 담을지).

**`PrefabRebaseResult`**: `{PrefabInstanceId old, current; bool rebased; ErrorCode error; PrefabInstanceEditState before; Array<PrefabOverrideIssue> issues}`.

**세션 인스턴스의 본문**: 레벨 인스턴스와 같은 Level 규칙(15.29.22절 M1).

**순서 문제**: 바깥·안쪽 인스턴스가 함께 바뀌는 경우는 없다 — 레벨 인스턴스의 중첩은 펼친 원형 안(추적 인스턴스 하나)이고, prefab 세션의 중첩·variant는 서로 다른 추적 인스턴스다. 한 Level 행을 미리 나눠 두므로 인스턴스 사이 다시 spawn 순서는 결과에 영향이 없다 — 행의 referrer는 본문 객체라 다른 인스턴스의 다시 spawn이 파괴하지 않는다.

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
- `PrefabRebase_LayerOnlyChangeRebases`: 세션 중첩의 추가 중첩 G prefab만 다시 저장 → 층 키 비교로 전파.
- `PrefabRebase_BodyWalkOncePerLevel`: 한 Level의 인스턴스 셋을 전파할 때 본문 훑기 한 번(시험 계수).
- `PrefabRebase_SessionFillKeepsAddedRoots`: 세션 fill로 넘긴 세션 Actor가 전파 뒤 인스턴스 추가 노드로 남음.
- `PrefabRebase_OrderIndependentOfLevelCreation`: Level을 만든 순서를 바꿔도 결과 순서가 같음.
- `PrefabRebase_RejectsSessionInstance`: `RebasePrefabInstance`에 세션 인스턴스 → `InvalidArgument`.

### 16.8 뒤 단계 메모

- PF7b(16.24절이 원형 대 원형 차이로 바꿨다): staged 다음 상태를 만드는 길은 PF6 펼치기의 임시 Registry 부품(15.16절 1단계)을 쓴다. 단위 비교는 `EncodeFieldUnit` byte 비교이고, 객체 참조 단위는 staged → live handle 표로 옮겨 비교한다. 추가·삭제 노드가 같아도 추가 노드의 타입이 바뀌면 다른 구조다. `attachParent`·`rootComponent`·선언 subobject 목록 차이도 구조 차이(재생성)다.
- PF7d(Make variant): 세션에서 새로 더한 Actor는 지금 무작위 Entity라 다시 spawn 뒤 `Derive(I, X)`로 바뀐다(15.29.20 R4와 같은 문제) — P7-D8의 "파생 Entity 그대로"는 이미 추가 노드로 기록된 노드에만 맞다. 추가 노드에 걸린 인스턴스 값 항목은 V의 추가 노드 값 항목으로 옮긴다(추가 Record와 값 항목의 경계는 상세에서).
- PF7e(Unpack): Core `ObjectRegistry`에 생성 출처를 바꾸는 API가 없다(출처는 생성 때 `ConstructionContext::SetCreationOrigin`으로만 정한다) — PF7e0으로 Core 보강을 둔다. 그 밖에 인스턴스 Actor를 Level의 Transient `spawnedActors`에서 영속 actors로 옮기고 장부 칸을 푼다(`ReleaseInstanceActor`). UE `ULevelInstanceSubsystem::BreakLevelInstance`(LevelInstanceSubsystem.cpp:1640, `_Impl` :1686, 하위 단계 재귀 :1857)는 Actor를 현재 Level로 복사한다(정체성이 바뀐다 — Rocks는 같은 객체를 옮긴다, 16.32.1절).
- PF7f(복제 NodeGuid): 다시 매길 범위에 중첩 배치 `instanceGuid`(= 중첩 NodeGuid), `crossReferences` 대상 경로, 자기 `overrides` 주소 `instancePath` 머리, `Derive(N, …)`로 만든 본문 `SoftEntityId` 값을 넣는다(16.34절 D2가 주소 대신 Entity 틀 머리를 바꾸도록 고쳤다).
- PF7c·PF7g0·PF7g: 단계마다 상세를 이 장에 이어 쓴다(500줄 넘으면 나눈다).

### 16.9 상세 교차검증 반영(개정 2)

교차검증(필수 5·권장 7·사소 5)을 본문에 반영했다:

- 필수: M1 옮긴 원형 주소는 추가 번호 매기기 전에 넣고 옛 → 새 번호 표로 주소·parent·removed·payload 참조를 고침(16.6 규칙 3), M2 옮긴 항목은 편집 범위 검사 뒤에 합침(규칙 2), M3 `typeVersions` 충돌은 옮긴 항목을 버리고 Error 로그·검토 진단(규칙 6), M4 spawn 실패 배치가 저장 때 사라지는 빈틈(16.2 빈틈 4) → PF7a0(16.6a절), M5 층 원형은 층마다 키도 비교(P7-D1).
- 권장: R1 `RevertPrefabCarriedEntry`는 `unapplied`만 고침, R2 사라진 노드의 삭제 항목은 옮기지 않음을 결정·시험으로, R3 `RebasePrefabInstance`에 세션 목록, R4 본문 훑기는 Level마다 한 번·행을 인스턴스별로 나눔, R5 세션 fill 콜백 `PrefabSessionInputs`·세션 다시 해석도 같은 Private 길, R6 순서는 Level 에셋 AssetId·instanceGuid·세션 인자 순, R7 뒤 단계 실현 메모(16.8절 — PF7e0 신설).
- 사소: S1 빈틈 3 문장(옵션 수준 migrate 콜백은 있음), S2 UE 행(:2734), S3 빈틈 1·2 확인, S4 표 코드·자손 중복은 집합, S5 "평소 결과가 이김"의 단위(규칙 4).
- 시험 보강 11건을 16.6·16.6a·16.7절 목록에 넣었다.

### 16.10 PF7a0 구현 기록(개정 3)

- 구현 전 확인으로 16.6a절을 고쳤다: 빈틈 4는 "저장 때 사라짐"이 아니라 "편집기 열기가 배치 실패로 레벨을 읽기 전용으로 잠금"이었다(`LevelEditing.cpp`). 보관과 함께 그 잠금을 풀고, 고아 참조 행이 함께 있으면(펼치지 못한 배치의 노드를 가리켰을 수 있다) 읽기 전용을 남긴다. World 배치 hook 계약(`LevelPlacementHooks::sync` 주석)에 "펼치지 못한 원소를 다시 내거나 Save를 거부"를 넣었다.
- Runtime `PrefabLevelPlacements`: 보관 표 `failed_`(Level handle·instanceGuid·원소 사본·잃음 오류, GuidLess 순), `OnSpawn` 실패가 `KeepFailed`로 넣음(같은 (Level, Guid)는 바꿈, 사본 실패는 Error 로그 뒤 잃음 표지), `FailedCount`, `CollectFailed`(Save인데 잃음 표지면 그 오류), `RetryFailedPrefabPlacements`. 없어진 Level 항목은 `PruneFailed`가 보관·다시 시도 때 지운다(`World::GetLevelAsset`).
- PrefabEditor `PrefabPlacementSync::Collect`: 추적 기록과 보관 사본을 GuidLess로 섞어 낸다(같은 Guid면 추적 먼저).
- LevelAssetsEditor `OpenLevel`: 읽기 전용 판정에서 배치 실패만으로는 빼고(Warning 로그), 배치 실패와 고아가 함께면 읽기 전용.
- 시험(새 파일 `PrefabPlacementFailedTests.cpp`): `PrefabPlacement_FailedSpawnKeptOnSave`(없는 prefab 둘 — sync 없이 쓴 본문과 sync 저장 본문이 같은 byte, 두 번 열어도), `PrefabPlacement_FailedSpawnRetried`(실패 다시 시도는 보관 유지·Stats failed, prefab을 만든 뒤 다시 시도 → 추적, 모르는 Level StaleHandle, 파괴한 서브 Level의 보관 지움), `PrefabPlacement_FailedSpawnOrderDeterministic`(거꾸로 쓴 기록 → 저장·Tryout sync 모두 instanceGuid 순, 두 번 저장 같은 byte). 기존 기대값 고침: `LevelPlacementEditing_SaveSyncsAndOpenExpands`(hook 오류·hook 없음 — 읽기 전용 아님, Save sync가 원소를 그대로 둠), `PrefabPlacement_OpenWarnsOnRevisionAndSkipsFailedPlacement`(읽기 전용 아님·보관 2). 잃음 표지(사본 할당 실패)는 할당 실패 주입 장치가 없어 시험하지 않는다.
- 확인: EngineTests Debug 빌드 PASS, Prefab 286·World 386·Level 130 실패 0.

### 16.11 PF7a0 리뷰 반영(개정 4)

리뷰(필수 1·권장 7·사소 5)를 반영했다(16.6a절 본문도 고침):

- 필수 M1: `KeepFailed`가 같은 (Level, Guid)를 바꾸던 것을 없애고 늘 upper bound에 넣는다 — 빈 Guid·중복 Guid 원소가 조용히 하나로 합쳐지지 않는다. 시험 `PrefabPlacement_FailedSpawnDuplicateGuidsKept`.
- 권장: R1 sync 묶인 hook의 통째 실패는 World가 Save sync를 거부(`LevelRecord::unkeptPlacements`, `DependencyFailed` — 계약 주석에 넣음), R2 빈 원소 결정 기록(로드 Reject 기본 → 빈 원소는 배치 아님), R3 다시 시도 중 `KeepFailed`는 Fatal(`retrying_`), R4 다시 시도가 파괴 대기 Level을 Destroyed로 거부(`World::CheckPlacementLevel`을 public으로), R5 읽기 전용 판정이 보수적 근사임·다시 시도가 고아를 되살리지 않음을 적음, R6 `DiscardFailedPrefabPlacement` 계획, R7 시험(중복 Guid, 파괴 대기, World 거부 — 잃음 표지는 할당 실패 주입 장치가 없어 그대로 미시험, Tryout 보관 순서는 기존 OrderDeterministic이 봄).
- 사소: S1 잃음 표지를 따로 둔 배열(`lost_`), S2 `FailedCount` uint32, S3 Collect 섞기의 made 정렬 전제 주석, S4 `OpenLevel` 경고 if/else, S5 16.6a절 문구.
- 재확인(권장 1·사소 3·시험 1): 보관 못 한 표지가 있으면 열기부터 읽기 전용(`World::GetUnkeptLevelPlacements`, `LevelOpenResult::unkeptPlacements`), Tryout sync가 메모리 기록을 바꾸는 것은 의도로 기록, 원소 없는 펼치기도 표지를 0으로 덮음, `retrying_`·`syncing_`은 범위 객체(`DepthScope`). 잃음 표지 배열 `lost_`는 없앴다 — 그 배열 할당도 실패할 수 있어, 보관 실패는 spawn hook 오류로 돌려 World 표지(할당 없음)를 쓴다. 할당 실패 시험은 원형 공급 콜백이 allocator를 실패로 돌리는 방식(`PrefabPlacement_FailedSpawnUnkeptRefusesSave`).

### 16.12 PF7a1 구현 전 확인(개정 5)

- 16.6절 규칙 3이 기댄 "수집·펼치기가 쓰는 공용 wire 참조 다시 쓰기 부품"은 없다(수집은 handle → 번호 인코딩 콜백, 펼치기는 번호 → handle 해석 콜백만 쓴다 — 바이트만 든 옮긴 payload에는 쓸 수 없다). 참조 wire는 U32라 스키마 없이 찾을 수 없어 Core에 스키마 걷기 부품 `RewriteUnitReferences`·`RewriteRecordReferences`를 새로 둔다(16.6절 "참조 번호 다시 쓰기"). 옛 스키마 payload의 모르는 멤버 안 번호는 고칠 수 없어, 표가 항등이 아니면 그 옮긴 항목을 크게 알리고 버린다.
- PF7a1을 둘로 나눈다(16.5절): PF7a1a는 Core 부품과 spawn의 `unapplied` 기록, PF7a1b는 수집 옮기기·번호 다시 매기기·되돌리기와 나머지 시험이다.

### 16.13 PF7a1a 구현 기록(개정 6)

- Core `ObjectRecord.h`: `ReferenceNumberMap`(번호 → 번호 콜백, null 0은 부르지 않음), `ReferenceRewriteResult{changed, unknownMembers}`, `ReferenceUnitSlot{Whole, MapValue}`, `RewriteRecordReferences`(Record 머리 schema로 클래스 → 값 struct 순으로 타입을 찾음)와 `RewriteUnitReferences`(lease + 경로 — 중간 단계는 struct 멤버, 끝 단계 필드의 단위 값 또는 Map 값 칸 하나). 제자리에서 4 byte만 바꾸고 길이는 그대로다. 걷는 자리는 16.6절 목록과 같다(InstancedStruct 내용 타입은 머리 schema로 찾고, 등록되지 않았으면 모르는 멤버로 센다).
- 시험 fixture `WeakNestHolder`(ReflectionTestFixtures — Optional·Map 값·InstancedStruct·그 배열·struct 정적 배열 안 weak 멤버 struct)를 더했다. 클래스 기본값 지문 골든(`ClassDefaults_FingerprintGolden`)에 그 줄과, PF5f1a(6774d4620)에서 빠졌던 `WeakRestoreHolder` 줄을 넣었다.
- `PrefabOverrideEntryRef{kind, entry}`(PrefabOverrideIssue.h — `==`·(kind, entry) 순 `<`), `PrefabInstanceRecord::unapplied`. 적용 부품 `OverrideApply::AddIssue`가 거부 코드 넷(Cooked 거부 묶음과 같은 판정)의 항목을 정렬·중복 없이 모으고(`Unapplied()`), 추적 spawn이 항목에 옮긴다. 진단 수신 목록이 없어도 같은 길이다.
- 16.6절 표 정정: 삭제 항목은 spawn에서 고아 진단을 받지 않는다(대상 노드가 원형에 없으면 진단 없이 목적 달성 — 같은 절 본문). 표의 `PrefabOverrideOrphaned` 행에서 삭제를 뺐다.

### 16.14 PF7a1a 리뷰 반영(개정 7)

- 필수 M1: 노드를 만든 추가 항목의 Record 적용 실패(`ApplyRecordResult` — 형식 불일치)가 `unapplied`에 들어 "추가 = 노드 없음" 뜻과 어긋났다. 노드를 만든 추가 항목은 표에 넣지 않는다(`OverrideApply::AddIssue`가 `added_`로 판정). 실패한 멤버 값은 잃는다 — 노드가 있어 수집이 그 노드를 다시 찍고, 실패 멤버만 떼어 값 항목으로 옮기는 규칙은 두지 않는다(결정 — 진단은 남는다. 모르는 멤버는 원래 decode가 진단 없이 건너뛴다). 시험에 그 경우와 만들지 않은 추가 노드를 겨눈 값 항목, 검토 추가 노드를 더했다.
- 권장 R1: 옛 버전 Record를 지금 스키마로 걷는 것을 `versionMismatches`로 세고 수집 버림 조건에 넣었다(단위 입구는 `typeVersions`로 수집이 판단). R2: 바꿀 자리를 모았다가 걷기가 성공한 뒤 한 번에 쓴다 — 오류면 버퍼 그대로(수집이 사본을 둘 필요 없음). R3: Map 키 wire도 대조(`TypeMismatch`), InstancedStruct 내용 머리가 클래스면 `CorruptData`. R4: key 항목 값은 참조를 담지 않는다(`IsPrefabKeyedMapValueKind`) — 참조 값 Map의 key 항목은 수집이 만들지 않으므로 늘 형식 불일치인 기존 적용 판정은 그대로 둔다. R5: Core 시험 보강(위 목록). 층 원형·한 번에 여러 인스턴스 spawn의 표는 인스턴스마다 `OverrideApply` 하나(`applyOf`)라 같은 길이고, PF7a1b의 레벨 다시 열기 시험(층 포함)이 함께 본다.
- 사소: S1 16.6절 시그니처 고침, S2 정렬 삽입은 그대로(PrefabLimits 안), S3 Optional InstancedStruct 내부는 방어 주석, S4 `WeakRestoreHolder` 골든 줄이 빠진 채 지나간 것은 단계별 검증이 바뀐 시험만 돌렸기 때문이다(전체 Foundation 시험은 이번에 돌렸다).
- 재리뷰(개정 8): 버전 차이만으로 버리면 표가 항등이 아닌 주 시나리오(사라진 노드 주소를 옮겨 넣음)에서 검토 항목 보존이 무력화된다. 위험은 "지금 참조인 자리가 그 버전에서 U32 정수였을 수 있음"뿐이라, 결과에 `changedInMismatched`(버전이 다른 Record 안에서 바꾼 참조 수)를 두고 버림 조건을 그것으로 좁혔다(단위 입구는 `typeVersions` 차이 + `changed ≠ 0`). 버전 비교는 연 reader의 `SchemaVersion()`으로(머리 두 번 읽기 없앰). PF7a1b 시험 목록에 `PrefabRebase_ReviewEntryRenumbered`·`PrefabRebase_UnappliedLayeredAndBatch`를 더했다.

### 16.15 PF7a1b 구현 전 확인(개정 9)

16.6절 규칙을 코드에 옮기며 정한 세부다.

- **입력**: `PrefabCollectInput::carried`는 `PrefabCollectCarried{const PrefabOverrideSet* set; Span<const PrefabOverrideEntryRef> entries;}`다. `CapturePrefabPlacement`는 `{&record->overrides, record->unapplied}`를 넘긴다. 항목 종류는 값·key·추가만 받는다. 종류가 다르거나, 번호가 그 목록 범위 밖이거나, set이 null인데 항목이 있으면 Error 로그 뒤 `InvalidArgument`다. 옮기는 코드는 수집 파일이 이미 2천 줄을 넘어 Private `PrefabOverrideCarry.h/.cpp`에 둔다.
- **옛 번호 → 새 번호**:
  - 옛 원형 주소: 지금 원형에 있으면 그 노드 번호다(`FindNode(주소)` — 인스턴스에서 지운 노드도 원형에는 있다). 없고 옮길 값·key의 주소나 옮길 추가 노드의 부모이면 원형 부분 끝에 넣은 번호다. 둘 다 아니면 0이다.
  - 옛 추가 주소: NodeGuid가 같은 평소 추가 노드가 있으면 그 번호다(평소가 이긴다). 없고 옮길 추가 노드면 추가 부분 끝 번호다. 둘 다 아니면 0이다.
  - 표가 항등(모든 옛 번호 k → k)이면 payload는 byte 그대로 옮긴다.
- **사용자가 지운 대상은 버린다**(Warning, 진단 없음 — 지운 결과라 목적 달성):
  - 옮긴 추가 노드의 부모가 0이 되면 그 노드를 버린다(부모 추가 노드를 사용자가 지워 평소에도 없고 옮기지도 않음): `Prefab {Prefab} instance {Instance} drops carried added node {Node}; its parent is gone`. 자손과 그 노드를 겨눈 값·key도 같은 까닭으로 따라 버려진다.
  - 옮긴 값·key는 대상 주소가 0이거나(만든 추가 노드를 사용자가 지움) 대상이 이 인스턴스에서 지운 원형 노드면 버린다: `Prefab {Prefab} instance {Instance} drops a carried entry; its node {Node} is gone`.
- **평소 결과가 이기는 단위를 넓힌다**(규칙 4):
  - 같은 단위뿐 아니라, 같은 주소에서 사슬 접두가 겹치는 평소 값·key가 있어도 옮긴 항목을 버린다. 필드가 Atomic ↔ struct로 바뀌면 평소 항목은 다른 깊이로 기록되는데, 겹친 채 두면 집합 검증(접두·값 key 공존 규칙)이 실패해 저장이 막힌다.
  - key끼리는 사슬이 같으면 key byte로 가르므로 엄격 접두만 겹침으로 본다.
  - 규칙 4처럼 조용히 버린다(사용자가 그 노드를 새로 고쳤다).
- **추가 노드를 버리면 다시 매긴다**: 번호를 다시 쓰다가 추가 노드 Record를 버리면 그 뒤 번호가 바뀐다. 그래서 번호 표를 다시 만들고 남은 Record를 원본 사본에서 다시 쓴다. 버림이 없을 때까지 되풀이하는데, 한 번에 하나 이상 줄어 끝난다.
- **옮긴 값·key가 쓰는 타입**(타입 행·단위 스키마):
  - 대상이 지금 원형 노드면 그 원형 노드 타입이다.
  - 평소 추가 노드면 그 노드 타입이다.
  - 옮긴 Object 추가 노드면 그 `type`이다.
  - 원형에 없는 주소와 옮긴 선언 subobject는 옛 `typeVersions` 행 가운데 (상속 포함) 필드에 `path[0]`이 있는 등록 타입들이다. 없으면 등록되지 않은 행 타입 전부를 쓴다(어느 행인지 알 수 없다).
  - 타입마다 옛 행이 있고 평소 행이 다른 버전이면 충돌이다(규칙 6). 평소 행이 없으면 옛 행을 더한다. 옛 행이 없으면 더하지 않는다(spawn이 그대로 검토로 본다).
  - 단위 스키마는 그 가운데 첫 등록 타입이다. 필드 ID가 전역 유일이라 어느 타입이든 경로 풀이는 같다.
- **진단 모양**:
  - 참조를 0으로 바꾼 옮긴 항목은 `PrefabReferenceToRemovedNode`를 받는다. 값이면 {Value, `PrefabOverrideBodyEntry`, 대상 NodeGuid}, 추가면 {Added, 결과 추가 위치, NodeGuid}다.
  - 버린 항목의 `PrefabOverrideNeedsReview`도 같은 kind·node다.
  - path는 대상이 지금 원형 노드면 그 경로 번호, 추가 노드면 0(진단 관례), 원형에 없는 주소면 `PrefabIssueNoPath`다.
- **편집 범위 검사**: `ReportEditScope`의 계약 검사는 `address > 지금 원형 노드 수`로 고친다. 옮긴 주소가 원형 부분 끝에 있어도, 그 검사 때 평소 값·key는 지금 원형 노드만 가리킨다.
- **되돌리기**:
  - `RevertPrefabCarriedEntry(PrefabWorld&, PrefabInstanceId, PrefabOverrideEntryRef)`(PrefabEditor `PrefabOverrideRevert.h`)를 둔다. 추가 항목이면 옛 집합 부모 사슬의 자손 추가 항목과, 그 주소들을 겨눈 값·key 항목을 함께 뺀다(표에 있는 것만).
  - 오류: 낡은 id `StaleHandle`, 표에 없는 항목 `NotFound`, 값·key·추가가 아닌 종류 `InvalidArgument`.
  - `PrefabWorld::ForgetUnappliedEntry(id, entry)` → `Result<bool>`(뺐는지)은 할당하지 않는다(`TryRemoveAt`). 그래서 여러 항목을 빼다가 중간에 실패하지 않는다.
- **층 빼기는 아직 옮기지 않는다**: `RemovePrefabAddedNested`의 다시 수집(`PrefabNestedEdit.cpp`)은 옮기기 입력을 주지 않는다. 뺀 층 안 옛 주소를 원형 부분 끝에 넣으면, 경로 머리가 더는 없는 NestedInstance라 집합 검증에 걸리기 때문이다. 대신 표가 비지 않으면 Warning(잃는 수)을 남긴다. 다시 spawn 기계를 공용 부품으로 옮기는 PF7a2에서 "뺀 층 안 주소의 항목은 버림"으로 함께 다룬다.
- **시험 자리**: 수집 단위 시험이라 PrefabEditor `PrefabCarriedOverrideTests.cpp`(CollectScene)에 둔다. 층 원형 시험은 `PrefabLayeredOpenTests.cpp`(SaveScene), 일괄 spawn 시험은 `PrefabSpawnLeaseTests.cpp`(LeaseScene)에 둔다. "레벨 다시 열기"는 같은 길인 "옛 집합으로 추적 spawn → 표·노드로 수집"으로 대신한다(열기는 저장한 집합으로 `SpawnPrefabPlacement`를 부를 뿐이다). `CapturePrefabPlacement` 연결은 추적 인스턴스에 그 함수를 직접 불러 본다.

### 16.16 PF7a1b 구현 기록(개정 10)

- 코드:
  - PrefabEditor Private `PrefabOverrideCarry.h/.cpp`(`prefab_editor_detail::PrefabCarry`)를 새로 두었다. `Prepare`는 옛 집합 검증, 옮길 항목 표지, 옛 원형 주소 번호 표, 원형 부분 끝 주소를 맡는다. `Merge`는 평소 추가 노드 대응, 옮긴 추가 노드 번호·Record 다시 쓰기 되풀이, 값·key 합치기, 타입 행·충돌, 진단을 맡는다.
  - 수집(`Collector::Run`)은 원형 주소를 넣은 뒤 `Prepare`를 부른다. 정렬·편집 범위 검사 뒤에는 `Merge`를 부르고 다시 정렬한다.
  - `PrefabCollectInput::carried`(`PrefabCollectCarried`)를 두었고, `CapturePrefabPlacement`가 그 입력을 채운다.
  - `PrefabWorld::ForgetUnappliedEntry`(이진 탐색 + `TryRemoveAt`)와 `RevertPrefabCarriedEntry`를 두었다.
- 층 빼기 다시 수집(`PrefabNestedEdit.cpp`)은 표가 비지 않으면 Warning만 남긴다(16.15절).
- 시험(16.6절 PF7a1b 목록, 17개 — 시험 이름 `PrefabRebase_`):
  - `PrefabCarriedOverrideTests.cpp` 14개: 목록 13개(층·일괄 둘 제외)와 입력 계약 시험 `PrefabRebase_CarriedInputContract`.
  - 층 원형 `PrefabRebase_UnappliedLayered`(`PrefabLayeredOpenTests.cpp`).
  - 일괄 spawn `PrefabRebase_UnappliedBatch`(`PrefabSpawnLeaseTests.cpp`).
  - PF7a1a의 `PrefabRebase_UnappliedRecorded`(Runtime).
- 번호 표 시험의 원형 노드 순서: 원형 노드 순서는 NodeGuid(Actor entityGuid)를 따른다. 그래서 `PrefabRebase_ReviewEntryRenumbered`·`CarriedRenumbersPayload`·`CarriedAddedValuesNoFatal`·`RevertCarriedKeepsRecord`는 `SpawnParams::entityGuid`로 NodeGuid를 고정해 "빠진 X가 B 앞"을 보장한다. 무작위 Guid로 두면 X가 B 뒤일 때 B 번호가 그대로라, 바꾼 참조가 없어 버리지 않는다(옳은 동작이지만 시험 가정이 깨진다).
- 시험이 다루지 못한 것: 규칙 4 넓힘의 사슬 접두 겹침(필드가 Atomic ↔ struct로 바뀐 스키마)은 fixture 스키마를 바꿀 수 없어 시험하지 못했다. 코드 검토로 본다.

### 16.17 PF7a1b 리뷰 반영(개정 11)

- **스키마로 풀 수 없는 항목은 wire로 판정한다**(필수):
  - 문제: 표가 항등이 아닐 때(PF7의 주 시나리오 — 원형 노드 하나가 빠지거나 늘기만 해도 번호가 밀린다) 사라진 필드 값(`NotFound`), 형식 불일치 값(`TypeMismatch`), 등록 해제 타입(lease 없음)이 모두 버려졌다. 16.6절 고아 보존 목표가 이 조합에서 깨진 것이다.
  - 고침: Core `ScanWireNumbers(scratch, wireType, payload, visit, user)` → `{numbers, opaque}`를 두었다. 스키마 없이 0이 아닌 U32 자리를 모두 찾는다. 내려가는 곳은 Record 필드, RecordList 항목, Optional 내부, Map 값, ValueArray 원소, InstancedStruct 내용이다. Map 키·Set 원소는 참조가 될 수 없어 보지 않는다. Bytes·모르는 wire tag·자를 수 없는 원소 wire는 `opaque`로 센다(수동 codec 값이 번호를 담았을 수 있다).
  - 수집은 스키마 다시 쓰기를 믿을 수 없을 때(실패, `unknownMembers`, 버전 판정) 원본 payload를 이 걷기로 본다. 버리는 경우는 둘이다: 번호 표가 바꾸는 번호(1..옛 주소 수이고 새 번호가 다름)일 수 있는 U32가 있거나, `opaque`가 있을 때. 그 밖은 byte 그대로 옮긴다. 옛 주소 수보다 큰 U32는 참조일 수 없어(spawn이 거부한다) 정수로 본다. Record 입구(등록 해제 타입 추가 노드·옛 버전 Record)도 같다. Error 로그의 까닭은 걷기 결과(`numbers that may be node references`·`values that cannot be walked`·걷기 오류 이름)다.
- **표에 없는 값·key는 옮기지 않는다**(필수): 옮길 추가 노드를 주소로 둔 값·key를 모두 다시 표시하던 넓힘(규칙 1)을 없앴다. 그대로 두면 `RevertPrefabCarriedEntry`로 뺀 값이 다음 수집에 되살아났다. spawn 표는 만들지 않은 추가 노드의 값·key에 늘 Orphaned를 주므로 넓힘이 필요 없다.
- **payload 참조 대상 주소도 넣는다**(권장 R3): `Prepare`가 옮길 값·추가 노드 payload를 `ScanWireNumbers`로 훑는다. 옛 원형 주소일 수 있는 U32 번호의 주소를 `needed`에 넣어, 지금 원형에 없으면 원형 부분 끝에 둔다. 그래서 사라진 X·Y가 함께 돌아오면 X.partner → Y가 이어진다. 정수 U32 때문에 쓰이지 않는 주소가 들 수 있으나 무해하다(아래 R2). 훑기의 손상은 넘기고, 뒤 다시 쓰기가 같은 손상으로 그 항목을 버린다(Error 로그).
- **버린 옮긴 추가 노드의 값·key는 조용히 뺀다**(사소 S2): 부모가 사라졌거나 다시 쓸 수 없어 버린 노드다. 그 노드를 버릴 때 이미 Warning·Error를 남겼으므로 "its node is gone" Warning을 다시 내지 않는다.
- **진단 표지 주석**(사소 S1): `PrefabOverrideBodyEntry` 주석에 수집의 옮기기 진단(kind Value·Key·Added)도 쓴다고 적었다. 소비자는 kind를 Removed로 가정하지 않는다.
- **결정**:
  - 후보가 여럿일 때 충돌 판정(권장 R1)은 그대로 둔다. 원형에 없는 주소의 후보 가운데 하나라도 평소 행과 버전이 다르면 버린다. 실제 타입이 충돌 타입이면, 남긴 항목은 돌아온 노드에서 평소 행(새 버전)으로 판정된다. 그러면 옛 payload를 새 버전으로 적용하는 조용한 오적용이 된다(규칙 6이 막으려는 것). 옛 집합은 원형 주소의 실제 타입을 기록하지 않아 가를 수 없으므로 보수적으로 버린다.
  - 쓰이지 않는 옮긴 주소(권장 R2): `Prepare`가 넣은 주소를 `Merge`가 그 항목을 버린 뒤에도 남긴다. 빼고 다시 매기면 평소 추가 노드 번호와 그 payload까지 다시 써야 한다. 집합 검증을 지나고, spawn은 쓰이지 않는 원형 주소에 진단을 내지 않으며(주소 풀이는 항목이 쓸 때만 진단), 다음 수집은 그 주소를 넣지 않는다.
  - 버전이 다른 Record의 판정 한계(사소 S3): `changedInMismatched`는 바꾼 자리만 센다. 옛 버전에서 참조였던 자리가 지금 정수로 바뀌었으면 걷기가 그 자리를 다시 쓰지 않아 놓친다. 다른 까닭(모르는 멤버 등)으로 wire 판정에 넘어간 경우에만 그 U32를 번호로 보아 잡는다. 남는 한계로 둔다 — 마이그레이션(PF7g)이 옛 버전 Record를 지금 버전으로 올리면 사라진다.
- 시험(필수 둘과 시험 빈틈):
  - Core `ObjectRecordReferenceTests.cpp`: `ObjectRecord_ScanWireNumbersAllPositions`(참조 16개의 번호별 수, 단위 값, Optional·Map 값 struct·InstancedStruct·배열·정적 배열 안 weak 참조와 정수 slot)와 `ObjectRecord_ScanWireNumbersOpaqueAndErrors`(Bytes·모르는 tag opaque, 빈 InstancedStruct·null, 인자·손상·visit 오류).
  - `PrefabCarriedOverrideTests.cpp` 넷:
    - `PrefabRebase_UnresolvableCarriedKeptByWire`: 비항등 표에서 사라진 필드 I64·형식 불일치·등록 해제 타입 추가 노드는 남고, 사라진 필드 U32(옛 A 번호)는 검토 진단과 함께 버린다.
    - `PrefabRebase_RevertCarriedValueOnAddedNode`: 옮긴 추가 노드 위 값 하나만 되돌린다.
    - `PrefabRebase_CarriedRewriteRepeats`: 첫 다시 쓰기가 옛 버전 Actor M을 버리면 C 번호가 당겨지고, 부모·Record가 맞아 돌아오면 같은 값이다.
    - `PrefabRebase_CarriedReferenceToMissingNode`: 사라진 X·Y의 참조가 이어진다.
  - 새 시험은 결과 집합에 `ValidatePrefabOverrideSet`을 명시로 단언한다.
- 시험이 다루지 못한 것:
  - 되풀이에서 Record 안 참조의 재작성: 추가 노드 Record는 이벤트 바인딩을 기록하지 않는다(P4-D11). 참조를 담은 추가 노드는 Actor뿐인데, Actor가 옮겨지는 경우는 옛 버전(검토)이나 등록 해제 타입뿐이다. 둘 다 바뀌는 번호가 있으면 wire 판정으로 버린다. 그래서 fixture에 참조 필드를 가진 컴포넌트가 생기기 전까지는 코드 검토로 본다(매 번 원본 사본에서 다시 쓴다).
  - 옮긴 선언 subobject의 부모가 평소 추가 Object인 경우와 후보가 여럿인 상속 필드: fixture에 선언 subobject를 가진 추가 타입·상속 필드 타입 행 조합이 없다.
  - 층 빼기 Warning 경로: PF7a2가 이 경로를 옮기기로 바꾸며 시험한다(16.7절).

### 16.18 PF7a2 구현 전 확인(개정 12)

16.7절을 코드에 옮기며 정한 세부다.

- **나누기**: PF7a2a는 공용 다시 spawn 부품, 배치 해석 함수, 레벨 인스턴스 하나의 `RebasePrefabInstance`, 층 빼기 옮기기다. PF7a2b는 `RebasePrefabEditInstance`·`PrefabSessionInputs`·`RebasePrefabWorldInstances`(Level마다 한 번 훑기·결정적 순서)와 레벨 인스턴스 되돌리기 함수(before로 다시 spawn — P7-D6 undo 입력을 쓸 길)다.
- **해석 길은 Prefab 공개 함수다**: 16.7절 2의 "Private 함수"는 모듈 경계(Prefab ↔ PrefabEditor) 때문에 둘 수 없다. `ResolvePrefabPlacement(placements, placement, failure)` → `PrefabPlacementResolved{source, layered}`를 `PrefabLevelPlacements.h`에 둔다. 공급 resolve, 공급 계약 검사(null·다른 에셋 원형·lease), 집합에 NestedInstance가 있는 Editor 구성이면 상주 lease 거부와 `MakePlacementLayeredArchetype`까지다. `SpawnPrefabPlacement`가 이것을 부르며 오류·로그는 그대로다. Stats는 `SpawnPrefabPlacement`만 센다.
- **키를 먼저 싸게 본다**: 층 원형은 펼치기라 비싸다. 그래서 먼저 키만 본다 — 공급 `resolve(record.asset)`의 `ResolvedRevision()`과 추적 항목 `resolvedRevision`, 지금 원형 `LayeredNested()` 층마다 `resolve(layer.prefab)` 키와 `layer.archetype->ResolvedRevision()`이다. 모두 같으면 끝(`rebased = false`). 다르면 S를 Capture한 뒤 S로 `ResolvePrefabPlacement`해 다음 원형을 만든다(S의 NestedInstance 목록은 층 표와 같다 — 수집 `spawned` 계약).
- **공용 부품**(PrefabEditor Private `PrefabInstanceRespawn.h/.cpp`, 코드 이동이라 동작 불변 — PF6e3b 시험이 그대로 지난다):
  - `PreparePrefabRespawn(placements, id, capture, variant, out, failure)`: 편집 World·Editor 구성 검사 → Settle → 추적 항목 → S Capture(numbers·진단). 세션 소속 검사는 부르는 쪽 몫이다.
  - `WalkPrefabRespawnRows(prefabs, level, instances, excluded, asset, rows, failure)`: 본문 훑기 한 번으로 인스턴스 여럿의 행을 모은다. 행은 인스턴스 자리 번호(slot)와 주소 번호를 지닌다. PF7a2a는 하나로, PF7a2b의 Level마다 한 번 훑기는 여럿으로 부른다.
  - `RespawnPrefabInstance(prepared, rows, slot, input, next, placement, nextIssues, failure)`: before 사본 → 파괴·Settle → spawn(실패면 되돌림) → 자기 slot 행 다시 잇기 → R4 Warning → 갱신 콜백 → 진단 붙이기. 입력 `PrefabRespawnInput`은 로그 주체 asset, addedRoots, guids, issues·before·current, 갱신 콜백(`replace(old, next)`·`forget(handle)`·user — 세션은 채우고 레벨 인스턴스는 비운다)이다.
- **`RebasePrefabInstance` 세부**:
  - 반환은 `Result<void>`다. `out`은 들어올 때 비우고(old = current = instance), 실패에도 old·current·error를 채운다.
  - 세션 인스턴스 판정은 넘긴 세션들의 `Variant()`·`Nested()` 원소 대조다.
  - 다음 기록은 S 그대로이고 `baseRevision`만 기준 원형 새 키다.
  - `sync.FillCaptureInput`의 fill이 준 Actor(addedRoots)는 파괴되고 인스턴스 추가 노드가 된다. 옛 handle은 무효다(호출자 표 갱신은 ST).
  - 진단은 `options.issues`면 `out.issues`, 아니면 Warning 로그다. `options.before`면 `out.before`에 S와 옛 원형을 담는다.
  - 공급 lease가 있으면(게임 형태 공급) `Unsupported`다. 편집 World 공급은 lease를 주지 않는다.
  - 해석·키 판정 실패는 인스턴스를 그대로 두고 Error 로그 `Prefab {Prefab} instance {Instance} could not be rebased: {Error}`다.
- **층 빼기는 옮긴다**: `PrefabCollectCarried::removedLayers`(`Span<const Guid>`)를 둔다. 경로 머리가 이 G인 옛 원형 주소는 원형 부분 끝에 넣지 않고 0으로 둔다. 그러면 16.15절 "사용자가 지운 대상" 규칙으로 그 주소의 값·key와 그 아래 추가 노드가 Warning 뒤 버려지고, payload 참조는 null과 `PrefabReferenceToRemovedNode`다. `RemovePrefabAddedNested`는 `{&record.overrides, record.unapplied, {G}}`를 넘기고 잃는 수 Warning을 없앤다.
- **시험**:
  - PF7a2a(`PrefabRebaseTests.cpp` — SaveScene 한 World): `PrefabRebase_NonOverriddenFollowsNewBase`, `PrefabRebase_OverriddenKept`, `PrefabRebase_SameRevisionNoop`, `PrefabRebase_StructuralChangeRecreatesWithSameIds`, `PrefabRebase_NestedChangeRebasesOuter`, `PrefabRebase_LayerOnlyChangeRebases`(레벨 층 인스턴스), `PrefabRebase_SpawnFailureRestores`(Entity 충돌 → 되돌림·`AlreadyExists`·값 그대로), `PrefabRebase_ResolveFailureLeavesInstance`(공급 `NotFound` — 편집기 패키지 집합에 지우기가 없어 공급을 감싼다), `PrefabRebase_OrphanAfterRebase`, `PrefabRebase_RejectsSessionInstance`(상태 불변 오류 셋), `PrefabRebase_BeforeState`.
  - PF7a2a(`PrefabNestedEditTests.cpp`): `PrefabEditing_RemoveNestedCarriesOutsideLayer` — 층 밖 고아는 옮기고 층 안 고아는 버린다.
  - PF7a2b: `PrefabRebase_FailureKeepsOthers`, `PrefabRebase_SessionInstances`, 세션 층 키 비교, `PrefabRebase_BodyWalkOncePerLevel`, `PrefabRebase_SessionFillKeepsAddedRoots`, `PrefabRebase_OrderIndependentOfLevelCreation`, 레벨 인스턴스 되돌리기.

### 16.19 PF7a2a 구현 기록(개정 13)

16.18절대로 구현했다. 코드에서 정한 세부와 시험이다.

- **파일**:
  - Prefab `PrefabLevelPlacements.h`: `PrefabPlacementResolved{source, layered, Spawned()}`·`ResolvePrefabPlacement`. `SpawnPrefabPlacement`는 이것을 부른 뒤 revision 비교·Stats·spawn만 한다.
  - PrefabEditor Private `PrefabInstanceRespawn.h/.cpp`: `PrefabEditFail`·`PushPrefabEditIssue`·`CopyPrefabEditPlacement`(PF6e3b 내부 도우미를 옮김), `PrefabRespawnPrepared`·`PreparePrefabRespawn`, `PrefabRespawnRow`·`PrefabRespawnRows`·`WalkPrefabRespawnRows`, `PrefabRespawnInput`·`RespawnPrefabInstance`.
  - `PrefabNestedEdit.cpp`는 세션 몫(소속 검사·`Replace`·갱신 콜백 `OnReplace`·`OnForget`)과 더하기·빼기 계획만 남는다.
  - 공개 `PrefabEditor/PrefabRebase.h`: `PrefabRebaseOptions`·`PrefabRebaseResult`·`RebasePrefabInstance`. 구현은 `PrefabRebase.cpp`다.
  - 수집 `PrefabCollectCarried::removedLayers`와 옮기기 `PrefabCarry::UnderRemovedLayer`.
- **정한 세부**:
  - 행 훑기 hook은 인스턴스마다 주소 번호 표를 차례로 찾아 처음 찾은 slot을 행에 적는다. 다시 잇기는 자기 slot 행만 쓴다.
  - `PrefabRespawnInput::forget`이 null이면 옛 handle 목록을 모으지 않는다(레벨 인스턴스).
  - 잃음·되돌림 로그 문구는 PF6e3b 그대로다(`edit instance ... was lost while respawning`). 레벨 인스턴스도 같은 문구를 쓴다.
  - 전파의 `nextIssues`는 S Capture 진단이다(다음 기록이 S 그대로라 그 진단이 다음 상태의 것이다).
  - 키 비교는 `CurrentKey`(공급 resolve 뒤 원형 null·다른 에셋이면 `InvalidArgument`)를 기준과 층마다 부른다. 층 재료가 null이면 바뀐 것으로 본다.
  - 준비(`PreparePrefabRespawn`)가 Settle과 추적 항목 찾기를 다시 한다. fill이 World를 바꿨어도 지금 상태로 Capture한다.
  - 시험 `PrefabRebase_BeforeState`는 `PrefabRebase_OverriddenKept`에 합쳤다(before 원형·기록·값 항목 수).
- **시험**(모두 통과 — Prefab 320, World 399, Level 130, 새 시험 두 번 더 돌림):
  - `PrefabRebaseTests.cpp` 열: `PrefabRebase_NonOverriddenFollowsNewBase`, `PrefabRebase_OverriddenKept`, `PrefabRebase_SameRevisionNoop`, `PrefabRebase_StructuralChangeRecreatesWithSameIds`(파생 Entity·본문 strong·weak·SoftEntityId), `PrefabRebase_NestedChangeRebasesOuter`, `PrefabRebase_LayerOnlyChangeRebases`(기준 키 그대로, 다시 보면 같은 키), `PrefabRebase_SpawnFailureRestores`(`AlreadyExists`·되돌린 id·옛 키·값), `PrefabRebase_ResolveFailureLeavesInstance`(감싼 공급 `NotFound`), `PrefabRebase_OrphanAfterRebase`(Orphaned 진단·`unapplied`·sync 기록), `PrefabRebase_RejectsSessionInstance`(`InvalidArgument`·`StaleHandle`·Tryout World `Unsupported`).
  - `PrefabNestedEditTests.cpp`: `PrefabEditing_RemoveNestedCarriesOutsideLayer` — 열 때 고아 둘(층 밖 target·층 안 extra), 빼면 target만 남고 "drops a carried entry" Warning 하나, 다음 기록·다시 저장한 V에 G 층 주소가 없다.
- 시험이 다루지 못한 것:
  - 레벨 인스턴스의 잃음(파괴·Settle·되돌림 실패): 결정적으로 만들 길이 없다. 공용 부품은 PF6e3b와 같은 코드다.
  - 게임 형태 공급 lease 거부: 편집 World에 상주 lease 공급을 묶는 시험 장면이 없다.

### 16.20 PF7a2b 구현 전 확인(개정 14)

16.7절의 세션·World 함수를 코드에 옮기며 정한 세부다.

- **시그니처를 바꾼다**:
  - `RebasePrefabEditInstance(PrefabEditSession&, PrefabLevelPlacements&, PrefabInstanceId, const PrefabPlacementCaptureInput& capture, const PrefabRebaseOptions&, PrefabRebaseResult&, failure)`. `PrefabInstanceEditInput`의 issues·before·current는 결과 칸(`PrefabRebaseResult`)과 겹치므로 받지 않는다. capture의 guids는 비면 `InvalidArgument`다(세션 표여야 저장과 같다 — 15.29.20절).
  - `RebasePrefabWorldInstances(PrefabLevelPlacements&, PrefabPlacementSync* sync, Span<PrefabEditSession* const>, const PrefabSessionInputs&, const PrefabRebaseOptions&, Array<PrefabRebaseResult>& out, failure)`. sync가 null이면 배치 서비스를 얻을 길이 없어 첫 인자로 받는다. sync가 있으면 그 `Placements()`가 같아야 한다(다르면 `InvalidArgument`).
  - `PrefabSessionInputs{fill(PrefabEditSession&, PrefabInstanceId, PrefabPlacementCaptureInput&, user), user}`. fill 전에 guids는 `session.Guids()`로 채운다. fill이 없으면 addedRoots 없이 Capture한다.
- **세션 인스턴스 다음 원형도 같은 해석이다**: variant 편집 인스턴스의 추적 항목 asset은 V의 기준 prefab이고(V overrides로 spawn — 15.29.13절), 중첩은 그 prefab이다. 그래서 `ResolvePrefabPlacement(S)`가 그대로 맞다. 다른 점은 variant의 clearUnmatchedEntities와 세션 갱신 콜백뿐이다.
- **세션 갱신은 `PrefabNestedEdit.cpp`가 준다**: 세션의 friend는 `PrefabNestedEditAccess`라, Private 함수 `PrefabSessionRespawnHooks(session, input)`(replace·forget·user 채움)와 `PrefabSessionContains(session, id, variant)`를 거기에 두고 `PrefabInstanceRespawn.h`에 선언한다.
- **추적 항목 포인터는 다시 찾는다**: 한 Level의 인스턴스를 차례로 다시 spawn하면 앞 인스턴스의 spawn·파괴가 PrefabWorld 장부를 다시 배치할 수 있다. `RespawnPrefabInstance`는 시작에서 `prepared.record`를 id로 다시 찾는다(없으면 `StaleHandle` — 상태 불변). 주소 번호 표의 handle은 그 인스턴스가 파괴되기 전까지 산다.
- **Level 순서 열쇠**: (`GetLevelAsset` AssetId, `GetLevelInstanceGuid`, `Level::Name()`)의 GuidLess·이름 byte 순이다(Level 객체는 Registry 이름이 없다 — `CreateLevel` 이름은 Level 칸이다). `CreateLevel`로 만든 Level은 에셋이 없어 이름으로 가른다. 열쇠가 같은 Level은 계약 밖이다(편집 World에서 같은 에셋·같은 레벨 인스턴스 Guid·같은 이름은 생기지 않는다) — 그때는 ForEachLevel 순이다.
- **일괄 절차**:
  1. 검사: 편집 World·Editor 구성, Settle, sync의 Placements 대조.
  2. sync가 있으면 Level마다(순서 열쇠 순) `RetryFailedPrefabPlacements`. 실패는 Error 로그 뒤 계속한다(그 Level 보관만 남는다).
  3. 대상 목록: 레벨 인스턴스(sync가 있을 때 — `CollectInstances(level)`에서 세션 원소 뺌) → 세션(인자 순, Variant → Nested 순). 결과 `out`은 이 순서로 하나씩이다.
  4. 대상마다 키 비교. 해석 실패는 그 결과 원소 오류와 Error 로그다. 같으면 `rebased = false`.
  5. 바뀐 대상을 추적 항목 Level로 묶어 Level 순서대로: 대상마다 fill·준비·다음 원형 해석(실패는 그 원소 오류, 묶음에서 뺌) → 남은 대상으로 본문 한 번 훑기(excluded = addedRoots 합) → 대상마다 다시 spawn(slot). 훑기 실패는 그 묶음 모든 대상의 오류다.
  6. 반환은 첫 실패 오류, failure는 첫 실패 진단이다.
- **계수**: `PrefabRebaseOptions::stats`(null 가능 `PrefabRebaseStats*` — `bodyWalks`·`rebased`·`failed`)로 Level마다 한 번 훑기를 시험한다.
- **레벨 인스턴스 되돌리기**: `RespawnPrefabPlacementInstance(PrefabPlacementSync&, Span<PrefabEditSession* const>, PrefabInstanceId, const PrefabInstanceEditState& state, const PrefabRebaseOptions&, PrefabRebaseResult&, failure)`. `RespawnPrefabEditInstance`의 레벨 판이다 — state 검사(같은 asset·instanceGuid, Editor 구성, 층 목록 일치) 뒤 그 원형·기록으로 다시 spawn한다. P7-D6 undo가 쓴다.
- **시험**(`PrefabRebaseWorldTests.cpp`): `PrefabRebase_FailureKeepsOthers`, `PrefabRebase_SessionInstances`(중첩 N·variant 편집 인스턴스, 세션 id 갱신), `PrefabRebase_SessionLayerOnlyChange`, `PrefabRebase_BodyWalkOncePerLevel`, `PrefabRebase_SessionFillKeepsAddedRoots`, `PrefabRebase_OrderIndependentOfLevelCreation`, `PrefabRebase_RetriesFailedPlacements`, `PrefabRebase_LevelInstanceUndo`, `PrefabRebase_EditInstanceRejects`.

### 16.21 PF7a2b 구현(개정 15)

- **공용 흐름**: `PrefabRebase.cpp`의 네 함수가 같은 부품을 쓴다.
  - 키 비교(`KeysChanged`).
  - 준비: fill·Capture → `ResolvePrefabPlacement(S)` → 다음 원형·기록. 상주 lease는 거부한다.
  - Level 묶음 다시 spawn: 추적 항목 다시 찾기 → 본문 한 번 훑기 → slot마다 `RespawnPrefabInstance`. 세션 인스턴스는 `PrefabSessionRespawnHooks`로 세션 자리를 갱신한다.
  - 결과 원소 오류와 첫 실패 진단을 함께 적는다(`PrefabRebaseStats` 계수 포함).
- **묶을 Level은 준비 때 적는다**: 앞 Level 묶음의 다시 spawn 뒤에는 추적 항목 포인터를 쓸 수 없다(16.20절). 그래서 준비할 때 Level handle을 저장하고, 훑기 직전 id로 다시 찾는다. 없으면 그 원소만 `StaleHandle`이다.
- **Level 순서 열쇠의 이름은 `Level::Name()`이다**: Level 객체는 Registry 이름이 없다(`CreateLevel` 이름은 Level 칸이다). 16.20절 문구를 고쳤다. 열쇠가 같으면 ForEachLevel 순이다(정렬의 마지막 열쇠가 순번).
- **여러 인스턴스 훑기 전제 검사**(PF7a2a 리뷰 R2): `WalkPrefabRespawnRows`가 두 가지를 본다. 어기면 `InvalidArgument`와 Error 로그다(처음 slot이 조용히 이기지 않는다).
  - 인스턴스마다 추적 항목 Level이 훑는 Level인지.
  - 주소 번호 표 handle을 두 인스턴스가 나누지 않는지(같은 Actor를 두 fill이 준 경우).
- **결과 칸 비우기**(리뷰 S3): 들어올 때 `before.placement`도 비운다.
- **세션 fill**: 세션 대상은 guids를 `session.Guids()`로 채운 뒤 `PrefabSessionInputs::fill`을 부른다(없으면 guids만).
- **시험**(`PrefabRebaseWorldTests.cpp` 9개):
  - `FailureKeepsOthers`: 같은 Level 둘 중 하나의 spawn이 실패해도 다른 하나는 전파한다. 계수는 훑기 1·전파 1·실패 1.
  - `SessionInstances`: Outer 세션 중첩과 V 세션 variant를 한 번 훑기로 전파하고 세션 자리를 갱신한다.
  - `SessionLayerOnlyChange`: 층 세션 인스턴스는 Duo만 다시 저장해도 전파한다.
  - `BodyWalkOncePerLevel`: 두 Level의 셋 → 훑기 2, 키가 같은 다음 호출은 0.
  - `SessionFillKeepsAddedRoots`: 세션 fill Actor가 같은 NodeGuid의 추가 노드가 된다.
  - `OrderIndependentOfLevelCreation`: Alpha·Beta를 거꾸로 만든 World도 결과 순서가 같다. 처음 실행에서 이 시험이 실패해 Level 이름 출처를 바로잡았다.
  - `RetriesFailedPlacements`, `LevelInstanceUndo`(undo·redo·결과 칸 재사용), `EditInstanceRejects`.
- **검증**: EngineTests 빌드 경고 없음, `PrefabRebase_` 40/0(세 번), `Prefab` 329/0.
- **PF7a2a 리뷰의 나머지**(R1 잃은 레벨 인스턴스 기록 보관, R3 G 자신의 NestedInstance 항목, R4 시험 빈틈, S1·S2·S4·S5·S6)는 다음 리뷰 반영 단계에서 한다.

### 16.22 PF7a2a·PF7a2b 리뷰 반영(개정 16)

PF7a2a 리뷰(필수 없음, 권장 넷·사소 여섯)와 PF7a2b 리뷰(필수 하나, 권장 다섯·사소 넷)를 함께 반영한다.

- **fill의 addedRoots를 바로 복사한다**(PF7a2b 필수 M1): 일괄 전파는 모든 대상의 fill·준비를 마친 뒤 묶음별로 훑고 다시 spawn한다. fill이 인스턴스마다 같은 scratch를 채워 Span을 돌려주면 앞 대상의 Span이 덮인다. `RebaseStaged`가 fill 직후 roots를 자기 배열에 복사하고 capture가 그 사본을 가리킨다(네 함수 모두). `PrefabSessionInputs`·`PrefabPlacementInputs` 주석에 Span 수명을 적었다.
- **잃은 레벨 인스턴스의 기록을 보관한다**(PF7a2a R1): 파괴·Settle·되돌림 spawn이 실패해 레벨 인스턴스를 잃으면 지금 기록 S를 `PrefabLevelPlacements::KeepPlacement(level, placement)`(새 공개 함수 — 16.6a절 보관과 같은 자리)로 넣고 Warning을 낸다. 다음 저장이 그 배치를 지우지 않고 `RetryFailedPrefabPlacements`가 다시 펼친다(PF7a0 원칙). 세션 인스턴스는 세션을 다시 열면 되므로 넣지 않는다. 보관 넣기 앞부분(다시 시도 중 Fatal·Level 정리)과 자리 찾기는 `KeepFailed`와 나눠 쓴다.
- **객체를 나누는 두 대상만 뺀다**(PF7a2b R2): 같은 Level 묶음에서 주소 번호 handle을 나누는 대상(같은 Actor를 두 fill이 줌)은 그 둘만 `InvalidArgument`와 Error 로그로 빼고 나머지로 훑는다(전파는 멈추지 않는다 — 3.7절). 검사는 handle 표 하나로 한 번에 본다. `WalkPrefabRespawnRows`의 같은 검사는 부르는 쪽 계약으로 남는다. 입력 주석에 "인스턴스마다 겹치지 않는 roots"를 계약으로 적었다.
- **묶음 조립 실패는 묶음 전체의 오류다**(PF7a2b R1): 할당 실패 때 아직 오류가 없는 모든 대상에 오류를 적는다(키가 같은 대상과 구별되지 않는 조용한 원소를 남기지 않는다).
- **세션 Nested()의 무효 자리는 대상이 아니다**(PF7a2b R3): 잃은 자리(잃을 때 Error 로그)는 Variant처럼 건너뛴다.
- **되돌리기는 S Capture 진단을 붙이지 않는다**(PF7a2b R4): `RespawnPrefabPlacementInstance`의 다음 기록은 state라 nextIssues가 빈다(`RespawnPrefabEditInstance`와 같다).
- **층 빼기에서 G 자신을 버린다**(PF7a2a R3): 옮긴 추가 노드 가운데 빼는 층 G 자신(NestedInstance)은 로그 없이 버린다(남기면 다음 집합의 층 목록이 spawn 원형과 어긋난다). 그 아래 옮긴 추가 노드는 "parent is gone" Warning으로 따라 빠진다.
- **해석 실패 로그는 한 번이다**(PF7a2a S4·S5): `CurrentKey`가 해석 실패·다른 원형·상주 lease를 인스턴스와 해석한 prefab을 담아 한 번 Error 로그로 낸다. 상주 lease 거부는 fill·Capture 전(키 비교)으로 옮기고 준비 단계의 같은 검사는 지웠다.
- **문구 정리**(PF7a2a S1·S2·S6, PF7a2b S3·S4):
  - 층 빼기 주석: 집합 검증은 머리 G가 없는 주소를 받는다 — 버리는 까닭은 사용자가 지운 대상이고 같은 G를 다시 더할 때 겹치기 때문이다.
  - 만들어지지 않은 추가 노드(null handle)에는 세션 빼기의 `PrefabAddedNodeParentMissing`을 내지 않는다(수집 옮기기가 Warning을 낸다 — 두 번 보고하지 않음).
  - 공용 다시 spawn 로그를 "edit instance"에서 "instance"로 바꿨다(레벨 인스턴스도 쓴다).
  - Level 순서 열쇠의 건너뛰기 조건을 주석으로 적었다. `PrefabRebaseStats::rebased`는 되돌리기도 센다고 적었다.
- **대상 중복 검사**(PF7a2b S1): 선형 탐색 대신 slot 집합이다.
- **한계 기록**(PF7a2b S2): 일괄 전파에서 대상 i를 Capture한 뒤 대상 j의 fill이 World를 바꾸면 i의 S는 바뀌기 전 상태다. "fill 뒤 지금 상태로 Capture"는 대상마다만 성립한다.
- **시험**:
  - 공용 도우미를 `PrefabRebaseTestScene.h`로 옮겼다.
  - `PrefabRebase_SessionInstances`에 같은 Level 레벨 인스턴스를 더해 세션·레벨 인스턴스가 한 묶음(훑기 1·전파 3)인 경우를 본다.
  - 새 `PrefabRebaseEdgeTests.cpp` 9개:
    - `BodyLinksToTwoInstances`: 두 인스턴스를 가리키는 본문 strong·weak가 각자 이어진다.
    - `SharedRootsRejectsOnlyThatPair`: 겹친 두 세션 인스턴스만 거부되고 레벨 인스턴스는 전파한다.
    - `ScratchFillPerInstance`: M1을 검증한다.
    - `EditInstanceSingle`: 세션 단일 성공, before·issues 칸.
    - `OrphanReturns`: 고아 → 되살림, 선택 끔이면 Warning·before 없음.
    - `LevelFillAddedRoots`: 레벨 fill Actor가 추가 노드가 되고 본문 참조가 이어진다.
    - `LayerResolveFailureLeaves`: 층 prefab만 해석 실패, Error 로그 하나.
    - `ResolvePlacementDirect`.
    - `PrefabPlacement_KeepLostPlacement`.
- **남은 시험 빈틈**:
  - 층 빼기 옮기기의 payload·key·부모 갈래(PF7a2a R4 a–c): 층 안 노드를 가리키는 미적용 payload·key 항목 fixture가 없다.
  - 준비 뒤 묶음 전에 인스턴스가 사라지는 경우(StaleHandle).
  - 실제 잃음 경로: 파괴·Settle·되돌림 실패를 결정적으로 만들 길이 없어 보관은 `KeepPlacement` 단위 시험으로 본다.
- **검증**: EngineTests 빌드 경고 없음. `PrefabRebase_` 48/0, `Prefab` 338/0(두 번), `World` 404/0, `Level` 134/0.

### 16.23 PF7a2 재리뷰 반영(개정 17)

- ~~**보관 기록도 저장에서 추가 중첩을 거부한다**(R2)~~ PF8b2b(29장 16.37.3절 B9 1): `RejectAddedNested`를 지웠다 — 추적 기록·보관 원소 모두 저장이 그대로 쓴다(`PrefabPlacement_KeptNestedSavedAsIs`). 옛 결정: 잃은 레벨 인스턴스의 기록(`KeepPlacement`)은 편집 World 기록이라 NestedInstance 추가 노드를 품을 수 있다. 저장 sync가 추적 기록과 보관 원소 모두에 같은 검사(`RejectAddedNested`)를 한다. 레벨에서 읽은 보관 원소가 품었으면 P6-D8을 어긴 레벨이라 역시 거부한다(조용히 다시 쓰지 않는다). Tryout은 받는다.
- **대상 중복은 id 전체로 본다**(R3): 세션 원소는 낡은 id일 수 있어 slot만 보면 같은 slot의 살아 있는 id가 빠진다. 열쇠는 generation과 slot이고, 낡은 id는 대상으로 남아 결과가 `StaleHandle`이다.
- **준비 단계의 상주 lease 검사를 되살린다**(S1): 키 비교 뒤 공급이 lease를 주면 `Unsupported`와 Error 로그다.
- **`KeepPlacement` 주석**(S3): 빈 instanceGuid도 받고 다시 시도가 `InvalidArgument`로 보관에 남긴다.
- **시험**(R1·S2):
  - `PrefabRebase_ScratchFillPerInstance`: 두 fill Actor가 모두 파괴(대기)되고 새 노드 handle이 그와 다른지 본다. 복사가 없으면 앞 대상의 Actor가 본문에 남아 잡힌다.
  - `PrefabPlacement_KeepLostPlacement`: 저장 sync가 보관 기록을 instanceGuid 순으로 섞어 낸다.
  - 새 `PrefabPlacement_KeptNestedRejectedOnSave`: 추가 중첩을 품은 보관 기록은 저장 sync `InvalidArgument`, Tryout은 받는다.
