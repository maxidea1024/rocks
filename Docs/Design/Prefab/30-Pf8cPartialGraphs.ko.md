# prefab 설계 — PF8c 부분 그래프 분할

[목차](README.ko.md)

### 16.38 PF8c 상세(개정 147)

16.37.4절 요지(P6-D6 — 4096 노드를 넘는 펼침)를 구현 단위로 푼다. 지금은 펼친 원형이 본문 graph 하나라서, 노드 합이 `MaxPrefabNodes`(4096)를 넘으면 펼치기가 `CapacityExceeded`·`PrefabNodeLimit`로 실패한다(`PrefabExpander::CheckNodeLimit`, 걷기 어림 `PrefabResolve.cpp`). 그래서 편집기 열기·spawn·쿠킹·레벨 배치 쿠킹(16.37.3절 B3·B9)이 모두 같은 한도에 막힌다.

#### 16.38.1 결정

- **E1 원형은 그래프 목록이다.** `PrefabArchetype`의 본문 칸(`Body()`·`BodyTypes()`·`BodySubobjects()`·`Judged()`)을 `Graphs()`(`Span<const PrefabArchetypeGraph>`)로 바꾼다(하위호환 없음 — 옛 접근자는 지운다).
  - 원소는 `{ Array<uint8> body; uint32 firstNode; uint32 nodeCount; Array<WorldBodyType> types; Array<WorldBodySubobject> subobjects; Array<uint32> imports; Array<TypeId> importTypes; WorldBodyTableCheck judged; }`이다.
  - `importTypes`는 유도 칸이다(PF8c2 구현에서 더함). 원형 마무리(`FinishPrefabArchetype`)가 import마다 E5 1의 타입(`NodeType(imports[i])`, 선언 subobject 노드는 소유 타입 스키마의 그 subobject 타입, `PrefabGraphImportNone`은 빈 TypeId)을 채운다. 부품에 미리 채워 오면 계약 위반(`InvalidArgument`)이다. spawn·펼치기·쿠킹 평탄화가 그대로 `WorldBodyLoadOptions::importTypes`로 넘긴다(Stage마다 다시 풀지 않는다).
  - 그래프는 원형 노드 순서의 **이어진 구간**이다(그래프 g는 `[firstNode, firstNode + nodeCount)` — 앞 그래프 끝 = 다음 그래프 처음). 노드 0개 원형은 그래프가 없다. 평범한 원형(저장 본문)은 그래프 하나다.
  - `imports[slot − 1]`은 그 graph 외부 번호 slot이 가리키는 **원형 노드 번호**다. 가리킬 노드가 없으면 `PrefabGraphImportNone`(0xFFFFFFFF — 죽은 weak 대상, 아래 E4)이다. 그래프 하나면 늘 빈다.
  - 노드 단위 표(`NodeInfo()`·`NodePaths()`·`NodeEntity`·`NodeKey`·`NodeType`·`Roots()`)는 지금처럼 원형 전체 번호다. `NodeType`의 선언 subobject `owner`도 원형 번호다(그래프 지역 Outer + firstNode).
- **E2 나누기 규칙**(펼치기 — 원래 원형 경계, 16.37.4절).
  - 단위: 층(본문 층·묶음 주 층·추가 중첩 층 — 15.16·15.22절)마다 그 층 원형의 그래프 하나가 단위 하나다(층 원형이 이미 여러 그래프면 그 그래프마다). 묶음 추가 Object는 Outer가 있으면 그 Outer 노드의 단위에, Outer 없는 추가 Object(Actor)는 Actor마다 그 Actor와 Outer 자손이 묶음 마지막 층 뒤의 새 단위 하나다(Actor마다 하나 — 묶기 손실이 작다). 선언 subobject는 소유 노드를 따른다. graph v2 노드 Outer는 같은 graph의 앞 노드여야 하므로(NodeTable `outer` — 0 또는 자기보다 앞 번호) Outer 사슬은 한 단위 안에 있어야 한다.
  - 단위 크기는 묶기 전에 미리 센다(그 단위에 붙는 추가 Object와 그 선언 subobject 포함). `CollectBundleOutput`은 추가 노드를 모든 묶음 층 노드 뒤에 내므로, 노드 순서로 걸으며 세면 이미 닫은 앞 그래프에 추가 노드가 뒤늦게 붙어 4096을 넘을 수 있다. 그래서 단위마다 크기를 먼저 정하고 묶은 뒤 안정 분할로 놓는다.
  - 묶기: 단위를 층 순서로 걸으며 지금 그래프에 더해 `MaxPrefabNodes` 이하면 더하고, 넘으면 새 그래프를 연다. 단위 하나가 `MaxPrefabNodes`를 넘으면 `CapacityExceeded`·`PrefabNodeLimit`와 Error 로그(그 층의 prefab·노드 수)다.
  - 노드 순서: 그래프 하나면 지금 펼친 순서 그대로다(바이트·키 불변 — 4096 이하의 지금 원형은 아무것도 바뀌지 않는다). 둘 이상이면 그래프 순으로 놓고 그래프 안은 지금 순서를 지킨다(안정 분할 — Outer가 앞이라는 조건이 그대로 선다). 노드 번호를 쓰는 펼치기 칸(노드 정보·경로 번호·Entity·별칭 대상·진단 노드)은 같은 순열로 옮긴다.
  - 합 한도: 펼친 노드 합(추가 노드 포함)은 `MaxPrefabInstanceNodes`(65536) 이하다. 넘으면 지금 문구 그대로 `PrefabNodeLimit`다(한도 이름만 바뀐다). 걷기 어림(`PrefabResolve.cpp`)도 같은 한도다. 인스턴스 하나가 spawn 묶음 한도와 같은 값 이하이므로 묶음마다 인스턴스가 적어도 하나다(`PrefabLimits.h` 주석을 고친다).
  - 레벨 배치 Entity 다시 매기기 한도(`PrefabPlacementRemap.cpp` `MaxRemapEntities = MaxPrefabNodes * 2`, "펼침은 MaxPrefabNodes를 넘을 수 없다")를 `MaxPrefabInstanceNodes * 2`로 바꾼다. 두지 않으면 4096을 넘는 배치 복제가 strict 경로에서 `CapacityExceeded`, 그 밖에서 Warning과 옛 id 유지(복사 뒤 Entity 참조 어긋남)다.
  - 그래프 수 한도 `MaxPrefabGraphs` = 64(이름 있는 상수). 이웃한 두 그래프의 합은 `MaxPrefabNodes`를 넘으므로(탐욕 묶기) 그래프 n개면 ⌊n/2⌋ × 4097 ≤ 65536이라 31 이하다. 상수는 쿠킹 형식 읽기 검사용이다.
- **E3 그래프 사이 강한 참조는 graph import다**(D17 (a) 그대로). 다시 인코딩은 그래프마다 그 노드 집합을 `WorldBodyNodePolicy::Fixed`로 쓴다. 집합 밖 강한 참조는 Admit hook이 판정한다: 대상이 같은 원형의 다른 그래프 노드면 `Import`, 아니면 지금처럼 `Reject`.
- **E4 그래프 사이 weak 참조도 graph import다**(D17 개정). D17은 graph v2에 weak import가 없어 그래프 사이 참조 표 + 사후 경로 쓰기를 골랐다. 그 뒤 ST4c1b(Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.4절)가 `GraphWeakExternalPolicy::Import`를 더했다(형식 그대로 — 강한 import와 같은 slot 표). 그래서 weak도 import로 쓴다. 참조 표·경로 쓰기·Commit 뒤 쓰기가 없어 원자성과 코드가 단순하다. graph ApplyFields는 import 대상을 `transaction.AcquireType`으로 받아 같은 트랜잭션의 staged 객체를 받고, graph 안 weak 값은 지금도 staged 노드에 써진다. "staged weak 대상은 게시된 객체만"(펼치기 Commit 뒤 weak 행)은 RowWriter·`PathRestoreWeakReference` 경로(층 사이 행 — 15.24절)만의 제약이다.
  - 여러 그래프를 쓸 때만 `weakExternals = Import`다(그래프 하나는 지금과 같은 byte — 집합 밖 weak는 지금처럼 0).
  - Import 정책은 hook에 묻지 않는다. 그래서 죽은 대상이나 원형 밖 대상의 weak 값도 import가 된다. 인코딩 뒤 import 표를 만들 때 대상을 가른다(PF8c2 리뷰 반영).
    - 죽은 대상(`GraphExternal::type`이 빈 TypeId — 저장 때 회수됨): slot은 `PrefabGraphImportNone`이고 spawn이 null import(미해결 — null로 쓰인다)로 넘긴다. 그래프 하나일 때 죽은 weak 대상이 null로 써지는 것과 같은 결과다.
    - 살아 있는데 원형 밖인 대상: 그래프 하나일 때 `PrefabEncodeHooks`가 거부하는 것과 같게 `InvalidArgument`·`PrefabExternalReference`와 Error 로그다(조용히 null로 쓰지 않는다 — 4096 이하·초과가 같은 계약).
- **E5 spawn은 그래프를 한 트랜잭션에 함께 올린다**(Prefab 공용 부품 `PrefabGraphStage` — spawn·펼치기·쿠킹 평탄화가 같이 쓴다. 2026-12-18 공개 API `Prefab/PrefabGraphStage.h`로 옮겼다 — 번역 text-sync의 override 모으기가 펼친 원형을 임시 Registry에 올린다, Docs/Design/Localization/07-TranslationFiles/07.03-TextSync.ko.md "LZ5c3d2c 구현 규칙").
  1. 그래프마다 `BeginWorldBody`·`ValidateWorldBody`를 한다. 판정은 그 그래프의 `judged`, 삭제 표지는 원형 전체 표지를 그 구간으로 자른 것이다. import 타입(W4)은 slot마다 원형 `NodeType(imports[i])`의 타입이다(선언 subobject 노드면 소유 타입 스키마의 그 subobject 타입, `PrefabGraphImportNone`은 빈 TypeId — weak 전용 import라 강한 값이 쓰면 graph가 거부한다). 삭제 노드를 가리키는 import도 타입은 그대로 두고 3에서 handle만 null로 넘긴다.
  2. 모든 그래프에 `CreateWorldBodyObjects`를 한다. 그 handle을 원형 노드 순서로 이어 원형 handle 표를 만든다.
  3. 그래프마다 `ApplyWorldBodyFields(imports)`를 한다. import i는 원형 handle 표의 `imports[i]` 번째이고, 삭제 노드면 null(미해결 import — 그 값은 null)이다. 모든 그래프의 객체가 이미 있으므로 방향(앞·뒤 그래프)과 순환에 제약이 없다(OF 5.4 — 같은 트랜잭션 SCC).
  4. override 적용(`OverrideApply::ApplyStaged(transaction, 원형 handle 표)`)을 모든 그래프 적용 뒤 한 번 한다. load의 `afterApply`는 쓰지 않는다.
  5. 그래프마다 `CheckWorldBodyRequired`를 한다. 순서(필드 → override → Required)는 지금 `StageWorldBodyObjects` + `afterApply`와 같다.
  6. 그 뒤(행 쓰기·클러스터 가입·Commit)는 지금 그대로이고, Commit 뒤 그래프마다 `FinishWorldBodyCommit`을 한다.
  - 삭제 노드 참조 진단(13.6.2절)은 그래프 안 참조(`NodeSummary().removedReferences`)에, 삭제 노드를 가리키는 import 출현 수(`CountWorldBodyImportReferences` — 아래 W3)를 더한 값으로 낸다. 진단 노드는 referrer의 원형 번호다.
    - import의 삭제 표지는 모든 그래프를 Begin한 뒤 만든다. 대상 그래프 Stage의 `NodeSummary(지역 번호).removed`를 쓴다. graph는 표지 노드의 Outer 자손(선언 subobject 포함)도 지우므로 직접 표지만 보면 자손을 가리키는 import가 진단 없이 null이 된다. Outer는 늘 같은 그래프라 대상 그래프의 요약이 자손 삭제까지 담는다.
    - Begin이 중간에 실패하면 그 부품은 다시 쓸 수 없다. 뒤의 Begin·Stage·`RemovedReferences`는 `InvalidArgument`다(일부 그래프만으로 진행하지 않는다).
  - 그래프 하나인 원형도 같은 부품을 탄다(단계 순서가 같아 결과도 같다).
- **E6 쿠킹 형식**(PF8a C1 개정). 쿠킹 asset은 본문을 늘 그래프 목록으로 둔다(그래프 하나여도).
  - `body`(bulk)는 그래프 byte를 차례로 이은 것이다.
  - 새 칸 `cookedGraphs`(`Array<PrefabCookedGraph>`, MaxElements 64 = `MaxPrefabGraphs`)의 원소는 `{ uint32 byteCount; uint32 nodeCount; Array<WorldBodyType> types; Array<WorldBodySubobject> subobjects; Array<uint32> imports; }`이다.
  - `nodeInfo`·`cookedNodePaths`는 원형 전체 노드 순서이고, `objectCount`는 노드 합이다.
  - `bodyTypes`·`bodySubobjects`는 그래프 표의 합집합이다(유도 키·타입 닫힘·지문 행이 지금처럼 읽는다).
  - MaxElements 65536(`MaxPrefabInstanceNodes`): `nodeInfo`·`cookedNodePaths`·`cookedPaths`(경로 행은 펼친 중첩 배치마다 — 4096을 넘을 수 있다)·`cookedPathAliases`(층마다 올린 접두 별칭 — 층 수만큼 늘어 4096을 넘을 수 있다). `cookedAliases`는 이미 65536이다. 같은 값의 이름 있는 한도를 쓰고, MaxElements 대조 시험이 본다. 편집기 저장 본문의 노드 수 한도는 코드 검사 `MaxPrefabNodes` 그대로다. `PrefabAsset_NodeInfoMaxElementsMatchesLimit`는 새 값과 대조한다.
  - 편집기 asset은 `cookedGraphs`가 빈다(본문은 `body` 하나 — 지금 그대로). 모양 검사(`PrefabComposition.cpp`): `HasNoCookedFields`에 `cookedGraphs`를 넣고(편집기 asset에 남으면 거부), `ValidCookedShape`는 objectCount 0이면 `cookedGraphs`도 빈다를 본다. 반사 한도가 65536으로 커지므로 편집기 asset의 본문 노드 한도는 `ValidatePrefabComposition`이 코드로 본다(objectCount·nodeInfo 수 > `MaxPrefabNodes`면 `CapacityExceeded`·`PrefabNodeLimit` — 중첩 수 한도와 같은 진단).
  - 편집기 쿠커(`PrefabCook.cpp` — 지금 `bulk.Add(archetype.Body())`)는 그래프 byte를 차례로 이어 쓰고 `cookedGraphs`를 채운다.
  - 게임 해석 검사(손상은 `CorruptData`·`CorruptPackage`와 Error 로그):
    - 그래프 수 1..64(노드 0개면 0).
    - 각 nodeCount 1..`MaxPrefabNodes`, 각 byteCount 1..`MaxPrefabBodyBytes`. graph 한도(`MakePrefabGraphLimits` — 필드·원소 합)는 그래프마다 걸리므로 원형 전체 합은 그래프 수 배까지 된다.
    - byteCount 합 = body 크기, nodeCount 합 = objectCount = nodeInfo 수.
    - import는 objectCount 미만이거나 `PrefabGraphImportNone`, 자기 그래프를 가리키지 않음, 수는 그 graph 외부 참조 수와 같음.
    - 그래프마다 NodeTable이 그 nodeInfo 구간과 맞음(`ValidatePrefabNodeInfo`를 구간마다).
    - 그래프 표의 합집합 = `bodyTypes`·`bodySubobjects`.
    - 그래프 envelope·NodeTable을 읽지 못하면(한도 초과·표지 없음 포함) `CorruptData`·`PrefabNodeTableMismatch`다(할당 실패만 `OutOfMemory`). 목록이 없는데 노드가 있으면 Error 로그가 다시 쿠킹하라고 알린다(PF8c3 전 쿠킹 결과).
  - `PrefabCookFlattenVersion`을 올린다(2 — 쿠킹 키가 바뀐다). 프리팹 처리기 버전 Guid도 함께 올린다. 커밋된 쿠킹 결과(`Programs/Sandbox/TestContent`)에는 prefab이 없어 다시 쿠킹할 것이 없다(PF8c3 구현 때 확인).
  - 구현 세부(PF8c3):
    - 반사: `PrefabCookedGraph`는 `ROCKS_STRUCT`이고 `imports`는 MaxElements 65536이다(한 그래프가 가리키는 다른 그래프 노드 수 이하 — `MaxPrefabGraphImports`). `types`·`subobjects`는 `bodyTypes`·`bodySubobjects`처럼 한도 속성이 없다. 65536 칸 한도는 이름 있는 상수 `MaxPrefabCookedNodes`(= `MaxPrefabInstanceNodes`)·`MaxPrefabCookedPaths`·`MaxPrefabCookedPathAliases`로 두고 MaxElements 대조 시험이 본다.
    - import 수 대조는 W5 `ReadGraphExternalCount`로 한다(아래 E9). 해석이 Validate 없이 본다.
    - 그래프 표의 각 행은 그래프 안에서 이미 정렬·유일이다. 합집합을 만들 때 같은 키(TypeId, (owner, subobject))의 행 둘이 지문까지 같으면 하나로 두고, 지문이 다르면 쿠커는 `InvalidArgument`와 Error 로그다(한 원형 안 같은 타입의 기본값 지문은 하나다 — 다르면 인코딩 결함). 게임 해석은 합집합이 `bodyTypes`·`bodySubobjects`와 byte 단위로 같은지 본다(정렬 병합 후 대조).
    - 노드 타입이 그 그래프 표에 있는지는 `CheckWorldBodyTables`·graph Validate가 그래프 단위로 본다(spawn). 해석은 그래프마다 `CheckWorldBodyTables`로 `judged`를 만든다(지금 본문 하나에 하던 것과 같다).
- **E7 쿠킹 평탄화**(`CookPrefabArchetype`). 편집기 원형을 E5 부품으로 임시 Registry에 올리고, EditorOnly 노드를 빼고, 그래프마다 Cooked로 다시 인코딩한다. 나누기는 편집기 원형의 그래프 구간을 그대로 쓴다. 뺀 노드만큼 구간이 줄고, 비게 된 그래프는 없앤다. import는 남은 노드 번호로 다시 매긴다. 뺀 노드를 가리키던 강한 참조는 C5 검사가 이미 거부하고, weak는 `PrefabGraphImportNone`이 된다. 그래프 수가 줄기만 하므로 새로 나누지 않는다.
  - 구현 세부(PF8c3):
    - `EncodePrefabGraphs`에 `omitted`(쿠킹이 뺀 노드)와 `softUses` 출력(선택)을 더한다. 여러 그래프 인코딩의 weak Import 정책은 hook에 묻지 않으므로, import 표를 만들 때 대상이 `omitted.handles`에 있으면 `PrefabGraphImportNone`이다(살아 있는 대상이지만 게임에 없다 — 그래프 하나일 때 hook이 null로 쓰는 것과 같은 결과). 그래프 하나면 지금처럼 hook이 null로 쓴다.
    - 그래프마다 나온 Soft 쓰임은 WorldBody 공개 함수 `MergeWorldBodySoftUses(added, uses)`로 합친다(같은 값은 plain·lazy·editorOnly·required를 OR — 정렬·유일 유지). override payload의 쓰임(16.36.3절 N2a)도 이 함수로 합친다.
    - 남은 구간 시작은 편집기 그래프마다 남은 첫 노드의 새 번호다. 남은 노드가 없는 그래프는 시작을 두지 않는다.
    - 그래프마다 `CheckWorldBodyTables`(Cooked)로 `judged`를 채우고 `AppendPrefabGraphNodeTable`로 표를 잇는다.
- **E8 노드 표 읽기 공용 함수.** 원형 본문 NodeTable을 읽던 곳(override 수집·번호 다시 매기기·제자리 갱신·되돌리기 계획·쿠킹 평탄화·`SamePrefabArchetypeShape`)은 Prefab 공개 함수 `ReadPrefabArchetypeNodes(allocator, archetype, Array<GraphNodeTableEntry>& out)`를 쓴다.
  - 그래프마다 `ReadGraphNodeTable`을 부르고, `outer`를 원형 번호로 옮긴다(지역 outer + firstNode, 0은 그대로 — 원형 번호 + 1 표기). record는 원형 그래프 byte를 가리킨다(원형 수명).
  - 그래프 본문의 NodeTable 노드 수가 그 그래프 `nodeCount`와 다르면 `CorruptData`와 Error 로그다. 대조는 `AppendPrefabGraphNodeTable`이 한다. 펼치기·쿠킹 평탄화·PF8c3 쿠킹 읽기는 이 함수로 표를 만든 뒤 `FinishPrefabArchetype`에 넘기므로 Finish 앞에서 걸린다(Stage가 Create 결과를 이어 붙여 원형 번호로 쓰므로, 어긋나면 handle이 조용히 밀린다).
  - record 안의 참조 번호는 그래프 지역 번호다. 같은 그래프 참조는 지역 번호 + 1이고, 다른 그래프 참조는 graph 외부 token(`GraphExternalReferenceBit | slot`)이다. 그래서 record의 참조를 원형 번호로 읽는 곳(override 수집의 원형 값 비교·`ArchetypeReference`, 되돌리기 계획의 원형 값 해석, 제자리 갱신의 전·후 record)은 두 번째 공개 함수 `ReadPrefabArchetypeRecords(allocator, types, archetype, Array<GraphNodeTableEntry>& out, Array<uint8>& storage)`를 쓴다(PF8c2 리뷰 반영).
    - `ReadPrefabArchetypeNodes`와 같은 표를 만든다. 그래프가 둘 이상이면 record를 storage에 복사하고 `RewriteRecordReferences`로 번호를 원형 번호 + 1로 바꾼 사본을 가리키게 한다. 바꾸는 규칙은 셋이다. 지역 k(1..nodeCount)는 firstNode + k가 된다. 외부 slot은 `imports[slot − 1] + 1`이 되고, `PrefabGraphImportNone`이면 0(null)이 된다. 그 밖의 번호(지역 범위 밖·slot 범위 밖)는 `CorruptData`다.
    - 그래프 하나면 storage는 비고 record는 원형 byte다(지역 번호가 곧 원형 번호이고 import가 없다 — byte·비용 그대로).
    - 번호 표가 항등이 아닌 그래프(firstNode ≠ 0이거나 import가 있음)의 record에서 스키마로 걷지 못한 자리(`unknownMembers` — 수동 codec 참조 필드·옛 스키마 멤버)가 나오면 `InvalidArgument`와 Error 로그다. 그 자리의 번호를 옮길 수 없어 조용히 틀린 대상을 읽게 되기 때문이다. 원형은 지금 스키마로 막 인코딩한 것이라 옛 스키마 멤버는 나오지 않는다. 노드 하나의 거부로 그 원형 전체의 수집·되돌리기·제자리 갱신이 실패한다(조용히 틀린 대상을 읽는 것보다 낫다 — 수동 codec 참조 필드를 가진 타입이 4096 넘는 prefab에 들면 그 타입을 스키마 걷기가 가능하게 고친다).
    - `versionMismatches`·`changedInMismatched`는 보지 않는다. 펼친 원형은 지금 스키마로 다시 인코딩한 것이라 0이다. 타입 hot reload 뒤 캐시에 남은 원형이면 0이 아닐 수 있지만, 그래프 하나일 때 원형 record를 지금 스키마로 읽는 것과 같은 한계다(UE도 reload 뒤 원형을 다시 만든다).
    - storage는 out이 쓰는 동안 살아 있어야 한다(옮기지 않는다).
    - 노드 타입·Outer만 쓰는 곳(번호 다시 매기기·쿠킹 평탄화·`SamePrefabArchetypeShape`)은 `ReadPrefabArchetypeNodes` 그대로다.
    - 외부 token 비트는 ObjectSerialization 공개 상수 `GraphExternalReferenceBit`(`ObjectGraph.h`)로 낸다. graph 내부 `ExternalReferenceBit`은 그 상수를 쓴다.
  - `SamePrefabArchetypeShape`는 그래프 구간·import 표가 같은지도 본다(다르면 다른 모양 — 제자리 갱신을 하지 않는다).
  - 주석·사용 예도 고친다: `PrefabBodyEncodeResult`("외부 참조 0" — 여러 그래프면 import가 있다), `PrefabCookFlatten.h`, `PrefabArchetype.h`의 spawn 예, `PrefabSpawn.h`의 `ObjectHandle nodes[MaxPrefabNodes]` 예(원형 노드는 65536까지), `AssetDiagnostic.h` `PrefabNodeLimit` 설명.
- **E9 W 선행(WorldBody·ObjectSerialization).**
  - W1 단계 나누기: `CreateWorldBodyObjects(stage, transaction) → Result<Span<const ObjectHandle>>`, `ApplyWorldBodyFields(stage, transaction, Span<const ObjectHandle> imports)`(options.afterApply가 있으면 그 뒤에 부른다), `CheckWorldBodyRequired(stage, transaction)`. 순서를 어기거나 두 번 부르면 `InvalidArgument`이고 transaction을 고정한다. 한 단계가 실패하면 그 뒤의 단계와 `FinishWorldBodyCommit`도 `InvalidArgument`다(afterApply 실패 뒤 Required가 지나 Finish 조건이 서지 않게). `StageWorldBodyObjects`는 셋을 imports 없이 차례로 부른 것과 같다.
  - W2 인코딩 외부: `WorldBodyEncodeOptions::weakExternals`(`GraphWeakExternalPolicy`, 기본 Default)와 `WorldBodyEncodeResult::externals`(slot 순 `GraphExternal` — graph 저장 결과 `Externals()`의 사본, target·type·required·weakOnly. 인코딩이 그 type을 `DescribeWorldBody`의 importTypes로 넘기고, 해석도 그 type을 `importTypes`로 준다. 회수된 weak 대상은 빈 TypeId·weakOnly다). Include 정책과 Import를 함께 주면 graph가 `InvalidArgument`다(그대로 넘긴다).
  - W4 import 타입: `WorldBodyLoadOptions::importTypes`(`Span<const TypeId>` — Stage가 사는 동안 유효)를 더하고 `ValidateWorldBody`가 graph 입력 `importTypes`로 넘긴다. 지금은 넘기지 않아 import 있는 graph가 Validate에서 실패한다(외부 수와 길이 다름). 길이가 다르면 graph Validate의 `InvalidArgument`를 지금 규칙대로 본문 손상 `CorruptData`·`CorruptPackage`로 바꾼다(import 표와 본문이 어긋난 것은 쿠킹 데이터 손상이다 — graph header 외부 수를 따로 읽는 공개 함수가 없다). 본문 타입 표 검사(표의 모든 행이 노드에 쓰여야 함)는 import 타입을 표에 넣지 않는다 — import 대상 타입은 그 노드가 속한 그래프 표가 판정한다.
  - W3 import 참조 수: `ObjectGraphStage::CountImportReferences(node, Span<const uint8> importMask) → Result<uint32>`. 그 노드 값 가운데 외부 번호 i의 `importMask[i − 1]`가 0이 아닌 참조 값(배열 원소마다, weak 포함)을 센다. mask 길이는 외부 참조 수와 같아야 한다. Validate 전·범위 밖·길이 다름은 `InvalidArgument`다. WorldBody `CountWorldBodyImportReferences(stage, node, mask)`가 그대로 넘긴다.
  - W5 외부 수 읽기(PF8c3): ObjectSerialization 공개 함수 `ReadGraphExternalCount(allocator, bytes, limits) → Result<uint32>`. `ReadGraphNodeTable`과 같은 envelope 검사(header·한도)를 하고 header의 외부 참조 수를 낸다. 손상은 envelope 읽기의 오류 그대로다. 프리팹 쿠킹 해석이 import 수 대조에 쓴다(W4의 "공개 함수가 없다"는 이 함수로 풀린다 — spawn의 Validate 길이 검사는 그대로 둔다).
- **E10 바뀌지 않는 것.**
  - 저장 prefab 본문(편집기 저장·세션 저장)은 그래프 하나·4096 이하 그대로다. 세션이 4096을 넘는 펼침을 열 수는 있다. 그 세션 본문을 더 키워 저장하면 지금처럼 `PrefabNodeLimit`다.
  - 레벨 배치·추적 항목·수집·전파는 원형 노드 번호로 일한다. 원형 record의 참조는 E8 `ReadPrefabArchetypeRecords`가 원형 번호로 옮긴 사본으로 읽으므로 그래프 경계를 모른다(읽기 함수만 바뀐다).
  - 층 원형(`MakePrefabLayeredArchetype`)도 펼치기라 같은 규칙으로 나뉜다.
- **UE 대응.** UE는 Level Instance·Packed Level Actor가 레벨 단위로 나뉘고, 한 Actor 그래프의 노드 수 한도를 두지 않는다. Rocks의 4096은 graph 한 개의 저장 한도이고 그래프 목록은 그 위의 펼침 단위다. 그래서 UE보다 좁지 않다(합 65536).

#### 16.38.2 나누기

- **PF8c1 W 선행**(ObjectSerialization·WorldBody): E9 W1–W4와 그 시험.
- **PF8c2 원형 그래프 목록**(Prefab·PrefabEditor):
  - E1·E2·E3·E4·E5·E8·E10.
  - 펼치기가 그래프마다 인코딩한다(`EncodePrefabNodes`에 노드 부분집합 + 같은 원형 다른 그래프 노드의 handle → 번호 표).
  - 프리팹 graph 한도(`MakePrefabGraphLimits`)의 외부 참조 수 0을 `MaxPrefabGraphImports`(= `MaxPrefabInstanceNodes` — 한 그래프가 가리키는 다른 그래프 노드 수 이하)로 올린다. 저장 prefab 본문은 외부 참조가 없어 import 타입 없이 Validate하므로, 외부가 섞이면 지금처럼 손상(`CorruptData`)이다.
  - 해석 입력(`PrefabArchetypeInput`)은 편집기 저장 본문 하나 그대로다(쿠킹 입력은 PF8c3).
  - PF8c2와 PF8c3 사이의 중간 상태: 쿠킹 평탄화(`CookPrefabArchetype`)는 편집기 원형의 모든 그래프를 E5 부품으로 올리지만, Cooked 다시 인코딩은 그래프 하나로 한다(남은 노드가 4096을 넘으면 `PrefabNodeLimit`). `MakePrefabCookedFields`·편집기 쿠커는 그래프가 둘 이상이면 `InvalidArgument`와 Error 로그다. 그래서 4096을 넘는 prefab의 쿠킹은 PF8c3까지 지금처럼 실패한다(조용히 자르지 않는다).
- **PF8c3 쿠킹 형식**(ObjectSerialization·WorldBody·Prefab·PrefabEditor): E9 W5, `MergeWorldBodySoftUses`, E6·E7(새 반사 항목은 stable ID 등록 — `cookedGraphs`는 `ids add --field`, `PrefabCookedGraph`는 `ids add --type`), `CopyPrefabArchetypeInput`·`ResolvePrefabArchetype` 쿠킹 그래프 목록, 16.37.3절 B3·B9의 한도 주의 지우기, TestContent 확인(prefab 없음 — 재쿠킹 대상 없음).

#### 16.38.3 시험

PF8c1:

- `ObjectGraph_CountImportReferences`(ObjectSerialization `WeakExternalImportGraphTests.cpp`): 강한·weak·배열 원소 import 출현을 mask대로 센다. 길이 다름·Validate 전·범위 밖은 `InvalidArgument`다.
- `WorldBody_SplitStageMatchesStage`: Create → Apply → Required가 `StageWorldBodyObjects`와 같은 객체·값이다. 순서 어김·두 번 부름은 `InvalidArgument`이고 transaction이 고정된다. Apply가 실패(imports 수 틀림·afterApply 실패)한 뒤의 Required·Finish는 `InvalidArgument`이고 Commit이 실패한다.
- `WorldBody_CrossGraphImports`: 두 본문을 Fixed + Admit(강한 Import) + weak Import로 인코딩한다. 한 트랜잭션에서 Create 둘 → Apply(서로의 handle) → Required → Commit 하면 양방향 강한·weak 참조가 서로의 새 객체를 가리킨다. Required 강한 import 자리에 null import를 주면 Required 거부다.
- `WorldBody_ImportTypesValidate`: import 있는 본문은 `importTypes`가 없거나 길이가 다르면 Validate `CorruptData`·`CorruptPackage`이고, 맞으면 지난다. 빈 TypeId import를 강한 값이 쓰면 graph 계약대로 `StaleHandle`이다.
- `WorldBody_EncodeExternalsInSlotOrder`: `externals`가 slot 순 target이고, Default 정책의 집합 밖 weak는 0이며 외부가 없다.
- `WorldBody_DeadWeakImport`: 인코딩 전에 회수된 weak 대상은 빈 TypeId·weakOnly 외부가 되고, 그 본문이 Describe와 Validate를 지나며, null import로 올리면 그 값이 null이다(E4 `PrefabGraphImportNone`이 기대는 경로). Include 정책과 weak Import를 함께 주면 `InvalidArgument`다.

PF8c2:

- `PrefabExpand_SplitsOver4096IntoGraphs`(Prefab): 3000 노드 prefab을 두 번 중첩한 prefab(바깥 본문 노드가 두 중첩 노드를 강한·weak 참조, 두 번째 중첩 노드가 첫 번째를 강한 참조 — 중첩 override 값)을 펼치면 그래프 셋 이상이다.
  - 각 그래프 ≤ 4096, 구간이 이어지고, 그래프 안 Outer가 앞이다.
  - spawn한 값·참조 대상이 노드 Entity로 대조해 맞다.
  - `NodeEntity`·`NodeKey`·`FindNode`가 그래프와 무관하게 같다.
- `PrefabExpand_SingleGraphUnchanged`: 4096 이하 펼침은 그래프 하나(firstNode 0, nodeCount = NodeCount())이고 import가 없다. 노드 순서가 펼친 순서 그대로다(기존 펼치기·쿠킹 결정성·키 시험이 바뀌지 않고 통과한다).
- `PrefabExpand_UnitOverLimitFails`: 한 층 Actor에 추가 Component를 더해 단위가 4096을 넘으면 `PrefabNodeLimit`다. 4096 노드 prefab 17개 중첩(합 69632)이면 Stage 전에 `PrefabNodeLimit`다(이 경우는 PF6 시험 `PrefabResolve_NodeLimitAfterExpansion`을 그 모양으로 바꿔 본다. 걷기 어림 시험 `PrefabChain_DiagonalReuseStillChecksDepthAndNodes`는 배가 사슬이 합 한도 전에 깊이 한도에 닿으므로 4배 사슬로 바꾼다).
- `PrefabSpawn_MultiGraphOverrides`: 여러 그래프 원형에 override를 준다.
  - 뒤 그래프 노드 값이 적용된다.
  - 앞 그래프 노드를 삭제하면, 뒤 그래프에서 그것을 가리키던 값이 null이고 삭제 참조 진단이 referrer 원형 번호로 난다.
  - 뒤 그래프 Actor에 추가 Component를 단다.
  - Required 강한 참조 대상 삭제는 지금처럼 거부한다.
- `PrefabSpawn_MultiGraphAtomic`: 뒤 그래프 Required 실패면 앞 그래프 객체도 공개되지 않는다(전부 Rollback).
- `PrefabEditing_MultiGraphCollectRoundTrip`(PrefabEditor): 4096을 넘는 인스턴스를 수집하면 빈 집합이다. 뒤 그래프 노드 값을 바꾸고 수집하면 항목 하나, 되돌리면 빈 집합이다. 제자리 갱신·전파가 원형 바뀜을 따라간다(`PrefabInPlace_MultiGraphFollowsArchetype` — 저장한 큰 prefab을 다시 저장해 전파하면 제자리 갱신이고 뒤 그래프 노드 handle이 그대로다).
- `PrefabArchetypeShape_GraphPartition`: 노드가 같아도 그래프 구간이 다르면 다른 모양이다.
- `PrefabArchetype_FinishRejectsBadGraphs`: 구간이 이어지지 않음·노드 0개 그래프·노드가 있는데 그래프 없음·구간 합 다름·빈 본문·importTypes를 미리 채움·import 범위 밖·자기 그래프가 `InvalidArgument`이고, 맞는 import는 importTypes(노드 타입, None은 빈 TypeId)를 채운다. `AppendPrefabGraphNodeTable`은 본문 노드 수와 `nodeCount`가 다르면 `CorruptData`다.

PF8c2 리뷰 반영(위 E4·E5·E8 보강):

- `PrefabSpawn_MultiGraphOverrides` 보강: variant B에 [N2] link.weak → [N1] needy Component(선언 subobject)를 더한다. [N1] needy Actor만 지우면, 뒤 그래프의 그 weak 값이 null이고 삭제 참조 진단이 [N2] link로 난다(Outer 자손 삭제 — 직접 표지가 아닌 import).
- `PrefabArchetype_ReadRecordsUsesArchetypeNumbers`(Prefab): 큰 장면 variant의 `ReadPrefabArchetypeRecords` record에서 참조 자리(`VisitRecordReferenceSlots`)가 원형 번호 + 1이다. 본문 link → [N1] beta·[N2] beta, [N2] link → [N1] gamma·[N1] needy Component, [N2] needy → [N1] beta, [N1] needy → [N1] link(지역 참조 — firstNode ≠ 0)를 본다. 모든 번호가 1..NodeCount이고, 그래프 하나 원형은 storage가 비고 record가 원형 byte 그대로다.
- `PrefabBody_GraphWeakImports`(Prefab): 여러 그래프 인코딩(`EncodePrefabGraphs`)에서 저장 전에 회수된 weak 대상은 `PrefabGraphImportNone` import다. 살아 있는 원형 밖 weak 대상은 `InvalidArgument`·`PrefabExternalReference`다.
- `PrefabExpand_MultiGraphRemovedReferenceIssue`(Prefab): variant B 위의 variant가 [N1] gamma를 지우면, 펼친 원형의 해석 진단 `PrefabReferenceToRemovedNode`가 [N2] link 노드(NodeGuid·경로 [N2])로 난다. 원형이 여전히 여러 그래프이고, spawn한 [N2] link.strong이 null이다.
- `PrefabEditing_MultiGraphReferenceRoundTrip`(PrefabEditor): Inner의 link Actor가 같은 prefab Actor를 강한·weak 참조하고, 바깥 본문 link가 [N1]·[N2] 노드를 행으로 가리킨다.
  - 그대로 수집하면 빈 집합이다(뒤 그래프 지역 참조·그래프 사이 import 모두).
  - [N2] link.strong을 [N1] 대상으로 바꾸면 값 항목 하나다. 되돌리면 [N2] 대상 handle로 돌아오고 다시 빈 집합이다.
  - 본문 link.weak를 null로 바꿔 되돌리면 [N2] 대상 handle이다.
- `PrefabEditing_MultiGraphEventRoundTrip`(PrefabEditor): Inner의 publisher Component fired가 listener Component Add에 묶여 있다. 둘째 중첩(뒤 그래프)에서 발행하면 같은 중첩 listener만 받는다. 그대로 수집하면 빈 집합이고 진단이 없다(바인딩 대상 번호도 원형 번호로 옮긴다). 바인딩을 풀면 이벤트 차이 진단 `PrefabOverridePathInvalid`가 publisher 노드로 난다.
- `PrefabInPlace_MultiGraphFollowsArchetype` 보강: BigInner 첫 노드를 같은 prefab Actor를 강한 참조하는 link Actor로 둔다. 다시 저장할 때 그 대상을 다른 Actor로 바꾼다. 제자리 갱신한 뒤 뒤 그래프 link의 참조는 같은 중첩의 새 대상 handle이다(바뀐 원형 record 참조를 원형 번호로 푼다).

PF8c3:

시험 파일은 Prefab `PrefabPartialGraphCookTests.cpp`다(장면: 바깥 본문 link + SaveActor 1099개, 중첩 N1 = SaveActor 3000개, N2 = 같은 prefab 또는 EditorOnly Actor 3000개, 본문 link.strong → [N1] 첫 노드·link.weak → [N2] 첫 노드 행).

- `PrefabCook_SplitsOver4096IntoPartialGraphs`(16.37.5절의 이름): 쿠킹 원형 그래프 셋의 구간·import가 편집기 원형과 같다. 쿠킹 칸은 그래프 byte를 이은 본문(구간마다 byte 같음)·그래프 목록(byte 수·노드 수, 타입·subobject 표와 import의 행 내용이 그래프와 같음)·표 합집합(그래프 행이 모두 있고 남는 행이 없음)이다. 게임 해석(Cooked)이 같은 그래프(byte·구간·import·importTypes)를 만들고, 게임 spawn 값과 그래프 사이 강한·weak 참조가 같은 인스턴스의 새 객체다.
- `PrefabCook_EditorOnlyEmptiesGraph`: N2가 EditorOnly Actor뿐이면 쿠킹 그래프가 둘(뺀 노드 3000)이고, 본문 그래프 import는 N1 대상과 `PrefabGraphImportNone`이다.
- `PrefabSpawn_PartialGraphCrossReferences`(16.37.5절의 이름): 위 쿠킹 원형을 게임 해석해 spawn하면 그래프 사이 강한 참조는 새 N1 객체이고 EditorOnly 노드를 가리키던 weak는 null이다(그래프 사이 weak가 살아 있는 경우는 첫 시험이 본다).
- `PrefabCookedArchetype_RejectsBadGraphs`: 모두 `CorruptData`다. 목록 없음(노드 있음)·노드 합 어긋남은 `PrefabNodeTableMismatch`, 그래프 65·nodeCount 0·4097·byte 합 어긋남·import 범위 밖·자기 그래프·import 수가 외부 수와 다름·합집합 표 어긋남·그래프 표 지문 충돌·편집기 입력의 목록은 `CorruptPackage`다. 고치지 않은 입력은 지난다.
- `ObjectGraph_ReadExternalCount`(ObjectSerialization — W5): 외부 둘인 graph는 2, 없으면 0, 잘린 byte `CorruptData`, 외부 수 상한 초과 `CapacityExceeded`, 상한이 형식 한도 초과 `InvalidArgument`다.
- `PrefabAsset_NodeInfoMaxElementsMatchesLimit` 확장: nodeInfo·cookedNodePaths·cookedPaths·cookedPathAliases·cookedAliases·cookedGraphs·`PrefabCookedGraph::imports`의 MaxElements가 이름 있는 한도와 같다.
- `PrefabPlacementRemap_Over4096`(PrefabEditor — PF8c2): 4096을 넘는 배치를 복제하면 모든 노드 Entity·SoftEntityId가 새 instanceGuid 기준으로 다시 매겨진다(경고 없음).
- `PrefabCook_Over4096PackageRoundTrip`(PrefabEditor `PrefabCookTests.cpp`): 3000 노드 prefab을 두 번 중첩하고 본문 1100 노드인 prefab을 저장·쿠킹하면 패키지의 `cookedGraphs`가 셋이고 byte 합이 bulk 크기다. 그 패키지를 읽어 게임 해석하면 7100 노드·그래프 셋이고, 게임 spawn이 Actor 7100개를 만든다.
- `LevelCook_PlacementOver4096Cooks`(PrefabEditor `PrefabLevelCookTests.cpp`): 배치 prefab 위에 3000 노드 prefab 층 둘을 추가 중첩(값 항목 하나 포함)한 배치를 가진 레벨이다. 배치 쿠킹이 실패 없이 층 revision 둘·추가 중첩 둘·값 항목 하나를 남기고, 레벨 쿠킹이 실패·경고 없이 끝난다(16.37.3절 B3·B9의 한도 주의가 풀림). 4096을 넘는 쿠킹 원형의 게임 해석·spawn은 위 시험이 본다.
- `PrefabComposition_ShapeRules` 보강(Prefab): 편집기 asset의 objectCount 또는 nodeInfo 수가 `MaxPrefabNodes`를 넘으면 `CapacityExceeded`·`PrefabNodeLimit`다.
- `PrefabSoftValues_UsesMergeOrsFlags`(Prefab — `MergeWorldBodySoftUses`): 같은 값은 네 표지를 OR하고, 새 값은 정렬 자리에 표지 그대로 들어가며, 빈 목록은 쓰임을 바꾸지 않는다.
