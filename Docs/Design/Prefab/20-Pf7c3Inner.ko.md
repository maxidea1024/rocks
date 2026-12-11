# prefab 설계 — PF7c3 안쪽 목표 적용 구현 명세

[목차](README.ko.md)

[19-Pf7c2Apply](19-Pf7c2Apply.ko.md)의 계속이다(16.29.13절부터). 개정 기록은 16장 머리 기준일에 이어 쓴다.

#### 16.29.13 PF7c3 구현 전 확인(개정 118)

16.28.9절(안쪽 목표)과 16.29.2절 R5를 구현 단위로 정한다. 입력은 PF7c2까지의 `PlanPrefabApply`·`ClosePrefabApplySelection`·`SplitPrefabApplyLayers`·열기 apply 입력·`ApplyPrefabInstance`다.

**결정**(권장안으로 정했다):

- **D1 — Apply 한 번에 목표 하나**: Unity의 "Apply to Prefab 'X'" 메뉴처럼 고른 항목 묶음마다 목표 T 하나를 고른다. 항목마다 목표가 다르면 편집기가 목표마다 Apply를 부른다. 16.28.9절의 "항목마다 목표 원형 T를 고를 수 있다"는 "고른 묶음마다"로 읽는다. 한 번의 Apply가 저장하는 prefab은 T와 사이 층들이다.
- **D2 — 목표 기준 plan**: `PlanPrefabApply`는 목표 표와 항목마다 닿는 가장 안쪽 목표를 낸다. 입력 `target`이 0이 아니면 결과 plan은 T 기준이다: T의 주소 체계로 옮긴 집합이고, 분류는 T 기준으로 다시 한다(R5). 그 plan으로 PF7c2의 고르기 닫힘·층 나누기·열기·저장을 그대로 쓴다. I를 T의 인스턴스로 보는 것과 같다.
- **D3 — 사이 층 빼기는 따로 함수**: `MergePrefabOverrideSets`에 칸을 더하지 않는다. 같은 겹침 규칙을 쓰는 `SubtractPrefabOverrideSet`을 두고, Apply가 첫 저장 전에 저장 전 원형으로 O' = Subtract(O, D)를 만들어 열기에 넘긴다(미리 빼기 — 아래). 16.28.9절의 "병합의 빼기 입력"은 이 함수다.
- **D4 — Entity 대응표가 필요 없다**: 아래 Entity 절대로 같은 World의 SoftEntityId를 고칠 일이 없다. 16.28.9절의 `EntityRemap` 문장과 시험 `PrefabApply_InnerAddedNodeEntityRemapped`를 거둔다. 집합 안 SoftEntityId 값을 T frame으로 옮기는 일(데이터)만 한다.
- **D5 — 첫 실패에서 멈춘다**: 빼기는 모두 저장 전에 끝내 결정적 실패가 저장 전에 드러난다. 저장은 안쪽부터 하고, 실패하면 남은 바깥 층은 저장하지 않는다. 메모리가 바뀐 저장이 하나라도 있으면 전파는 마지막에 한 번 한다.

##### 목표 표

`PrefabApplyPlan::targets`는 I가 쓰는 층 원형의 나무다. 0번은 P(빈 접두)이고, 원소마다 부모 목표와 거기서 온 걸음이 있다.

| 걸음 | 부모 X | 자식 | 사이 층 빼기 자리 |
|---|---|---|---|
| `Root` | — | P, 접두 `[]` | — |
| `Base` | variant X(접두 p) | X 기준 Q, 접두 p | X의 V(X 주소 체계) |
| `Nested` | 비variant X(접두 p) | 저장 중첩 h의 prefab N, 접두 p+[h] | X의 `nested[h].overrides`(h 아래 주소 체계) |
| `VariantAdded` | variant X(접두 p) | V가 더한 추가 중첩 h의 prefab, 접두 p+[h] | X의 V(X 주소 체계, 경로 머리 h 포함) |
| `InstanceAdded` | P(접두 `[]`) | I가 더한 추가 중첩 h의 prefab, 접두 [h] | 없음(I 집합 자신 — 다시 수집이 지운다) |

사슬 규칙(주소 a = (path, node), A는 I의 추적 원형):

1. X = P, 접두 `[]`에서 시작한다. X를 사슬에 넣는다.
2. rel = path에서 X 접두를 벗긴 경로다.
3. X가 variant(기준 Q)이고 Q 원형이 (rel, node)를 가지면 `Base`로 Q에 간다(접두 그대로).
4. 아니고 rel이 비지 않으면 머리 h = rel[0]이다. A 경로 행 (접두 + [h])의 prefab N(`PrefabArchetypePath::prefab`)의 원형이 (rel[1:], node)를 가지면 N으로 간다. 걸음은 이 순서로 가린다(앞이 이긴다):
   - X가 P(접두 `[]`)이고 h가 A의 층 표(`LayeredNested()`)의 G — I가 더한 추가 중첩 — 이면 `InstanceAdded`다. P가 variant여도 같다(Q에도 [h]가 없어 아래로 가면 V에 엉뚱한 빼기가 걸린다).
   - X가 비variant이고 X 평범한 원형에 경로 행 [h](X 기준)가 있으면 `Nested`다.
   - X가 variant이고 X 평범한 원형에 경로 행 [h]가 있고 Q 원형에는 없으면 `VariantAdded`다. Q에 있으면 h는 Q의 중첩이라 3에서 갔어야 한다 — 거기서 멈춘다(V가 Q 중첩 안에 더한 노드).
5. 그 밖이면 멈춘다.

- 원형은 `PrefabPlacementArchetypes::resolve`로 얻는 평범한 원형이다(층 원형 아님). variant 기준은 새 Runtime 칸 `PrefabArchetype::VariantBase()`에서 읽는다(아래 Runtime 변경).
- 목표 원소는 (접두, asset)으로 하나다. 사슬은 뿌리에서 내려가는 길이라, 한 주소가 닿는 목표는 그 길의 앞부분이다. prefab은 자신을 품을 수 없으므로 한 길에 같은 asset이 두 번 오지 않는다. 다른 길에서는 같은 asset이 다른 접두로 여러 번 온다(P가 N을 [N1]·[N2]로 둘 품으면 목표 둘).
- 추가 항목의 사슬은 부모 주소의 사슬이다. 부모가 0인 최상위 추가 노드·추가 중첩은 빈 접두 사슬(P와 기준 사슬 — 노드 검사 없음)이다.
- 표는 쓰이는 목표만 담는다(어느 항목이든 닿는 목표와 그 조상). 순서는 너비 우선, 같은 부모 아래는 (접두, asset) 순이다.

##### 닿는 목표

`PrefabApplyPlan`에 항목마다 가장 안쪽 목표 번호 `valueTargets`·`keyTargets`·`addedTargets`·`removedTargets`(set의 같은 칸과 길이가 같다)를 더한다. 항목이 닿는 목표는 그 번호와 그 조상이다.

- 출발: 그 항목 주소(값·key·삭제) 또는 부모 주소(추가) 사슬의 끝이다.
- 참조: 걸은 참조 자리의 대상 주소(객체 참조 번호)와 SoftEntityId가 가리키는 S 주소도 사슬에 같은 목표가 있어야 한다. 그래서 항목 번호는 대상 사슬과의 공통 조상까지 내려온다. S 주소 어디에도 없는 SoftEntityId는 제한하지 않는다(어느 목표에서나 `External`이다).
- 묶음: 추가 노드 부분 나무(최상위 추가 조상과 자손 추가 노드, 그 주소를 둔 값·key 항목)는 한 묶음이다. 묶음 원소의 번호는 모두 그 공통 조상이다. plan.links(항목 → 추가 항목)도 같은 묶음처럼 공통 조상을 잡는다. 고정점까지 되풀이한다(번호는 뿌리 쪽으로만 가므로 끝난다).
- 예외: 층 머리 G(I가 더한 추가 중첩) 링크는 제한하지 않는다. G 아래 항목이 `InstanceAdded` 목표로 가면 G는 I에 남는다.
- G 추가 항목 자신은 부모 0이라 빈 접두 사슬(P와 기준 사슬)에 닿는다. 그래서 G를 기준 Q에 올릴 수 있다(Q의 새 중첩 배치 — PF7c2 길). 그때 G 아래 항목의 사슬은 G prefab으로 가므로 Q를 따라가지 못한다. 그 항목은 I override로 남고, 전파가 같은 배치 [G]를 흡수(PF7c2c1)해 G 층 노드의 override가 된다.
- 옮긴 항목(`Carried`)은 0(P)이다.

##### 목표 기준 plan

`PrefabApplyPlanInput`이 바뀐다.

- `archetypes`(`const PrefabPlacementArchetypes*`): 목표 표를 만든다. null이면 목표 표는 P 하나이고 `target`은 0만 받는다(개정 119 — PF7c3a 구현 메모).
- `variant` 칸은 남기고, `archetypes`가 있으면 P 원형의 `VariantBase()`와 대조한다(개정 119).
- `target`(uint32, 기본 0): 0이면 지금 plan(P 기준)이다.

target이 k(T, 접두 p)이면 결과 plan은 이렇게 만든다(16.29.2절 R5):

0. **낡은 I 거부**: 목표 표는 지금 공급의 원형으로, S·A는 I 추적 원형으로 만든다. 둘이 섞이지 않게 전파의 `Changed()`(PrefabRebase.cpp — 층마다 해석 키 비교)와 같은 판정으로 I가 지금 원형과 같은지 보고, 다르면 `InvalidArgument`(Error 로그 — 먼저 전파하라)다. target 0은 지금처럼 이 검사가 없다(P 저장물만 쓰므로 PF7c2 규칙 그대로).
1. P 기준 plan을 만든다(목표 표·닿는 목표 포함).
2. **남길 항목**: 닿는 목표에 k가 있는 항목만 남긴다. 그 밖(옮긴 항목 포함)은 T plan에 없다.
3. **주소**: 원형 칸은 남긴 항목이 쓰는 주소와 그 참조 대상 주소에서 접두 p를 벗긴 주소다. 추가 칸은 남긴 추가 노드 그대로(추가 주소는 늘 빈 경로 `([], X)`)다. 번호는 새로 매기고 payload·record 참조 번호는 공용 `PrefabOverrideRenumber`로 다시 쓴다. 참조 대상은 닿는 목표 규칙 덕에 늘 남는다. typeVersions는 남긴 항목 노드 타입의 행만 둔다.
4. **SoftEntityId**: p가 비지 않으면 원형 노드 값 `AddressEntity(p + rel, X)`를 `AddressEntity(rel, X)`로 고친다. T 중첩 층으로 갈 항목도 같다 — PF7c2 나누기는 SoftEntityId를 바꾸지 않으므로(PrefabApplyLayers.h) T 열기 세션 frame(T 뿌리)의 값이어야 한다. P 목표에서 S 값이 P frame이던 것과 같은 규칙이다. 대응표는 남긴 원형 칸 주소로 만든다. 고치는 부품은 복제 hook의 집합 다시 쓰기(PrefabPlacementRemap.cpp `Apply`의 값·key·추가 record 걷기)를 내부 헤더 `PrefabOverrideEntityRemap.h`로 빼 함께 쓴다. 추가 노드 값(X)은 그대로다. 대응표에 없는 값은 그대로 두고, 분류가 `External`로 본다.
5. **분류**는 T 기준으로 다시 한다(같은 `ApplyPlanner`). 원형은 T 원형이고, variant는 T가 variant인지다. 층 표지는 T 안 경로 머리다. `Placement`는 T의 빈 경로 최상위 root다(T가 중첩이면 그 root transform은 T를 쓰는 모든 곳의 배치라 올리지 않는다 — UE root transform 규칙). 살아 있는 handle 표는 P 수집 번호에서 남긴 주소로 옮긴다.
6. **출처**: `origins`(종류마다 T 항목 → P plan 항목 번호)를 둔다. 0 목표 plan에서는 항등이다.
7. `skippedStates`는 P plan 그대로다. instanceGuid·asset(P)·resolvedRevision(I 추적 항목)도 그대로다.

T plan 칸의 뜻은 이렇다:

- `set`·분류·`layers`·`paths`·`links`는 T 기준이다.
- `variant`는 T가 variant인지다.
- `targets`는 P 기준 표 그대로이고, `target`은 k다.
- `SplitPrefabApplyLayers`에는 T 평범한 원형을 넘긴다. Split은 `plan.target != 0`이면 `targets[target]`의 asset·revision과 대조하고(0이면 지금처럼 plan.asset·resolvedRevision), 노드 찾기·노드 타입은 그 원형에서 얻는다. Apply는 원 World `Archetypes().resolve(targets[k].asset)`로 그 원형을 얻고 `ResolvedRevision`이 `targets[k]`와 다르면 `InvalidArgument`다.

**고른 항목 옮기기**: `TranslatePrefabApplySelection(base, target, fromBase, out, issues)`가 P plan 번호로 고른 항목을 T plan 번호로 옮긴다(`origins`의 역). T plan에 없는 항목은 빼고 `PrefabApplySkipped`(Info)를 낸다. 편집기는 목록을 P plan으로 보이고, "Apply to Prefab 'T'"를 누르면 이것으로 옮긴다.

##### 사이 층 빼기

`SubtractPrefabOverrideSet(allocator, types, layer, base, erase, out, issues)`는 O(base)에서 erase가 덮는 단위를 뺀 집합을 out에 쓴다. 규칙은 병합의 겹침 규칙과 같다(16.29.7절).

- erase 값 경로와 같거나 그 아래인 O 값은 버린다. erase 값 경로가 O key 경로의 진접두이거나 같으면 O key도 버린다.
- O 값이 erase 값의 진조상이면 실패다(`PrefabOverrideNeedsReview` — 스키마가 바뀐 자리라 사이 층의 다른 필드까지 잃는다).
- erase key는 같은 (경로, keyKind, key)의 O key를 버린다. 같은 필드의 O 통째 값과 섞이면 실패다(병합의 섞임 실패와 같다).
- erase 삭제는 병합의 삭제 규칙대로 그 노드와 Outer 자손을 주소로 둔 O 항목·O 추가 노드와 그 자손을 버린다. R removed에는 더하지 않는다(T가 지웠다).
- erase는 원형 칸 주소·값 경로·key·삭제만 본다. payload는 보지 않는다. 모양 검사는 항목 주소 번호 범위·빈 경로 아님·추가 칸 없음이다. 주소 칸은 병합 주소 대응이 본다(O·layer 어디에도 없으면 실패, 같은 주소가 두 번 있어도 같은 O 칸으로 간다 — 개정 119).

**미리 빼기**: 빼기는 첫 저장 전에 모두 끝낸다(안쪽 저장 뒤 공급은 새 T'를 준다 — PrefabEditorArchetypes가 패키지 메모리를 매번 읽는다. T가 지운 노드는 T'에 없어 Outer 자손 판정과 병합 입력 계약이 깨진다).

- Apply는 사이 층 X마다 패키지 집합에서 X 저장물을 읽어(열기와 같은 복사 부품) 그 자리 집합 O(V 또는 `nested[h].overrides`)를 얻는다.
- layer는 저장 전 원형이다. `Base`·`VariantAdded`면 기준 원형에 V의 추가 중첩을 붙인 층 원형(열기 variant 병합과 같다), `Nested`면 `ResolvePrefabPlacement(nested[h])`의 spawn 원형이다.
- erase는 닫힌 고르기의 값·key·삭제 항목 가운데 원형 칸 주소인 것을 그 자리 주소 체계로 옮긴 것이다(T 주소 앞에 접두 차이를 붙이고, `Nested` 걸음이면 머리 h를 벗긴다).
- 결과 O'와 O의 해시(`HashPrefabOverrideSet`)를 둔다. O'가 O와 같으면(지울 것이 없음) X는 저장 목록과 열린 편집기 검사에서 빠진다.
- 빼기 실패(진조상 값·섞임·계약)는 아무것도 저장하기 전의 실패다.

`PrefabApplyLayer`에 미리 뺀 집합 `replaced`(bool)·`base`(O')·`baseHash`(O 해시)를 더한다. 열기는 이렇게 쓴다:

- variant 층·저장 중첩 층에서 `replaced`면, 저장물의 그 자리 집합 해시가 `baseHash`와 같은지 본다(다르면 `InvalidArgument` — 미리 뺀 뒤 바뀌었다). 같으면 O 대신 O'를 쓴다. 그 뒤는 지금처럼 `Merge(O', S_L)`이고, S_L이 비면 병합 없이 O'다.
- 본문 층·새 중첩 배치 층의 `replaced`는 모양 검사(`CheckApplyOpenShape`)가 거부한다. 걸음 표상 생기지 않는다.
- 집합이 비고 `replaced`만 있는 층도 받는다.

##### 저장·전파·표지

`ApplyPrefabInstance`는 이 순서로 한다(PF7c2 순서에서 바뀐 곳만):

1. **입력 검사**: 다시 모은 plan과 대조할 때 `target`과 `targets` 표(asset·접두·걸음·revision)도 같아야 한다. 적용 World의 원형 공급은 `input.set`과 같은 패키지 집합·캐시여야 한다(계약 — 사이 층 열기가 새 안쪽 원형을 보는 전제).
2. **미리 빼기**: 위 절대로 사이 층마다 O'를 만든다. 실패하면 아무것도 바꾸지 않는다.
3. **열린 편집기 거부**: 저장할 prefab 전부(T와 O'가 O와 다른 사이 층)가 대상이다.
4. **저장 목록**: T와, 뿌리에서 T까지 길의 각 걸음 부모 X(걸음이 `InstanceAdded`이거나 O' = O면 빼고)다. 안쪽부터 저장한다(T → … → P).
   - T: T plan의 닫힌 고르기를 `SplitPrefabApplyLayers`로 나눈 층 그대로다(PF7c2).
   - 사이 층 X: 층 하나(`replaced`)다. 열기는 적용 World 세션이다. 안쪽 저장이 끝난 뒤라 X 세션은 새 안쪽 원형으로 spawn되고, 저장의 다시 수집이 안쪽과 같아진 값을 뺀다.
5. 저장마다 열기·Settle·저장·닫기는 PF7c2와 같다. 결과는 `PrefabApplySave` 원소 하나다. 첫 실패(열기·저장 — 디스크 실패 포함)에서 멈춘다.
6. **전파**: 메모리가 바뀐 저장(`written`)이 하나라도 있으면 원 World `RebasePrefabWorldInstances`를 한 번 한다. 해석 키가 층마다 비교되므로 어느 층이 바뀌었든 I와 같은 prefab을 쓰는 인스턴스가 따라간다.
7. **명시 표지**: 모든 저장이 written이고 I가 새 원형으로 갱신됐을 때만 지운다. I는 전파 결과 원소(`old == instance`)로 찾는다(PF7c2 방식 — 16.29.2절 R5의 `FindInstanceByGuid` 문장은 이것으로 바뀐다). 열쇠는 P plan 주소다(T plan 항목을 `origins`로 P plan 항목에 옮겨 PF7c2 `FinishClearMarks`). 부분 성공이면 사이 층이 아직 값을 가려 I의 값이 override로 남으므로 표지를 그대로 둔다.

결과 `PrefabApplyResult`가 바뀐다(하위호환 없음):

- `saves`(`Array<PrefabApplySave>`, 저장 순서): 원소마다 asset, `saved`, `written`, `save`(`PrefabSaveResult`), `previousRevision`, `error`를 둔다.
- `saved`: 모든 저장이 디스크까지 끝났는지다.
- `written`: 메모리가 바뀐 저장이 있는지다.
- 위 `save`·`previousRevision` 칸은 `saves`로 옮긴다.
- 돌려주는 오류는 첫 저장 실패 오류다. 없으면 전파의 첫 실패, 없으면 닫기 오류다. undo는 `saves`마다 previousRevision을 등록한다.

##### Entity(D4 근거)

- 추가 Actor는 부모가 없어 빈 접두 사슬(P와 기준 사슬)로만 간다. 기준 Q에 들어가면 I에서 주소 `([], X)`의 원형 노드가 된다. `Derive(I, AddressEntity([], X)) = Derive(I, X)`라 Entity가 같다.
- 안쪽 접두 목표로 가는 추가 노드는 늘 부모가 있는 비Actor다. SoftEntityId는 소유 Actor Entity와 이름 경로라 그대로다(개정 117과 같은 근거).
- 그래서 `PrefabAddedNodeAddressChanged`는 PF7c3에서도 나지 않는다. 흡수의 Actor 분기는 계약 보호로 남긴다.
- 안쪽 목표에 올린 원형 노드 값 자신의 SoftEntityId(집합 frame)는 위 목표 기준 plan 4로 옮긴다.

##### Runtime 변경

`PrefabArchetype::VariantBase()`(AssetId — variant면 기준 prefab, 아니면 빈 id)를 둔다.

- 펼치기가 입력 `base`로 채운다. 층 원형은 기준 원형의 값을 그대로 지닌다.
- `FinishPrefabArchetype` 모양 비교(`SamePrefabArchetypeShape`)에 넣는다.
- 해석 키는 이미 기준을 담으므로 revision은 바뀌지 않는다.

##### 나누기

| 단계 | 내용 |
|---|---|
| PF7c3a | Runtime `VariantBase`, 목표 표·닿는 목표, 목표 기준 plan(`target`·`origins`·Entity 옮기기·다시 분류), `TranslatePrefabApplySelection`, `SubtractPrefabOverrideSet`, 열기 `replaced` 층 |
| PF7c3b | `ApplyPrefabInstance` 미리 빼기·여러 저장·결과 `saves`·부분 성공·표지 규칙, 끝 시험 |

##### 시험

PF7c3a(데이터):

- `PrefabArchetype_VariantBase`: variant 펼친 원형의 기준, 평범한·중첩 원형은 빈 id, 모양 비교.
- `PrefabApplyPlan_TargetsTable`: 걸음 다섯 가지와 표 순서. 비variant P가 variant N을 [N1]로 품고, P variant 판·I 추가 중첩을 함께 본다.
- `PrefabApplyPlan_ReachLimitedByReference`: N 밖 노드를 가리키는 값은 P까지만, SoftEntityId 대상도 같다.
- `PrefabApplyPlan_ReachAddedGroup`: 추가 부분 나무의 한 원소가 밖을 가리키면 묶음 전체가 P까지다. 층 머리 G 예외도 본다.
- `PrefabApplyPlan_TargetPlanStripsAndRemaps`: 접두 벗김, 번호 다시 쓰기, SoftEntityId T frame, `origins`.
- `PrefabApplyPlan_TargetPlanReclassifies`: T root transform은 `Placement`, T 본문 → T 중첩의 행 없는 자리는 `CrossLayer`, 대응표 밖 SoftEntityId는 `External`.
- `PrefabApplyPlan_TargetRequiresArchetypes`: archetypes null·범위 밖 target은 `InvalidArgument`.
- `PrefabApplyPlan_TranslateSelection`: 닿지 않는 고른 항목은 Skipped Info, 나머지는 T 번호.
- `PrefabMerge_SubtractValuesAndKeys`, `PrefabMerge_SubtractRemovedDropsSubtree`, `PrefabMerge_SubtractAncestorValueFails`, `PrefabMerge_SubtractRejectsAdded`.
- `PrefabApplyOpen_ReplacedIntermediateLayer`: `replaced`만 있는 중첩 층·variant 층으로 열어 저장하면 O'가 저장된다. 저장물 해시가 다르면 `InvalidArgument`, 본문 `replaced`는 거부한다.
- `PrefabApplyPlan_StepVariantInstanceAdded`: variant P와 I 추가 G — G 아래 항목의 걸음은 `InstanceAdded`이다(`VariantAdded` 아님).
- `PrefabApplyPlan_TargetRejectsStaleInstance`: P·N을 바꾼 뒤 전파 전 I로 target plan을 만들면 `InvalidArgument`다.

PF7c3b(끝 시험 — 결과 원형은 다시 해석해 확인):

- `PrefabApply_InnerTargetClearsIntermediate`: P의 O_1이 덮던 단위를 N에 올린다. N 값, O_1에서 빠짐, I 다음 수집 빈 집합, 다른 곳의 N 인스턴스도 새 값을 본다.
- `PrefabApply_InnerTargetVariantBase`: P(variant)의 V가 덮던 값을 Q에 올리면 V에서 빠진다.
- `PrefabApply_InnerTargetTwoLevels`: P → N1 → M1에서 M에 올리면 P의 `O_{N1}`과 N의 `nested[M1]`이 모두 빠진다.
- `PrefabApply_InnerTargetPartialSave`: 사이 층 P 열기를 막으면 T 저장은 남는다. `saves` 둘(T 성공, P 실패), 전파 한 번, 표지 그대로.
- `PrefabApply_InnerAddedNodeKeepsSoftReference`: [N1] 노드 아래 추가 Component를 N에 올린다. 레벨 SoftEntityId가 그대로 풀리고, 흡수되며, AddressChanged는 없다.
- `PrefabApply_InnerTargetAddedActorToBase`: 추가 Actor를 Q에 올리면 Entity가 같다.
- `PrefabApply_InnerTargetInstanceAddedNested`: I가 더한 G 아래 값을 G prefab에 올리면 G는 I에 남고 값은 원형에서 온다.
- `PrefabApply_InnerTargetOpenEditorRejected`: 사이 층 편집기가 열려 있으면 `Unsupported`이고 아무것도 저장하지 않는다.
- `PrefabApply_InnerTargetVariantInstanceAdded`: variant P와 I 추가 G에서 G prefab에 올리면 저장 목록은 G prefab 하나다.
- `PrefabApply_InnerTargetRemovedNodeDropsIntermediate`: I가 [N1]의 B를 지우고 O_{N1}에 B 자식 값과 B 아래 추가 Component가 있을 때 N에 올리면, N에서 B가 빠지고 O_{N1}에서 그 항목들이 빠진다.
- `PrefabApply_InnerTargetSubtractFailsBeforeSave`: 빼기 실패(섞임·진조상)면 아무 패키지도 바뀌지 않는다.
- `PrefabApply_InnerTargetSharedNested`: 같은 N을 [N1]·[N2]로 품을 때 (N, [N1])에 올리면 [N2]에도 보이고 O_{N2}는 그대로다.
- `PrefabApply_InnerTargetSoftEntityToNested`: T 본문이 T 중첩 [M1] 노드를 SoftEntityId로 가리키는 값을 올리면 T frame 값이 전파 뒤 풀린다.
- `PrefabApply_InnerTargetSkipsUnchangedIntermediate`: 추가 Actor를 Q에 올리면 P(V)는 저장 목록에 없다(O' = O).
- `PrefabApply_InnerTargetPlanMismatch`: plan 뒤 목표 표가 바뀌면(사이 층 저장) 거부한다.
- 지금 시험은 결과 칸 `save`·`previousRevision`을 `saves[0]`으로 옮긴다.

##### PF7c3a 구현 메모(개정 119)

- 파일: Runtime `PrefabArchetype::VariantBase()`(펼치기가 variant 기준을 채우고, 층 원형은 `layeredBase`의 기준을 잇는다 — `SamePrefabArchetypeShape`도 비교). PrefabEditor `PrefabApplyPlan.h`(목표 표·닿는 목표·origins·`TranslatePrefabApplySelection`), `PrefabApplyTargets.cpp`(목표 표 `ApplyTargetBuilder`, 목표 기준 plan `ApplyRetargeter`), 내부 헤더 `PrefabApplyPlanInternal.h`, `PrefabOverrideEntityRemap.h`(복제 hook `PrefabPlacementRemap.cpp`와 함께 쓰는 SoftEntityId 다시 쓰기), `PrefabOverrideMerge.h`의 `SubtractPrefabOverrideSet`(병합기의 빼기 모드), `PrefabRebase.cpp`의 `PrefabInstanceArchetypeChanged`(전파 `Changed()`와 낡은 I 거부가 같은 판정), `SplitPrefabApplyLayers` 목표 칸 대조, 열기 `PrefabApplyLayer::replaced`·`base`·`baseHash`.
- 스펙과 다른 점(권장안으로 정함):
  - `PrefabApplyPlanInput::variant`는 남긴다. `archetypes`가 있으면 P 원형 `VariantBase()`와 대조해 다르면 `InvalidArgument`다. 원형 공급 없이 plan만 보는 PF7c1·PF7c2 시험과 호출자가 그대로 쓴다.
  - `archetypes`는 선택이다. null이면 목표 표는 P 하나이고 `target`은 0만 받는다(그 밖은 `InvalidArgument`). Apply(PF7c3b)는 늘 준다.
- 참조 고정점은 걸은 참조 자리(객체 참조 번호)와 S 주소에서 찾은 SoftEntityId를 모두 쓴다. `plan.links`의 대상도 이 참조에 들어 있어 따로 보지 않는다. 값 → 추가 항목 링크는 값 번호를 묶음 번호와의 공통 조상으로 내린다. 그래서 값이 남는 목표에는 묶음도 늘 남는다(목표 plan 닫힘이 성립한다).
- S 주소에 없는 I 노드를 가리키는 SoftEntityId는 어느 plan에서나 `External`(올리지 않음)이라 닿는 목표를 제한하지 않아도 된다.
- 열기: 미리 뺀 저장 중첩 층은 해시 검사 뒤 O'로 층 원형을 푼다(O'이 뺀 추가 중첩이 원형에 남지 않게). 층 집합이 비면 병합 없이 O'를 쓴다. variant 층은 V 대신 O'에 S_V를 얹는다.
- 수집은 원형 노드 전부를 주소로 쓴다. 그래서 빈 O'로 열어 다시 저장한 중첩 집합은 항목이 없을 뿐 주소 표는 있다(시험은 항목만 본다).
- 시험: `PrefabApplyTargetTests.cpp` 열(`PrefabArchetype_VariantBase`, `PrefabApplyPlan_TargetsTable`·`ReachLimitedByReference`·`ReachAddedGroup`·`StepVariantInstanceAdded`·`TargetPlanStripsAndRemaps`·`TargetPlanReclassifies`·`TargetRequiresArchetypes`·`TranslateSelection`·`TargetRejectsStaleInstance`), `PrefabApplyPlan_TargetPlanKeysAndRemoved`, 병합 넷(`PrefabMerge_Subtract*`), 열기 셋(`PrefabApplyOpen_ReplacedIntermediateLayer`·`ReplacedVariantLayer`·`ReplacedPartialLayer`). 다시 분류 시험의 CrossLayer는 Mid [M1] 노드 추가 Component → Mid 본문 Component로 본다. 본문 link → 중첩 노드는 행으로 담을 자리라 `Applicable`이다. 전파 로그 문구가 "could not be compared with its current archetype"로 바뀌어 `PrefabRebase_LayerResolveFailureLeaves`가 그 문구를 센다. Prefab 시험 485 통과.
- 리뷰 반영(중요 2·사소 7):
  - `TranslatePrefabApplySelection`은 base가 P plan이고 target이 그 목표 plan인지(목표 표 내용 같음, origins가 오름차순·base 표 안) 본다. origins는 이진 검색으로 찾는다.
  - 목표 plan 값·key는 정렬하지 않고 집합 순서인지만 확인한다(정렬하면 origins·targets가 어긋난다 — 어기면 Error 로그와 `InvalidArgument`).
  - 빼기 결과 typeVersions는 남은 O 값·key 노드 타입 행만 둔다(타입을 모르는 고아 칸 항목이 남으면 O 행 전부).
  - `archetypes`를 준 target 0 plan도 층 prefab을 모두 풀어 하나만 실패해도 실패한다. 수집 진단 위치는 P plan 번호다(헤더에 적음).
  - 시험 보강: key·삭제 항목의 목표·origins·Translate, typeVersions 거르기, 일부만 뺀 O'와 S_L이 함께 있는 저장 중첩 층 열기.
  - 시험하지 않은 분기: 목표 plan 값 참조 번호를 다시 쓸 수 없을 때의 `NeedsReview` 실패. 스키마로 걸을 수 없는 자리를 쓰는 S를 시험 장면에서 만들기 어렵다. 같은 부품(`RenumberPrefabValueReferences`)의 실패는 병합 시험이 본다.

##### PF7c3b 구현 메모(개정 120)

- 파일: `PrefabApply.h`(결과 `PrefabApplySave`·`saves`, 순서 주석), `PrefabApply.cpp`(목표 표 대조 `FinishSameTargets`, 표지 열쇠 `FinishOriginRefs`, 저장 하나 `FinishSaveOne`), 내부 `PrefabApplyIntermediate.h/.cpp`(미리 빼기 `PreparePrefabApplyIntermediates` — 사이 층 저장물 복사, 층 원형, 빼기 집합 D, O' 층 입력).
- 순서(스펙과 같고 자리만 정함): T 열린 편집기는 입력 검사 바로 뒤에 보고(PF7c2 자리), 바뀌는 사이 층은 미리 빼기 뒤에 본다. 표지 열쇠는 저장 전에 같은 준비 입력의 target 0 plan을 다시 만들어 T plan 항목을 `origins`로 옮긴다(저장 뒤에는 I가 바뀐다).
- 스펙과 다른 점(권장안으로 정함):
  - O' = O 판정은 해시 대신 항목 수(값·key·추가·삭제)로 한다. 빼기는 항목을 버리기만 하고, typeVersions 거르기는 해시를 바꿔도 뜻이 같다. baseHash는 O 해시 그대로다.
  - 세션 닫기 실패도 첫 실패로 보고 멈춘다(적용 World에 편집 Actor가 남아 다음 열기가 어긋난다). 돌려주는 오류 순서는 스펙대로다.
  - 미리 빼기는 사이 층 저장물이 목표 표와 맞는지 본다(variant 여부, `Base` 걸음의 기준, `Nested` 걸음의 중첩 배치와 그 prefab). 다르면 `InvalidArgument`(Error 로그 — plan을 다시 만들라)다.
  - variant 사이 층의 빼기 원형은 기준 원형에 V를 넘겨 `MakePlacementLayeredArchetype`(V에 추가 중첩이 있을 때)으로 만든다. 열기 variant 병합의 nestedOnly 층 원형과 같은 노드다.
  - 빼기 집합 D는 닫힌 항목이 쓰는 원형 칸 주소만 담는다(병합 주소 대응이 D 주소 전부를 찾으므로 참조 대상 칸은 넣지 않는다). payload는 담지 않는다.
- Entity(D4): 추가 Actor를 Q에 올린 결과 노드 Entity는 P에 올릴 때와 같은 `Derive(I, X)`다. 편집기가 막 만든 레벨 Actor의 Entity는 레벨 Entity라 P 목표(PF7c2)와 똑같이 흡수가 바꾼다 — 목표에 따른 차이가 없다는 것이 D4의 뜻이다.
- 시험: `PrefabApplyInnerTests.cpp` 열아홉(16.29.13절 PF7c3b 목록 열다섯과 리뷰 보강 넷). 빼기 실패 시험은 저장 뒤 패키지 메모리의 O_1 값 경로를 줄이거나(진조상) key 필드로 바꿔(섞임) 만든다(수집은 그런 집합을 만들지 않는다). 부분 성공은 적용 World에 P 편집 세션을 먼저 열어 P 열기를 `AlreadyExists`로 막는다. `PrefabApply_UndoMaterial`은 `saves[0]`을 본다.
- 리뷰 반영(중요 1·사소 6):
  - 시험 보강: `VariantAddedIntermediate`(V 주소가 머리 G1을 지니는 빼기), `NestedVariantBase`(접두 [N1]의 Base 걸음 — Variant V와 P O_1이 함께 빠짐), `SubtractsKey`(key 항목 빼기 성공), `DiskFailureStops`(T 디스크 실패 — written이지만 멈추고 표지 유지), 부분 성공의 failure 진단. P 열기는 중첩 Pair 배치 spawn에서 `AlreadyExists`이고 그 진단 귀속은 중첩 prefab(열기 규칙 그대로)이다.
  - 표지 열쇠를 옮길 때 목표 plan 항목과 다시 만든 P plan 항목이 같은 노드(원형 칸은 접두 + 목표 경로, 추가 칸은 같은 NodeGuid)인지 대조한다(어기면 Error 로그와 `InvalidArgument` — 결정성 계약).
  - 메모리를 바꾸지 않고 멈췄는데 저장 오류가 없으면 계약 위반 Error 로그와 `InvalidArgument`다(`Failure(None)` 방지).
  - 미리 빼기는 열려 있지 않은 사이 층 패키지를 패키지 집합에 연다(내용은 그대로 — 주석에 적음).
  - 시험하지 않은 분기: 세션 닫기 실패에서 멈춤(적용 World Settle·파괴 실패를 장면에서 만들기 어렵다).
  - 후속: 패키지 대표 `PrefabAsset` 읽기 순서(Find/Open → 대표 → Resolve)가 Apply·미리 빼기·열기·편집기 공급 네 곳에 겹친다. 내부 공용 helper로 모으는 일은 PF7 끝 정리 때 한다.
- Prefab 시험 504 통과.
