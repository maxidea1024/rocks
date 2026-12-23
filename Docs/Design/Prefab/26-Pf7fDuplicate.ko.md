# prefab 설계 — PF7f 복제 NodeGuid 다시 매기기

[목차](README.ko.md)

### 16.34 PF7f 상세(개정 137)

15.16절 2와 16.1절이 넘긴 일이다. 복제한 prefab이 NodeGuid를 그대로 지니면, 사본이 원본을 중첩하거나 원본이 사본을 중첩할 때 문제가 생긴다. 바깥 본문 층 Entity와 중첩 층 Entity가 겹치기 때문이다. 그러면 SoftEntityId를 담을 수 있는 override가 있을 때 해석이 `Unsupported`·`PrefabDuplicateNodeGuid`로 거부한다(15.17절 frame 겹침 검사).

16.4절 P7-D11과 16.5절 PF7f 줄이 적은 범위(중첩 `instanceGuid`·`crossReferences` 대상 경로·자기 `overrides` 주소 머리·`Derive(N, …)` 본문 값)는 아래 D2가 고친다. 주소는 그대로 두고 Entity 틀만 바꾼다.

#### 16.34.1 UE 근거

UE 5.8(로컬 클론 release, commit f45729c0b6f097038e72b52d366a62baeca3275b)이다.
- Blueprint 복제는 `UBlueprint::PostDuplicate`(Engine/Source/Runtime/Engine/Private/Blueprint.cpp:615)에서 `FBlueprintEditorUtils::PostDuplicateBlueprint`(Editor/UnrealEd/Private/Kismet2/BlueprintEditorUtils.cpp:1547)를 부른다.
- 그 함수는 Blueprint Guid(:1701), 변수 Guid(:1707), 그래프 노드 Guid를 모두 새로 만든다. 노드 Guid는 `FBlueprintDuplicationScopeFlags::TheSameNodeGuid`가 없으면 `UEdGraphNode::CreateNewGuid`로 만든다(:1716-1722, EdGraphNode.cpp:795).
- 변수 Guid를 참조하는 노드는 옛 → 새 표(`NewVarGuids`)로 고친다(:1738-1742).
- 그래서 사본의 노드 식별자는 원본과 겹치지 않는다. Rocks도 같게 한다. 다만 무작위가 아니라 사본 id에서 파생한다(결정성 — 레벨 복제 4.2절과 같다).

#### 16.34.2 결정

**D1 — 사본 본문 NodeGuid.** 본문 Object 노드(Actor·더한 Component 등 — 선언 subobject 제외)의 NodeGuid는 `PrefabDuplicatedNodeGuid(사본 id, 옛 NodeGuid)` = `DeriveGuid(PrefabDuplicatedNodeDomain, 사본 AssetId, 옛 NodeGuid)`다(`PrefabDuplicatedNodeDomain = "Rocks.Prefab.DuplicatedNode.v1"`).
- Actor의 `entityGuid`도 같은 값이다(Actor NodeGuid = entityGuid 규칙 — 11.4절).
- 선언 subobject 노드는 `PrefabSubobjectNodeGuid(새 소유 NodeGuid, SubobjectGuid)`로 따라 바뀐다.
- 같은 원본·같은 사본 id면 같은 byte다.
- 인코딩은 root를 NodeGuid 순으로 놓으므로 사본의 노드 순서는 원본과 다를 수 있다. 노드 번호를 쓰는 칸은 D5가 고친다.

**D2 — 중첩 배치 Entity 틀.** 사본 `nested[i]`의 `entityFrame`을 사본에서 파생한 틀로 바꾼다.
- 옛 틀 F = `entityFrame`(비면 `[instanceGuid]`)이다. 새 틀 F' = `[PrefabDuplicatedNodeGuid(사본 id, F[0])] ++ F[1..]`이다. F'는 `[instanceGuid]` 한 원소가 될 수 없으므로 늘 정규형이다(`IsCanonicalPrefabEntityFrame`).
- `instanceGuid`와 모든 주소는 그대로다: `crossReferences` 대상 경로, 접두 별칭(`from`·`to`), 노드 별칭의 `from`·`toPath`, 중첩 집합 주소. 주소 열쇠(`NodeKey`)는 주소 경로로 세고, 노드 Entity(`NodeEntity`)만 틀로 센다(16.33.2절 O3). 그래서 바뀌는 것은 Entity 값뿐이다.
- 까닭(본문 NodeGuid만 바꾸면 겹침이 남는다): 원본 A가 중첩 M(prefab B)을 가지면 사본 C도 같은 M을 가진다. C가 A를 N으로 중첩하면 N 묶음의 F_N(A 원형 `NodeEntity`)에 `Derive([M], b)`가 있다. 바깥 집합 O에는 C 자신의 M 층 Entity `Derive([M], b)`가 있다. 둘이 같은 값이라 겹친다(A가 C를 중첩해도 같다). 한 층 풀기가 남긴 틀(`[N_old, L]`)을 가진 중첩도 같다. 틀 머리를 사본에서 파생하면 사본 중첩 층 Entity가 원본과 갈린다.
- 중첩 배치 집합의 추가 노드 NodeGuid는 바꾸지 않는다(그 집합 frame 안이다 — 바깥 Entity는 새 틀로 바뀐다).
- variant는 바꾸지 않는다. 본문·`nested`가 없고, 펼치기가 variant 주 층을 다시 매기지 않으므로 복제가 만드는 겹침이 없다. 추가 노드는 기준 frame 안이다.

**D3 — Entity 대응표.** 본문 노드에 World `RemapEntities`를 부른다(레벨 복제와 같은 부품).
- `issue` = D1(본문 Actor `entityGuid`).
- `deriveExpanded` = 중첩 배치 대응이다. 배치마다 구성 걷기(레벨 복제 배치 hook과 같은 부품 — 14.9절·15.27절 상위 집합)로 펼친 노드 지역 Entity e를 모은다. 그리고 `DerivePrefabAddressEntity(F, e)` → `DerivePrefabAddressEntity(F', e)`를 더한다(e는 배치 집합 주소·추가 노드·추가 중첩도 포함한다).
- 걷기의 prefab 찾기는 원본 `assetReferences`에서 `PrefabAsset`의 `assetReferences`를 따라 닿는 열린 `PrefabAsset`이다(Hard 의존 닫힘). 저장은 구성 대상(variant `base`, 중첩 prefab, 집합의 추가 중첩 prefab)을 모두 Hard 의존으로 둔다(`CollectUses`). 복제는 미해결 import가 있으면 hook 전에 거부한다(`MissingDependency`). 그래서 hook에서는 구성 대상이 모두 열려 있다.
- 걷기는 엄격하다(`AddPrefabPlacementEntities`): 찾지 못한 prefab(NotFound), 조회 오류, 깊이·기준 사슬·걷기 한도 초과(CapacityExceeded)는 Error 로그와 복제 실패다. 레벨 복제 배치 hook(14.9절)은 같은 걷기를 Warning으로 쓴다 — 레벨 배치는 지운 prefab을 허용하기 때문이다. 복제에서 Warning 뒤 옛 값을 두면 사본 값이 옛 틀 Entity로 남아 아무것도 가리키지 않게 된다(조용한 손상).
- 배치 안의 같은 e는 하나로 줄인다. 서로 다른 배치가 같은 from을 내면 원본에 이미 frame 겹침이 있다는 뜻이라 Error 로그("... nested placements expand to the same entity id ...")와 `InvalidArgument`로 복제가 실패한다. 본문 대응과의 from·to 겹침은 `RemapEntities`의 `InvalidArgument`다.
- 원본 자신을 가리키는 Soft 값은 지금처럼 사본 id다(인코딩의 Soft 다시 쓰기).

**D4 — 중첩 배치 집합 값.** 사본 중첩 배치 override 집합의 SoftEntityId 값을 D3 대응표 전체(`issued`)로 고친다(`RemapPrefabOverrideSetEntities`).
- 바깥 frame 값(P6-D9 — 본문 Actor, 다른 중첩 배치의 노드)이 바뀐다.
- 집합 frame 값(그 중첩 안을 가리키는 값)은 대응표의 바깥 값과 겹치지 않으므로 그대로다(겹치면 원본이 이미 frame 겹침 검사에 걸린다).

**D5 — 노드 번호·NodeGuid를 쓰는 칸.** 노드 대응(옛 NodeGuid → 새 NodeGuid, 선언 subobject 포함)과 번호 대응(옛 번호 → 새 번호)을 원본 nodeInfo와 새 nodeInfo로 만든다.
- 노드 별칭: 대상이 본문 노드(`toPath` 빔)인 별칭의 `to`를 노드 대응으로 바꾼다. 대상 경로 별칭(`toPath` 있음)은 중첩 주소라 그대로다. 정렬 열쇠(`from`)는 그대로라 다시 정렬하지 않는다.
- `crossReferences`: `referrer`를 번호 대응으로 바꾸고 (referrer, path) 순으로 다시 정렬한다(`PrefabCrossReferenceLess` — Prefab 공개 비교). 대상 주소는 그대로다.
- 그대로인 칸: `bodyTypes`·`bodySubobjects`(타입 열쇠), `objectCount`, 의존 표, `pathAliases`, `nested`의 `instanceGuid`·`prefab`·`baseRevision`·`transform`·집합 주소.

**D6 — revision과 대조.**
- 본문 없이 중첩만 있는 prefab은 본문을 인코딩하지 않는다. 옛 revision은 `ComputePrefabContentRevision(names, {}, {}, 구성)`으로 대조한다. 저장도 본문이 없으면 빈 byte·빈 nodeInfo와 구성으로 이 식을 쓴다(SavePrefab의 v2 분기). 사본 revision은 같은 식에 사본 구성을 넣은 값이다.
- 이제 복제는 늘 본문을 다시 인코딩한다. 그래서 자기 참조가 없어도 옛 본문이 저장된 `contentRevision`으로 다시 인코딩되는지 먼저 본다. 어긋나면 `Unsupported`이고 "다시 저장" Error 로그다. **동작 변경**: 전에는 자기 참조가 없는 낡은 prefab을 그대로 복제했다. 이제 그런 prefab도 다시 저장해야 복제된다(사본 본문을 새로 인코딩해야 하므로 낡은 본문을 옮길 수 없다).
- 새 nodeInfo는 원본 행마다 노드 대응의 값과 kind·SubobjectGuid가 같은 행 하나씩이어야 한다(순열). 노드 수·본문 표(`description`의 타입 표·subobject 표)도 같아야 한다. 어긋나면 `Unsupported`와 Error 로그다(내부 불변식 위반 — 조용히 쓰지 않는다).
- 사본 `contentRevision`은 `ComputePrefabNormalizedRevision`을 다시 센다. 입력은 다시 매긴 임시 객체, 새 NodeGuid 콜백, 새 nodeInfo, 사본 구성(새 틀의 `nested`, 고친 별칭·`crossReferences`)이다. self 인자는 **원본 id**다. 임시 객체의 자기 참조는 아직 원본 id를 가리키고 표지(`PrefabSelfReference`)로 바뀐다. 그래서 그 값은 사본 본문(사본 id를 가리킴)을 사본 id로 센 값과 같다. 사본을 열어 다시 저장해도 revision이 그대로다.

**D7 — 사본 대표 칸 쓰기(AssetRuntime·AssetDatabase).** 복제 hook은 지금 bulk만 바꿀 수 있다(11.4절 "sink 제약" — 정공법은 AssetDatabase 몫이라고 적었다). 그 정공법을 더한다.
- `AssetDuplicateFields`(AssetRuntime `AssetTypeHooks.h`)는 `Write(registry, access, asset)`와 `Restore(registry, access, asset)`를 가진다. 가상 소멸자가 있다.
- 계약은 `EditorCopyFields`(EditorCopyFields.h)와 같다. 값은 `ResolveForWrite`로, 참조는 Registry 참조 API로 쓴다. 트랜잭션 기록·통지·dirty를 만들지 않는다. Restore는 실패하지 않는다.
- 다른 점: Restore는 Write가 성공한 뒤에만 불린다. 실패한 Write는 아무것도 바꾸지 않아야 한다(`EditorCopyFields`는 실패 뒤에도 Restore를 부른다).
- Restore가 되돌리지 못하면 원본 메모리가 사본 값을 지닌 채 dirty도 아니어서, 다음 저장이 원본을 사본 값으로 덮는다. 그래서 구현은 이를 계약 위반으로 보고 `platform::Fatal`로 끝낸다. 같은 handle·접근으로 Write가 성공했으므로 정상 경로에서는 일어나지 않는다.
- `AssetDuplicateSink::ReplaceFields(UniquePtr<AssetDuplicateFields>&& fields)`: 사본 대표 에셋에만 다른 칸을 준다. null이거나 두 번 부르면 `InvalidArgument`다.
- `EditorPackageSet` 복제 쓰기는 hook 뒤, writer 전에 원본 대표 객체에 `Write`를 부른다. Write가 성공했으면 모든 출구에서 `Restore`를 부른다. `Write`가 실패하면 복제가 실패하고 아무것도 쓰지 않는다.
- 태그·Build 의존 hook은 쓰기 계획에서 원본 값으로 한 번 불리고, 복제가 칸을 바꿨으면 `Write` 뒤에 사본 id로 다시 불린다(2026-12-23 정정). 그래서 사본의 태그는 사본이 담는 값과 같다. 처음에는 "그 hook이 보는 칸을 바꾸지 않는다"가 계약이었지만, 레벨 복제가 조명 자료·안쪽 레벨 id를 바꾸면서 사본 태그가 원본을 가리켰다. 제자리 문구 재발급은 다시 부르지 않으므로 옛 계약이 그대로다.
- 메모리 원본은 쓰기 동안만 바뀌고 그 뒤 같다(`WriteCopy`와 같은 규칙). 원본의 dirty·변경 세대·지문은 그대로다.
- ID 수정(`FixDuplicateId`)은 지금처럼 hook을 부르지 않는다. 밖에서 파일을 복사해 생긴 같은 id 둘 가운데 하나를 새 id로 바꿔도 NodeGuid는 원본과 같다. 본문·override payload의 에셋 문구 id(D10)도 같은 까닭으로 원본과 같다(패키지 그래프 Text만 새 id). 이것은 11.4절의 알려진 한계에 더한다(AssetDatabase 후속 — ID 수정이 복제 hook을 부름).

**D8 — prefab hook 순서**(`DuplicatePrefab`):
1. 원본 칸을 복사한다. 원본 `assetReferences`에서 닿는 열린 `PrefabAsset` 표를 만든다(D3).
2. 본문을 임시 Registry로 해석한다.
3. 옛 정규화 revision을 대조한다(D6).
4. 중첩 배치마다 새 틀을 정하고 대응(D2·D3)을 모은다.
5. 본문 노드에 `RemapEntities`를 부른다(issue = D1, deriveExpanded = 4의 대응). Actor `entityGuid`와 본문 SoftEntityId가 바뀐다.
6. 다시 인코딩한다(Component NodeGuid 콜백 = D1, Soft 다시 쓰기 원본 → 사본).
7. 노드 대응·번호 대응을 만들고 대조한다(D5·D6).
8. 중첩 틀·집합(D2·D4), 별칭·`crossReferences`(D5)를 고친다.
9. 새 revision을 센다(D6).
10. `ReplaceBulk`와 `ReplaceFields`를 부른다. `ReplaceFields`는 `nodeInfo`·`contentRevision`·`nested`·`aliases`·`crossReferences`를 Move로 맞바꾸고 되돌린다.

빈 prefab(본문·중첩 모두 없음)과 variant는 바꿀 것이 없다(D2). 본문 없이 중첩만 있는 prefab은 2·3·5–7을 건너뛰고 틀·집합(D2·D4)과 revision(D6)만 바꿔 `ReplaceFields`만 부른다.

**D9 — 붙여넣기.** 편집기 붙여넣기는 Entity를 새로 매긴다(WorldEditing WE-D4 — 복제·붙여넣기 뒤 `ReissueEntityGuids`). 그래서 G 층을 거친 frame 겹침(본문 Actor Entity가 `Derive(G, x)`)은 공개 길로 만들 수 없다. 15.23절 작은 빈틈의 양성 시험은 Runtime 입력 시험으로 둔다.

**D10 — 에셋 문구(개정 175, 2026-12-17).** 사본 본문 노드와 사본 칸 override payload(자기 집합·중첩 배치 집합)의 에셋 문구(Localized Text) id를 `DeriveDuplicatedTextId(사본 id, 옛 id)`로 바꾼다([LevelPackage 4.2절 LZ5c2a2](../LevelPackage/04-CookDuplicateReferences.ko.md) — 레벨과 같은 규칙). 본문은 인코딩(`EncodePrefabBody`)과 사본 revision 셈(`ComputePrefabNormalizedRevision` — 인자 `WorldBodyRewrite`)이 같은 `textCopy`를 받아 D6 값이 사본을 열어 다시 센 값과 같다. payload는 `RewritePrefabOverrideTextIds`가 Soft 바꾸기 다음에 바꾸고, 바꾼 수가 있으면 variant·빈 prefab도 칸과 revision을 바꾼다. 결정적 id라 묶음 기록 hook(G6)이 센 해석 키와 실제 사본이 같다.

#### 16.34.3 시험

- AssetDatabase `AssetDuplicateTests`:
  - `AssetDuplicate_ReplaceFieldsWritesCopyOnly`: 사본 파일에 새 칸 값이 있고 원본 메모리·파일·dirty·변경 세대는 그대로다. 두 번 부르거나 null이면 `InvalidArgument`다. `Write`가 실패하면 복제가 실패하고 사본 파일이 없으며, Restore는 성공한 Write 뒤에만 불린다.
- PrefabEditor:
  - `PrefabAsset_DuplicateRewritesSelfReference` 고침: 사본 NodeGuid가 D1 파생 값이고 kind·subobject가 같다. 선언 subobject는 새 소유자에서 파생한다. 사본 Actor `entityGuid` = 새 NodeGuid다. 사본 revision은 사본을 열어 다시 센 정규화 해시와 같다. 원본 메모리 칸은 그대로다.
  - `PrefabAsset_DuplicateChecksSavedRevision` 고침: 자기 참조가 없어도 어긋난 revision이면 거부한다.
  - `PrefabAsset_DuplicateRemapsReferences`(PrefabDuplicateNestTests.cpp): 본문 Actor → 본문 Actor, 본문 → 중첩 노드 SoftEntityId(새 틀), 중첩 배치 집합의 바깥 값(본문 Actor·다른 중첩 노드)이 사본을 놓은 인스턴스 안을 가리킨다. 본문 없는(중첩만) prefab도 틀·집합 값이 바뀌고 revision은 빈 본문과 사본 구성의 해시다.
  - `PrefabAsset_DuplicateRemapsVariantNested`(PrefabDuplicateNestTests.cpp): 중첩 prefab이 variant이고 본문 값이 그 기준 본문 노드를 가리키면, 걷기가 기준 사슬을 따라 사본 값을 고친다.
  - `PrefabSessionUnpack_DuplicateRemapsAliases`: 세션 다 풀기로 생긴 본문 대상 노드 별칭의 `to`가 사본 본문 노드이고, 사본 원형이 옛 주소를 새 본문 노드로 푼다.
  - `PrefabAsset_DuplicateNestsOriginal`(PrefabDuplicateNestTests.cpp): 원본이 중첩을 가진다. 사본 안에 원본을 중첩하고 SoftEntityId를 담을 수 있는 노드에 값 override를 주어 저장하면 해석·spawn이 된다. 원본 안에 사본을 중첩해도 같다. 한 층 풀기가 남긴 꼴의 틀(`[N_old, L]`)을 가진 원본도 같다(PF7f 전에는 frame 겹침 거부).
  - 기존 `PrefabAssetHooks_DuplicateComposedPrefab`은 사본 틀 머리(D2)·새 revision을 본다. cross reference 저장 시험은 사본 `crossReferences` referrer가 사본 link 노드 번호이고, 사본을 놓으면 행과 본문 SoftEntityId가 사본 인스턴스의 중첩 객체를 가리키는지 본다.
- Prefab Runtime `PrefabResolve_FrameCollisionThroughAddedNested`: 바깥 본문 Actor NodeGuid가 `Derive(G, x)`이고 중첩 집합이 G(같은 안쪽 prefab)를 더하고 값을 주면 거부한다(D9).
