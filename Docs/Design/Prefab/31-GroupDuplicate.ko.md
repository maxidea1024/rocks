# prefab 설계 — 묶음 복제의 값 그래프 본문 참조(PA1f3)

[목차](README.ko.md)

### 16.39 묶음 복제 상세(개정 148)

Advanced Copy(Rocks Strata 36장 36.3절 23 STD210)는 에셋 여럿을 한 번에 복제하고, 사본끼리의 참조를 사본으로 고친다(AssetSystem 7.1절 26 A2k). writer는 대표 칸의 import와 Soft 값을 바꾼다. 하지만 값 그래프 본문 bulk(레벨·prefab 본문) 안의 값은 바꾸지 못한다. 그래서 지금은 레벨·prefab 사본이 함께 복사한 다른 사본을 가리키면 집합이 `Unsupported`로 거부한다(A2k 2). 이 절은 그 거부를 없애는 길이다.

바꿔야 하는 값은 셋이다.
- 본문 Soft 값(Actor 칸의 에셋 참조, 레벨 배치 `PrefabPlacement::prefab`)이 함께 복사한 원본을 가리킨다.
- 함께 복사한 prefab P를 배치·중첩·기준으로 쓰는 값이 있다. P 사본 P'는 본문 NodeGuid·중첩 틀을 사본 id에서 파생한 값으로 다시 매긴다(16.34절 D1·D2). 그래서 P 안을 가리키는 Entity 값(SoftEntityId, 펼친 노드 Entity)이 P' 기준으로 바뀌어야 한다.
- 배치의 `baseRevision`은 원형의 해석 키(`resolvedRevision`)다. P'의 키는 P와 다르다.

#### 16.39.1 UE 근거

UE 5.8(로컬 클론 release, commit f45729c0b6f097038e72b52d366a62baeca3275b)이다.
- `UAssetToolsImpl::AdvancedCopyPackages`(Engine/Source/Developer/AssetTools/Private/AssetTools.cpp)는 사본을 만든 뒤 사본 사이의 참조를 고친다. 기본 길은 메모리 `ObjectTools::ConsolidateObjects`이고, 헤더 패치 길(`FAssetHeaderPatcher`)은 import 이름 표와 Soft 경로 표를 고친다.
- UE 레벨이 Blueprint·Level Instance를 놓으면 본문 객체가 클래스·에셋 경로를 직접 가리킨다. 그래서 경로를 고치면 끝이다. UE에는 원형에서 파생한 Entity 값과 해석 키가 없다.
- Rocks는 본문이 값 그래프라 경로 외에 원형 기준 Entity 값과 키가 있다. 같은 결과(사본 레벨이 사본 prefab의 인스턴스를 놓고, 그 안을 가리키는 값이 사본 인스턴스를 가리킴)를 내려면 이 절의 다시 매기기가 필요하다.

#### 16.39.2 결정

**G1 — 묶음 문맥(AssetRuntime).** `AssetDuplicateGroup`(AssetRuntime 공개, 새 헤더 `AssetDuplicateGroup.h`)이다.
- 한 번의 묶음 복제가 쓰는 remap 표(`Span<const PackageAssetRemap>` — A2k 1의 표, `from` 정렬)를 가진다.
- `AssetId CopyOf(AssetId original)`: 표에 있으면 사본 id, 없으면 null이다.
- 기록: `Result<void> Record(AssetId original, Guid kind, UniquePtr<AssetDuplicateRecord>&& record)`, `const AssetDuplicateRecord* Find(AssetId original, Guid kind)`. 열쇠는 원본 id다(참조하는 쪽은 원본 id를 본다). `AssetDuplicateRecord`는 가상 소멸자만 가진 기반이고, 형식은 `kind`를 정한 모듈이 정한다. 같은 열쇠를 두 번 기록하면 `AlreadyExists`, 표에 없는 원본이면 `InvalidArgument`다.
- `AssetTypeHookContext::group`(`AssetDuplicateGroup*`)이다. 평범한 복제(Duplicate·Copy Here)는 null이고, hook은 그때 자기만 있는 묶음처럼 동작한다(지금 동작 그대로).
- 수명: 세션 `AdvancedCopy`가 쓰기 구간 동안 쥔다. hook 호출 동안만 hook이 본다.

**G2 — 쓰기 차례(EditorBackend 세션).** 기록을 쓰는 쪽(prefab)이 읽는 쪽보다 먼저 써져야 한다.
- `AdvancedCopy`는 쓰기 전에 차례를 정한다. 묶음 안 prefab 사이의 Hard 의존(색인 의존 — 기준·중첩·집합 추가 중첩, `CollectUses`)을 따라 기준·안쪽 prefab을 먼저 쓴다(같은 깊이는 요청 차례). 그다음 나머지를 요청 차례로 쓴다. prefab 아닌 사본은 기록을 읽지 않거나(일반 에셋) prefab 기록만 읽으므로(레벨) 이것으로 충분하다.
- 묶음 안 prefab 의존에 순환이 있으면(prefab 규칙상 저장될 수 없다 — 손상) 쓰기 전에 `Unsupported`와 Error 로그(그 prefab 경로)다.
- `report.copied`는 요청 차례 그대로다. 기록 단계는 쓴 차례다(undo는 뒤에서부터 지운다 — A2k 4와 같다).

**G3 — Soft 다시 쓰기 표(WorldBody).** `WorldBodySoftRewrite`를 표로 바꾼다: `struct WorldBodySoftRewrite { Span<const PackageAssetRemap> table; }`(`from` 정렬, 하위호환 없음).
- 인코딩은 Soft 값의 id가 표의 `from`이면 `to`로 쓴다. 객체 경로는 그대로다.
- 지금 쓰는 곳은 원소 하나인 표다: 레벨·prefab 복제의 원본 → 사본, prefab revision의 self → `PrefabSelfReference`.
- 묶음 복제 hook은 묶음 표 전체를 넘긴다. 자기 항목(원본 → 사본)이 표에 있으므로 지금 동작을 포함한다.

**G4 — 집합(AssetDatabase).** `EditorPackageSet::Duplicate`가 묶음 문맥을 받아(`AssetDuplicateGroup*` — null이면 지금과 같음) hook 문맥에 넘긴다.
- 값 그래프 본문 대표의 `Unsupported` 거부(A2k 2)를 없앤다.
- 묶음 문맥의 표와 writer `referenceRemap`은 같은 표다(서비스 `AssetDuplicateRequest`에 `group`을 더하고, `remap`은 `group`이 있으면 그 표여야 한다 — 다르면 InvalidArgument).

**G5 — prefab 기록(PrefabEditor).** prefab 복제 hook은 묶음이 있으면 끝에서 기록을 남긴다. `PrefabDuplicateRecordKind`, 형식은 `PrefabDuplicateRecord`(PrefabEditor 공개)다.
- `resolvedRevision`: 사본의 Editor 구성 해석 키다(`ComputePrefabResolvedRevision` — 사본 `contentRevision`·표, 기준·참조 키). 기준·참조 prefab이 묶음에 있으면 그 기록의 키를 쓰고, 없으면 지금 원형의 키(`GetPrefabArchetype`의 키 길과 같은 걷기)를 쓴다.
- `entities`: 원형 지역 Entity 대응(옛 → 새, `from` 정렬)이다. 16.34.2절 D3의 `issued` 전체(본문 Actor D1, 중첩 펼친 값 D2·D3)다. variant는 기준의 대응을 그대로 담는다(variant 주 층은 다시 매기지 않는다 — D2). 빈 prefab은 빈 대응이다.
- 기록은 `ReplaceBulk`·`ReplaceFields`가 성공한 뒤에 남긴다. 복제가 뒤에서 실패해도 그 묶음은 되돌려지므로(A2k 4) 기록이 남아도 쓰이지 않는다.

**G6 — prefab 사본이 묶음 prefab을 쓸 때(PrefabEditor).** 원형 대응 MapQ = 기록 Q의 `entities`(없는 값은 그대로)다.
- 중첩 배치 i의 원형 Q가 묶음에 있으면:
  - 펼친 값 대응(D3 `deriveExpanded`)이 `Derive(F, e)` → `Derive(F', MapQ(e))`다(e는 원본 Q 걷기의 지역 Entity).
  - 그 배치 override 집합의 집합 frame 값(그 중첩 안을 가리키는 Q 지역 값)을 MapQ로 고친다(D4는 바깥 값만 고쳤다 — 원형이 그대로였기 때문이다).
  - `baseRevision`은 기록 Q의 `resolvedRevision`이다. `prefab` Soft 칸은 writer가 사본 id로 쓴다.
- variant V의 기준 B가 묶음에 있으면 V의 override 집합 값(B 지역 값)을 MapB로 고치고, revision을 다시 센다(16.34.2절 D6과 같은 식 — 사본 구성). `base` Soft 칸은 writer가 쓴다. 기준이 묶음에 없으면 지금처럼 바꿀 것이 없다.
- 본문 Soft 값은 G3 묶음 표로 다시 쓴다.
- 기록이 없으면(차례 위반 — G2 계약) Error 로그와 `Unsupported`다(조용히 옛 값을 두지 않는다).

**G7 — 레벨 사본이 묶음 prefab을 놓을 때(LevelAssetsEditor·Prefab 배치 hook).** 레벨 복제는 배치 원소 hook(14.9절)으로 배치를 다시 매긴다. 묶음이 있으면 `EntityRemapAssets`에 묶음 문맥을 더해 넘긴다(`group` — null이면 지금과 같음).
- 배치 원형 P가 묶음에 있으면:
  - `derive`: 펼친 값 대응이 `Derive(F, e)` → `Derive(F', MapP(e))`다(F'는 새 instanceGuid의 틀).
  - `apply`: override 집합의 집합 frame 값(P 지역 값)을 MapP로 고치고, `baseRevision`을 기록 P의 `resolvedRevision`으로 쓴다.
- 배치 `prefab` 값과 다른 본문 Soft 값은 G3 묶음 표로 다시 쓴다.
- 기록이 없으면 G6과 같다.
- 원형이 묶음에 없으면 지금 동작이다(`baseRevision` 그대로, 대응은 원형 걷기 그대로).

**G8 — 바뀌지 않는 것.**
- 주소(경로·별칭·`crossReferences` 대상 경로)는 그대로다. 사본 원형도 주소가 같다(D2).
- 레벨의 다른 레벨 Entity 값(같은 레벨 값이 아닌 SoftEntityId)은 지금처럼 그대로다(LevelPackage 4.2절 한계 — 대상 레벨이 함께 복사돼도 Entity는 사본 레벨이 다시 매긴 값이라 맞지 않는다. 경고 `UnresolvedEntityReference`가 센다).
- ID 수정(`FixDuplicateId`)은 지금처럼 hook을 부르지 않는다.

#### 16.39.3 단계

- **PA1f3a**: G1(묶음 문맥·기록 API), G2(쓰기 차례), G3(Soft 표), G4(집합·서비스 문맥). 레벨·prefab 본문의 Soft 값을 묶음 표로 다시 쓴다. 이 단계에서는 집합이 아직 값 그래프 사본이 묶음 prefab을 Hard 의존으로 가리키면 `Unsupported`로 거부한다(G6·G7 전까지 — 다른 에셋·레벨을 가리키는 것은 받는다).
- **PA1f3b**: G5·G6(prefab 기록, 중첩·variant). prefab → prefab을 받는다.
- **PA1f3c**: G7(레벨 배치). 남은 거부를 없앤다.

#### 16.39.4 시험

- AssetRuntime `AssetDuplicateGroup_*`: `CopyOf`, 기록·찾기, 같은 열쇠 `AlreadyExists`, 표 밖 원본 `InvalidArgument`.
- WorldBody·LevelAssets: Soft 다시 쓰기 표(여러 항목, 표 밖 값 그대로, 객체 경로 그대로, 결정성).
- AssetDatabase `AssetDuplicate_Group*`: 묶음 문맥이 hook에 닿는다. `remap`과 묶음 표가 다르면 InvalidArgument. 레벨 사본이 함께 복사한 다른 레벨·일반 에셋을 Soft로 가리키면 사본 본문이 사본 id다(PA1f3a). PA1f3a에서 레벨 → 묶음 prefab은 `Unsupported`(PA1f3c에서 받음으로 바뀜).
- EditorBackend `EditorAssetSession_AdvancedCopyOrder`: 요청이 레벨·바깥 prefab·안쪽 prefab 차례여도 안쪽 → 바깥 → 레벨로 쓴다. `report.copied`는 요청 차례다. undo는 모두 지운다.
- PrefabEditor `PrefabAsset_GroupDuplicate*`(PA1f3b):
  - 바깥 O가 안쪽 I를 중첩하고 둘을 함께 복사한다. O' 중첩의 `prefab`은 I', `baseRevision`은 I' 원형의 키(열어 센 값과 같다), O' 본문에서 중첩 안을 가리키는 SoftEntityId가 O'를 놓은 인스턴스의 I' 층 객체를 가리킨다. 집합 frame 값도 I' 노드다.
  - variant V와 기준 B를 함께 복사한다. V' 기준은 B', 기준 노드를 가리키던 override 값이 B' 노드다. V'·B'를 열어 다시 저장해도 revision이 그대로다.
  - 셋 사슬(O → I → J)과 I만 빠진 묶음(O·J — O의 중첩 I는 원본 그대로, I 안의 J는 원본 그대로).
- LevelAssetsEditor·PrefabEditor `LevelDuplicate_GroupPlacement*`(PA1f3c): 레벨 L이 P를 놓고 본문 값이 P 인스턴스 안을 가리킨다. L·P를 함께 복사하면 L'를 열었을 때 배치가 P'를 펼치고(`baseRevision` 같음 — 원형 바뀜 Warning 없음), 값이 P' 인스턴스 객체를 가리킨다. P만 빠지면 지금 동작이다.
- `EditorAssetSession_AdvancedCopy*`에 레벨·prefab 묶음 하나를 더한다(undo·redo).
