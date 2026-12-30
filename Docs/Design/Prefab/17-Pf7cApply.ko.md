# prefab 설계 — PF7c Apply to source 구현 명세

[목차](README.ko.md)

[15-Pf7Propagation](15-Pf7Propagation.ko.md) 16장의 계속이다(16.28절부터). 개정 기록은 16장 머리 기준일에 이어 쓴다.

### 16.28 PF7c 상세(개정 22)

기준: 16.4절 P7-D7, 3.7절 Apply to source 항목. 이 절이 둘과 다르면 이 절이 맞다. P7-D7의 "쓰기는 PF4 적용 부품(staged 부분 Record)"은 그대로 쓸 수 없다. 세션 노드는 이미 살아 있는 객체이고, 적용 부품은 Commit 전 staged 객체에만 쓴다. 그래서 길을 16.28.3절로 바꾼다.

#### 16.28.1 UE·Unity 대조

UE 5.8.4(16.3절과 같은 clone):

- `FKismetEditorUtilities::ApplyInstanceChangesToBlueprint`(ED/UnrealEd/Private/Kismet2/Kismet2.cpp:2177)가 인스턴스 Actor를 BP 기본 객체에 복사한다.
  - 복사는 `EditorUtilities::CopyActorProperties`(Editor.cpp:1690)이고, 옵션은 `OnlyCopyEditOrInterpProperties | PropagateChangesToArchetypeInstances | SkipInstanceOnlyProperties`다(Kismet2.cpp:2210).
  - 인스턴스가 더한 Component는 `AddComponentsToBlueprint`(:2216)로 BP에 옮긴다. 그 뒤 인스턴스를 새 BP로 다시 만든다(`CreateBlueprintInstanceFromSelection` :2228).
- 원형을 따르던 다른 인스턴스로의 전파는 `PropagateChangesToArchetypeInstances`가 한다(Editor.cpp:1704·1758). 인스턴스 값이 옛 원형 값과 같을 때만(`Identical_InContainer` :1762) 새 값을 쓴다. Rocks는 이 전파를 저장 뒤 PF7a2·PF7b 전파로 한다.
- root Component의 transform(relative location·rotation·scale)은 CDO로 복사하지 않는다(Editor.cpp:1886–1907 `bIsTransform`·`SourceComponentIsRoot`). 인스턴스 배치 위치가 원형으로 새지 않게 하려는 규칙이다.
- UE는 인스턴스 전체만 적용한다. 속성 하나만 고르거나 안쪽 원형을 고르는 길은 없다.

Unity는 속성 단위·Component 단위·추가 객체 단위 적용과 적용 대상(바깥·안쪽 prefab) 고르기를 제공한다. 사용자 지시(prefab 전체 범위 — 축소 없음)로 Rocks도 이 범위를 다 한다: 항목 고르기(16.28.2절)와 안쪽 목표(16.28.9절).

#### 16.28.2 규칙 — 무엇을 올리는가

인스턴스 I(prefab P의 추적 인스턴스 — 레벨 배치, 세션 중첩, variant 편집 인스턴스 모두)의 지금 집합 S는 원형 A(P의 해석된 원형)에 대고 Capture한 집합이다. Apply는 P를 P'로 바꿔, 고른 항목 S_sel에 대해 다음이 성립하게 한다:

- P'의 해석된 원형 A'에서, 고른 항목의 단위 값·추가 노드·삭제가 I의 지금 상태와 같다.
- 고르지 않은 단위는 A 값 그대로다.

**항목 분류**: Capture가 낸 S의 항목마다 다음 가운데 하나다. 편집기는 이 분류를 그대로 보여 준다.

| 분류 | 뜻 | 올림 |
|---|---|---|
| `Applicable` | 올릴 수 있다 | 고르면 올린다 |
| `InstanceScope` | 최상위 필드가 `EditScope = "Instance"`다(UI 툴킷 7.3절 (a), UE `SkipInstanceOnlyProperties`) | 올리지 않고 인스턴스에 남는다 |
| `Placement` | 최상위 root의 relativeTransform·attachParent다(UE root transform 규칙 — 앵커가 배치 위치다) | 올리지 않는다 |
| `Carried` | 수집이 옮긴 고아·검토 항목이다(16.6절 — 대상이 원형에 없거나 버전이 다름) | 올리지 않는다 |
| `CrossLayer` | 중첩 층 안 단위가 그 층 밖 노드를 가리킨다(P6-D9 — 중첩 안에서 바깥을 가리키는 참조는 원형이 담지 못한다) | 올리지 않는다 |

- 추가 노드 record 안의 필드는 분류하지 않는다. 추가 노드는 통째로 옮긴다(UE `AddComponentsToBlueprint`와 같다).
- `EditScope = "Archetype"` 필드 항목(편집 위치 위반 — 진단만 있던 값)은 `Applicable`이다. 원형으로 옮기는 것이 그 필드의 제자리다.
- 분류는 항목 순서대로 하고, 한 항목에 둘 이상이 맞으면 표 위쪽이 이긴다.

**고르기 닫힘**: 고른 목록은 다음처럼 닫는다. 닫은 결과를 돌려주므로 편집기가 실제 올릴 목록을 보여 줄 수 있다.

- 추가 노드 항목을 고르면 그 자손 추가 노드와, 그 노드들을 주소로 둔 값·key 항목이 따라온다.
- 추가 노드를 주소로 둔 값·key 항목을 고르면 그 노드와 조상 추가 노드가 따라온다.
- 삭제 항목은 혼자다. 삭제한 노드의 Outer 자손은 원형에서 함께 사라진다(spawn과 같다).
- 올리지 않는 분류의 항목이 닫힘에 끌려 들어오면 고르기 전체가 `InvalidArgument`다(그 항목을 진단으로 낸다). 예: `InstanceScope` 값을 가진 추가 노드는 통째로 옮기므로 이 경우가 없다. 실제로는 `CrossLayer` 값이 매달린 추가 노드가 해당한다.

#### 16.28.3 길 — 새 편집 세션에 병합 입력으로 연다

Apply는 P를 **적용 전용 편집 World**에 새로 연다. 열 때 원래 입력(본문, 중첩 `overrides`, variant `overrides`)에 S_sel을 합쳐서 연다. 그 세션을 `SavePrefab`으로 저장한다. 그다음 세션을 닫고 원 World를 다시 맞춘다.

까닭:

- 살아 있는 세션 노드에 쓰면 구조 필드(attachParent 등 setter 없는 ReadOnly)·추가 노드·삭제를 따로 만들어야 한다. spawn의 적용 부품은 staged에서 이것을 다 한다(13.6절). 합친 입력으로 열면 그 부품을 그대로 쓴다.
- 새 세션이라 사용자가 연 다른 세션의 저장하지 않은 편집이 섞이지 않는다. 실패하면 세션을 버리면 된다(원자적 — 저장 전 실패는 아무것도 바꾸지 않는다).
- 결과 P'는 늘 `SavePrefab`이 만든다. 행·revision·검증을 다시 구현하지 않는다.

적용 전용 편집 World는 호출자(편집기 — ST)가 만들어 넘긴다. 빈 편집 World와 그 `PrefabLevelPlacements`다. Prefab 모듈은 World를 만들지 않는다(P7-D5와 같은 나눔).

#### 16.28.4 층 나누기와 주소 옮기기

S는 A의 주소 체계다. 주소 번호 1..`archetypeNodes`는 A 노드이고, 그 뒤는 S의 추가 노드다. P의 저장물은 층으로 나뉜다. 그래서 S_sel을 층마다 나누고 그 층의 주소 체계로 옮긴다.

**층**:

- P가 variant(base Q)면 층은 하나다: `P.overrides`(V)이고 주소 체계는 Q 원형 + V 추가 노드다. A의 노드 주소는 Q 원형 노드 주소이거나 V 추가 노드 주소 `([], X)`다. 그래서 주소를 바꿀 필요가 없다.
- P가 variant가 아니면 층은 다음과 같다.
  - **본문**: 경로가 빈 A 노드(P 본문 노드)와 본문 층 추가 노드다. 주소 체계는 본문 원형 B(구성 칸을 뺀 본문 원형 — 열기가 놓는 것) + S 본문 추가 노드다.
  - **중첩 i**: 경로 머리가 `nested[i]` NodeGuid N_i인 A 노드다. 주소 `([N_i] + rest, X)`는 `(rest, X)`로 바뀐다. 주소 체계는 N_i 원형 + `nested[i].overrides`(O_i) 추가 노드 + S 중첩 i 추가 노드다.

**추가 노드의 층**: 가장 가까운 A 노드 조상(Outer 사슬)의 층이다. 최상위 추가 Actor(`parent` 0)는 본문 층이고, variant면 V다.

**번호 다시 매기기**: payload·record 안 참조 번호를 그 층 번호로 바꾼다. Core `RewriteUnitReferences`·`RewriteRecordReferences`(16.13절)를 번호 표와 함께 쓴다. 대상 주소별 처리는 다음과 같다.

| 참조 대상 | 본문 층 항목 | 중첩 i 층 항목 |
|---|---|---|
| 같은 층 노드 | 그 층 번호 | 그 층 번호 |
| 본문 층 → 중첩 노드 | 0으로 두고 교차 고침 목록에 넣는다(16.28.6절) | — |
| 중첩 i → 다른 층 노드 | — | `CrossLayer`(16.28.2절 — 올리지 않음) |
| 0(null) | 0 | 0 |

SoftEntityId 값은 바꾸지 않는다. S의 SoftEntityId는 A 주소 Entity로 정규화되어 있다. 세션의 본문 Actor Entity는 NodeGuid이고, 중첩 노드 Entity는 `DerivePrefabEntityId(N_i, AddressEntity(rest, X))`다. 이것은 `AddressEntity([N_i] + rest, X)`와 같다(`DerivePrefabAddressEntity` 정의). 그래서 값이 이미 세션 Entity다.

#### 16.28.5 집합 병합 `MergePrefabOverrideSets`

중첩·variant 층은 저장물에 이미 집합 O(O_i 또는 V)가 있다. 층으로 옮긴 S_L은 "원형 + O"에 대고 잰 차이다. 그러므로 새 층 집합 R은 다음을 만족해야 한다: **spawn(원형, R)의 상태 = spawn(원형, O) 위에 S_L을 적용한 상태**.

규칙(같은 주소 체계 — 주소는 (경로, NodeGuid)로 맞춘다):

- **값 항목**: S_L 항목의 (주소, 단위 경로)와 같은 O 항목은 버리고 S_L 항목을 넣는다. 단위 분해는 두 집합이 같은 스키마 정규화(`AddOverrideUnits`)를 쓰므로 같은 필드는 같은 단위 경로다. 스키마 버전이 다른 O 항목(검토 항목)은 16.27절 M1처럼 버리지 않고 남긴다. 그 노드의 S_L 항목은 지금 버전이다. 그래서 O의 옛 타입 버전 행과 겹치면 병합이 실패한다(`NeedsReview` 진단). 사용자가 검토 항목을 먼저 정리한다.
- **key 항목**: (주소, 경로, keyKind, key)로 같은 방식이다. 필드 통째 값 항목과 key 항목이 같은 필드에서 섞이지 않는다(필드마다 한 종류 — 13.4절).
- **삭제**: S_L이 원형 노드를 지우면 `removed`에 더하고, 그 노드와 Outer 자손을 주소로 둔 O 값·key 항목을 버린다. S_L이 O 추가 노드를 지우면 그 추가 항목과 자손 추가 항목을 버리고, 그 노드들을 주소로 둔 O 항목도 버린다.
- **추가**: S_L 추가 항목을 R 끝에 붙인다. O 추가 노드의 NodeGuid와 겹치면 계약 위반이다(같은 인스턴스 안 NodeGuid는 유일하다). `InvalidArgument`와 Error 로그다.
- **참조 번호**: R 주소 표는 원형 노드, O 추가(남은 것), S_L 추가 순이다. 남은 O 항목과 S_L 항목의 payload·record 번호를 R 번호로 다시 매긴다. 버린 O 추가 노드를 가리키던 번호는 0이다. 그런 값이 남는 것은 그 단위가 S_L에 없을 때뿐이다. 그때 I의 지금 값은 이미 null이므로(지운 노드를 가리키던 값 — spawn이 null로 썼다) 결과가 같다.
- **typeVersions**: 두 집합의 행을 합친다. 같은 타입의 버전이 다르면 위 값 항목 규칙대로 실패한다.
- O의 명시 열쇠·`unapplied`는 저장물 집합에 없다(추적 항목 몫). 병합은 집합만 본다.

병합은 데이터만 본다(World 없음). 시험의 기준은 위 등식이다: 같은 원형에 대해 "O로 spawn한 뒤 S_L 값을 쓴 상태"와 "R로 spawn한 상태"를 Capture해 비교한다.

#### 16.28.6 열기의 apply 입력

`PrefabEditOpenInput::apply`(`const PrefabApplyLayers*` — 16.28.4절 나누기의 결과)를 더한다. null이면 지금 열기와 같다.

- **variant**: 기준 원형을 `Merge(V, S_V)`로 추적 spawn한다.
- **중첩 i**: `SpawnPrefabPlacement`의 overrides를 `Merge(O_i, S_i)`로 바꾼다.
- **추가 중첩 항목**(NestedInstance — ~~S가 세션 인스턴스에서 왔을 때만 있다. 레벨 배치 집합은 spawn이 거부한다, P6-D8~~ PF8b2b부터 레벨 인스턴스 집합에도 있다(29장 16.37.3절 B9 1) — 처리는 같다. 레벨 인스턴스의 G가 P 자신이면 P가 P를 품어 저장 순환 검사가 `PrefabCycle`로 거부한다):
  - variant면 V의 추가 항목이다(병합 그대로).
  - 비variant이고 본문 층(`parent` 0)이면 P의 새 중첩 배치가 된다. NodeGuid는 그 추가 노드 NodeGuid이고, transform은 그대로다. 그 안 노드 항목(경로 머리 = 그 NodeGuid)이 새 배치의 overrides다. 열기는 새 배치를 다른 중첩처럼 spawn하고 `Nested()`에 더한다. 저장은 `nested`에 그 배치를 쓴다.
- **본문**: `PlacePrefabArchetype`에 `overrides`(본문 층 S_B)와 `added` 출력을 더한다.
  - 추가 노드도 Place 규칙을 따른다: Placed 목록에 넣고 Entity = 주소 Entity다. 추가 Actor는 NodeGuid다.
  - 세션 대응표에 추가 Component handle → NodeGuid를 넣는다. 다시 저장해도 NodeGuid가 그대로다(P7-D7).
  - S_B의 삭제는 그 노드를 놓지 않는다.
- **교차 고침**: 본문 층 단위 가운데 중첩 노드를 가리키던 참조를 쓴다. 이 단위는 놓기 때 0이었다(16.28.4절 표). 열기가 끝난 뒤 살아 있는 세션 노드에 쓴다.
  - 원형 값을 쓰던 `PrefabRevertPlanner`를 "주어진 단위"를 쓰도록 넓힌다. 단위 출처는 S 항목 payload, 또는 추가 노드 record의 그 최상위 필드다.
  - 참조 번호는 해석 콜백으로 세션 handle을 얻는다. 본문은 세션 노드 표, 중첩은 `FindPrefabNode(Nested()[i], rest)`다.
  - 구조 필드라 계획할 수 없으면(`Unplannable`·`TopRoot`) Apply 전체가 실패한다. 진단은 그 항목이다.
  - 본문 → 중첩 참조는 저장이 행(`crossReferences`)으로 쓴다. attachParent 자리는 행이 아니다(14.8절). 그래서 본문 Component를 중첩 노드에 붙이는 항목은 저장 전에 이 단계에서 걸러진다.

#### 16.28.7 흡수 규칙 — 원형에 들어간 추가 노드(spawn)

Apply로 I의 추가 노드 X가 P' 노드가 된다. 본문 층·variant면 주소 `([], X)`이고, 중첩 i 층이면 `([N_i], X)`다(그 층 집합 안에서 `([], X)` — 바깥 원형은 경로 머리를 붙인다). 그 뒤 I와, X를 복사해 지닌 다른 인스턴스(편집기 복사는 추가 NodeGuid를 그대로 둔다 — 14.9절)의 집합에는 여전히 추가 항목 X가 있다. 본문 층이면 주소가 겹쳐 지금 spawn이 실패한다(레벨 로드도 실패해 배치가 PF7a0 보관으로만 남는다). 중첩 층이면 주소가 달라 X가 둘 생긴다.

규칙(Runtime spawn 적용 부품): 추가 항목 X에 대해 원형에 NodeGuid가 X인 노드가 있고, 그 노드의 Outer가 추가 항목의 `parent` 노드이며 타입(선언 subobject는 SubobjectGuid)이 같으면 **흡수**한다. 주소가 아니라 (NodeGuid, Outer, 타입)으로 맞춘다.

- 새 객체를 만들지 않는다. 추가 record를 그 원형 노드의 staged 객체에 적용한다(추가 노드를 만들 때와 같은 Record 적용 — 참조 번호는 같은 주소 표로 푼다).
- 그 추가 노드를 주소로 둔 값·key 항목과 자손 추가 항목은 그 원형 노드에 걸린다.
- 노드 Entity: 본문 층·variant면 추가 노드 Entity `Derive(I, X)`와 원형 노드 Entity `Derive(I, AddressEntity([], X))`가 정의상 같다. 그래서 SoftEntityId·세이브 참조가 그대로 맞는다. 중첩 층이면 원형 노드 Entity가 `Derive(I, AddressEntity([N_i], X))`라 다르다. spawn은 흡수한 노드의 옛 Entity → 새 Entity 대응을 낸다(`PrefabSpawnedNode` 옆 출력). 편집기 전파는 이 대응으로 같은 World 안 SoftEntityId를 고친다(16.28.9절과 같은 부품). 고칠 수 없는 곳(다른 Level·세이브 데이터)은 `PrefabAddedNodeAddressChanged` Warning에 남긴다. 그래서 Apply 준비는 중첩 층으로 가는 추가 노드를 결과에 따로 표시하고, 편집기는 그 Warning을 미리 보여 준다.
- 다음 수집은 원형 노드 X를 원형 노드로 보고 차이만 쓴다. 추가 항목은 다음 저장에서 사라진다.
- 진단: `PrefabAddedNodeAbsorbed`(새 코드, Info 정보 — 인스턴스·NodeGuid)다. 사용자 값은 잃지 않는다(record를 적용했다).
- Outer 주소나 타입이 다르면 흡수하지 않는다. 그 추가 항목은 고아(`PrefabOverrideOrphaned`)로 `unapplied`에 들어가 옮겨진다(16.6절). 주소 겹침 spawn 실패는 이 규칙으로 없어진다.
- Cooked 구성: 쿡된 원형과 레벨이 같은 쿡에서 나오면 흡수할 일이 없다. 그래도 흡수를 만나면 진단만 하고 같은 규칙이다(쿡 거부는 PF8이 정한다).

이 규칙 덕분에 Apply가 원 World를 따로 다룰 필요가 없다. I는 보통 전파(PF7a2 — 구조가 달라 다시 spawn)로 흡수를 거친다. 올린 값은 A' 값과 같아 다음 수집에서 빠진다. 올린 삭제는 대상이 A'에 없어 목적 달성으로 빠진다(3.7절 표).

#### 16.28.8 마무리 — 저장·닫기·원 World·명시 열쇠

`ApplyPrefabInstance`가 차례로 한다:

1. **준비**: I를 Capture하고(`CapturePrefabPlacement` — 명시 열쇠 포함) 분류한다. 고르기를 닫고, 층을 나눠 주소를 옮긴다. 실패하면 아무것도 바꾸지 않는다.
2. **열기**: 적용 전용 편집 World에 P를 apply 입력으로 연다(16.28.6절). 교차 고침까지 한다.
3. **저장**: `SavePrefab(session.SaveInput)`. 저장 진단은 결과에 붙인다.
4. **닫기**: 세션 Actor와 중첩·variant 인스턴스 Actor를 파괴 요청하고 세션을 비운다. 2–3이 실패해도 닫는다.
5. **원 World**: `RebasePrefabWorldInstances(원 World)`. I를 포함한 그 World의 P 인스턴스가 P'로 간다. 다른 열린 World는 편집기가 P7-D5대로 돈다.
6. **명시 열쇠**: 호출자가 준 `PrefabExplicitOverrides`(I의 것)에서 올린 단위·key의 표지를 지운다. 올린 추가 노드는 `Forget`이다. 주소는 A 주소다. 5 뒤 I의 추가 노드는 원형 노드가 된다. 같은 주소 `([], X)`라 같은 열쇠다. 그래서 표지를 지우지 않으면 올린 값이 원형 값과 같아도 명시로 남는다.

- 3까지 실패하면 P는 그대로이고 I도 그대로다(원자적).
- 3이 성공하고 5가 실패하면, P'는 저장되었고 원 World 인스턴스 일부가 옛 원형이다. 그 결과를 그대로 돌려준다(전파 실패 규칙 — 16.21절). 6은 5가 I를 갱신했을 때만 한다.

같은 인스턴스를 연쇄로 다시 적용하지 않는다(3.7절): 5의 전파는 원형 저장 뒤 한 번이다.

**undo**: P7-D6대로 ST가 묶는다. 결과는 P 옛 저장물(패키지 byte가 아니라 저장 전 revision — ST가 패키지 undo를 맡는다)과 전파 before 목록을 돌려준다.

#### 16.28.9 안쪽 목표 적용 (PF7c3)

구현 단위는 16.29.13절([20-Pf7c3Inner](20-Pf7c3Inner.ko.md))이 정한다: 목표는 Apply 한 번에 하나이고, 빼기는 `SubtractPrefabOverrideSet`이며, 같은 World Entity 대응표는 필요 없다(개정 118).

항목마다 목표 원형 T를 고를 수 있다. 목표는 그 항목 노드를 품은 층 사슬의 원형이다: I의 prefab P, P가 variant면 기준 사슬의 각 prefab, 중첩 노드면 그 중첩 prefab N과 N 안쪽.

- T에 올릴 S_T는 16.28.4절처럼 T의 주소 체계로 옮긴 항목이다(경로 머리를 T까지 벗긴다).
- 사이 층 L(I와 T 사이 — P의 O_i, 중간 variant의 V 등)에서 같은 단위를 덮던 항목을 지운다. 지우지 않으면 바깥 층이 이겨 올린 값이 I에 보이지 않는다. 지우는 것은 L 집합에서 그 (주소, 단위)·key 항목을 빼는 병합이다(`MergePrefabOverrideSets`의 빼기 입력).
- 저장 순서는 안쪽부터다(T → … → P). 각 원형마다 적용 전용 세션을 열어 저장하고, 그 원형을 쓰는 원 World 인스턴스를 전파한다.
- 앞 원형 저장이 성공하고 뒤가 실패하면 부분 성공이다. 앞 저장은 그 자체로 맞는 변경이다(가려져 안 보일 뿐). 결과는 원형마다 성공·실패를 돌려준다.
- 추가 노드를 안쪽 T에 올리면 T의 노드가 된다. 그 Entity는 T 안 주소 Entity이고 I에서는 `AddressEntity(경로, X)`다. 이것은 I의 추가 노드 Entity `Derive(I, X)`와 다르다(경로가 붙는다). 그래서 I 쪽 SoftEntityId 참조가 바뀐다. 안쪽 목표에 추가 노드를 올리면 `PrefabAddedNodeAddressChanged` Warning(인스턴스·NodeGuid)을 내고, 같은 World 안 그 Entity를 가리키는 SoftEntityId는 전파 전에 대응표로 고친다(`EntityRemap` — 복제 hook과 같은 부품). 다른 Level·세이브 데이터의 참조는 고칠 수 없으므로 Warning에 남긴다.

#### 16.28.10 오류·진단

- 준비 오류(Capture·분류·고르기 닫힘·주소 옮기기): 그 오류, P·I 그대로.
- 열기 오류(병합 계약 위반·spawn·놓기·교차 고침 계획): 그 오류와 진단, 세션 닫음, P·I 그대로.
- 저장 오류: 그 오류와 저장 진단, 세션 닫음.
- 전파 오류: 저장은 남는다. 결과에 전파 결과를 그대로 담는다.
- 새 진단 코드(AS 4.6절 표 개정): `PrefabAddedNodeAbsorbed`(Info), `PrefabAddedNodeAddressChanged`(Warning), `PrefabApplySkipped`(항목 분류가 올림 아님 — 고른 항목에만, Info).

#### 16.28.11 API(PrefabEditor)

```cpp
// 항목 분류(16.28.2절)
enum class PrefabApplyClass : uint8 { Applicable, InstanceScope, Placement, Carried, CrossLayer };

// 준비 결과: S, 항목마다 분류, 층 나누기
struct PrefabApplyPlan { PrefabOverrideSet set; Array<PrefabApplyClass> values, keys, added, removed; ... };

// I를 Capture하고 분류한다(편집기 목록용 — 고르기 전)
Result<void> PlanPrefabApply(PrefabWorld& prefabs, PrefabInstanceId instance,
                             const PrefabExplicitOverrides* explicitOverrides, PrefabApplyPlan& out);

// 고르기 닫힘: selected(빈 = 올릴 수 있는 것 전부)를 닫아 closed에 담는다
Result<void> ClosePrefabApplySelection(const PrefabApplyPlan& plan,
                                       Span<const PrefabOverrideEntryRef> selected,
                                       Array<PrefabOverrideEntryRef>& closed);

// 집합 병합(16.28.5절 — 데이터만)
Result<void> MergePrefabOverrideSets(Allocator&, const PrefabOverrideSet& base,
                                     const PrefabOverrideSet& apply, PrefabOverrideSet& out,
                                     Array<PrefabOverrideIssue>* issues);

// 마무리까지 한 번에(16.28.8절)
struct PrefabApplyInput { PrefabWorld* source; PrefabInstanceId instance; ... selection;
                          EditorPackageSet* set; const AssetDatabaseLock* lock;
                          PrefabLevelPlacements* scratch; ObjectHandle scratchLevel;
                          PrefabExplicitOverrides* explicitOverrides; };
Result<PrefabApplyResult> ApplyPrefabInstance(const PrefabApplyInput& input, AssetDiagnostic*);
```

이름·칸은 구현 전 확인(16.28.12절)에서 정한다. 공개 주석은 목적·예·인자·오류·수명을 적는다.

#### 16.28.12 단계와 시험

| 단계 | 내용 |
|---|---|
| PF7c0 | 구현 전 확인: Capture가 옮긴 항목을 S 번호로 내는지, NestedInstance 추가 주소가 A에서 어떻게 보이는지, `PlacePrefabArchetype` overrides 길, 플래너 넓히기 모양 |
| PF7c1 | 데이터: 분류·고르기 닫힘·층 나누기·주소 옮기기, `MergePrefabOverrideSets`, 흡수 규칙(Runtime spawn) |
| PF7c2 | 열기 apply 입력(본문 놓기 overrides·중첩·variant·새 중첩 배치), 교차 고침(플래너 넓히기), `ApplyPrefabInstance` 마무리 |
| PF7c3 | 안쪽 목표: 목표 고르기, 사이 층 빼기 병합, 안쪽부터 저장, 추가 노드 Entity 대응 |

시험(모두 PrefabEditor 시험, 결과 원형은 다시 해석해 확인):

- 분류: `PrefabApply_ClassifyEntries`(Instance 범위·최상위 root transform·옮긴 고아·교차 층 각각), `PrefabApply_ArchetypeScopeApplies`.
- 고르기: `PrefabApply_SelectionClosesAddedSubtree`, `PrefabApply_SelectionPullsAddedAncestors`, `PrefabApply_SelectionRejectsSkippedInClosure`.
- 병합: `PrefabMerge_ValueReplaces`, `PrefabMerge_KeyReplaces`, `PrefabMerge_RemoveArchetypeNodeDropsEntries`, `PrefabMerge_RemoveAddedNodeDropsSubtree`, `PrefabMerge_AddedRenumbers`, `PrefabMerge_StaleVersionConflictFails`, `PrefabMerge_SameAsLayeredSpawn`(등식 차등 시험).
- 흡수: `PrefabSpawn_AddedNodeAbsorbed`(record 값 유지·Entity 같음·다음 수집에서 추가 항목 없음), `PrefabSpawn_AddedNodeOuterMismatchOrphaned`, `PrefabSpawn_CopiedInstanceAbsorbsAfterApply`.
- 본문 Apply: `PrefabApply_BodyValue`(다른 인스턴스 전파 포함, Instance 범위 값은 남음), `PrefabApply_BodyKeys`, `PrefabApply_BodyAddedComponentKeepsNodeGuid`, `PrefabApply_BodyAddedActor`, `PrefabApply_BodyRemovedNode`, `PrefabApply_BodyStructureField`(attachParent — 살아 있는 쓰기로는 못 하던 것), `PrefabApply_SelectedEntriesOnly`.
- 중첩·variant: `PrefabApply_NestedNodeValueGoesToNestedOverrides`, `PrefabApply_VariantMerges`, `PrefabApply_BodyToNestedReference`(교차 고침 → 행), `PrefabApply_CrossLayerSkipped`, `PrefabApply_SessionNestedAddedNested`(새 중첩 배치).
- 마무리: `PrefabApply_ExplicitMarksCleared`, `PrefabApply_FailureLeavesAssetAndInstance`(열기·저장 실패 — 패키지 byte·인스턴스 그대로), `PrefabApply_SaveThenRebaseFailureReported`, `PrefabApply_SourceInstanceCollectsEmpty`(올린 뒤 전체 올림이면 다음 수집이 Instance 범위 항목만).
- 안쪽 목표: `PrefabApply_InnerTargetClearsIntermediate`, `PrefabApply_InnerTargetVariantBase`, `PrefabApply_InnerTargetPartialSave`, `PrefabApply_InnerAddedNodeEntityRemapped`.

### 16.29 PF7c 상세 교차검증 반영(개정 23)

교차검증(치명 0·필수 6·권장 6·사소 3)을 반영한다. 길(적용 전용 세션 + 병합 입력 + `SavePrefab`)은 그대로다. 16.28절과 다르면 이 절이 맞다.

**길의 장점 보충**: 저장은 세션의 중첩·variant 인스턴스를 다시 수집한다. 그래서 병합 결과 R은 "spawn 입력으로 같은 상태를 만든다"만 만족하면 된다. R의 byte 모양은 저장 결과가 아니다. 병합 시험은 16.28.5절 등식(Capture 비교)으로 하고, Apply 시험은 저장된 P'를 다시 해석·spawn해 Capture한다.

#### 16.29.1 필수

- **F1 — 고르기 닫힘은 참조도 닫는다**: 고른 값·key 항목의 payload와 고른 추가 노드 record가 가리키는 추가 노드도 따라온다. 객체 참조 번호와 SoftEntityId(그 추가 노드의 A 주소 Entity) 모두다. 닫힘은 고정점까지 반복한다(따라온 노드의 record도 다시 본다). 따라온 노드의 조상 규칙(16.28.2절)도 같이 돈다. 시험 `PrefabApply_SelectionPullsReferencedAdded`.
- **F2 — `External` 분류**: SoftEntityId 값이 A 노드 주소 Entity와 S 추가 노드 Entity 어디에도 없으면(레벨의 다른 Actor 등) 그 항목은 `External`이다. 올리지 않는다. 추가 노드 record 안에 그런 값이 있으면 그 추가 노드가 `External`이다(통째로 옮기므로). 준비 단계가 판정한다. 객체 참조는 수집이 이미 거부한다(`PrefabExternalReference`). 분류 표 순서: `InstanceScope`, `Placement`, `Carried`, `External`, `CrossLayer`.
- **F3 — 병합의 통째 값·key 섞임**: 집합 하나 안에서는 필드마다 한 종류지만, O와 S_L 사이에서는 섞일 수 있다.
  - S_L이 key 필드 F의 key 항목이고 O가 F 통째 값이면, S_L key 연산(넣기·쓰기·지우기)을 O payload에 접어 새 통째 값 항목을 만든다. key 비교는 컨테이너 동등 규칙(Name 대소문자 무시)이다.
  - S_L이 F 통째 값이면, F를 접두로 둔 O의 값·key 항목을 모두 버린다.
  - 일반 규칙: S_L 값 항목 경로가 O 항목 경로의 접두이거나 그 반대면 O 항목을 버린다(단위 정규화가 같아 대개 같은 경로지만, 버전이 바뀐 struct는 다를 수 있다).
  - 시험 `PrefabMerge_KeysFoldIntoWholeValue`, `PrefabMerge_WholeValueDropsKeys`.
- **F4 — 흡수는 만들 때와 같은 결과**: 흡수할 원형 노드의 staged 객체를 노드 기준 Record(클래스 기본값 — 추가 노드를 만들 때 쓰는 기준과 같다)로 되돌린 뒤 추가 record를 적용한다. 원형 값은 쓰지 않는다. 그래서 X를 복사해 지닌 인스턴스 I2가 기본값으로 둔 필드는 흡수 뒤에도 기본값이다. PF7c0 확인 목록에 "추가 record가 클래스 기준 대비 차이인지"를 더한다. 시험 `PrefabSpawn_CopiedInstanceAbsorbsAfterApply`에 "I2만 기본값으로 둔 필드"를 넣는다.
- **F5 — 흡수는 펼치기에도**: X는 다른 원형 집합에도 있을 수 있다(P의 다른 variant의 추가 X, P를 중첩한 바깥 prefab `nested[i].overrides`의 추가 X — 편집기 복사가 NodeGuid를 유지한다).
  - 흡수는 spawn과 펼치기(PrefabExpand 묶음 적용)가 같이 쓰는 적용 부품(`PrefabOverrideApply`)에 둔다.
  - 펼치기 frame 겹침 검사(15.6절, `PrefabDuplicateNodeGuid`)는 흡수한 추가 항목을 겹침으로 세지 않는다.
  - 시험 `PrefabResolve_VariantAddedNodeAbsorbedAfterApply`, `PrefabResolve_NestedOverrideAddedNodeAbsorbed`.
- **F6 — 열린 편집 세션과 충돌**: 사용자가 P(또는 안쪽 목표 T)를 편집 세션으로 열어 두었으면 Apply를 `Unsupported`와 Error 로그("close or save the open editor of prefab ... first")로 거부한다. 열린 세션 목록은 Prefab 모듈이 모르므로 입력 `openAssets`(편집기가 넘기는 열린 prefab AssetId 목록)로 받는다. 거부하지 않으면 사용자가 뒤에 자기 세션을 저장할 때 P'를 옛 기준으로 덮어 올린 변경이 조용히 사라진다. 시험 `PrefabApply_OpenSessionRejected`.

#### 16.29.2 권장

- **R1 — 병합 입력과 주소 표**:
  - `MergePrefabOverrideSets`는 층 원형을 받는다(삭제 노드의 Outer 자손 판정에 NodeTable이 필요하다).
  - R 주소 표의 원형 칸은 O의 원형 주소 칸 그대로다(고아 주소 포함 — 옮기기가 `archetypeNodes` 안에 둔다, 16.15절).
  - S_L의 원형 주소 칸 가운데 O 추가 노드에 해당하는 주소는 R의 O 추가 칸 번호로 옮긴다.
  - typeVersions 충돌은 타입 단위다: O에 타입 T의 옛 버전 행이 있으면, S_L에 T 노드 항목이 하나라도 있을 때 병합 전체가 `NeedsReview`로 실패한다(상관없는 노드라도). 시험 `PrefabMerge_StaleVersionConflictFails`가 다른 노드 경우를 담는다.
- **R2 — 준비의 Capture**:
  - 부착된 인스턴스도 올릴 수 있어야 한다. `CapturePrefabPlacement`는 부착 인스턴스를 거부하므로(PrefabPlacementSync.cpp 부착 검사), 준비는 추적 항목에서 `CollectPrefabOverrides`를 직접 부르는 내부 길을 쓴다(Capture와 같은 입력 — fill·명시 열쇠·옮기기).
  - Capture 결과에 옮긴 항목 표(S 번호의 `PrefabOverrideEntryRef` 목록)를 출력으로 더한다(수집 입력 `carried`의 결과 번호). `Carried` 분류가 이것을 쓴다.
  - `ApplyPrefabInstance`는 `PrefabApplyPlan`을 입력으로 받는다. 다시 수집한 S가 plan의 S와 byte로 같은지 본다. 다르면 `InvalidArgument`(편집기가 고른 뒤 인스턴스가 바뀌었다 — 다시 고르게 한다).
- **R3 — 올리지 못하는 상태 알림**:
  - 수집이 기록하지 못한 body 진단 상태(Event 바인딩 차이, rootComponent 바꿈, 앵커 없이 뗀 root 등 — `PrefabOverridePathInvalid` 본문 진단)는 S에 없어 올라가지 않는다. 준비 결과에 그 진단을 `PrefabApplySkipped`(Warning)로 담는다.
  - 추가 노드 record 안의 `EditScope = "Instance"` 필드는 통째 옮기기대로 원형에 들어간다(UE `AddComponentsToBlueprint`와 같다). 저장이 `PrefabEditScopeViolation`(원형 저장물의 Instance 필드가 클래스 값과 다름)을 내므로 따로 진단하지 않는다.
- **R4 — 교차 고침은 행 길로**: 플래너를 넓히지 않는다. 본문 층 단위 가운데 중첩 노드를 가리키는 참조 자리를 `PrefabCrossReference` 행으로 바꿔 `PlacePrefabArchetype`의 `references.rows`에 덧붙인다(강한 자리는 staged 쓰기, weak는 Commit 뒤 복원 — 이미 있는 길). payload의 참조 자리 경로는 Core 참조 걷기(`RewriteUnitReferences` 계열)에 자리 경로 출력을 더해 얻는다.
  - 행으로 담을 수 없는 자리(Map·Set 원소 안, attachParent — 14.8절)는 준비 단계에서 `CrossLayer`로 분류한다(올리지 않음). 열기·저장에서 늦게 실패하지 않는다.
  - 16.28.6절 교차 고침 문단과 16.28.11절 플래너 언급은 이것으로 바뀐다.
- **R5 — 안쪽 목표**:
  - 전파는 모든 저장이 끝난 뒤 원 World마다 `RebasePrefabWorldInstances`를 한 번 부른다(해석 키가 층마다 비교되므로 충분하다). 저장마다 전파하지 않는다. 명시 열쇠 정리는 그 뒤 I를 전파 결과 원소(`old == instance`)로 찾아 한다(개정 118 — 16.29.13절).
  - `CrossLayer`·`External` 분류는 목표 T 기준으로 다시 한다(T 밖 노드를 가리키는 참조).
  - 사이 층 빼기는 층마다 그 층 주소 체계로 옮긴 (주소, 단위)·key를 뺀다(예: P의 `O_{N1}`과 N1 prefab의 `nested[N2].overrides`). 시험 `PrefabApply_InnerTargetTwoLevels`.
  - 저장 순서·부분 성공 규칙(16.28.9절)은 그대로다. 전파는 부분 성공이어도 마지막에 한 번 한다.
- **R6 — Cooked 흡수**: 16.28.7절의 "같은 쿡이면 흡수할 일이 없다"는 틀렸다. Apply 뒤 다시 저장하지 않은 레벨은 추가 X를 그대로 지니고 쿡에 들어간다. 규칙:
  - 쿡 실행에서도 같은 흡수 규칙이다(본문 층은 Entity가 같아 무해하다).
  - 쿡(PF8)은 흡수가 일어나는 배치를 Warning(`PrefabAddedNodeAbsorbed`)으로 알린다. Actor Entity가 바뀌는 흡수는 쿡 오류다 — 실행 중 다른 Level·세이브 참조가 깨지기 때문이다(개정 117 — 비Actor 중첩 흡수는 참조가 바뀌지 않아 Warning뿐이다. 19-Pf7c2Apply.ko.md PF7c2c2). 해결은 그 레벨을 편집기에서 다시 저장하는 것이다.
  - Apply 결과는 영향받는 원 World 밖 레벨을 알 수 없으므로, 편집기(ST)가 "이 prefab을 쓰는 레벨 다시 저장" 안내를 낸다.

#### 16.29.3 사소

- S1: 분류가 겹치면 16.29.1절 F2의 순서(`Applicable`이 아닌 분류 가운데 앞쪽)가 이긴다.
- S2: I가 편집 World의 세션 중첩·variant 편집 인스턴스이면 원 World 전파에 그 세션 목록이 필요하다. 입력에 `sessions`(`Span<PrefabEditSession* const>`) 칸을 둔다.
- S3: 16.28.4절 SoftEntityId 문장을 고친다.
  - 본문 층: S 값은 A 주소 Entity이고 세션 본문 Entity와 같다(그대로 맞다).
  - 중첩 층: O_i 안의 값은 집합 frame(`AddressEntity(rest, X)`)이고, S_i 값은 바깥 frame(`Derive(N_i, AddressEntity(rest, X))`)이다. spawn의 SoftEntityId 다시 매기기는 대응표에 없는 값을 그대로 두므로 세션 값이 맞다. R은 저장되지 않고 세션 저장이 다시 수집해 집합 frame으로 되돌리므로 결과가 맞다.

#### 16.29.4 바뀐 API와 단계

- 분류: `PrefabApplyClass { Applicable, InstanceScope, Placement, Carried, External, CrossLayer }`.
- `PlanPrefabApply`는 추적 항목에서 직접 수집한다(부착 인스턴스 포함). plan에 S, 분류, 옮긴 항목 표, 건너뛴 상태 진단, 중첩 층으로 가는 추가 노드 표시를 담는다.
- `MergePrefabOverrideSets(allocator, archetype, base, apply, out, issues)`.
- `PrefabApplyInput`: `plan`(필수), `selection`, `openAssets`, `sessions`, 적용 전용 World(`scratch`·`scratchLevel`), `set`·`lock`, `explicitOverrides`.
- PF7c0 확인 목록에 더함: 추가 record가 클래스 기준 대비 차이인지(F4), 수집의 옮긴 항목 결과 번호를 낼 자리(R2), 참조 걷기에 자리 경로를 낼 자리(R4).
- 시험 추가(아래 16.29.5절 결과 반영): `PrefabApply_SelectionPullsReferencedAdded`, `PrefabApply_ExternalSoftEntitySkipped`, `PrefabMerge_KeysFoldIntoWholeValue`, `PrefabMerge_WholeValueDropsKeys`, `PrefabResolve_VariantAddedNodeAbsorbedAfterApply`, `PrefabResolve_NestedOverrideAddedNodeAbsorbed`, `PrefabApply_OpenSessionRejected`, `PrefabApply_AttachedInstance`, `PrefabApply_PlanMismatchRejected`, `PrefabApply_SkippedStatesReported`, `PrefabApply_UnrowableCrossSlotSkipped`, `PrefabApply_InnerTargetTwoLevels`.

#### 16.29.5 PF7c0 구현 전 확인(개정 24)

- **추가 record는 전부 Record다**: 수집은 추가 노드를 `EncodeObjectRecord`로 쓴다(ObjectRecord.h — "기준 없이 모든 값을 쓴다"). 빠지는 필드는 소유 목록·Actor entityGuid·복제 제외·Transient·Event, 추가 루트의 attachParent(앵커 없으면 relativeTransform도)뿐이다(PrefabOverrideCollect.cpp 추가 노드 인코딩). 그래서 F4는 "클래스 기준으로 되돌린 뒤"가 필요 없다. 흡수는 원형 노드 staged 객체에 그 record를 그대로 적용한다. 빠진 필드 가운데 Transient·복제 제외는 원형에도 저장되지 않아 클래스 값이고, 소유 목록은 흡수 노드 자신의 구조다. 결과는 추가 노드를 만들 때와 같다. 시험 "I2만 기본값으로 둔 필드"는 그대로 둔다(record가 기본값을 담아 덮는지 확인).
- **옮긴 항목 표**: 수집은 옮긴 항목을 결과 끝에 붙인 뒤 다시 정렬한다(PrefabOverrideCollect.cpp — `carry_.Merge` 뒤 `Sort`). 정렬 전에 옮긴 항목의 열쇠(값 (주소 NodeGuid·경로), key (주소·경로·keyKind·key), 추가 NodeGuid)를 모아 두고, 정렬 뒤 그 열쇠로 결과 번호를 찾아 `PrefabCollectInput::carriedOut`(`Array<PrefabOverrideEntryRef>*`)에 낸다.
- **참조 자리 경로**: Core `ReferenceNumberMap`은 번호만 받는다(ObjectRecord.h). 교차 참조를 행으로 바꾸려면 자리마다 경로(필드 단계, 배열 index, Map 값 여부)가 있어야 한다. Core에 단위 입구 걷기 `VisitUnitReferenceSlots`(같은 스키마 걷기 — 자리 경로와 번호를 콜백으로)를 더한다. Map 값 안·Set 원소·InstancedStruct 안 자리는 행 경로로 쓸 수 없다고 표시한다(`rowable` 거짓). ObjectSerialization 변경이라 리플렉션·메타 세션에 공지한다(필드·ID 변화 없음 — 함수 추가).
- **중첩 층 추가 노드 주소**: 펼치기는 묶음 추가 노드를 그 층의 주 경로로 낸다(PrefabExpand.cpp `CollectBundleOutput` — `mainPath`). 그래서 O_i 추가 노드의 A 주소는 `([N_i], X)`다(16.28.7절 문장과 같다).
- **놓기 overrides**: `PlacePrefabArchetype`는 spawn과 같은 `SpawnChunk`에 params 하나로 들어간다(PrefabSpawn.cpp). `params.overrides`·`issues`를 넘기고 추가 노드 출력(`PrefabSpawnedNode`)을 받는 인자만 더하면 된다. 놓기 Entity 규칙(Entity = 주소 Entity, 다시 매기기 없음)이 추가 노드에도 그대로인지는 PF7c2 시험(`PrefabApply_BodyAddedActor`가 Entity = NodeGuid를 단언)으로 확인한다.

#### 16.29.6 PF7c1 흡수 규칙 구현(개정 25)

- **계획(`BuildOverridePlan`)**: 추가 항목마다 흡수 후보 실효 노드 `AddedNodePlan::absorb`를 정한다. 모르는 타입·검토·걷어 낸 노드는 후보가 없다.
  - 최상위 추가 Actor는 주 층 빈 경로의 Object 원형 루트가 후보다.
  - 부모가 있는 Object 노드는 부모 실효 노드(원형 노드, 또는 흡수한 추가 노드의 원형 노드)와 같은 층·경로에서 같은 NodeGuid의 Object 노드가 후보다.
  - 선언 subobject는 소유 노드도 흡수했을 때만 후보다. 이때 그 원형 노드의 `PrefabSubobjectNodeGuid(소유 NodeGuid, SubobjectGuid)` ClassSubobject 노드가 후보다.
- **주소 모호성 검사**(15.17절 `PrefabDuplicateNodeGuid`): 후보가 있는 추가 항목은 세지 않는다. 그 주소는 원형 노드로 풀린다. 후보가 없는 겹침(추가 중첩 인스턴스 G가 주 층 노드, 경로 머리 등)은 그대로 거부한다.
- **적용(`OverrideApply::CreateAdded`)**: 후보의 staged 객체에서 타입을 대조하고, 부모가 있으면 Outer도 대조한다. Outer는 새 Core 함수 `ConstructionContext::GetOuter`로 읽는다. 이 함수는 AcquireType과 같은 기준이라 이 트랜잭션의 공개 전 객체도 받는다.
  - 같으면 흡수한다. 노드를 만들지 않고 `PrefabAddedNodeAbsorbed`(Warning)를 남긴다. 추가 Record는 그 원형 노드에 그대로 적용한다(16.29.5절).
  - 다르면 고아(`PrefabOverrideOrphaned`)이고 `unapplied`에 든다.
  - 흡수한 추가 노드는 `AddedNodes()`가 null이다. 주소 조회(`HandleOf`·`EffectiveOf`)는 그 원형 노드로 풀린다. Actor `entityGuid` 쓰기는 하지 않는다(원형 노드 Entity가 맞다).
- **지우기 대응**: 흡수 후보가 있는 추가 노드는 흡수하지 못했어도 그 NodeGuid를 지우기 대응(`EntityRemap{X → 0}`)에 넣지 않는다. 같은 주소 Entity를 원형 노드가 가지므로 넣으면 대응이 겹친다(`from` 유일 검사가 InvalidArgument). spawn(`AddRemovedEntities`)과 펼치기(`ExpandAddMissingEntities`)가 같은 규칙이다. 이 규칙은 주 층 빈 경로 후보로 좁혔다(16.29.8절).
- **중첩 층 흡수의 옛 Entity**: spawn은 옛 Entity `Derive(I, X)` → 새 Entity 대응을 내지 않는다. `deriveExpanded`는 글자 그대로의 `{from, to}`이고 `to` 유일 검사가 있어서다(원형 노드 자신의 대응과 겹친다). 편집기 Apply(PF7c2)가 전파 전에 같은 World의 SoftEntityId 값을 고친다. 고칠 수 없는 곳은 `PrefabAddedNodeAddressChanged`로 남긴다(16.28.7절).
- **진단 코드**: `PrefabAddedNodeAbsorbed`·`PrefabAddedNodeAddressChanged`·`PrefabApplySkipped`를 `AssetDiagnosticCode` 끝에 더했다. 셋 다 경고다(AS 4.6절 표).
- **바뀐 기존 시험**: 주소 겹침이 흡수 후보가 되는 경우는 거부 대신 흡수 또는 고아다.
  - `PrefabOverride_AddedNodeGuidClashRejected`는 `…ClashOrphaned`가 됐다. 타입이 달라 고아로 두고 spawn은 성공한다.
  - `PrefabOverridePlan_LayerContractAndAmbiguity`의 추가 최상위 Actor 겹침은 흡수 후보 단언으로 바꿨다.
- **시험**:
  - `PrefabSpawn_AddedNodeAbsorbed`: 원형 값이 아닌 Record 값을 단언하고, 다음 수집에서 추가 항목이 사라지는지 본다.
  - `PrefabSpawn_AddedRootActorAbsorbed`: Actor는 하나이고 Entity는 `Derive(I, X)`다.
  - `PrefabSpawn_AddedNodeOuterMismatchOrphaned`
  - `PrefabSpawn_CopiedInstanceAbsorbsAfterApply`: I2만 기본값으로 둔 필드가 그대로 기본값인지 본다.
  - `PrefabResolve_VariantAddedNodeAbsorbedAfterApply`
  - `PrefabResolve_NestedOverrideAddedNodeAbsorbed`
  - `ConstructionGetOuter_SeesLiveAndThisTransactionObjects`
- **수집 `carriedOut`**(16.29.5절): `PrefabCollectInput::carriedOut`(`Array<PrefabOverrideEntryRef>*`, null 가능).
  - 합치기 직전 값·key·추가 수를 기억하고, 합친 뒤 끝에 붙은 옮긴 값·key의 정렬 열쇠를 복사한다. 값 열쇠는 (주소, 경로)이고 key 열쇠는 (주소, 경로, 종류, key)다.
  - 정렬 뒤 같은 비교로 이분 탐색해 위치를 낸다. 옮긴 항목은 평소 결과와 겹치면 버려지므로 열쇠가 유일하다. 찾지 못하면 계약 위반 Fatal이다.
  - 옮긴 추가 노드는 정렬하지 않으므로 평소 추가 노드 뒤 위치를 그대로 낸다.
  - 표는 (종류, 위치) 순이다. 들어올 때와 실패할 때 비운다.
  - 시험: `PrefabCollect_CarriedOutPositions`.

#### 16.29.7 PF7c1 병합 구현 전 확인(개정 26)

- **F3 접기는 필요 없다**: 수집은 key 단위 필드(`IsPrefabKeyField`)를 원형·인스턴스 wire가 같으면 늘 key 항목으로 낸다(PrefabOverrideCollect.cpp 단위 판정 `keyed`). 명시 단위도 key 필드는 명시 key로만 쓴다. 통째 값이 되는 것은 두 wire가 다를 때뿐이고, 이는 스키마 버전이 다를 때다.
  - 그래서 같은 스키마에서 모은 O와 S_L은 같은 필드에서 같은 종류다.
  - 섞임(S_L key가 O 통째 값 아래, 또는 그 반대)은 옛 버전 O 항목에서만 난다. 병합은 이것을 접지 않고 실패시킨다: `InvalidArgument`, `PrefabOverrideNeedsReview` 진단, Error 로그("re-save the layer first").
  - 대개는 typeVersions 충돌(R1)이 먼저 잡는다.
  - 16.29.1절 F3의 접기와 시험 `PrefabMerge_KeysFoldIntoWholeValue`는 `PrefabMerge_MixedKindsFail`로 바뀐다. `PrefabMerge_WholeValueDropsKeys`(S_L 통째 값이 O의 접두 겹침 값·key를 버림)는 그대로다.
- **시그니처**: `MergePrefabOverrideSets(Allocator&, TypeRegistry&, const PrefabArchetype& layer, const PrefabOverrideSet& base, const PrefabOverrideSet& apply, PrefabOverrideSet& out, Array<PrefabOverrideIssue>* issues)`.
  - `layer`는 O가 얹히는 원형이다. variant면 기준 Q의 해석 원형이고, 중첩 i면 N_i의 해석 원형이다.
  - `TypeRegistry`는 참조 번호 다시 쓰기의 노드 타입 조회에 쓴다.
  - 파일은 PrefabEditor `PrefabOverrideMerge.h`다.
- **입력 계약**: 두 집합은 `ValidatePrefabOverrideSet(Caller)`를 통과해야 한다. 병합이 먼저 부른다.
  - S_L 원형 칸 주소는 셋 가운데 하나여야 한다. 어디에도 없으면 계약 위반 `InvalidArgument`다.
    - O 원형 칸 주소(경로·NodeGuid가 같음)
    - O 추가 노드 주소(A에서는 원형 노드였다)
    - `layer` 노드
- **R 주소 표**: 다음 순서로 둔다.
  - O 원형 칸 그대로
  - S_L만 쓰는 `layer` 노드 주소(S_L 순서) — 여기까지가 `archetypeNodes`다.
  - 남은 O 추가 노드(O 순서)
  - S_L 추가 노드(S_L 순서)
  - O 번호와 S_L 번호마다 R 번호 표를 만든다. 버린 노드는 0이다.
- **삭제**:
  - S_L 삭제가 O 추가 노드면 그 노드와 자손 추가 노드를 버린다.
  - 원형 노드면 R `removed`에 더한다(정렬·중복 없음). 그 원형 노드의 Outer 자손은 `layer` 본문 NodeTable의 outer로 판정한다.
  - 다음은 버린다: 지운 원형 노드나 그 Outer 자손을 부모 사슬에 둔 O 추가 노드, 버린 노드를 주소로 둔 O 값·key 항목.
- **값·key 덮기**(같은 R 주소):
  - S_L 값 경로와 접두 겹침(어느 쪽이든)인 O 값을 버린다.
  - S_L 값 경로가 접두인 O key를 버린다.
  - (경로·keyKind·key)가 같은 O key를 버린다.
  - 섞임은 위 실패다.
  - S_L 항목은 모두 넣는다.
- **추가 노드**: S_L 추가 NodeGuid가 남은 O 추가 NodeGuid와 같으면 계약 위반 `InvalidArgument`다. `parent`는 R 번호로 옮긴다.
- **참조 번호**: 남은 O 값 payload와 O 추가 record는 O→R 표로 다시 쓴다. S_L 것은 S_L→R 표로 다시 쓴다(Core `RewriteUnitReferences`·`RewriteRecordReferences`).
  - 단위의 노드 타입은 다음에서 얻는다.
    - 원형 노드: `layer` NodeTable 타입. 선언 subobject는 소유 타입 subobject 표.
    - 추가 노드: `type`. 선언 subobject는 소유 추가 노드 타입의 표.
  - 표가 항등이 아닌데 `unknownMembers`가 0이 아니면 실패한다. 버전이 다른 옛 항목의 참조를 믿을 수 없으므로 `PrefabOverrideNeedsReview`이고, 조용히 버리지 않는다.
  - key 값은 참조가 될 수 없어 다시 쓰지 않는다(`IsPrefabKeyedMapValueKind`).
- **typeVersions**: 행을 합친다. 같은 타입의 버전이 다르면 실패한다(R1).
- **결과**: 값·key는 수집과 같은 순서로 정렬한다. 결과는 `ValidatePrefabOverrideSet(Caller)`로 확인한다.
- **진단**: 실패 진단은 `issues`에 하나 붙인다. kind·entry는 원인 항목(S_L 번호)이다.
- **시험 장면**: 데이터만으로 만든다.
  - Q = 원형, O = Q 인스턴스 J를 고쳐 모은 집합이다.
  - A는 source World에서 같은 고침을 한 뒤 만든 원형이다. O 추가 노드는 같은 NodeGuid의 원형 노드다. 주소 (경로·NodeGuid)가 해석 원형 `Resolve(Q, O)`와 같다.
  - S_L = A 인스턴스 I를 더 고쳐 모은 집합이다.
  - 등식 시험은 둘을 Q에 대고 수집해 같은지 본다.
    - spawn(Q, R)
    - spawn(Q, O)에 I와 같은 고침을 한 것

#### 16.29.8 PF7c1 흡수 규칙 리뷰 반영(개정 27)

- **고아 뒤 다시 모으기**: 흡수하지 못한(타입·Outer 다름) 추가 노드 X는 `unapplied`로 옮겨진다. 그런데 지금 원형에 같은 주소 (빈 경로, X)의 노드가 있어서, 옮기면 한 집합에 같은 주소가 둘이 되고 수집 검증이 실패한다. 옮기기(`PrefabCarry::Merge`)는 이 추가 노드와 그 자손을 버린다. 그리고 Error 로그와 `PrefabDuplicateNodeGuid`(Added, 본문 항목) 진단을 남긴다.
- **흡수 후보의 Entity**: 계획은 후보마다 `absorbKeepsEntity`를 정한다. 후보가 주 층에 있고 그 주소 Entity가 추가 노드 Entity(NodeGuid)와 같으면 참이다. 즉 주 층 빈 경로 노드일 때다.
  - 참이면 16.29.6절대로다. 지우기 대응에서 빠지고, 옛 값이 원형 노드로 그대로 풀린다.
  - 거짓이면(중첩 경로·층) 흡수해도 옛 Entity `X`가 원형 노드로 풀리지 않는다. 지우기 대응은 만들지 않은 노드처럼 `X → 0`을 넣는다. 매달린 값을 남기지 않는다.
  - 거짓인 흡수는 `PrefabAddedNodeAbsorbed`와 함께 `PrefabAddedNodeAddressChanged`를 낸다. 같은 World 값 고치기는 편집기 Apply(PF7c2)가 전파 전에 한다(16.28.7절). 개정 117: Actor 흡수일 때만 `PrefabAddedNodeAddressChanged`를 낸다. 비Actor 노드 Entity는 SoftEntityId가 풀 수 없어 고칠 값이 없다(19-Pf7c2Apply.ko.md PF7c2c2).
  - 중첩 층 흡수의 쿡 거부는 PF8이다(AS 4.6절 표).
- **고아의 Entity**: 참인 후보가 고아면 그 Entity를 가리키던 참조는 이제 다른 노드(같은 주소의 원형 노드)로 풀린다. 적용이 Warning 로그를 남긴다. 진단은 `PrefabOverrideOrphaned` 그대로다.
- **Required**: 흡수한 원형 노드도 추가 노드 Required 검사(`CheckStagedRequired`) 대상에 넣는다. 추가 Record를 그 노드에 적용했기 때문이다.
- **후보가 null**: 후보 원형 노드를 집합의 삭제나 부모 삭제로 만들지 않았으면(staged 객체가 null) 타입을 대조할 수 없다. 그래서 고아다. Entity는 원형 노드의 지우기 대응이 지운다.
- **흡수한 노드의 예외**(현재 동작): 흡수는 Record 필드 값만 원형 노드에 적용한다. 다음은 원형 값을 둔다.
  - 이름(추가 노드 `name` — 원형 노드 이름이 있다)
  - 앵커 없는 최상위 Actor의 `transform`(원형 루트의 배치)
  - Event 연결(원형 본문의 연결이 그대로다)
- **PF7c2로 넘김**: 흡수한 중첩 X는 인스턴스 기록의 옛 추가 주소로 찾을 수 없다(`record.added`가 null). 편집기 Apply는 재spawn한 기록의 원형 주소로 찾는다. `FindPrefabNode`·RelinkRows가 옛 추가 주소를 받으면 원형 주소로 바꾸는 일은 PF7c2에서 정한다.
- **정리**: 수집의 값·key 정렬 비교를 `ValueOverrideLess`·`KeyOverrideLess` 하나로 모았다. Sort와 carriedOut 위치 찾기(`algo::LowerBound`)가 같은 비교를 쓴다.
- **시험**:
  - `PrefabSpawn_AddedNodeOuterMismatchOrphaned`: 다시 모으기가 성공하고 추가 항목이 빠지며 `PrefabDuplicateNodeGuid`가 남는지 본다.
  - `PrefabResolve_NestedPathAbsorbChangesEntity`: 중첩 경로 흡수가 `PrefabAddedNodeAddressChanged`를 내고, X를 가리키던 SoftEntityId가 비는지 본다.
  - `PrefabResolve_NestedOverrideAddedNodeAbsorbed`: 집합 주 층 빈 경로 흡수는 AddressChanged가 없다.
  - `PrefabCollect_CarriedOutKeysAndValues`: 평소 노드와 옮긴 노드가 값 둘·key 하나씩을 가질 때 carriedOut이 옮긴 셋의 위치만 담는다.
  - 남은 시험(흡수한 선언 subobject의 Required, Cooked 흡수·고아, 추가 중첩 층 G 후보 경로, 흡수한 중첩 X 찾기, 앵커 없는 루트 transform)은 PF7c2 Apply 시험 장면에서 함께 쓴다.

#### 16.29.9 PF7c1 병합 구현 확정(개정 28)

16.29.7절을 구현하며 정한 세부다.

- **`layer`는 층 원형이다**: O에 추가 중첩(NestedInstance G)이 있으면 A에는 G 층 노드 `([G] + rest, x)`가 있다. 16.29.7절의 세 경우(O 원형 칸·O 추가 노드·`layer` 노드)에는 이 노드가 없어 계약 위반이 되던 빈틈이다. 그래서 `layer`는 O의 추가 중첩 층을 붙인 층 원형(`MakePlacementLayeredArchetype(기준, O)` — 15.29.15절)이다. 추가 중첩이 없으면 기준 원형 그대로다. 그러면 G 층 노드도 `layer.FindNode`로 찾는 `layer` 노드다. 타입·Outer도 층 원형 본문 NodeTable에서 얻는다.
- **노드 타입**(참조 번호 다시 쓰기용):
  - `layer` 노드: NodeTable 타입. 선언 subobject는 소유 노드 타입의 subobject 표다(수집 노드 판정과 같다).
  - 추가 Object: `type`. 추가 DeclaredSubobject: 소유 노드(`parent`) 타입의 subobject 표다.
  - `layer`에 없는 O 원형 칸(고아 — 원형에서 사라진 노드)은 타입이 없다. O→R 번호 표가 항등이 아니면 그 항목의 wire를 `ScanWireNumbers`로 훑는다. 바뀔 번호(O 추가 노드 번호)가 있거나 Opaque 자리가 있으면 실패한다(`InvalidArgument`·`PrefabOverrideNeedsReview`). 없으면 byte 그대로 둔다.
- **O 번호 표가 항등인 경우**: S_L만 쓰는 `layer` 주소가 없고 버린 O 추가 노드도 없으면 O→R은 항등이다. 그때 O 항목은 다시 쓰지 않는다.
- **옛 버전 항목**: 단위의 노드 타입에 대한 그 집합의 typeVersions 행이 없거나 지금 버전과 다르면 지금 스키마 걷기를 믿지 않는다. 옛 버전에서 참조였던 자리를 지금 스키마가 정수로 볼 수 있어서다. 고아 칸처럼 wire로 본다(바뀔 번호가 있으면 `PrefabOverrideNeedsReview` 실패). Record는 `changedInMismatched`가 0이 아니거나 모르는 멤버가 있으면 wire로 본다(16.6절과 같은 판정).
- **O 원형 칸은 대개 layer 전부다**: 수집은 원형 노드 주소를 모두 낸다. 그래서 S_L만 쓰는 layer 주소는 O를 모은 뒤 layer가 노드를 얻었을 때(또는 추가 중첩 G 층 노드)만 생긴다.
- **덮기 경계**(같은 R 주소):
  - O 값과 S_L 값의 경로가 접두 겹침(같음 포함)이면 O 값을 버린다.
  - O key 경로가 S_L 값 경로와 같으면 섞임 실패다. S_L 값 경로가 O key 경로의 진접두면 O key를 버린다(`PrefabMerge_WholeValueDropsKeys`).
  - O 값 경로가 S_L key 경로의 접두(같음 포함)면 섞임 실패다. O 통째 값의 일부를 key로 덮을 수 없다(접기 없음).
  - (경로, keyKind, key)가 같은 O key는 버린다.
- **R에 남는 칸**: 덮기·삭제로 항목을 모두 잃은 원형 칸 주소도 R 주소 표에 남긴다(번호를 바꾸지 않는다). 참조 대상일 수 있고, 항목 없는 주소는 spawn이 보지 않는다.
- **S_L 추가 노드의 부모**: 지운 노드나 그 자손 아래 S_L 추가 노드는 계약 위반 `InvalidArgument`다(같은 인스턴스 수집은 그런 집합을 내지 않는다).
- **정렬 비교 공용화**: 값·key 정렬 비교(`ValueOverrideLess`·`KeyOverrideLess`)를 PrefabEditor 내부 헤더 `PrefabOverrideOrder.h`로 옮겨 수집과 병합이 같이 쓴다.
- **구현**: PrefabEditor `PrefabOverrideMerge.h`·`PrefabOverrideMerge.cpp`. `out`이 `base`·`apply`와 같은 객체면 읽기 전에 `InvalidArgument`다(out 그대로). 그 밖의 실패는 out을 빈 집합으로 둔다.
- **시험**(PrefabOverrideMergeTests.cpp — 등식 시험은 spawn(Q, R)을 모은 집합과 spawn(Q, O) 위에 같은 고침을 한 뒤 모은 집합을 항목마다 비교한다):
  - `PrefabMerge_ValueReplaces`·`PrefabMerge_KeyReplaces`
  - `PrefabMerge_RemoveArchetypeNodeDropsEntries`: 원형 노드 삭제가 그 O 항목과 그 아래 O 추가 노드를 버린다.
  - `PrefabMerge_RemoveAddedNodeDropsSubtree`: O 추가 최상위 Actor 삭제가 그 아래 추가 Component까지 버린다.
  - `PrefabMerge_AddedRenumbers`: S_L만 쓰는 layer 노드가 원형 칸 끝에 들어가 O 추가 번호가 밀리고, 부모·참조 번호가 R 번호다.
  - `PrefabMerge_StaleVersionConflictFails`·`PrefabMerge_MixedKindsFail`·`PrefabMerge_WholeValueDropsKeys`
  - `PrefabMerge_SameAsLayeredSpawn`: 값·key·Optional·참조·추가 노드를 섞은 등식이다.
  - `PrefabMerge_UnknownAddressFails`: 세 경우 어디에도 없는 S_L 주소와 out 별칭을 거부한다.
- **리뷰 반영**:
  - S_L 추가 NodeGuid는 남은 O 추가 노드뿐 아니라 O 빈 경로 원형 칸(고아 포함)·layer 빈 경로 노드와도 대조한다. 겹치면 그 추가 항목으로 `PrefabDuplicateNodeGuid`다(결과 검증의 뭉개진 진단 대신).
  - 모든 실패는 Error 로그를 남긴다(out 별칭 거부, layer 노드 타입 lease 실패, 실패 뒤 out 비움).
  - 시험 더함: `PrefabMerge_AddedNodeValueEdited`(S_L이 O 추가 노드 값을 고침 — 등식), `PrefabMerge_OrphanSlotCheckedByWire`(고아 칸 wire 판정 통과·실패), `PrefabMerge_MixedKindsValueSideFails`.
  - 추가 중첩 G가 있는 층 원형을 `layer`로 넘기는 경우와 옛 버전 추가 Record 실패는 층 원형 장면이 있는 PF7c2 Apply 시험(`PrefabApply_VariantMerges`·`PrefabApply_SessionNestedAddedNested`)에서 함께 쓴다.
