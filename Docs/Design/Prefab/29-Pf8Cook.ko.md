# prefab 설계 — PF8 쿠킹 평탄화

[목차](README.ko.md)

### 16.37 PF8 상세(개정 142)

3.6절 D8(쿠커가 평탄화)·P6-D6(4096 노드를 넘는 펼침의 부분 그래프 분할)·14.8절(쿠킹 레벨의 배치 원형 갱신 판정은 PF8)·16.36.3절 N6(배치 override payload 안 Soft 값은 PF8까지 Warning)을 구현 단위로 내린다.

지금 상태는 다음과 같다.

- `PrefabCookProcessor`는 쿠킹을 거부한다(`Unsupported`).
- 게임 해석(`GetPrefabArchetypeById`·Cooked 구성)은 구성 칸(기준·중첩)을 실행 중에 펼칠 수 있다. 다만 본문 표가 Cooked 지문이어야 하므로 편집기 저장 본문은 Cooked 해석이 `UnsupportedVersion`으로 거부한다. 시험은 Cooked 지문 본문을 직접 쓴 패키지를 쓴다(14.8절).
- 펼친 원형은 graph 하나(4096 노드 이하)다(P6-D6). PF8c에서 부분 그래프 여럿으로 바뀌었다(30장 16.38).

세 묶음으로 나눈다.

- **PF8a 쿠킹 평탄화(그래프 하나)**: 쿠커가 편집기 해석으로 기준 사슬·중첩을 펼친다. 고아·타입 진단은 쿠킹 오류다. EditorOnly 노드를 뺀 뒤 Cooked 구성으로 다시 인코딩하고, 경로 표·주소 별칭과 함께 쿠킹 `PrefabAsset`에 쓴다. 게임 해석은 그 칸을 그대로 원형으로 만든다(사슬을 걷지 않는다). 의존은 펼친 본문 Soft 값을 다시 분류해 정하고, Hard 닫힘 크기 예산을 검사한다.
- **PF8b 레벨 쿠킹 연결**(PF8b1 — 16.37.3절 B1–B8, PF8b2 — 추가 중첩 배치 B9): 다음을 한다.
  - 레벨 쿠킹이 배치 기록 `baseRevision`을 그 prefab의 cooked revision으로 바꾸고, 게임 로드가 대조한다(다르면 `Unsupported`·`PrefabCookedRevisionMismatch`).
  - 배치 override payload 안 Soft 값을 쿠킹 의존으로 넣는다(N6 Warning을 없앤다).
  - 배치 override가 cooked 원형에 없는 노드를 가리키면 쿠킹 오류다. EditorOnly로 빠진 노드를 가리키는 항목은 쿠킹 집합에서 뺀다.
  - 기준·중첩 변경이 쓰는 prefab과 배치 레벨을 다시 쿠킹하는지(cookKey 전이)를 시험으로 고정한다.
- **PF8c 부분 그래프 분할**: 4096 노드를 넘는 펼침을 원래 원형 경계로 부분 그래프 여럿으로 나눈다(편집기·쿠킹 공통).
  - 그래프 사이 강한 참조는 같은 트랜잭션 import, weak는 그래프 사이 참조 표로 둔다(D17).
  - spawn은 부분 그래프마다 graph v2 복원을 하고 한 `ConstructionContext`에 모은다(3.3절 3항).

순서는 PF8a → PF8b → PF8c다. PF8a만으로 편집기에서 만든 prefab·레벨이 게임에서 돈다. PF8b는 쿠킹 레벨과 쿠킹 prefab이 어긋나는 경우를 잡는다. PF8c는 큰 중첩 prefab을 연다.

PF8a만 있을 때의 한계(PF8b가 푼다):
- 배치 override가 EditorOnly로 빠진 노드를 가리키면 게임 spawn에서 고아 진단(Warning)이 난다.
- 배치 override payload 안 Soft 값은 쿠킹 의존에 들지 않는다(N6 Warning 그대로).
- 쿠킹 레벨 배치의 `baseRevision`은 대조하지 않는다(14.8절 그대로).

#### 16.37.1 UE 근거

- 블루프린트 쿠킹은 상속 사슬을 펼쳐 쿠킹 클래스마다 CDO와 컴포넌트 템플릿을 쓴다. 실행 중에는 사슬을 다시 해석하지 않는다(2.4절 cooked 빠른 경로). PF8a의 평탄화가 같은 목적이다.
- Level Instance 쿠킹은 편집기 전용 정보(override 차이·편집 주소)를 버리고 펼친 결과만 남긴다(2.5절). Rocks는 D9 1차로 배치 기록을 남기므로(배치 override는 게임에서 적용한다), 원형 쪽만 펼치고 주소 표를 남긴다.
- UE `AActor::IsEditorOnly`·`UObject::IsEditorOnly` 객체는 쿠킹에서 빠진다. 가리키던 weak는 null이 되고, 쿠킹 객체가 강하게 가리키면 저장 오류다. PF8a의 EditorOnly 노드 빼기가 같다(레벨 LP-W6과 같은 규칙).

#### 16.37.2 PF8a 결정

**C1 쿠킹 형식.** `PrefabAsset`에 쿠킹 칸을 더한다. 편집기 패키지에서는 비어 있다.

- `ROCKS_STRUCT PrefabCookedPath { Array<Guid> path (MaxElements 16); Array<Guid> entityPath (MaxElements 64); Array<Transform> transforms (MaxElements 16); AssetId prefab; }`는 펼친 원형 경로 행(`PrefabArchetypePath`)과 같은 뜻이다.
  - `prefab`은 AssetId 값(표지)이고 참조가 아니다. 의존 분류·참조 검사가 보지 않으므로 쿠킹 패키지는 기준·중첩 prefab을 import하지 않는다. 시험이 이를 확인한다.
- `ROCKS_STRUCT PrefabCookedAlias { PrefabNodeAddress from; PrefabNodeAddress to; }`는 펼친 주소 별칭이다(대상은 정규 주소).
- `ROCKS_STRUCT PrefabCookedPathAlias { Array<Guid> from (MaxElements 16); Array<Guid> to (MaxElements 16); }`는 펼친 접두 별칭이다.
- `PrefabAsset` 칸은 모두 ReadOnly다.
  - `ContentHash cookedRevision`: 쿠킹 원형의 해석 키다. 0이 아니면 쿠킹 원형이다.
  - `Array<PrefabCookedPath> cookedPaths` (MaxElements 65536 — PF8c3, 30장 16.38.1절 E6): 0번은 빈 경로다.
  - `Array<uint32> cookedNodePaths` (MaxElements 65536 — PF8c3): 노드마다 경로 번호다. 비면 모두 0이다.
  - `Array<PrefabCookedAlias> cookedAliases` (MaxElements `MaxPrefabNodeAliases`)
  - `Array<PrefabCookedPathAlias> cookedPathAliases` (MaxElements 65536 — PF8c3)
  - `Array<PrefabCookedGraph> cookedGraphs` (MaxElements 64 — PF8c3): 본문 그래프 목록이다(30장 16.38.1절 E6).
  - 두 별칭 표는 from 순으로 정렬하고 from이 겹치지 않는다(쿠킹 결과가 결정적이다). 정렬은 원형 별칭 색인과 같은 비교다.
- 쿠킹 원형의 나머지 칸은 다음과 같다.
  - `body`·`nodeInfo`·`bodyTypes`·`bodySubobjects`·`objectCount`는 펼친 Cooked 본문의 값이다.
  - `base`·`overrides`·`nested`·`crossReferences`·`aliases`·`pathAliases`는 비운다.
  - `contentRevision`은 편집기 값을 그대로 둔다(출처 표지 — 해석 키로 쓰지 않는다).
  - `assetReferences`·`softReferences`는 C6의 다시 분류 결과다.
- 모양 규칙(`ValidatePrefabComposition`에 더함):
  - 쿠킹 칸이 있으면(`cookedRevision` 0 아님) 구성 칸이 모두 비어야 한다.
  - `cookedNodePaths`는 비었거나 노드 수와 같아야 한다.
  - `cookedPaths`가 있으면 0번이 빈 경로여야 한다.
  - `cookedRevision`이 0이면 다른 쿠킹 칸도 모두 비어야 한다.
  - 위반은 Caller `InvalidArgument`·`PrefabUnsaveableNode`, Loaded `CorruptData`·`CorruptPackage`다.
- 저장(`SavePrefab`)은 쿠킹 칸을 쓰지 않는다. 그래서 편집기 저장 검증에서 쿠킹 칸은 늘 비어 있다.

**C2 패키지 종류 대조.** 대조는 `CopyPrefabArchetypeInput`이 한다.

- 쿠킹 패키지(`PackageKind::Cooked`)의 PrefabAsset은 `cookedRevision`이 0이 아니어야 한다.
- 편집기 패키지는 0이어야 한다.
- 어기면 `CorruptData`·`CorruptPackage`와 Error 로그다. 예: `Prefab {Prefab} is a cooked package without cooked archetype fields`.
- 그래서 지금 14.8절 시험처럼 Cooked 지문 본문과 구성 칸을 손으로 쓴 쿠킹 패키지는 거부된다. 그 시험은 PF8a 평탄화(`CookPrefabArchetype`·`MakePrefabCookedFields`)로 만든 패키지로 바꾼다. 쿠킹 쪽 holder 시험은 `PrefabResolve_GameSourceCookedHolder`가 된다.
- lease 일괄 spawn(`SpawnPrefabBatch`)은 늘 쿠킹 패키지를 거친다(AssetLoader가 Cooked 패키지만 받는다). Cooked 구성 spawn은 검토·고아 항목을 거부하므로, 일괄 spawn에서 그런 항목이 있는 인스턴스는 실패다. 적용하지 못한 항목 추적(`unapplied`)은 Editor 구성 `SpawnPrefabArchetype` 몫이다. 그래서 시험 `PrefabRebase_UnappliedBatch`는 `PrefabRebase_CookedBatchRejectsUnapplied`로 바꾼다. 이 시험은 검토·고아 항목이 있는 일괄 spawn이 아무 인스턴스도 남기지 않고 실패하는지 본다.
- 편집기 패키지를 Cooked 구성으로 해석하는 길(본문 지문이 Cooked라 지금도 `UnsupportedVersion`)은 그대로다. 키도 C5 6의 쿠킹 표지가 없어 쿠킹 원형 키와 갈린다.
- 쿠킹 원형 해석은 Cooked 구성에서만 한다. Editor 구성으로 쿠킹 원형을 해석하면 계약 위반 `InvalidArgument`와 Error 로그다.

**C3 게임 해석.**

- `PrefabArchetypeInput`에 쿠킹 칸(`cookedRevision`·`cookedPaths`·`cookedNodePaths`·`cookedAliases`·`cookedPathAliases`)을 더한다. 쿠킹 입력은 `HasPrefabComposition`이 거짓이다(구성 칸이 비었다).
- 해석 키:
  - `GetPrefabArchetype`·`CollectPrefabResolveInput`는 쿠킹 입력의 키를 세지 않는다. `cookedRevision`을 그대로 키로 쓴다.
  - 쿠커가 키를 구한 방법(C5)과 게임이 세는 방법이 갈라지지 않게 하려는 것이다.
  - 구성 칸이 없어 걷기 깊이·자식이 없으므로 걷기 판정은 그대로다.
- `ResolvePrefabArchetype`가 쿠킹 입력을 받으면 다음과 같이 원형을 만든다.
  - 표 판정은 Cooked다.
  - 부품(`PrefabArchetypeParts`)의 `nodePaths`·`paths`(경로 행 그대로)·`aliases`(from → to 주소)·`pathAliases`를 쿠킹 칸에서 채운다.
  - `aliasTargetsRequired`를 참으로 두고(쿠커는 대상 있는 별칭만 쓴다) `FinishPrefabArchetype`에 넘긴다.
  - 부품에 `pathAliasRowsRequired`를 더해 참으로 둔다. 지금 Finish는 대상 경로 행이 없는 접두 별칭을 조용히 버리는데, 쿠킹 입력은 C5가 행을 모두 남기므로 없으면 손상이다. 편집기 해석은 거짓이다(지금 동작).
  - 노드 정보 검증(`ValidatePrefabNodeInfo`)은 NodeGuid 유일성을 주소 단위로 본다(`PrefabNodeGuidScope::Address`). 같은 prefab을 두 번 중첩하면 펼친 본문에 같은 NodeGuid가 경로만 달리해 되풀이되기 때문이다. 이 검증은 빈 NodeGuid만 거부하고, 주소 (경로, NodeGuid) 겹침은 Finish가 본다. 편집기 입력은 본문 단위(`Body`)로 지금처럼 본다. 실패는 Error 로그 `Prefab {Prefab} node info does not match its body: {Error} (diagnostic {Code})`와 그 진단이다.
  - `VariantBase()`는 빈 id이고 `ResolveIssues()`는 비었다.
  - 층 정보(`LayeredNested()`·`LayeredBase()`·층 기본값 바뀜 표)는 비었다. 게임에는 층 원형이 없다(쓰는 곳은 편집기 중첩 편집뿐이다).
- 쿠킹 입력의 오류:
  - Editor 구성: `InvalidArgument`와 Error 로그.
  - Finish가 내는 `InvalidArgument`는 모두 `CorruptData`로 바꾸고, 진단 코드가 비었으면 `CorruptPackage`를 둔다(있으면 그대로 — 예: 노드 주소 Entity 겹침 `PrefabDuplicateNodeGuid`). 대상은 경로 행 모양, 별칭 from 빔·길이, 별칭이 서로 다른 노드로 감, 접두 별칭 길이·to 길이, 접두 별칭 충돌, 대상 없는 별칭·접두 별칭이다. 쿠킹 입력에서 이것들은 계약 위반이 아니라 패키지 손상이다.
  - 같은 from이 두 번 나오는 별칭(대상이 같든 다르든)은 Finish 전에 쿠킹 별칭 정렬·중복 검사(`CheckPrefabCookedAliases`)가 `CorruptData`로 거부한다. 쿠킹 입력에서 "별칭이 서로 다른 노드로 감"은 그래서 이 검사가 잡는다.
  - 그 밖은 `ResolvePrefabArchetype`과 같다.

**C4 쿠커 흐름.** `PrefabCookProcessor::Cook`은 다음 순서로 간다.

1. 문맥 검사: allocator·registry·entry·index·hooks·dependencies·bulkSource가 하나라도 없거나 처리기가 등록되지 않았으면 `InvalidArgument`와 Error 로그 `Prefab {Prefab} cook context is incomplete (...)`다(빠진 칸을 함께 적는다).
2. 편집기 해석: 쿠커 공급(`MakeCookPrefabResolveSources(context)`)으로 `GetPrefabArchetypeById(Editor)`를 부른다.
   - 공급은 대상 자신은 열린 패키지를, 기준·중첩은 `context.dependencies->Open`을 쓴다. 기준·중첩은 편집기 Hard 의존이라 열린다.
   - 원형 캐시(Editor 구성)는 처리기가 쥔다. 같은 명령의 다른 prefab이 같은 중첩을 다시 해석하지 않는다.
     - 처리기 수명이 곧 명령 수명이다. 호스트가 명령마다 처리기를 만든다(`ProductCookProcessors` — 명령이 명령 동안 쥐는 처리기 묶음 — 레벨 처리기의 지문 기억과 같다). 그래서 명령 시작·끝 hook을 따로 두지 않는다.
     - 처리기는 한 스레드에서 쓴다(쿠킹 실행기 계약 — 레벨 처리기와 같다). 캐시는 `mutable` 멤버이고 잠금이 없다. 실행기가 처리기를 여러 스레드에서 부르게 되면 그때 캐시를 대상별로 나누거나 잠근다.
     - 공급의 `memoRevisionsMayChange`는 참이다. 캐시가 다른 명령까지 살아도 키(contentRevision 포함)가 낡은 원형을 막는다.
     - 등록이 다른 TypeRegistry를 걸면 캐시를 비운다(레벨 처리기 지문 기억과 같다).
   - Editor 구성이라 편집기 저장 본문 그대로 해석된다.
3. 고아·타입 거부: `ResolveIssues()`가 비지 않으면 진단마다 Error 로그를 남기고 쿠킹 오류다. 오류는 `InvalidArgument`, 진단 코드는 첫 진단 코드다.
   - Error 로그: `Prefab {Prefab} cannot be cooked: {Kind} {Code} at entry {Entry}`.
   - 편집기는 Warning으로 열지만 쿠킹은 일관된 결과만 낸다(D8, UE 쿠킹이 깨진 상속을 거부하는 것과 같다).
4. Cooked 다시 쓰기(C5).
5. 쿠킹 키: `cookedRevision`을 구한다(C5 6).
6. 의존 다시 분류(C6)와 Hard 예산(C7).
7. 쓰기: 레벨 쿠커와 같이 에디터 객체의 칸을 잠깐 쿠킹 값으로 바꾸고 `WriteCookedPackage`로 쓴 뒤 되돌린다(성공·실패 모두).
   - 본문 bulk는 쿠킹 byte이고 패키지 안에 둔다(`PackageBulkPlacement::Package` — 게임 해석이 `Package::BulkBytes`로 바로 읽는다). 편집기 bulk 공급 앞에 쿠킹 본문을 잇는 공급을 끼워 쓴다.
   - 기준(`base`)·중첩(`nested`)을 비우므로 쿠킹 패키지는 기준·중첩 prefab을 import하지 않는다.
   - 참조 배열(`assetReferences`·`softReferences`)은 Registry 참조 API로 바꾸므로, 쓰기 빌림을 배열 바꾸기가 끝날 때까지 쥔다.
   - 쓰기 실패는 Error 로그 `Prefab {Prefab} cooked package could not be written: {Error} (diagnostic {Code})`와 그 오류다.
8. 처리기 버전 Guid를 올린다(출력 의미가 바뀐다).

**C5 Cooked 다시 쓰기**(`CookPrefabArchetype` — Prefab 모듈, `#if ROCKS_WITH_EDITOR_DATA`). World `StripEditorOnlyLevelObjects`처럼 쿠킹 전처리 몫이다. 입력은 편집기 원형(Editor, 펼친 것)이고 출력은 쿠킹 부품이다.

1. 정책 없는 임시 Registry(공급 이름 pool, 문맥 `PrefabCookRegistryContext`)에 원형 본문을 Editor 구성으로 Stage하고 Commit한다(spawn·펼치기와 같은 `BeginWorldBody`).
2. 쿠킹 EditorOnly 검증을 먼저 한다. 레벨 쿠킹 저장 검증(`ValidateLevelForSave(Cook)`의 EditorOnly 규칙 — LevelPackage 6.4절)과 같은 규칙·같은 진단이다. 이를 위해 World가 Level 없이 root 집합(Outer 없는 객체 — prefab 본문 root, World의 Actor)과 그 Inner에 부르는 공용 함수 `ValidateEditorOnlyObjects(registry, types, access, roots, found)`를 낸다. Level 검증의 EditorOnly 부분은 이 함수의 본체를 함께 쓴다. Outer 있는 root는 계약 위반 `InvalidArgument`다(found는 그대로). 쿠킹에 남는 노드가 없으면(모두 EditorOnly) 볼 대상이 없어 통과한다. 규칙:
   - `EditorOnlyRoot`: 비EditorOnly Actor의 `rootComponent`가 EditorOnly 클래스(또는 그 아래) 객체다.
   - `EditorOnlyAttachment`: 비EditorOnly SceneComponent의 `attachParent`(weak)가 EditorOnly 클래스(또는 그 아래) 객체다. weak라 null이 되어 조용히 root로 옮겨지는 것을 막는다.
   - `EditorOnlyStrongReference`: 소유 배열(Actor `components`) 밖의 강한 참조가 EditorOnly 클래스(또는 그 아래) 객체를 가리킨다. EditorOnly 필드의 참조는 위반이 아니다.
   - EditorOnly 클래스인 선언 subobject는 실행 중 규칙을 두지 않는다. MetaCompiler가 선언 subobject 타입으로 EditorOnly 클래스를 이미 거부하고(RMC3002), 실행 중 subobject 클래스 바꾸기도 없다. 그래서 owner의 Cooked 클래스 레코드가 요구하는 subobject가 빠지는 구멍은 생기지 않는다(처음 계획한 `EditorOnlySubobject` 진단은 닿을 수 없어 두지 않는다).
   - 위반이 있으면 위반마다 Error 로그(`Prefab {Prefab} node {Node} field {Field}: {Violation} {Target}`)와 쿠킹 오류 `InvalidArgument`다. 진단 코드는 첫 위반의 같은 이름 `AssetDiagnosticCode`이고 detail은 위반 수다(레벨 쿠커와 같다).
   - 검증이 위반 없이 실패하면(인코더 한도 등) Error 로그 `Prefab {Prefab} editor-only check could not run: {Error}`와 그 오류다.
3. 뺄 노드를 정한다. 노드의 Outer 사슬에 EditorOnly 클래스(`ROCKS_CLASS(EditorOnly)`) 객체가 있으면 뺀다(자신 포함). 그래서 EditorOnly Actor의 Component·선언 subobject와 EditorOnly Component 아래 객체도 빠진다. 남는 Actor의 `components`에서 뺄 Component를 순서를 지켜 뺀다. 빈 자리에 null을 남기지 않는다. 이 몫도 World 공용 함수(`StripEditorOnlyComponents`)로 두고 Level 빼기가 함께 쓴다. Level 빼기도 같은 Outer 사슬 규칙으로 Component를 고른다(검증의 EditorOnly 노드와 같다).
4. 남는 노드가 뺄 노드를 가리키는 자리는 검증을 지났으므로 weak(또는 EditorOnly 필드)뿐이다. weak는 null로 쓴다.
   - 이를 위해 `EncodePrefabNodes`에 인자 `omitted`(뺀 노드 handle)를 더한다. 집합 밖 참조 가운데 `omitted`에 있는 대상은 weak면 null로 쓴다. 강한 참조면 계약 위반 `InvalidArgument`와 Error 로그다(검증이 먼저 막는다). 그 밖의 집합 밖 참조는 지금처럼 `PrefabExternalReference`다.
   - `SoftEntityId` 값이 뺀 노드의 Entity를 가리키면 빈 값으로 쓴다(weak와 같다 — 게임에 없는 Entity다). 그래서 `omitted`는 뺀 노드의 Entity 목록도 담는다.
5. 남은 노드를 원형 노드 순서 그대로 Cooked 구성으로 인코딩한다(`EncodePrefabNodes(Cooked)`). EditorOnly 필드는 빠지고 클래스 레코드는 Cooked다.
   - `nodeInfo`·노드 Entity·노드 경로 번호는 남은 노드의 행이다.
   - 경로 행은 모두 남긴다. 접두 별칭 대상이 빈 경로 행일 수 있다.
   - 주소 별칭 가운데 대상이 빠진 노드인 것은 버린다(그 주소를 가리키던 게임 override는 PF8b가 쿠킹 집합에서 뺀다).
   - 그렇게 버린 노드 별칭으로만 이어지던 접두 별칭(to가 경로 행이 아니고 남은 별칭 from 경로의 앞부분도 아님)도 버린다. 옛 주소가 고아가 된 것이다(대상 노드를 지운 편집기 원형과 같은 결과). 그래서 쿠커의 마무리는 `pathAliasRowsRequired`를 거짓으로 두어 Finish가 사슬이 이어지는 접두 별칭만 남기게 한다. 남은 칸은 사슬이 모두 이어지므로 게임 해석(참)을 지난다.
6. 쿠킹 키 `cookedRevision` = BLAKE3(`PrefabCookedRevisionDomain`, `PrefabCookFlattenVersion`, W)다. 계산은 공개 함수 `ComputePrefabCookedRevision(sources, allocator, types, id, failure, flattenVersion)`가 한다. 원형 캐시를 받지 않는다(부를 때마다 임시 키 메모로 걷는다). `flattenVersion`은 시험만 바꾼다.
   - W는 대상의 걷기 키를 Cooked 구성으로 센 값이다(`CollectPrefabResolveInput` 1단계 머리 걷기만 — 입력 복사·캐시 없음, `CheckPrefabResolveChain`과 같은 걷기).
   - W의 입력은 각 prefab의 contentRevision, 기준·중첩 키, 본문 타입의 (TypeId, 스키마 버전, Cooked 클래스 레코드·subobject 지문, EditorOnly 클래스 표지)다(3.5절).
   - 추가 노드 타입도 입력이다. override 집합이 더한 Object 노드(`overrides.added`와 `nested[i].overrides.added`의 Object 종류)의 타입은 그 prefab 본문 표에 없지만, 펼친 Cooked 본문 표에는 들어간다. 그래서 그 타입의 지금 지문 행(TypeId, 스키마 버전, 클래스 기본값·subobject 지문, EditorOnly 표지)을 TypeId 순·중복 하나로 키에 섞는다(`PrefabResolveKeyInput::addedTypes`, 모든 구성). 안 섞으면 variant가 더한 Component 타입의 기본값만 바뀌었을 때 키가 그대로라 다시 쿠킹되지 않고, 게임 Cooked 해석이 지문 다름으로 거부한다. 저장 스키마 버전은 override 해시(contentRevision)에 이미 있다.
     - EditorOnly 클래스 표지는 새로 더한다. `WorldTypeFingerprint`에 `editorOnly`를 더하고 `ComputePrefabResolvedRevision`이 키에 섞는다(모든 구성). 클래스가 EditorOnly로 바뀌면 빠지는 노드가 달라지는데 스키마 버전·기본값 지문은 그대로일 수 있어서다. 레벨 유도 키(LevelCook `WriteDerivedKey`)도 같은 칸을 쓴다(레벨 빼기도 같은 구멍이다).
   - `PrefabCookFlattenVersion`은 이름 있는 상수다(지금 3 — 플랫폼별 값을 대상 프로파일의 값으로 쓴다, [가상 텍스처 5.4절](../VirtualTexture/05-RuntimeAssetVolume.ko.md)). C5 규칙(빼기·별칭·경로 행)을 바꾸면 이 상수와 처리기 버전 Guid를 함께 올린다. 그래서 같은 원천에서 쿠킹 출력 의미가 바뀌면 키도 바뀐다(PF8b 배치 대조가 낡은 배치를 잡는다, 캐시 키 (AssetId, revision)에 다른 원형이 오지 않는다).
   - 도메인 표지가 있으므로 편집기 패키지를 Cooked 구성으로 해석한 원형의 키(W 그대로)와 쿠킹 원형의 키는 갈린다.
   - 편집기 원천과 코드 기본값이 같으면 같은 값이다. PF8b의 레벨 쿠커가 같은 함수로 같은 값을 얻는다. 쿠킹 결과 byte를 읽지 않는다.
7. 결과(`PrefabCookedArchetype`): 쿠킹 원형, Soft 쓰임(인코딩 결과 `softUses`), 뺀 노드 수다.
   - 쿠킹 원형은 Cooked 본문 byte와 표, 남은 노드 정보·경로 번호, 경로 행, 남은 별칭(대상 정규 주소), 접두 별칭, 쿠킹 키를 담은 Cooked 구성 `PrefabArchetype`이다. 임시 Registry를 닫은 뒤 게임 해석과 같은 `FinishPrefabArchetype`(`aliasTargetsRequired` 참, `pathAliasRowsRequired` 거짓 — C5 5)으로 마무리한다. 그래서 쿠커가 쓰는 칸은 게임에서 다시 만든 원형(둘 다 참)의 판정을 지난다.
   - 쿠커는 이 원형에서 쿠킹 칸을 만든다(`MakePrefabCookedFields`).
8. 끝나면 임시 Registry를 닫는다. 닫기 실패는 오류다.

오류(진단):

- Stage·Commit 오류(그 진단)
- EditorOnly 검증 위반(C5 2)
- 남은 노드 0개는 오류가 아니다. 노드 0개 원형(16.29.12절 빈 본문 놓기와 같다)으로 쿠킹하고 Warning `Prefab {Prefab} has only editor-only nodes; it is cooked empty`를 남긴다. 편집기 도우미만 담은 중첩 prefab은 바깥 prefab의 Hard 의존이라 쿠킹 대상으로 끌려오므로 오류로 하면 명령이 실패한다(UE도 편집기 전용 컴포넌트만 있는 블루프린트를 쿠킹한다).
- `EncodePrefabNodes`의 오류
- 키 걷기의 오류
- 임시 Registry 닫기 오류
- 할당 실패

**C6 의존 다시 분류.**

- 쿠킹 본문의 Soft 쓰임을 쿠킹 색인으로 다시 분류한다(`ClassifyWorldBodyReferences`, prefab 규칙 `PrefabReferenceRules(asset)`). Hard는 `assetReferences`(쿠커가 연 의존 패키지 객체 — import), Soft는 `softReferences`다. EditorOnly 쓰임은 Cooked 인코딩에 없으므로 빠진다.
- 없는 대상은 쿠킹 경고 `MissingDependency`이고, Required 쓰임이면 오류다(레벨과 같다).
- 부분집합 규칙: 펼친 본문은 기준·중첩 prefab 본문의 값을 담으므로 직접 의존만으로는 부족하다. 대상의 편집기 Hard 닫힘 C(색인 항목의 Hard 의존을 따라 걸은 에셋, 대상 자신 포함)로 판정한다.
  - 쿠킹 Hard 대상 ⊆ C.
  - 쿠킹 Soft 대상 ⊆ C ∪ (C 구성원들의 Soft 의존). 중첩 본문의 Soft 값은 그 중첩 prefab의 Soft 의존이고, Hard만 걷는 C에는 없기 때문이다.
  - 걷는 수는 `MaxPrefabCookClosure` = 65536 이하이고, 넘으면 `CapacityExceeded`와 Error 로그다.
  - 어긋난 대상은 `MissingDependency`와 Error 로그다(다시 저장하라는 안내 — 레벨 LP4d와 같은 문구).
  - 색인 조회는 C7 걷기와 메모를 함께 쓴다.

**C7 Hard 예산.**

- 쿠킹 prefab의 Hard 닫힘(쿠킹 Hard 의존에서 색인 Hard 의존을 따라 걸은 에셋 수 — C의 부분집합)이 `PrefabCookHardDependencyBudget` = 1024를 넘으면 쿠킹 경고다(게시를 막지 않는다).
  - 경고 진단은 `CookDiagnostic{warning, code = PrefabDependencyBudget, detail = 닫힘 수}`이다.
  - Warning 로그는 `Prefab {Prefab} pulls {Count} assets through hard dependencies (budget {Budget}); the largest is {Dependency} with {DependencyCount}`다. 가장 큰 기여 직접 의존(그 의존의 닫힘 수)을 함께 적어 원인을 바로 보이게 한다.
  - 같은 큰 중첩을 쓰는 prefab마다 경고가 난다. 대상별 진단이라 그대로 둔다.
  - 근거: 4.3절 "prefab별 하드 의존 크기 예산은 쿡이 검사한다". prefab 하나를 spawn하면 그 닫힘 전체가 상주하므로, 큰 닫힘을 쿠킹 때 드러낸다.
- 예산은 이름 있는 상수다. 프로젝트 설정은 필요가 생길 때 더한다.
- 새 진단 코드 `PrefabDependencyBudget`을 `AssetDiagnosticCode`에 더한다.

**C8 cookKey.**

- 유도 키는 끝에 닫힘 prefab 본문 타입 가운데 Sparks 클래스의 코드 digest 목록을 쓴다(없으면 빈 목록). 그 클래스가 함수에서 쓰는 하드 에셋은 쿠킹 패키지의 Hard 의존이다. 저장이 값·override가 고른 클래스를 `PrefabAsset::classTypes`에 남겨 `Prefab.BodyType` 태그로 낸다(ScriptRuntime [54.4절](../ScriptRuntime/54-EI11.ko.md)).
- 기준·중첩은 편집기 Hard 의존이다(PrefabEditing 저장의 구성 쓰임). 쿠커의 Hard SCC 전파로 그들의 cookKey가 대상 cookKey에 들어간다. 그래서 기준·중첩의 원천 내용이 바뀌면 대상이 다시 쿠킹된다.
- 그러나 처리기 유도 키(`WriteDerivedKey`)는 Hard 전파가 끝난 뒤 대상 자신의 cookKey에만 섞인다(CookKeys — 참조자는 바뀌지 않는다). 중첩 prefab 본문 타입의 Cooked 기본값만 바뀌면 바깥 prefab은 전파로 다시 쿠킹되지 않는다.
- 그래서 prefab 처리기의 `WriteDerivedKey`는 대상에서 색인을 걸어 구성 닫힘을 모은다.
  - 걷기는 Hard 의존 가운데 대표 타입이 PrefabAsset인 항목만 따라간다. 대상 자신을 포함한다.
  - 모은 prefab마다 `Prefab.BodyType` 태그 타입을 합집합으로 모은다(Guid 순, 중복 하나). 태그는 본문 타입과 추가 노드 타입(C5 6과 같은 범위)을 함께 담는다.
  - 타입마다 레벨 처리기와 같은 행을 쓴다: 스키마 버전, Cooked 클래스 기본값 지문, subobject 지문, EditorOnly 표지. 지문은 명령 동안 타입별로 기억한다.
  - 끝에 `PrefabCookFlattenVersion`을 쓴다.
  - 색인은 프로젝트 전체라 결정적이다. 걷는 수는 `MaxPrefabCookClosure` 이하이고, 넘으면 `CapacityExceeded`다(키를 쓰지 못하면 쿠킹이 그 오류로 실패한다).
- PF8b에서 레벨 처리기의 `WriteDerivedKey`도 배치 prefab(레벨의 Hard 의존 가운데 PrefabAsset)에서 같은 걷기로 모은 본문 타입을 더한다. 레벨에 쓰는 `baseRevision`(C5 6)이 그 입력으로 정해지므로, 입력이 바뀌면 레벨도 다시 쿠킹되어야 대조가 맞는다.
- 걷기·지문 행 쓰기는 레벨과 prefab이 함께 쓰는 helper로 둔다(WorldBodyEditor — 지문 기억 포함).
- 결과로 기준·중첩 prefab도 쿠킹 대상이 된다(쿠커가 Hard 의존을 대상으로 끌어온다). 게임은 이들을 열지 않으므로 패키지 크기에 주의가 필요하다. UE도 부모 블루프린트를 함께 싣는다. NeverCook 기준·중첩은 지금 쿠커 규칙대로 오류다.

**C9 한계.**

- (PF8c3에서 풀림) 펼친 노드가 4096을 넘는 원형은 부분 그래프 목록으로 쿠킹한다(30장 16.38.1절 E6·E7). 합 한도는 `MaxPrefabInstanceNodes`다.
- 쿠킹 레벨 배치 기록의 `baseRevision` 대조, 배치 payload Soft 의존, 배치 고아 거부는 PF8b다.(16.37.3절)

#### 16.37.3 PF8b 결정(개정 142 — 레벨 쿠킹 연결)

PF8b는 레벨 쿠킹이 배치 기록을 쿠킹 prefab에 맞춘다. 레벨 쿠커는 배치 원소 타입을 모르므로(World가 모르는 원소 — 14.7절) 원소 타입별 배치 쿠커를 둔다. prefab 배치 쿠커는 PrefabEditor에 있다.

**B1 배치 쿠커.**

- LevelAssetsEditor 새 공개 헤더 `LevelPlacementCook.h`에 추상 클래스 `LevelPlacementCooker`를 둔다. 함수는 둘이다.
  - `WritePlacementKey(NuggetKeyWriter&, const AssetIndexEntry& level, const AssetIndex&) const → Result<void>`: 레벨 cookKey 유도 입력을 쓴다(색인만 본다 — B5).
  - `CookPlacement(CookContext& context, InstancedStruct<>& element) const → Result<void>`: Strip한 임시 Registry Level의 배치 원소 하나를 쿠킹 값으로 고친다(B3). context는 레벨 쿠킹 문맥이다. 실패하면 진단은 `context.failure`다.
- `LevelCookProcessor::AddPlacementCooker(TypeId elementType, const LevelPlacementCooker& cooker) → Result<void>`. 쿠커는 처리기보다 오래 산다. 오류: 0 타입·같은 타입 두 번 `InvalidArgument`·`AlreadyExists`, 할당 실패.
- PrefabEditor `PrefabCookProcessor`가 `LevelPlacementCooker`도 구현한다. 원형 캐시·지문 행·평탄화 판을 함께 쓰기 위해서다. 등록은 `RegisterPrefabPlacementCooker(LevelCookProcessor&, PrefabCookProcessor&)`(PrefabEditor)이고 제품 `RegisterProductCookProcessors`가 부른다.
- 쿠커가 없는 원소 타입은 그대로 쓴다. 타입마다 Warning 한 줄을 남긴다(`... they are copied as saved and a cooked game may not spawn them` — prefab 배치는 B4 대조로 게임에서 펼쳐지지 않는다).
- 재인코드는 임시 Registry 접근 scope 안에서 dispatch를 부른다. dispatch는 쿠커마다 편집기 Registry 문맥(`context.access`) scope를 열고 부른다(쿠커는 편집기 Registry를 쓴다 — 바깥 scope가 남으면 `WrongContext`다).

**B2 레벨 쿠킹 흐름.** `RecodeLevelBodyCooked`(LevelRecode)의 Strip 뒤·인코딩 전에 배치 기록을 고친다.

1. World 새 함수 `ExchangeUnadoptedLevelPlacements(registry, access, level, Array<InstancedStruct<>>& placements)`(`LevelStrip.h`)로 임시 Level의 배치 기록을 꺼낸다. 맞바꾸기라 할당하지 않는다. 편입한 Level은 `InvalidArgument`다(편입 Level은 `World::SetLevelPlacements`가 맡는다).
2. 원소 순서대로 그 타입의 쿠커 `CookPlacement`를 부른다. 첫 실패에서 멈춘다.
3. 다시 맞바꿔 넣고 Cooked 구성으로 인코딩한다.
4. 고친 원소의 payload 안 Soft 값을 배치 Soft 값 hook(16.36.3절 N3)으로 모은다. 모으기 실패는 이제 쿠킹 오류다(흔적용이 아니다). 레벨 쿠킹이 그 쓰임을 `softUses`에 합치고(`MergeWorldBodySoftUses` — 저장 N4와 같은 규칙, EditorOnly 나누기도 N2a로 같다) 본문 쓰임과 함께 분류한다. 저장이 같은 값을 의존 표에 넣었으므로 부분집합 판정을 지난다. N6 Warning과 `LevelRecodeReport::placementSoftValues`는 없앤다.

Tryout 복제(같은 함수)는 배치 고치기 입력 없이 부른다. 꺼내기·쿠커 단계를 건너뛰고 쿠커 없음 Warning도 내지 않는다(Editor 구성 PrefabWorld가 배치를 펼친다).

**B3 prefab 배치 쿠킹.** `PrefabCookProcessor::CookPlacement`가 `PrefabPlacement` 원소마다 한다.

1. `prefab`이 비었으면 쿠킹 오류 `InvalidArgument`와 Error 로그다(로드 검증과 같은 계약 위반).
2. prefab이 쿠킹 색인에 없으면 그대로 둔다. 의존 분류가 이미 Warning(`MissingDependency`)을 낸다(2.4절 — 배치 prefab은 Required가 아니다). 게임은 그 배치를 펼치지 못한다(지금과 같다).
3. 쿠킹 원천을 얻는다(prefab마다 기억 — 아래 "기억"). 편집기 원형 E(C4 2 — 레벨 쿠킹 문맥의 쿠커 공급), 쿠킹 키 K(C5 6), 쿠킹 원형 C(C5)다. E의 고아·타입 진단은 쿠킹 오류다(C4 3과 같다 — related = 그 prefab).
4. `baseRevision`을 K로 바꾼다.
5. `overrides`가 비었으면 끝이다.
6. ~~NestedInstance 추가 노드가 있으면 PF8b1에서는 쿠킹 오류다.~~ PF8b2(B9)가 이 거부를 지웠다. NestedInstance 추가 노드가 있으면 B9 2의 층 원형으로 7–10을 한다.
7. 편집기 검사: E 위에 집합 S를 Editor 구성으로 펼친다(`ExpandPrefabOverrideSet` — B6).
   - 그 원형의 `ResolveIssues()`는 진단마다 Warning 로그로 남긴다. 거부는 9의 Cooked 검사가 정한다(게임이 받는 경고성 진단 — `PrefabReferenceToRemovedNode`·이름 겹침 고치기 — 은 쿠킹을 막지 않는다, B8).
   - 그다음 그 원형에 `CheckPrefabArchetypeEditorOnly`(C5 1–2만 — 임시 Registry에 올려 `ValidateEditorOnlyObjects`, B8)를 불러 EditorOnly 검증을 한다. 집합이 바꾼 부착·참조도 본다(EditorOnlyRoot·EditorOnlyAttachment·EditorOnlyStrongReference — 쿠킹 오류).
8. 빠진 노드 항목 빼기: 원형 주소 k(1..archetypeNodes)는 E에서 찾히고(`FindNode` — 별칭 포함) C에서 찾히지 않으면 빠진 주소다. EditorOnly 타입 추가 노드(Object)도 빠진 주소다. 추가 노드는 부모가 빠진 주소면 빠진다(부모 사슬로 — 끝날 때까지 되풀이). 쓰는 규칙은 다음과 같다.
   - 빠진 주소의 값·key 항목과 빠진 추가 노드를 뺀다. 원형 주소 행은 그대로 둔다(번호가 바뀌지 않는다 — 항목 없는 사라진 주소는 계획이 MissingNode로 두고 진단하지 않는다).
   - 남는 추가 노드의 주소 번호를 앞으로 당긴다. 값 payload·추가 record 안 참조 번호를 새 번호로 다시 쓰고, 빠진 주소를 가리키던 참조는 0(null)으로 쓴다(PrefabEditor `RenumberPrefabValueReferences`·`RenumberPrefabRecordReferences`). 스키마로 믿을 수 없는 자리에 바뀔 번호가 있으면 쿠킹 오류 `PrefabOverrideNeedsReview`다.
   - 빠진 주소의 `removed` 항목은 그대로 둔다(계획이 사라진 노드 삭제를 목적 달성으로 넘긴다).
   - 강한 참조로 빠진 노드를 가리키던 값은 7의 EditorOnly 검증이 이미 막았다. 그래서 null로 쓰는 참조는 weak뿐이다(C5 4와 같다). Cooked 적용은 사라진 주소 참조를 null과 경고 진단으로 받으므로(`PrefabReferenceToRemovedNode`), 0으로 쓰는 것은 spawn마다 나는 그 진단을 없앤다.
   - `typeVersions`는 남은 값·key 항목 대상 노드 타입의 행만 남긴다(원형 노드 타입은 E 본문 NodeTable, 추가 노드는 그 type).
   - 경로가 EditorOnly 필드를 지나는 값·key 항목(남는 노드의 것)도 뺀다(스키마에 없는 단계는 EditorOnly 필드 ID면 같다).
   - 남는 추가 노드 record에서 EditorOnly 필드를 뺀다(PrefabEditor `StripPrefabRecordEditorOnlyFields` — 최상위 필드와 Record 필드 struct 안을 되풀이해 걷는다. 컨테이너 원소 안은 걷지 않는다 — 게임 적용이 스키마로 걸러 읽는다). record를 못 읽으면 쿠킹 오류다.
   - EditorOnly 타입 추가 노드·EditorOnly 필드 항목은 게임 Cooked 계획도 진단 없이 걷어 낸다(13.6.4절). 그래도 쿠커가 빼는 까닭은 그 payload·record 안 Soft 값이 쿠킹 레벨 의존이 되지 않게 하기 위해서다(레벨 본문의 Cooked 인코딩, prefab 쿠킹의 "EditorOnly 필드에만 있는 대상은 의존이 아니다"와 같은 규칙).
   - 편집기 원형에도 없는 원형 주소(고아)의 항목은 번호를 다시 쓰지 않고 그대로 둔다. 9의 쿠킹 검사가 고아로 판정한다(빠진 주소가 있든 없든 같은 진단).
   - 이 빼기는 쿠커만 한다. 쿠커 없이 쓴 배치는 B4 대조로 어차피 펼쳐지지 않는다. 쿠킹 prefab에 뺀 주소 표를 두고 게임 계획이 넘기는 대안은 주소 별칭·접두 별칭을 실행 중에 다시 정규화해야 해서 택하지 않는다(쿠커는 E·C의 `FindNode`로 정확히 가른다).
9. 쿠킹 검사: C 위에 고친 집합 S'를 Cooked 구성으로 펼친다(`ExpandPrefabOverrideSet`). 실패하면 쿠킹 오류다(그 진단 — Cooked 적용은 고아·검토 항목을 거부한다, 13.6.4절). 게임 spawn과 같은 적용 부품이라 여기서 지나면 게임도 지난다.
10. 원소 `overrides`를 S'로 바꾼다. 뺀 항목이 있으면 Debug 로그로 수를 남긴다.

쿠킹은 집합을 다시 올리지 않는다(`MigratePrefabOverrideSet`). 저장한 버전 그대로 쓰고 게임 spawn이 올린다. UE가 저장 property 값을 쿠킹 뒤에도 버전으로 읽는 것과 같다. 9의 검사는 올린 결과로 판정한다.

**기억.** 처리기는 쿠킹 원천을 (prefab, E의 `ResolvedRevision()`)마다 기억한다(K·C·E). E 키가 기준·중첩 내용과 Editor 지문을 모두 담고, 타입 레코드는 실행 중 바뀌지 않으므로 같은 E 키면 K·C도 같다. prefab 자신의 `Cook`도 같은 기억을 쓴다. 같은 명령에서 prefab 쿠킹과 그 prefab을 둔 레벨 쿠킹이 한 번만 평탄화한다. `SetTestLimits`·등록소 바뀜은 기억을 비운다.

**B4 게임 대조.** `ResolvePrefabPlacement`는 Cooked 구성 원형이면 `archetype->ResolvedRevision()`과 `placement.baseRevision`을 대조한다. 다르면 그 배치는 펼치지 않는다. `Unsupported`와 failure 진단 `PrefabCookedRevisionMismatch`(asset = 배치 prefab)이고 Error 로그(`... was cooked against another revision of the prefab; recook the level`)다. 레벨 로드는 실패한 배치로 센다(`FailedPlacements`). Editor 구성은 지금처럼 Warning 뒤 지금 원형으로 펼친다(14.7절). 14.8절의 "Cooked면 대조하지 않음"을 이것으로 바꾼다.

**B5 레벨 유도 키.**

- `LevelCookProcessor::WriteDerivedKey`는 지금 행 뒤에 쿠커 수(u32)와 쿠커마다(원소 TypeId 순) TypeId 16 byte와 그 쿠커의 `WritePlacementKey`를 쓴다.
- prefab 쿠커의 `WritePlacementKey`: 레벨의 색인 Hard 의존 중 대표 타입이 PrefabAsset인 것에서 시작해 Hard 의존을 따라 걸은 prefab들의 `Prefab.BodyType` 태그 타입 행(`WorldBodyCookKeyRows`), 해석하지 못한 태그 값 수(u32), 평탄화 판(u32)이다. prefab `WriteDerivedKey`와 같은 걷기·행이다(공용 함수로 나눈다). 배치한 prefab의 본문 타입 기본값만 바뀌어도 레벨이 다시 쿠킹된다(K가 바뀌므로 — Hard 전파는 유도 키를 옮기지 않는다).
- 배치 집합이 더한 Object 노드 타입도 키에 든다. 9의 판정이 그 타입 스키마에 기대기 때문이다(PF8a C8과 같은 까닭).
  - `LevelAsset`에 EditorOnly 필드 `placementTypes`(`Array<Guid>`, TypeId 순·중복 없음)를 더한다.
  - 레벨 저장(`LevelEditing`)이 배치 원소 타입 hook으로 채운다. 새 확장 `LevelPlacementTypesExtension`·`LevelPlacementTypesHook{collect}`·`RegisterLevelPlacementTypes`·`CollectLevelPlacementTypes`다(N3 Soft 값 hook과 같은 꼴 — hook 없는 원소 타입은 Warning).
  - PrefabEditor `RegisterPrefabPlacementTypes`가 `AppendPrefabAddedTypes(placement.overrides, {})`로 등록한다.
  - 레벨 태그 `Level.BodyType`은 `bodyTypes`에 더해 `placementTypes` 가운데 `bodyTypes`에 없는 것을 낸다.
- `LevelCookProcessorId` 판을 3으로 올린다(배치 기록 쿠킹·payload Soft 의존 — 출력 의미가 바뀐다).

**B6 `ExpandPrefabOverrideSet`(Prefab 공개 — `PrefabResolve.h`).** `(allocator, types, names, base, set, failure) → Result<SharedPtr<const PrefabArchetype>>`. base(평범한 펼친 원형 — 구성은 base의 것) 위에 set 전부를 적용한 원형 하나다. 가상 variant(뿌리 입력 = 기준 base·overrides set, 항목 = 가상 뿌리와 캐시 원형 base)를 `ResolvePrefabResolveInput`으로 펼친다. `MakePrefabLayeredArchetype`과 같은 꼴이다(가상 뿌리 id 도메인 `Rocks.Prefab.Expand.v1` — layeredBase는 두지 않는다). 결과는 base의 (Asset, `ResolvedRevision`)을 지니고 `VariantBase()`는 base 에셋이다(가상 variant의 기준). 캐시에 넣지 않는다. ~~set의 NestedInstance 추가 노드는 거부한다.~~ 개정 144: B9 5가 `nested` 인자(G 원형)를 더해 NestedInstance를 펼친다. 오류: base·names null·층 원형 base `InvalidArgument`와 Error 로그, NestedInstance `Unsupported`·`PrefabOverridePathInvalid`, `ResolvePrefabResolveInput`의 오류(Cooked 적용의 고아·검토 거부, 노드 수 `PrefabNodeLimit` 등 — 가상 뿌리 귀속은 base 에셋으로 돌린다), 할당 실패. 펼치기(`ResolvePrefabResolveInput`의 다시 인코딩)와 쿠킹 평탄화는 자기 임시 Registry 접근 scope를 연다. 그래서 다른 Registry scope 안(레벨 쿠킹 재인코드)에서 불러도 된다.

**B7 한계.**

- (PF8c에서 풀림) 배치 펼침은 합 한도 `MaxPrefabInstanceNodes`까지 부분 그래프로 나뉜다(30장 16.38절). 넘으면 7·9의 펼치기가 `PrefabNodeLimit`로 실패해 쿠킹 오류다.
- 배치 payload 안 `SoftEntityId`가 빠진 노드를 가리키면 그대로 둔다. 게임에서 그 Entity는 없으므로 찾기가 빈 결과다. UE도 쿠킹이 EditorOnly Actor를 가리키는 soft 참조를 고치지 않는다(같은 근사 — 주의로만 둔다).
- 레벨 펼친 노드 참조 행(14.8절)의 `editorOnly`는 저장 때 판정이다. 다시 저장하지 않은 채 클래스가 EditorOnly로 바뀌면 행 대상이 쿠킹 원형에 없고, 게임은 그 행을 null 행으로 센다(실패하지 않는다). 레벨을 다시 저장하면 풀린다(주의).
- `placementTypes`는 저장이 채운다. 이 판 전에 저장한 레벨은 다시 저장할 때까지 비어 있어 그동안 키가 덜 바뀐다(하위호환을 두지 않는다 — 주의).
- 배치 prefab 쿠킹이 실패하면 그 레벨 쿠킹도 실패한다(B3 3 — 같은 원인 진단이 prefab과 레벨에 하나씩, 레벨 쪽 related = 그 prefab).
- 쿠킹 원천 기억은 처리기 수명(제품 호스트는 명령 하나) 동안 쥔다.
- B3 8의 EditorOnly 필드 빼기는 추가 record의 최상위·Record 필드 struct와 값·key 항목 경로까지만 본다. 컨테이너 원소(배열·Map·Optional·InstancedStruct) 안 struct의 EditorOnly 멤버, 경로가 struct 값에서 끝나는 값 항목 payload 안 EditorOnly 멤버의 Soft 값은 쿠킹 레벨 의존으로 남는다(게임 적용은 스키마로 걸러 읽어 값은 쓰지 않는다 — 대상 에셋이 쿠킹 집합에 더 들어갈 뿐이다. 주의).

**B8 쿠킹 거부 코드(PF8a C4 3 바로잡음).** Prefab 공개 `IsPrefabCookedRejectedIssue(AssetDiagnosticCode)`(`PrefabOverrideIssue.h`)가 Cooked 적용이 거부하는 진단 코드(`PrefabOverrideOrphaned`·`PrefabOverrideTypeMismatch`·`PrefabOverrideNeedsReview`·`PrefabAddedNodeParentMissing`·`PrefabAliasCollision`)를 판정한다. Cooked 적용(OverrideApply)이 같은 함수를 쓴다.
- prefab 쿠킹(C4 3)은 `ResolveIssues()` 가운데 이 코드만 쿠킹 오류로 하고 나머지는 Warning 로그다(게임이 받는 경고성 진단으로 쿠킹을 막지 않는다).
- B3 7·9도 같은 기준이다.
- `CheckPrefabArchetypeEditorOnly(allocator, types, names, archetype, failure)`(Prefab 공개 — `PrefabCookFlatten.h`)는 C5 1–2만 한다. `CookPrefabArchetype`의 1–2단계와 같은 코드다(같은 진단).

**B9 PF8b2 — 레벨 배치의 추가 중첩(개정 144).** 레벨 배치 집합의 NestedInstance 추가 노드(편집기에서 레벨 인스턴스 안에 더한 중첩 인스턴스)를 저장·쿠킹·게임까지 잇는다. P6-D8(12장)의 "레벨 배치 집합은 추가 중첩을 담지 않는다"를 레벨 배치에서 해제한다. 실행 중 spawn(추적 아님)의 거부는 그대로다.

- **까닭.** 편집기는 추적 spawn·Tryout 복제에서 이미 층 원형을 받는다(PF6e3 — 받는 쪽). 만드는 쪽은 세션 인스턴스뿐이라 B9 1이 레벨 인스턴스로 넓힌다. 둘 다 없으면 레벨 인스턴스 안 중첩을 남길 길이 variant 만들기뿐이다. UE Level Instance는 인스턴스 안에 LI를 더하지 못한다(UE보다 넓다). 쿠킹은 펼친 결과를 레벨에 굽지 않고 층 원형 재료(기준·G prefab)를 게임이 다시 쌓는다. 배치 하나의 노드 수 한도와 공유 원형 캐시는 평범한 배치와 같다.

1. **만들기·저장.**
   - **레벨 인스턴스 편집.** PrefabEditor에 입력 `PrefabLevelInstanceEditInput { PrefabPlacementSync* sync; Span<PrefabEditSession* const> sessions; PrefabInstanceId instance; Array<PrefabOverrideIssue>* issues; PrefabInstanceEditState* before; PrefabInstanceId* current; }`와 `AddLevelInstanceAddedNested(const PrefabLevelInstanceEditInput&, Guid node, AssetId prefab, const Transform&, AssetDiagnostic*) → Result<PrefabInstanceId>`·`RemoveLevelInstanceAddedNested(input, Guid node, failure)`를 둔다. undo·redo는 이미 있는 레벨 되돌리기 `RespawnPrefabPlacementInstance(sync, sessions, current, before, …)`(16.20절 — 층 목록이 맞는 state를 받는다)다. 세션 함수(15.29.20절)와 몸통을 나눠 쓴다(공용 다시 spawn 부품 `PrefabInstanceRespawn` — 레벨 인스턴스는 PrefabRebase가 이미 쓴다). 개정 146: 처음 적은 꼴(`PrefabLevelPlacements&` + 세션 입력, 새 `RespawnLevelPrefabInstance`)은 세션 원소 판정(`sessions`)과 레벨 Capture 입력(sync fill)을 받을 자리가 없어, 다른 레벨 인스턴스 API(`RespawnPrefabPlacementInstance`·Make variant)와 같은 꼴로 바꿨다. 세션 함수와 다른 점은 다음뿐이다.
     - 대상은 세션 원소가 아니라 `sync.Placements()`의 추적 레벨 인스턴스다. `sessions` 원소(Variant()·Nested())면 `InvalidArgument`와 Error 로그다(세션 함수를 쓴다 — `FindLevelTarget`과 같은 판정). 로그·진단 주체는 인스턴스 prefab이다.
     - Capture 입력은 `sync.FillCaptureInput`(전파와 같은 입력 — 기본 guids 뒤 sync fill)이다. fill이 준 `addedRoots`는 전파처럼 함께 파괴·다음 기록의 추가 노드가 된다(보통 비어 레벨 행만 다시 잇는다). 세션 갱신 콜백(8)은 없다(새 id만 돌려준다).
     - 순환 검사(`CheckCycle` — 세션 asset 뿌리)와 패키지 집합은 없다. 레벨 인스턴스 안 G는 prefab 저장물에 들지 않으므로 순환이 생기지 않는다. G 자신의 사슬·깊이는 공급 해석과 `MakePrefabLayeredArchetype` 깊이 검사가 본다. G가 인스턴스 prefab 자신이어도 된다. 주의: 그 인스턴스로 Apply(17장 — 본문 층 NestedInstance는 P의 새 중첩 배치)를 하면 P가 P를 품으므로 Apply 끝 prefab 저장의 순환 검사가 `InvalidArgument`·`PrefabCycle`로 거부한다(조용히 깨지지 않는다 — 더할 때 막지 않는 것은 레벨 인스턴스 안에서는 순환이 아니어서다).
     - undo 기록은 세션과 같은 `PrefabInstanceEditState`(before·current)다. 레벨 dirty 표시는 호출자(Strata 편집 명령) 몫이다.
   - **저장.** 배치 sync의 `RejectAddedNested`(15.29.19절 M1, 16.23절 보관 원소 R2)를 없앤다. 저장 sync도 Tryout처럼 NestedInstance 추가 노드를 그대로 쓴다. 캡처는 `layerRevisions`를 비운다(편집기 저장은 비워 둔다 — B9 4).
   - **의존.** NestedInstance의 `prefab`은 `placement.prefab`과 같은 배치 원소 본문의 Soft 값이라 저장 의존 분류가 레벨 Hard 의존으로 넣는다(N4 payload 걷기가 아니다 — 그것은 values·keys·추가 record만 본다).
   - **복제.** 레벨 복제 다시 매기기(`PrefabPlacementRemap`)는 이미 집합의 NestedInstance를 층 접두 `[G]`로 걷는다(prefab 복제와 같은 걷기). 레벨 배치에도 그대로 쓴다.
2. **층 원형 구성.** `MakePrefabLayeredArchetype`이 Cooked 구성도 받는다. 기준과 층이 모두 같은 구성이어야 하고(평범한 원형), 그 구성으로 해석한다. 섞이면 계약 위반 `InvalidArgument`다.
3. **층 원형이 lease를 쥔다.** `MakePrefabLayeredArchetype`에 `Array<AssetLease>* leases`(null 가능 — 계약 검사를 지나면 옮겨 가고 배열은 빈다)를 더한다. `MakePlacementLayeredArchetype`은 `AssetLease* baseLease`를 더 받는다. 층 원형이 그 lease들을 원형 수명 동안 쥔다. 상주 공급의 기준 lease와 G lease가 여기 든다.
   - 자리: 뿌리 입력(`PrefabArchetypeInput`)에 lease 배열을 옮기고, `ResolvePrefabResolveInput`이 원형을 동결하기 전에 원형의 private 칸으로 옮긴다. 공개 접근은 수만이다(`HeldLeaseCount()` — 시험·진단). 원형이 lease를 쥐어도 상주 G를 다시 해석하거나 캐시에 넣지 않는다(층 원형은 캐시에 들지 않는다).
   - 수명 계약: `AssetLease`는 AssetManager를 날포인터로 쥔다. 그래서 lease를 쥔 층 원형은 **게임 형태 PrefabWorld(`Assets()` 있음)의 추적 항목만** 쥔다. World·PrefabSubsystem이 AssetManager보다 먼저 닫힌다(`SpawnPrefab` 장부 lease 사본과 같은 계약). 소멸은 어느 스레드에서도 된다.
   - 추적 항목이 층 원형을 쥐므로 lease는 인스턴스 수명을 따른다. 떼기·나누기는 원형 SharedPtr를 옮기므로 새 칸이 없다.
   - 편집기 쪽 거부는 남긴다. 편집기 형태 PrefabWorld에 lease 있는 공급이 오면 지금처럼 `Unsupported`다(15.29.19절 R3 — undo 기록·Rebase staged가 원형을 AssetManager 수명 밖으로 들고 다닐 수 있다). PrefabRebase 준비의 상주 lease 거부(16.23 S1)도 그대로다.
   - 게임 형태에서는 R3 거부(상주 lease 공급 + NestedInstance, lease 있는 G 공급)를 없앤다. `MakePlacementLayeredArchetype`은 기준 lease를 받아(옮김) G 공급 lease와 함께 넘긴다.
4. **게임 해석.** `ResolvePrefabPlacement`는 구성과 무관하게 NestedInstance가 있으면 층 원형을 만든다(Editor 구성만이던 조건을 지운다). Cooked 구성이면 B4 기준 대조 뒤 층 대조도 한다.
   - `PrefabPlacement`에 `layerRevisions`(`Array<ContentHash>`)를 더한다. NestedInstance 추가 노드 순서로 G의 쿠킹 키다. 편집기 저장은 비워 두고 레벨 쿠커가 채운다(B9 6).
   - Cooked 구성이면 수가 NestedInstance 수와 같고, i번째가 그 G 원형의 `ResolvedRevision()`이어야 한다. 아니면 그 배치는 펼치지 않는다. `Unsupported`·`PrefabCookedRevisionMismatch`(asset = 그 G prefab, 수가 다르면 배치 prefab)와 Error 로그(`... was cooked against another revision of its added nested prefab {Nested}; recook the level`)다.
   - Editor 구성은 이 칸을 보지 않는다(지금 원형으로 다시 쌓는다).
   - 까닭: B3 8의 빠진 노드 판정은 `[G, …]` 주소를 G의 쿠킹 원형으로 갈랐다. G만 다른 키로 다시 쿠킹되면 기준과 같은 어긋남이 생긴다.
5. **`ExpandPrefabOverrideSet`의 층.** 인자 `Span<const SharedPtr<const PrefabArchetype>> nested`를 더한다(B6을 바꾼다). NestedInstance 추가 노드 순서의 G 원형이다(base와 같은 구성의 평범한 원형, 에셋 = 그 노드 `prefab`).
   - 가상 variant 항목에 G 원형들을 캐시 원형으로 더하고 뿌리 overrides에 set 전부를 둔다. variant의 게임 펼침과 같은 길이다. `PrefabLayered_SpawnMatchesExpansion`이 층 원형 + S spawn과 같은 값임을 본다.
   - 수가 다르거나 G가 없거나 층 원형이거나 구성·에셋이 다르면 계약 위반 `InvalidArgument`다. NestedInstance가 없으면 nested는 비어야 한다.
   - 같은 에셋 G가 둘이면 같은 원형이어야 한다(`MakePrefabLayeredArchetype`과 같은 규칙).
6. **레벨 쿠커.** B3를 다음처럼 바꾼다.
   - 3: NestedInstance 추가 노드마다 그 G의 쿠킹 원천(E_G·K_G·C_G — 같은 기억)을 얻는다. G가 쿠킹 색인에 없으면 그 원소는 그대로 둔다(2와 같다). Warning 로그로 G를 적는다. `baseRevision`도 편집기 키로 남으므로 게임 진단은 B4 기준 불일치(asset = 배치 prefab)다. G는 쿠킹 Warning이 알린다.
   - 모든 노드가 EditorOnly인 G(PF8a — 노드 0개 쿠킹)는 노드 0개 층이다. C_L에 그 층 노드가 없으므로 `[G, …]` 주소 항목은 모두 빠지고 NestedInstance 추가 노드는 남는다. 게임은 그 층에 아무것도 만들지 않는다.
   - 7: `ExpandPrefabOverrideSet(E, S, [E_G…])`(Editor)로 편집기 검사를 한다.
   - 8: 빠진 노드 판정은 E·C 대신 층 원형 E_L = `MakePrefabLayeredArchetype(E, S, [E_G…])`(Editor)과 C_L = `MakePrefabLayeredArchetype(C, S, [C_G…])`(Cooked)의 `FindNode`로 한다. 그래서 `[G, …]` 주소(G 안 EditorOnly 노드)도 같은 규칙으로 빠진다. 노드 타입(EditorOnly 필드 경로 판정)도 E_L에서 읽는다. NestedInstance 추가 노드 자신은 빠지지 않는다(부모 0 — Object가 아니다).
   - 9: `ExpandPrefabOverrideSet(C, S', [C_G…])`(Cooked)로 쿠킹 검사를 한다. 게임은 층 원형 + spawn inline 층 적용이라 같은 부품이 아니다. 두 길이 같은 판정을 낸다는 것을 Editor·Cooked 두 구성의 같음 시험(16.37.5절)이 고정한다.
   - 10: `layerRevisions`를 [K_G…]로 쓴다. NestedInstance가 없으면 비운다(저장 값이 남아 있어도).
   - 층 원형 만들기 실패는 그 진단으로 쿠킹 오류다(related = 배치 prefab, G 공급 실패면 G).
   - 유도 키는 그대로다. G는 레벨의 Hard 의존이라 B5 닫힘 걷기가 G의 본문 타입 행을 덮는다.
7. **나누기.**
   - PF8b2a(Prefab 런타임): 2·3·4·5와 그 시험.
   - PF8b2b(PrefabEditor·LevelAssetsEditor): 1·6, 16.37.5절 PF8b2 시험, 다른 자리의 P6-D8 문구 표시 — 14장 57·59줄 표(복제 "해당 없음"·저장 거부)·186줄, 15장 16.23 R2(보관 원소), 17장 110줄(Apply "세션 인스턴스에서 왔을 때만"), `PrefabRebase.cpp`·`PrefabPlacementSync.cpp` 주석.

#### 16.37.4 PF8c 결정(요지 — 상세는 [30장](30-Pf8cPartialGraphs.ko.md) 16.38절, weak는 그래프 사이 참조 표 대신 graph weak import로 바뀜)

- 펼친 원형을 부분 그래프 목록으로 바꾼다. `PrefabArchetype::Graphs()`가 그래프마다 byte·노드 범위·표를 준다. `Body()`는 그래프 하나일 때만이다.
- 나누는 경계는 원래 원형 경계(층)다. 한 층이 4096을 넘을 수는 없다(저장 한도).
- 그래프 사이 강한 참조는 graph v2 외부 참조로 쓰고 같은 트랜잭션 import로 잇는다. weak는 그래프 사이 참조 표(referrer 노드·경로·대상 노드)로 두고 Commit 전 staged 쓰기로 채운다(D17).
- 쿠킹 형식은 `cookedGraphs`(그래프마다 byte bulk·노드 수)와 그래프 사이 참조 표다. 펼친 노드 수 한도는 `MaxPrefabInstanceNodes`다.

#### 16.37.5 시험

PF8a(PrefabEditor `PrefabCookTests.cpp`, World `WorldLevelPackageTests.cpp`). `PrefabCookedArchetype_*`도 PrefabEditor에 둔다. 쿠킹 패키지·편집기 패키지가 모두 있어야 패키지 종류 대조를 볼 수 있기 때문이다.

- `PrefabCook_FlattenedEqualsCookedConfigResolved`: 기준·중첩 있는 prefab을 쿠킹한다. 쿠킹 패키지를 게임 해석한 원형과, 같은 편집기 원천의 편집기 원형에 C5를 직접 부른 결과가 같은 byte·같은 경로 행·같은 별칭·같은 키다.
- `PrefabCook_IsDeterministic`: 같은 원천을 두 번 쿠킹하면 같은 byte·같은 키다.
- `PrefabCook_EditorOnlyStripped`: EditorOnly Actor·Component와 그 아래 노드가 쿠킹 원형에 없다.
  - 남은 노드의 weak 참조는 null이다.
  - EditorOnly 필드 값은 없다.
  - 남은 Actor `components`에 빈 자리가 없다.
- `PrefabCook_EditorOnlyViolationsFail`: 다음 셋이 각각 쿠킹 오류이고 진단 코드가 그 위반이다(EditorOnly 선언 subobject는 RMC3002가 막는다 — C5 2).
  - 강한 참조로 EditorOnly 노드를 가리킴(`EditorOnlyStrongReference`).
  - 비EditorOnly Actor의 root가 EditorOnly Component(`EditorOnlyRoot`).
  - 일반 Component가 EditorOnly Component에 붙음(`EditorOnlyAttachment`).
- `PrefabCook_OnlyEditorOnlyNodesCooksEmpty`: EditorOnly 노드만 있는 prefab은 노드 0개로 쿠킹되고 Warning이다. 그것을 중첩한 바깥 prefab도 쿠킹된다. 본문 없이 중첩만 담은 prefab도 경계로 본다.
- `PrefabCook_OrphanOverrideFails`: variant override가 기준에 없는 노드를 가리키면 쿠킹 오류다(진단 코드 `PrefabOverrideOrphaned`).
- `PrefabCook_HardDependencyBudget`: Hard 닫힘이 예산을 넘으면 경고 진단(detail = 닫힘 수)이고 게시된다. 예산 안이면 경고가 없다.
- `PrefabCook_DependenciesFromFlattenedBody`: 다음을 본다.
  - 중첩 prefab 본문의 강한 에셋 참조(plain 쓰임)는 쿠킹 prefab의 Hard 의존이다.
  - 중첩 prefab 본문의 LazyLoad 값은 쿠킹 prefab의 Soft 의존이다(Soft 부분집합 규칙 통과).
  - 쿠킹 패키지는 기준·중첩 prefab을 import하지 않는다(`PrefabCookedPath::prefab`은 참조가 아니다).
  - EditorOnly 필드에만 있는 대상은 의존이 아니다.
- `PrefabCook_StaleDependencyListFails`: 닫힘 밖 대상을 쓰는 본문(저장 의존 표가 낡음)은 `MissingDependency`다. 닫힘 걷기가 한도를 넘으면 `CapacityExceeded`다(한도를 시험용으로 낮추는 내부 인자).
- `PrefabCook_SpawnsInGameWorld`: 쿠킹한 variant·중첩 prefab을 Game World(Cooked)에서 spawn한다.
  - 펼친 Actor 수·값이 편집기 spawn과 같다(EditorOnly 노드 제외).
  - 옛 주소 override(노드 별칭·접두 별칭)가 쿠킹 원형에서도 같은 노드로 간다.
- `PrefabCook_SharedNestedResolvedOnce`: 같은 명령에서 같은 중첩을 쓰는 두 prefab을 쿠킹하면 중첩 원형을 한 번만 해석한다(처리기 캐시).
- `PrefabCook_DerivedKeyFollowsBodyTypes`: 같은 입력이면 같은 유도 키다. 중첩 prefab 본문에 새 타입이 들면 바깥 prefab 유도 키가 바뀌고, 자기 본문에 새 타입이 들어도 바뀐다.
- `PrefabCook_DerivedKeyFollowsAddedTypes`: 같은 기준·같은 닫힘이어도 variant override가 새 타입의 Actor를 더하면 variant 유도 키가 다르다(태그가 추가 노드 타입을 담는다). 쿠킹 본문 표에도 그 타입이 든다.
- `PrefabCook_DroppedAliasDropsPathAlias`: 노드 별칭 대상이 EditorOnly 노드이고 접두 별칭이 그 별칭 from 경로로만 이어지면, 쿠킹은 성공하고 쿠킹 원형에 두 별칭이 모두 없다. 게임 해석도 통과한다.
- `PrefabRevision_AddedTypesEnterKey`(Prefab `PrefabArchetypeTests.cpp`): `addedTypes`가 다르면 키가 다르고, 형식은 문서 그대로다(시험이 다시 센 값과 같다).
  - 클래스 레코드(기본값·EditorOnly 표지)는 실행 중 바꿀 수 없어 시험이 타입 지문을 직접 바꾸지 못한다. 그래서 유도 키 시험은 본문 타입 집합이 바뀌는 경우로 걷기·합집합을 보고, 지문 행의 각 자리(EditorOnly 표지 포함)가 키에 드는지는 지문 시험(`WorldTypeFingerprint.editorOnly`·레벨 유도 키 시험)이 본다.
- `PrefabCook_FlattenVersionChangesKeys`: `PrefabCookFlattenVersion`(시험용 내부 인자)만 바꾸면 `cookedRevision`과 유도 키가 바뀐다.
- `PrefabCookedArchetype_RejectsWrongKindAndShape`: 다음을 본다.
  - 쿠킹 패키지에 쿠킹 칸 없는 asset(편집기 asset)이면 `CorruptPackage`다. 쿠킹 asset에 구성 칸(편집기 별칭)이 있으면 모양 검증이 `CorruptPackage`다.
  - 편집기 패키지에 쿠킹 칸이 있으면 `CorruptPackage`다.
  - 쿠킹 입력을 Editor 구성으로 해석하면 `InvalidArgument`다.
  - 경로 행 모양 위반, 별칭 충돌(같은 from이 다른 노드로도 감), 대상 없는 별칭, 대상 경로 행 없는 접두 별칭, 별칭 정렬 위반은 `CorruptData`다.
- `PrefabCookedArchetype_KeyIsStoredRevision`: 쿠킹 입력의 키는 `cookedRevision`이다(다시 세지 않는다 — 저장 값을 바꾸면 새 캐시의 해석 키도 그 값이다). 쿠커가 센 값(`ComputePrefabCookedRevision`)과 같고, 편집기 패키지를 Cooked 구성으로 걸은 키와 다르다.
- `LevelPackage_EditorOnlyObjectsMatchLevelCheck`: `ValidateEditorOnlyObjects`가 Level 쿠킹 검증과 같은 위반(코드·객체·대상·필드)을 낸다. Outer 있는 root는 `InvalidArgument`이고 found는 그대로다. EditorOnly Actor 하나뿐이면 통과한다.
- 기존 시험 바꿈: `PrefabResolve_GameSourceCookedHolder`(C2 — 평탄화로 만든 쿠킹 holder), `PrefabRebase_CookedBatchRejectsUnapplied`(C2 — 일괄 spawn은 쿠킹 전용), 쿠킹 패키지를 손으로 쓰던 시험은 평탄화 결과로 만든다.

PF8b(PrefabEditor `PrefabLevelCookTests.cpp` — 배치 장면 `PrefabPlacementTestScene.h`로 레벨과 prefab을 함께 쿠킹한다, 게임 로드는 `PrefabSubsystemTests.cpp`):

- `PrefabSubsystem_*` 기존 시험: 손으로 쓴 쿠킹 prefab(`WriteCookedPrefab` — 키 표지)을 prefab 쿠킹 처리기 출력으로 바꾸고, 레벨 쿠킹에 prefab 배치 쿠커를 건다(B1). 배치 기록 키가 쿠킹 키와 같아야 게임이 펼친다.
- `PrefabSubsystem_CookedRevisionMismatchSkipsPlacement`: 레벨을 쿠킹한 뒤 prefab만 다른 키로 쿠킹하면(평탄화 판을 바꾼 처리기), 게임 로드에서 그 배치가 펼쳐지지 않고 실패 배치 1이다. 진단은 `Unsupported`·`PrefabCookedRevisionMismatch`이고 같은 키면 펼친다.
- `LevelCook_PlacementBaseRevisionIsCookedKey`: 쿠킹 레벨 배치의 `baseRevision`이 그 prefab의 `ComputePrefabCookedRevision` 값이다. 같은 처리기로 prefab을 먼저 쿠킹하면 레벨 쿠킹이 평탄화를 다시 하지 않는다(쿠킹 원천 기억 수가 1 그대로).
- `LevelCook_PlacementPayloadSoftValuesAreDependencies`: 배치 추가 노드 payload 안 Soft 값이 쿠킹 레벨의 Hard 의존에 들고 Warning이 없다(`PrefabSubsystem_LevelCookWarnsPlacementSoftValues`를 바꾼다). 빠진 노드 항목의 Soft 값이 들지 않는 것은 `LevelCook_EditorOnlyNodeOverridesDropped`가 본다.
- `LevelCook_PlacementOrphanOverrideFails`: 원형에 없는 노드를 가리키는 배치 항목은 쿠킹 오류(`PrefabOverrideOrphaned`)다. 집합이 일반 Component를 EditorOnly Component에 붙이면 `EditorOnlyAttachment`다.
- `LevelCook_EditorOnlyNodeOverridesDropped`: 원형에 EditorOnly Actor 뿌리와 EditorOnly Component를 두고, 다음이 있는 배치를 쿠킹한다.
  - EditorOnly Component의 값 항목(Soft 값 포함), EditorOnly Actor 뿌리에 더한 일반 Component(부모 사슬), EditorOnly Component를 weak로 가리키는 남는 추가 노드, EditorOnly Component에 붙인 EditorOnly 타입 추가 노드, 남는 노드의 EditorOnly 필드 값 항목(Soft 값).
  - 쿠킹은 성공한다. 쿠킹 집합에 남는 추가 노드는 일반 Component·probe·EditorOnly 필드가 있는 Component 셋이고(그 record에 EditorOnly 필드가 없다), 값 항목이 없으며, 원형 주소 행은 그대로다. 남은 추가 노드 번호는 당겨진다. 빠진 Soft 값은 쿠킹 레벨 의존이 아니다.
  - 게임 로드(`PrefabSubsystem_EditorOnlyNodeOverridesSpawn`)가 그 배치를 진단 없이 펼치고 weak 값은 null이며 EditorOnly 타입 추가 노드가 없다.
- ~~`LevelCook_PlacementNestedInstanceFails`~~: PF8b2가 아래 `LevelCook_PlacementNestedInstanceCooks`로 바꾼다.
- `LevelCook_PlacementWithoutCookerWarns`: 배치 쿠커를 걸지 않은 레벨 쿠킹은 Warning 한 줄과 함께 저장 기록 그대로 쓴다(prefab 원천을 준비하지 않는다). 쿠커를 걸면 경고가 없다. 저장 기록 그대로의 편집기 키는 게임 대조가 막는다(`PrefabSubsystem_CookedRevisionMismatchSkipsPlacement`와 같은 길).
- `LevelCook_PlacementWarningIssuesCook`: 배치 집합이 prefab에서 지운 노드를 weak로 가리키면(경고성 `PrefabReferenceToRemovedNode`) 쿠킹은 성공하고, 게임(`PrefabSubsystem_WarningIssuePlacementSpawns`)이 그 배치를 펼치며 weak 값은 null이다.
- `PrefabCook_WarningIssuesDoNotFail`(`PrefabCookTests.cpp`): variant 집합의 경고성 진단만 있는 prefab은 쿠킹된다(B8).
- `PrefabCook_BaseChangeRecooksDependents`: 다음을 본다.
  - 아무것도 바꾸지 않으면 prefab·배치 레벨 유도 키가 그대로다.
  - 배치 prefab 본문 타입이 바뀌면(타입 기본값 변경과 같은 유도 키 행 — 시험은 태그 집합을 바꿔 본다, PF8a와 같은 까닭) prefab과 배치 레벨 유도 키가 모두 바뀐다. 중첩 원천 변경이 바깥 prefab 키를 바꾸는 것은 `PrefabCook_DerivedKeyFollowsBodyTypes`가 본다.
  - 배치 집합이 새 타입 노드를 더하면(`placementTypes`) 레벨 유도 키만 바뀐다.
- `PrefabExpand_OverrideSetMatchesSpawn`(Prefab): `ExpandPrefabOverrideSet(E, S)` 원형이 E + S 추적 spawn과 같은 노드 값을 내고 `VariantBase()`가 E 에셋이다. 이름 pool 없음·층 원형 base는 `InvalidArgument`, NestedInstance는 `Unsupported`·`PrefabOverridePathInvalid`다. `PrefabExpand_OverrideSetCookedOrphanFails`: Cooked base에 고아 항목이면 실패(`PrefabOverrideOrphaned`, 귀속은 base 에셋)다.
- `LevelStrip_ExchangeUnadoptedPlacements`(World): 임시 Level 배치 기록을 맞바꾸고 다시 맞바꾸면 처음 그대로다. 편입한 Level은 `InvalidArgument`이고 기록도 배열도 그대로다.

PF8b2(B9):

- `PrefabLayered_CookedArchetype`(Prefab): Cooked 기준·층으로 만든 층 원형의 노드 수·경로 머리·`NodeEntity`가 Editor 층 원형과 같은 모양이다(EditorOnly 노드 제외). 기준·층 구성이 섞이면 `InvalidArgument`다.
- lease 보관(PF8b2b — 게임 장면이 쿠킹 레벨을 로드해야 해서 `PrefabSubsystem_NestedInstancePlacementSpawns`에 둔다): 펼친 층 인스턴스 추적 항목의 원형이 기준·G lease를 쥐고(`HeldLeaseCount` = 1 + G 수), 레벨을 내리면 인스턴스와 함께 반납된다. 편집기 형태 PrefabWorld의 lease 있는 공급은 `Unsupported` 그대로다(시험 장면 없음 — 15.29.19절 R3와 같다).
- `PrefabExpand_OverrideSetNestedMatchesLayeredSpawn`(Prefab): `ExpandPrefabOverrideSet(E, S, [G])` 원형을 집합 없이 spawn한 값이 `MakePrefabLayeredArchetype(E, S, [G])` + S 추적 spawn과 같다(노드 순서·값·Entity). Editor 구성과 Cooked 구성(C, S, [C_G] 대 Cooked 층 원형 + S) 둘 다 본다. nested 수 다름·층 원형 G·구성 다름은 `InvalidArgument`다.
- `PrefabEditing_LevelInstanceAddedNested`: 편입한 레벨의 추적 인스턴스에 G를 더하면 층 인스턴스로 다시 spawn되고(층 노드 Entity `Derive(I, Derive(G, X))`), 레벨 행(다른 Actor의 참조·부착)이 다시 이어진다. 빼면 처음 원형으로 돌아간다. before 상태로 `RespawnPrefabPlacementInstance`를 부르면 되돌아간다. 세션 원소 id는 `InvalidArgument`다.
- `PrefabEditing_LevelSaveKeepsNestedInstance`(`PrefabEditing_LevelSaveRejectsNestedInstance`를 바꾼다): NestedInstance가 있는 배치를 가진 레벨이 저장되고, 다시 열면 층 인스턴스(층 노드 Entity 같음)로 펼친다. G가 레벨 Hard 의존에 든다. 보관 원소도 같다.
- `PrefabPlacementRemap_NestedInstanceLayerEntities`: 레벨 복제가 NestedInstance 배치의 층 노드 `SoftEntityId`를 새 instanceGuid 기준으로 다시 매긴다.
- `LevelCook_PlacementNestedInstanceCooks`: NestedInstance 추가 노드가 있는 배치를 쿠킹한다.
  - `baseRevision` = K, `layerRevisions` = [K_G]다.
  - G 안 EditorOnly 노드의 값 항목(`[G, …]` 주소)은 빠지고 G 안 남는 노드의 값 항목은 남는다.
  - G가 쿠킹 색인에 없으면 원소가 그대로이고 Warning이다.
  - 모든 노드가 EditorOnly인 G면 `[G, …]` 항목이 모두 빠지고 NestedInstance 노드는 남는다. 게임 로드가 그 배치를 실패 없이 펼친다.
- `PrefabSubsystem_NestedInstancePlacementSpawns`: 쿠킹한 레벨을 게임에서 로드하면 층 인스턴스로 펼친다. 층 Actor Entity가 편집기 spawn과 같고, 값 항목이 적용되며, 실패 배치 0이다.
  - G만 다른 평탄화 판으로 다시 쿠킹하면 그 배치는 펼치지 않는다(`PrefabCookedRevisionMismatch`, asset = G).
  - 모든 노드가 EditorOnly인 G(노드 0개 쿠킹)면 실패 배치 0이고 층에는 Actor가 없다. 시험 게임 장면은 기준 밖 prefab(Holder·G) 여럿을 함께 쿠킹·로드한다.
- `PrefabEditing_LevelInstanceAddedNestedRejects`: sync null·prefab 0(`InvalidArgument`), 없는 노드 빼기(`NotFound`), 사라진 인스턴스(`StaleHandle`), 세션 원소(`InvalidArgument`)를 거부하고, G가 인스턴스 prefab 자신이면 받는다.
- `PrefabPlacement_KeptNestedSavedAsIs`(`PrefabPlacement_KeptNestedRejectedOnSave`를 바꾼다): 보관 원소의 NestedInstance 기록이 Save·Tryout 용도 모두 그대로 쓰인다.
- 펼침의 노드 0개 층(PF8b2b 구현 중 찾음): 모든 노드가 EditorOnly인 G의 Cooked 원형은 본문이 비어(그래프는 노드 0개를 담지 못한다) 펼침이 그 층을 Stage하지 않는다 — Stage·본문 마무리·참조 보고를 건너뛴다. `PrefabLayered_CookedArchetype`이 노드 0개 Cooked 층으로 층 원형(노드 1개)과 추적 spawn을 본다.

PF8c: 30장 16.38.3절(`PrefabCook_SplitsOver4096IntoPartialGraphs`·`PrefabSpawn_PartialGraphCrossReferences` — 강한·weak 모두 import).
