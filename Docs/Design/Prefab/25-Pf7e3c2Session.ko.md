# Prefab 25. PF7e3c2 세션 한 층 풀기

[README](README.ko.md)의 16.33.14절부터다. [24-Pf7e3OneLevel](24-Pf7e3OneLevel.ko.md)이 500줄에 가까워 나눴다. 16.33.12절의 PF7e3c2 줄기와 16.33.13절(PF7e3c1 접두 별칭)을 잇는다.

### 16.33 PF7e3 — 한 층 풀기(이어서)

#### 16.33.14 PF7e3c2 구현 전 확인 — 세션 한 층 풀기

prefab P 편집 세션에서 중첩 인스턴스 N(prefab Q)을 한 층 푼다. N의 본문 층 노드는 P 본문이 되고, N의 직속 중첩 층 M마다 남는 중첩 인스턴스 J(= M')가 P의 새 중첩 배치가 된다. 레벨 한 층 풀기(16.33.8절)와 세션 풀기(16.32.6절 U13·U15)를 합친 것이다.

- **S1 API**: `UnpackPrefabSessionNested(placements, session, nested, out, failure = nullptr, options = {})`. `PrefabUnpackOptions`는 레벨과 같다(기본 Outermost, `set`은 층 사슬 저장물 — 직속 층이 있으면 있어야 한다).
  - 지금까지 완전 풀기였던 호출(직속 층이 있는 N)은 `Completely`를 적는다. 레벨 기본과 같다.
  - Outermost이고 N 원형에 직속 층이 없으면 Completely와 같다.
- **S2 J 만들기**: 레벨 부품 `BuildPrefabUnpackLayers`를 그대로 쓴다. 세션 중첩 N은 편집 World의 추적 인스턴스이고 저장된 중첩 배치의 overrides·틀을 그대로 가진다.
  - J instanceGuid = `DeriveGuid(PrefabUnpackedNestedDomain, N, L)`, 틀 = Frame(N) ++ F_L, transform = T_L × T_N, 집합 = 층 사슬을 쌓은 merged이다(16.33.8절 B2–B5).
  - 열쇠 겹침은 세션 Level 소유자 열쇠로 본다(레벨과 같은 식).
  - 낡은 N 원형(풀기 전에 Q가 다시 저장됨)은 거부한다(rebase first).
- **S3 모으기·NodeGuid**: 본문 Actor만 모은다(`CollectPrefabUnpack`의 `remaining` = J Actor). 본문 노드의 새 NodeGuid 규칙은 16.32.6절 그대로다.
  - J로 가는 노드는 P 본문 노드가 아니므로 대응표·별칭 계산에서 빠진다.
- **S4 노드 별칭**: 풀린 본문 노드마다 ([N] ++ p, X) → 새 NodeGuid를 둔다. N 원형 노드 별칭 가운데 대상이 본문으로 풀린 것은 ([N] ++ from) → 새 NodeGuid다(16.32.6절).
  - 대상이 J 쪽인 노드 별칭은 만들지 않는다. 그 from은 층 접두 [M]으로 올린 것이라 S5의 [N, M] → J와 J 원형의 별칭이 잇는다.
  - **넓히기(모든 모드)**: 풀린 노드의 경로와 본문 대상 노드 별칭의 from 경로마다 `VisitPrefabAliasSources`(N 원형)로 넓힌 옛 경로도 [N]을 붙여 노드 별칭으로 더한다. 정방향 `FindNode`(N 원형)가 같은 노드로 풀 때만 더한다(16.33.13절 명시 표지와 같은 확인).
  - 이것이 N이 자기 안에서 예전에 푼 중첩(사슬 to가 경로 행이 아닌 접두 별칭)을 덮는다.
  - Completely도 N 자산의 접두 별칭을 잃지 않는다(넓힌 옛 주소가 노드 별칭이 된다).
  - 한도(`MaxPrefabNestingDepth`)를 넘는 from은 버린다(풀기 전에도 만들 수 없던 주소다).
- **S5 접두 별칭(Outermost, J가 있을 때)**:
  - J마다(층 L) [N, L] → J다.
  - N 원형에서 [L]로 풀리는 옛 경로 s마다(`VisitPrefabAliasSources(N 원형, [L])` — 사슬 중간 고리까지) [N] ++ s → J로 합성한다. P 별칭 to는 Guid 하나라 [N] ++ (중간 고리)로는 쓸 수 없으므로 끝까지 넓혀 J로 바로 잇는다.
    - s가 N 안 정방향 해석(경로 행이 아니고 가장 긴 from 되풀이)으로 [L]이 될 때만 더한다(가림 확인).
    - 한도를 넘으면 버린다.
  - to가 [L] ++ 더 긴 경로인 별칭(층 L의 별칭을 올린 것)은 만들지 않는다. [N, L] → J 뒤 J 원형(L의 별칭)이 잇는다.
  - 살아 있는 Actor가 없어 J를 만들지 않은 층(B6)의 옛 주소는 고아다(지운 중첩과 같다).
  - 세션 `pathAliases_`에 같은 from이 다른 to로 있으면 InvalidArgument(Error 로그)다. 같은 to면 더하지 않는다.
- **S6 세션 갱신**(실패 없는 단계, 용량은 앞에서 잡는다):
  - `nested_`의 N 자리를 J들(층 순서)로 바꾼다.
  - 본문 Actor를 `actors_` 끝에 붙이고 대응표에 새 NodeGuid를 넣는다.
  - `aliases_`·`pathAliases_` 끝에 덧붙인다.
- **S7 바꾸기 순서**: 레벨과 같다. `SplitPrefabUnpack`(출처 표·J 옛 앵커·J 확인 값 → `SplitInstance`) → 세션 갱신 → `FinishPrefabUnpackSplit`(출처 → J 루트 앵커 → 본문 굽기).
  - 레벨 Outermost와 세션이 함께 쓰도록 이 둘과 되돌리기 부품(`CheckPrefabUnpackSplitRestore`·`CommitPrefabUnpackSplitParts`·`ApplyPrefabUnpackSplitRestore`)을 `PrefabUnpackCore.h`로 옮긴다.
- **S8 undo 상태**: `PrefabSessionUnpackState`에 `pathAliasesBefore`·`pathAliasesAfter`를 더한다.
  - 나눈 상태는 `core.split`·`core.reanchored`·`core.remainingChecks`(레벨과 같다)이고, J 수는 `core.split.parts.Size()`다.
  - 결과 `PrefabSessionUnpackResult`에 `remaining`(J id — 층 순서)·`droppedLayers`·`pathAliases`(더한 수)를 더한다.
- **S9 되돌리기**: 확인은 아무것도 바꾸지 않는다.
  1. 세션 어긋남: 자리 번호 + J 수 ≤ `nested_` 수, 별칭·접두 별칭 수가 더한 뒤 수, `actors_` 끝, 대응표 칸.
  2. J 확인(`CheckPrefabUnpackSplitRestore` — 열쇠로 지금 id). 세션 `nested_`[자리 … 자리 + J 수)가 그 id들이어야 한다. J를 세션 안에서 다시 spawn하면 세션 원소도 새 id로 바뀌므로 같다.
  3. 본문 확인.
  4. `CommitPrefabUnpackSplitParts`.
  - 적용은 `ApplyPrefabUnpackSplitRestore`다. N이 추적된 채 돌아오면(본문 앵커 실패여도) 세션을 되돌린다: J 자리를 N 하나로, 붙인 Actor 빼기, 대응표 되돌리기, 별칭·접두 별칭을 더하기 전 수로 줄이기.
  - 그 뒤 세션 인스턴스 전파(`RebasePrefabEditInstance`)를 잇는다(16.32.6절과 같다).
- **S10 저장·다시 열기**: J는 세션 `Nested()` 원소라 저장이 중첩 배치(instanceGuid J, prefab L, transform, merged 집합, 틀)로 쓴다. 다시 열면 같은 틀로 spawn해 Entity가 같다.
  - 접두 별칭 사슬 규칙(16.33.13절)이 저장·원형에 남긴다.
- **S11 시험**(16.33.4절 PF7e3c 목록):
  - 세션 한 층 풀기 결과: J 수·`Nested()` 자리·본문 Actor·별칭 [N, L] → J·Entity 같음.
  - 저장·다시 열기: J 배치·접두 별칭·같은 Entity.
  - P를 둔 레벨 배치의 [N, L, …] override가 저장 뒤 J 노드에 적용된다.
  - J를 뒤에 완전히 풀거나(노드 별칭으로 이어짐) 한 층 더 풀고(다음 접두 별칭) 저장한 뒤 옛 [N, L, …] 주소가 풀린다.
  - N 자산 접두 별칭 합성, Completely 넓히기.
  - 명시 표지 옮기기.
  - undo(되돌린 뒤 세션 상태가 풀기 전과 같음), redo, J 어긋남 거부, 직속 층이 있는데 `set` 없음 거부.

#### 16.33.15 PF7e3c2 구현

16.33.14절을 그대로 구현했다. 구현하며 정한 것은 아래와 같다.

- **층 표**: 레벨 부품 결과 `PrefabUnpackLayers`에 `layers`(parts 순서의 층 NodeGuid L)를 더했다. 접두 별칭 [N, L] → J의 L이다. J instanceGuid는 나누기 전에 읽는다. `SplitInstance`가 J 항목을 옮겨 가기 때문이다.
- **가림 확인**: `[N] ++ s → J` 합성과 원형 밖 선언 subobject의 넓힌 옛 경로는 N 원형 안 정방향 경로 바꾸기로 확인한다.
  - 확인 도구는 `SessionUnpackPathLeadsTo`다. 경로 행이면 멈추고, 아니면 가장 긴 from을 to로 바꾸기를 되풀이한다. to는 from보다 짧아서 반드시 끝난다.
  - 원형 노드는 `FindNode`가 같은 노드 번호로 풀 때만 넓힌다.
- **사슬 도구**: 노드 별칭 열쇠 사슬은 넓힌 옛 경로 수만큼 자라므로 할당 실패를 돌려준다. 앞에서 잡는 용량은 짐작값이다.
- **접두 별칭 충돌**: 세션 `pathAliases_`와 이번에 더한 것을 선형으로 대조한다(수가 작다). 같은 from·같은 to는 하나로 줄이고, 다른 to면 InvalidArgument로 거부하고 Error 로그를 남긴다.
- **세션 갱신**: `nested_`에서 N 자리를 빼고 그 자리부터 J id를 층 순서로 넣는다. 용량은 `nested_` 수 + J 수로 잡는다.
  - 본문 Actor는 나눴으면 `layers.body`, 아니면 모은 live 전부다.
  - 모든 층이 비어 나누지 않은 Outermost(B6)는 떼기 길로 간다. 이때 droppedLayers·droppedEntries는 결과에 남는다.
- **되돌리기**:
  - J 수는 적용 전에 센다. `ApplyPrefabUnpackSplitRestore`가 `split.parts`를 비우기 때문이다.
  - 확인은 이 순서다: 세션 어긋남(자리 + J 수, 별칭·접두 별칭 수, Actor 끝, 대응표) → J 확인 → 세션 `nested_`[자리 …]가 열쇠로 찾은 지금 id인지 → 본문 확인 → `CommitPrefabUnpackSplitParts`.
  - `nested_` 용량은 떼기 길에서만 더 필요하다. 미리 +1을 잡는다.
- **시험** `Tests/PrefabSessionOneLevelTests.cpp`(여섯):
  - ResultAndSave: J 자리·본문 Actor·[N, L] → J·Entity·층 값, 저장 배치 틀·접두 별칭, 원형 해석, 다시 열기 Entity.
  - PlacedOverrideFollows: 레벨 배치 옛 주소 override가 전파 뒤 J 노드에 적용되고, 명시 표지가 옮겨진다.
  - LaterUnpackKeepsChain: Outer ⊃ Top ⊃ Mid ⊃ Leaf. 한 층씩 두 번 풀어 [N, X, L] → [J1, L] → [J2]가 이어진다. 다른 세션에서 J2를 다 풀면 본문 노드로 풀린다.
  - ComposesAssetAliases: Top 자산 접두 별칭 [X, L] → L'을 [N, X, L] → J로 합성한다. Completely 넓히기도 본다.
  - UndoRedo: 되돌린 세션이 풀기 전과 같고, 같은 저장 revision이며, 다시 풀면 같은 J다.
  - Rejects: set 없음, 순서 어긋난 되돌리기, 뒤 → 앞 순서 되돌리기.
  - 기존 `PrefabSessionUnpack_LayeredNested`는 다 푸는 뜻이라 `Completely`를 적었다.

#### 16.33.16 PF7e3c2 리뷰 반영 — J로 가는 빈 경로 노드와 별칭 대상 경로

리뷰는 필수 하나(M1), 권장 셋(R1–R3), 사소 셋(S1–S3)을 냈다.

**M1 — J로 가는 빈 경로 노드.** N 원형 경로가 [](P 안 옛 주소 ([N], G))인데 한 층 풀기 뒤 J에 속하는 노드가 있다.
- (a) N 집합의 추가 Object 노드 가운데 L의 Actor 밑에 있는 것(B3 귀속 — J 집합 추가 노드).
- (b) Q 사슬 variant 추가 노드처럼 원형 노드인데 L에 귀속되는 것(J가 넘겨받는 adopted 노드).
- 두 노드 모두 그 선언 subobject를 포함한다.
- 접두 별칭 from은 길이 2 이상이라 [N]에 걸리지 않는다. 지금까지 노드 별칭 대상은 본문 NodeGuid뿐이었다. 그래서 ([N], G) 주소의 override·명시 표지와 그 노드를 가리키는 Q 노드 별칭이 조용히 고아가 됐다.
- 빌더는 J 집합에서 그 노드에 같은 NodeGuid G를 준다(I 추가는 그 G, adopted는 원형 NodeGuid). 따라서 P 안 지금 주소는 ([J], G)다.

고친 방법:
- **S12 형식**: `PrefabNodeAlias`에 `toPath`(`Array<Guid>`, 0..MaxPrefabNestingDepth − 1, 원소에 빈 Guid 없음)를 더한다.
  - 대상 주소는 (toPath, to)다. 비면 지금처럼 본문 노드다.
  - 원형 마무리는 대상을 그 주소로 정상 색인에서 찾는다(이미 주소 대상을 받는다). 펼친 층의 집합이 대상을 지웠으면 그 별칭은 버린다(고아 — 지운 노드와 같다).
  - 해석 형식 검사: 본문 대상 별칭(toPath 빔)만 본문이 있어야 한다. variant는 여전히 별칭이 없다.
  - revision은 toPath가 빈 별칭만 있으면 그대로다. 비지 않은 것이 있을 때만 대상 경로 칸(`AliasTargetSection` — (별칭 번호, toPath) 목록)을 접두 별칭 칸 뒤에 더한다.
- **저장**:
  - 대상 경로 별칭은 toPath[0]이 이번 저장의 중첩 배치일 때만 남긴다(아니면 버린다 — 그 J를 지운 경우의 고아). 본문 대상 별칭은 지금처럼 본문 nodeInfo에 있어야 남는다.
  - 같은 from의 두 별칭이 같은지는 (to, toPath)로 본다.
  - 대상 경로 원소가 비었거나 너무 길면 InvalidArgument로 거부한다.
- **S13 세션 한 층 풀기**: 나눌 때 J마다 그 J Actor 부분 트리 안에서 N 원형 경로가 []인 노드를 찾아 ([N], G) → ([J], G)를 더한다. 대상은 셋이다.
  - 경로 [] 원형 노드(선언 subobject 노드 포함).
  - N 집합 추가 Object 노드.
  - 그 추가 노드의 선언 subobject(본문 규칙과 같은 NodeGuid 파생).
  - N 원형 노드 별칭의 대상이 이런 노드면 ([N] ++ from, from.node) → ([J], G)를 더하고, 본문 대상처럼 넓힌다.
- **S14 기존 별칭 대상 다시 걸기**: 세션 별칭 가운데 대상 경로 머리가 N인 것(예: 앞서 N을 J로 남긴 풀기가 만든 ([N_old], G) → ([N], G))은 N을 풀 때 새 대상으로 바꾼다. 노드 별칭에는 접두 별칭 같은 사슬 되풀이가 없어서다.
  - 대상 (N, rest, X)이 본문으로 풀린 노드면 (빈 경로, 새 NodeGuid)다.
  - rest가 J를 만든 층 L로 시작하면 ([J] ++ rest[1..], X)다.
  - rest가 비고 그 노드가 J로 가면 ([J], X)다.
  - 어느 것도 아니면(파괴된 노드) 그대로 둔다. 저장이 머리가 중첩 배치가 아니므로 버린다(고아).
  - 바꾼 별칭은 undo 상태 `retargeted`(별칭 번호, 옛 to·toPath)에 둔다. 되돌리기가 옛 값으로 되쓴다.

**R2 — J 갱신 뒤 undo는 막힌다.** 풀린 동안 L prefab이 저장되어 세션 전파가 J를 갱신하면 J 확인(원형·revision·overrides 해시)이 거부한다. 레벨 한 층 풀기(16.33.10절)와 같은 한계다.
- 편집기는 그 undo 기록을 버리고 사용자에게 알린다.
- S9 2단계의 "J를 세션 안에서 다시 spawn하면 같다"는 id가 바뀌어도 열쇠로 다시 찾는다는 뜻이다. 내용이 바뀐 J까지 받는다는 뜻이 아니다.

**R3 — 경로 행 근사.** `SessionUnpackPathLeadsTo`는 지금 경로가 경로 행이면 멈춘다. 이는 경로 단위 근사다. `FindNode`는 노드 단위라 행이어도 그 노드가 없으면 바꾸기를 잇는다.
- 근사는 덜 만드는 쪽이다(잘못 잇지 않는다).
- 저장이 머리가 다시 놓인 접두 별칭을 버리므로 거의 닿지 않는다.
- 원형 노드 넓히기는 노드 단위 `FindNode`로 확인한다.

**R1 시험 보강**:
- 층 둘(J 둘 — 순서·층마다 별칭·되돌리기)
- 일부 층이 빔·모든 층이 빔(B6 떼기 길·되돌리기)
- J 갱신 뒤 되돌리기 거부(R2)
- 풀기 → 저장 → 되돌리기 → 저장
- M1(추가 노드·원형 별칭 대상의 옛 주소, 레벨 배치 override, 명시 표지)
- S14(J를 뒤에 다 풀면 대상 경로 별칭이 본문 대상으로 바뀜, 되돌리면 옛 값)

보강한 시험은 `PrefabSessionOneLevelEdgeTests.cpp` 다섯 개다(AddedNodesFollow·RetargetFollowsLaterUnpack·TwoLayers·EmptyLayers·RebasedRemainingBlocksUndo). 두 시험 파일이 쓰는 장면은 `PrefabSessionOneLevelTestScene.h`로 옮겼다.
- 풀기 → 저장 → 되돌리기 → 저장은 AddedNodesFollow·RetargetFollowsLaterUnpack·TwoLayers 끝에서 content revision이 처음과 같은지로 본다.
- R2 시험에서 세션 전파는 J에 같은 id를 다시 줄 수 있다. 그래서 거부는 id가 아니라 원형 판 확인("updated to another prefab revision")으로 본다.

세션 별칭·접두 별칭 충돌은 공개 API로 세션 표에 직접 넣을 길이 없다. 저장이 다시 놓인 머리 접두 별칭을 버리기 때문이다. 그래서 시험하지 않는다. 계약 위반 방어로 남긴다.

**S1–S3**: 사용 예 주석 정렬을 고치고, archetypeFresh가 빈 까닭 주석을 나눠 적는다. 접두 별칭 충돌 대조는 수가 작다는 전제로 선형이다(커지면 from 열쇠 색인).

16.34절부터는 [26-Pf7fDuplicate](26-Pf7fDuplicate.ko.md)에 있다.
