# prefab 설계 — 묶음 복제의 값 그래프 본문 참조(PA1f3)

[목차](README.ko.md)

### 16.39 묶음 복제 상세(개정 149)

Advanced Copy(Rocks Strata 36장 36.3절 23 STD210)는 에셋 여럿을 한 번에 복제하고, 사본끼리의 참조를 사본으로 고친다(AssetSystem 7.1절 26 A2k). writer는 대표 칸의 import와 Soft 값을 바꾼다. 하지만 값 그래프 본문 bulk(레벨·prefab 본문) 안의 값은 바꾸지 못한다. 그래서 지금은 레벨·prefab 사본이 함께 복사한 다른 사본을 가리키면 집합이 `Unsupported`로 거부한다(A2k 2). 이 절은 그 거부를 없애는 길이다.

바꿔야 하는 값은 다섯 가지다.
- 본문 Soft 값(Actor 칸의 에셋 참조, 레벨 배치 `PrefabPlacement::prefab`)과 override payload 안 Soft 값이 함께 복사한 원본을 가리킨다.
- 함께 복사한 prefab P를 배치·중첩·기준으로 쓰는 값이 있다. P 사본 P'는 본문 NodeGuid·중첩 틀을 사본 id에서 파생한 값으로 다시 매긴다(16.34절 D1·D2). 그래서 P 안을 가리키는 Entity 값(SoftEntityId, 펼친 노드 Entity)이 P' 기준으로 바뀌어야 한다.
- P 노드를 가리키는 override 주소(`PrefabNodeAddress::node`)와 `crossReferences` 대상 node도 P' NodeGuid로 바뀌어야 한다(아니면 override가 고아가 된다).
- 배치의 `baseRevision`은 원형의 해석 키(`resolvedRevision`)다. P'의 키는 P와 다르다. 사본 자신의 `contentRevision`도 바뀐 값으로 세야 한다.
- 함께 복사한 다른 레벨의 Entity를 가리키는 값(`entityLevels` 행)도 그 레벨 사본의 다시 매긴 Entity로 바뀌어야 한다.

#### 16.39.1 UE 근거

UE 5.8(로컬 클론 release, commit f45729c0b6f097038e72b52d366a62baeca3275b)이다.
- `UAssetToolsImpl::AdvancedCopyPackages`(Engine/Source/Developer/AssetTools/Private/AssetTools.cpp)는 사본을 만든 뒤 사본 사이의 참조를 고친다. 기본 길은 메모리 `ObjectTools::ConsolidateObjects`이고, 헤더 패치 길(`FAssetHeaderPatcher`)은 import 이름 표와 Soft 경로 표를 고친다.
- UE 레벨이 Blueprint·Level Instance를 놓으면 본문 객체가 클래스·에셋 경로를 직접 가리킨다. 그래서 경로를 고치면 끝이다. UE에는 원형에서 파생한 Entity 값과 해석 키가 없다.
- Rocks는 본문이 값 그래프라 경로 외에 원형 기준 Entity 값과 키가 있다. 같은 결과(사본 레벨이 사본 prefab의 인스턴스를 놓고, 그 안을 가리키는 값이 사본 인스턴스를 가리킴)를 내려면 이 절의 다시 매기기가 필요하다.

#### 16.39.2 결정

**G1 — 묶음 문맥과 기록(AssetRuntime).** `AssetDuplicateGroup`(AssetRuntime 공개, 새 헤더 `AssetDuplicateGroup.h`)이다.
- 한 번의 묶음 복제가 쓰는 remap 표(`Span<const PackageAssetRemap>` — A2k 1의 표, `from` 정렬)를 가진다. `AssetId CopyOf(AssetId original)`은 표에 있으면 사본 id, 없으면 null이다.
- 기록은 필요할 때 만든다: `Result<const AssetDuplicateRecord*> Record(AssetId original, Guid kind)`.
  - 처음 찾으면 원본 대표 객체(묶음이 열어 둔 원본 — G2)의 타입에서 기록 hook(`AssetTypeHooks::duplicateRecord` — 새 칸, base 사슬로 찾음)을 불러 만들고 담아 둔다. 다음부터는 담아 둔 것을 준다.
  - 만드는 중에 같은 열쇠를 다시 찾으면(순환) `Unsupported`와 Error 로그(그 원본 id)다. prefab 구성은 순환할 수 없고, 레벨 기록은 다른 레벨 기록을 읽지 않으므로(G7) 정상 경로에는 없다.
  - 표에 없는 원본은 `InvalidArgument`, hook이 없는 타입은 `NotFound`다.
  - `AssetDuplicateRecord`는 가상 소멸자만 가진 기반이고, 형식은 `kind`를 정한 모듈이 정한다.
  - 기록 hook은 원본만 읽는다. 같은 입력이면 같은 기록이다(결정성 — 복제 hook이 같은 계산을 다시 해도 같다).
- `AssetTypeHookContext::group`(`AssetDuplicateGroup*`)이다. 평범한 복제(Duplicate·Copy Here)는 null이고, hook은 그때 자기만 있는 묶음(표 = 원본 → 사본 하나)처럼 동작한다.
- 수명: 세션 `AdvancedCopy`가 쓰기 구간 동안 쥔다. hook 호출 동안만 hook이 본다.
- 구현 꼴(PA1f3a): 생성자 `(allocator, registry, access, hooks, table, lookup, user)`, 원본 찾기 `AssetDuplicateSourceLookup`(원본 id → 열린 대표 객체, 열리지 않았으면 NotFound). 표 테이블 쪽은 `AssetTypeHookTable::MakeDuplicateRecord(…, group, kind)`(기록 hook 없음 NotFound). hook이 null 기록을 주면 Error 로그와 InvalidArgument다. 실패한 기록은 담아 두지 않는다.
- 원본 bulk 읽기(PA1f3b1): 기록 hook에는 복제 sink가 없으므로 묶음이 원본 패키지 저장소의 bulk를 읽는 길을 가진다. 생성자 끝 인자 `AssetDuplicateBulkReader readBulk`(`Result<Span<const uint8>>(*)(void* user, AssetId original, const BulkDataRef&)` — user는 원본 찾기와 같다. 기본값은 없다: 읽기 길이 없는 묶음은 null을 적는다), `ReadSourceBulk(original, ref)`다. 표 밖 원본 InvalidArgument, 읽기 길 없음 NotFound, 그 밖은 읽기 오류 그대로다. 돌려준 byte는 그 원본 패키지가 열려 있는 동안 유효하다(세션은 쓰기 구간 동안 원본을 열어 둔다 — G2).

**G2 — 원본 열어 두기(EditorBackend 세션).** 기록은 아직 쓰지 않은 원본도 읽으므로, `AdvancedCopy`는 쓰기 전에 묶음의 원본을 모두 연다(이미 열린 것은 그대로). 끝에서 이 호출이 연 것만 닫는다(성공·실패 모두 — A2k 4 "이 호출이 연 원본은 끝에서 닫는다"를 묶음 전체로 넓힌다).
- 묶음은 원본 id로 열린 대표 객체를 찾는 길을 가진다(집합 조회 — 세션이 만든다).
- 여는 중 실패하면 그때까지 연 것을 닫고 그 오류다(report.path는 그 원본).
- 쓰기 차례는 요청 차례 그대로다(기록이 필요할 때 만들어지므로 차례가 필요 없다). `report.copied`·기록 단계도 요청 차례다.

**G3 — Soft 다시 쓰기 표(WorldBody).** `WorldBodySoftRewrite { Span<const PackageAssetRemap> table; }`(`from` 정렬, 하위호환 없음)이다. 개정 175(LZ5c2a2)에서 `WorldBodyRewrite { table; AssetId textCopy; }`로 바뀌었다(textCopy는 사본 에셋 문구 재발급 — [D10](26-Pf7fDuplicate.ko.md)).
- 인코딩은 Soft 값의 id가 표의 `from`이면 `to`로 쓴다. 객체 경로는 그대로다.
- 평범한 복제는 원소 하나인 표(원본 → 사본), prefab revision은 self → `PrefabSelfReference`이고, 묶음 복제 hook은 묶음 표 전체를 넘긴다.
- 표 조회는 공용 `RemapPackageAssetId`(AssetRuntime `PackageAssetRemap.h`)다. writer도 같은 함수를 쓴다.

**G4 — 집합·서비스(AssetDatabase).** `EditorPackageSet::Duplicate`가 묶음 문맥을 받아(`AssetDuplicateGroup*` — null이면 지금과 같음) hook 문맥에 넘긴다.
- 서비스 `AssetDuplicateRequest`에 `group`을 더한다. `group`이 있으면 `remap`은 그 표여야 한다(다르면 InvalidArgument).
- 집합 `Duplicate`는 묶음이 있으면 표가 같은지와 함께 `group->CopyOf(source) == newId`도 본다. 다르면 Error 로그와 InvalidArgument다. 기록 hook은 표의 사본 id로, 복제 hook은 `newId`로 노드 값을 파생하므로 둘이 다르면 기록과 사본이 조용히 어긋난다(PA1f3b1 리뷰).
- 값 그래프 본문 대표의 `Unsupported` 거부(A2k 2)는 단계마다 좁히고 PA1f3c에서 없앤다(16.39.3절).
- 집합의 거부 판정(PA1f3a): 묶음이 없으면 지금처럼 함께 복사한 에셋을 가리키는 모든 의존이다. 묶음이 있으면 Hard 의존 대상이 값 그래프 대표(prefab·레벨) 사본일 때만이다(원본 대표 타입으로 판정 — 원본은 G2로 열려 있다). Soft 의존은 받는다(G3).
- 집합의 거부 판정(PA1f3b3): 묶음이 있으면 집합은 거부하지 않는다. 값 그래프 사본을 Hard로 가리키는 값을 바꿀 수 있는지는 복사하는 대표의 복제 hook이 안다(집합은 대표 타입별 규칙을 모른다). prefab 복제 hook은 기록으로 바꾸고(G6·G7), 레벨 복제 hook은 PA1f3c까지 거부한다: 원본 레벨의 `assetReferences` 대상이 묶음에 있고 그 타입이 값 그래프 대표면 Error 로그(레벨 id·대상 id)와 `Unsupported`다(`entityLevels` 행 거부와 같은 꼴 — 진단 related는 없다). 묶음이 있는데 `assetReferences`에 null 칸(미해결 import를 null로 저장한 Hard 의존 — `dropUnresolved`)이 있으면 그 대상이 묶음 prefab인지 가를 수 없으므로 Error 로그(레벨 id·칸 차례)와 `Unsupported`다(hook은 import id를 보지 못한다. 집합이 다시 읽은 의존 표도 그 import를 잃었다 — PA1f3c가 판정을 배치 원형 id로 옮기며 없앤다). 대상 타입 조회·값 그래프 판정 실패도 Error 로그(레벨 id·대상 id)와 그 오류다. 묶음이 없을 때의 거부는 그대로다.

**G5 — override payload 안 Soft 값(Prefab).** override 값·key·추가 record payload는 wire byte라 writer도 G3도 그 안을 보지 못한다(PrefabOverride.h — "리플렉션 인코딩은 payload byte 안을 보지 못한다").
- `RewritePrefabOverrideSoftValues(set, table)`를 더한다(`CollectPrefabOverrideSoftValues`의 짝 — 같은 걷기로 payload 안 Soft 값의 AssetId 16 byte를 제자리에서 바꾼다).
- 복제 hook은 사본 칸의 override 집합(prefab 자기 `overrides`, `nested[i].overrides`, 레벨 배치 `overrides`)에 묶음 표로 부른다.
- **빈틈 고침**: 평범한 복제도 원소 하나인 표로 부른다. 지금은 payload 안 자기 참조가 원본을 가리킨 채 남는다(의존 표는 writer가 사본으로 바꾸므로 값과 의존이 어긋난다).
- 바꾸기 부품(PA1f3a):
  - ObjectSerialization `RewriteWireSoftReferences(scratch, wireType, Span<uint8>, remap, user)`: `ScanWireSoftReferences`와 같은 곳(Set 원소·Map 키 포함)의 Soft asset 16 byte를 제자리에서 바꾼다(byte 수 그대로). 컨테이너 원소 차례는 옛 값 기준으로 남는다(wire는 차례를 요구하지 않는다).
  - 바꾸기 콜백은 모두 `(user, asset)` 차례다(ObjectSerialization `WireSoftRemap`, `EntityRemapAssets::softAsset`). Prefab 콜백 꼴도 `WireSoftRemap`을 그대로 받는다(옮기는 adapter가 없다).
  - Prefab `RewritePrefabOverrideSoftValues`는 표 꼴과 콜백 꼴 둘이다. Soft 종류 key가 바뀌면 `keys`를 다시 정렬하고, 같은 항목 둘이 되면 InvalidArgument다(차례 비교는 모듈 안 `ComparePrefabKeyOverride` 하나).
  - 레벨 배치 overrides는 배치 hook `apply`가 고친다: `EntityRemapPlacementHook::apply(scratch, const EntityRemapAssets*, element, fresh, table)`로 바꾸고(G9의 `assets` 인자를 PA1f3a로 당김), `EntityRemapAssets::softAsset(user, asset)`(null이면 바꾸지 않음)을 레벨 복제 hook이 채운다.
  - prefab 복제 hook은 사본 칸에 자기 `overrides`를 더한다(`PrefabCopyFields`). variant·빈 prefab도 payload를 바꿨으면 본문 없는 길(칸·revision만)로 쓴다. payload를 바꾼 variant에 본문이 있으면(설계상 없다) Error 로그와 Unsupported다.

**G6 — prefab 기록(PrefabEditor).** `PrefabDuplicateRecordKind`, 형식 `PrefabDuplicateRecord`(PrefabEditor 공개)다. 기록 hook이 원본 prefab에서 센다. 복제 hook(16.34.2절 D8)과 같은 계산 부품을 쓴다.
- `nodes`: 원형 NodeGuid 대응(옛 → 새, 선언 subobject 포함 — D5의 노드 대응). variant는 비었다(variant 주 층은 다시 매기지 않는다 — D2).
- `entities`: 원형 지역 Entity 대응(옛 → 새, `from` 정렬)이다. 본문 Actor(D1)와 중첩 펼친 값(D2·D3)이다(D3의 `issued` — 더한 Component 노드는 Entity가 없어 들지 않는다). 본문 없는(중첩만) prefab은 틀 대응에서 센 중첩 펼친 값이다. variant는 비었다.
- 구현 꼴(PA1f3b1): 공개 헤더 `PrefabEditor/PrefabDuplicateRecord.h`. `nodes`·`entities`는 `EntityRemap` 표(Guid → Guid, `from` 정렬·중복 없음)다. 복제 계산은 쓰기 없는 부품 하나(`PreparePrefabCopy` — 원본 읽기·revision 대조·다시 매기기·사본 본문·사본 칸·사본 revision)로 나누고, 복제 hook은 그 결과를 sink에 쓰고 기록 hook은 그 결과에서 표를 뽑는다(같은 계산이라 같은 값 — 결정성). 기록 hook의 본문 읽기는 `AssetDuplicateGroup::ReadSourceBulk`다. 기록 hook이 계산에 실패하면 Error 로그(원본 id·오류)를 남기고 그 오류를 돌려준다(묶음 `Record`는 hook 오류를 로그하지 않고, 복제 경로와 달리 sink 진단도 없다).
- `resolvedRevision`: 사본의 Editor 구성 해석 키(`ComputePrefabResolvedRevision`)다(PA1f3b3 — 쓰는 곳 G7 `baseRevision`과 함께).
  - 입력은 사본 `contentRevision`(G8), 표(원본과 같다 — D5), 기준 키·참조 키다. 참조 키 차례는 구성 구조 차례(nested 차례 → overrides.added 차례 → nested[i].overrides.added 차례 — PrefabRevision.h)라 사본 id로 바뀌지 않는다.
  - 기준·참조 prefab이 묶음에 있으면 그 기록의 키, 없으면 지금 원형 키다(PrefabResolve의 키 걷기를 그대로 쓴다 — 새로 짜지 않는다).
  - 구현 꼴(PA1f3b3): `PrefabDuplicateRecord::resolvedRevision`(ContentHash)이다. 복제 계산 부품(`PreparePrefabCopy`)이 묶음이 있을 때 센다(복제 hook과 기록 hook이 같은 값 — 결정성).
    - 자식 키: 저장 전 판정 걷기 `CheckPrefabResolveChain`에 끝 인자 `PrefabChainKeys* keys = nullptr`(Prefab 공개)를 더한다. 걷기가 성공하면 `keys->root`는 뿌리 키, `keys->children`은 뿌리의 직접 자식 행 `PrefabChainChild { AssetId asset; ContentHash key; bool base; }`을 키 참조 차례(기준 → nested 차례 → overrides.added NestedInstance 차례 → nested[i].overrides.added NestedInstance — 같은 prefab이 여러 번이면 그만큼)로 담는다. 실패하면 비운다. 걷기 상태(완료 표)를 그대로 읽는다(키를 다시 세지 않는다).
    - 걷기 입력은 원본 구성(원본 id — 원본 칸)이다. 공급은 복제 hook의 prefab 찾기(원본 `assetReferences`에서 닿는 열린 prefab과 복제하는 prefab 자신 — G7)이고, Package는 대표 객체의 바깥 끝이다. 걷기 실패는 복제 실패다(Error 로그 — 원본 id·단계).
    - 사본 키: `ComputePrefabResolvedRevision(Editor, {사본 contentRevision, 원본 objectCount·bodyTypes·bodySubobjects(사본과 같다 — D5), 기준 키, 참조 키, AppendPrefabAddedTypes(원본 overrides·nested)})`다. 자식 행마다 그 prefab이 묶음에 있으면 기록의 `resolvedRevision`, 없으면 행의 지금 키다. 사본의 직접 자식은 모두 사본 칸이므로 복사 표지는 참이다.
    - 바꿀 것이 없어 조기 반환하는 길(variant·빈 prefab)도 센다. 그때 사본 contentRevision은 원본과 같으므로 사본 키는 원본 키와 같다.

**G7 — 층별 바꾸기 규칙(PrefabEditor·Prefab 배치 hook).** 묶음 prefab을 쓰는 곳은 셋이다: prefab의 중첩 배치(`nested[i]`), variant 자기 집합, 레벨 배치. 원형 구성 걷기(`AddPrefabPlacementEntities` — 14.9절·15.27절)는 층마다 그 층 prefab X를 안다(원형 층, 기준 사슬, 집합이 더한 중첩 인스턴스 층 — 머리는 추가 노드 Guid). 걷기의 층마다 X가 묶음에 있으면 기록 X로 다음을 바꾼다.
- Entity: 층 접두 F의 값 `Derive(F, e)` → `Derive(F', MapX(e))`다(F'는 바뀐 배치의 새 틀 — 레벨 배치는 새 instanceGuid, prefab 중첩은 D2 새 틀, 추가 중첩 층은 바깥 새 틀 ++ 추가 노드 Guid). MapX에 없는 e는 그대로다.
- override 집합 값(SoftEntityId): 층 지역 값을 MapX로 바꾼다. 바깥 값 대응(D4·레벨 `issued`)과 층 대응을 from이 겹치지 않는지 본 합친 표로 한 번에 고친다(겹치면 InvalidArgument — 원본에 이미 frame 겹침이 있다).
- override 주소 `(path, node)`와 `crossReferences[].target.node`: 그 주소의 층 prefab X가 묶음에 있으면 `node` → NodesX(node)다. path(instanceGuid)는 그대로다. 노드 별칭의 `from`은 이미 풀린 층이라 그대로다.
- 배치 `baseRevision`: 원본 배치의 `baseRevision`이 원본 원형의 지금 키와 같으면 기록 X의 `resolvedRevision`으로 쓴다. 이미 낡았으면(다르면) 옛 값 그대로 둔다(원형 바뀜 Warning을 지킨다).
  - 구현 꼴(PA1f3b3): prefab 중첩 배치 `nested[i]`의 지금 키는 G6 자식 행(그 배치의 행)이다. `baseRevision`은 writer가 바꾸지 않는 값이라 사본 칸에 바로 쓴다(사본 revision을 세기 전 — 임시 구성도 그 값을 센다). 바꾼 배치는 묶음 층 대응 수에 든다(조기 반환하지 않는다). 자식 행이 모자라거나 행의 prefab이 `nested[i].prefab`과 다르면 Error 로그(원본 id·차례)와 InvalidArgument다(걷기 결과와 구성이 어긋난 불변식 위반 — 시험 없음). 레벨 배치는 PA1f3c다.
- 배치 `prefab`·`added[k].prefab`·`base` Soft 칸은 writer가 묶음 표로 쓴다(리플렉션 Soft 칸).
- 기록을 만들 수 없으면(순환·조회 실패) 복제가 그 오류로 실패한다(조용히 옛 값을 두지 않는다).
- 사본 안 참조만 묶음을 따른다(복사 표지). 층 X를 가리키는 참조가 사본에 있을 때만 X가 X'다: 복제하는 prefab 자신의 칸(중첩 `prefab`·`base`·자기 집합과 중첩 집합의 추가 중첩)은 사본에 있고, 사본 층 안의 참조는 사본에 있다. 묶음 밖 층(원본 그대로 남는 층) 안의 참조는 원본을 가리킨 채다. 예: O·J만 함께 복사하면 O'는 원본 I를 중첩하고 그 I는 원본 J를 중첩한다(J를 J'로 바꾸지 않는다).
- 구현 꼴(PA1f3b2):
  - 걷기 결과는 지역 값 쌍이다: `AddPrefabPlacementEntities(assets, group, placement, Array<EntityRemap>& out)`(PrefabEditor 안 부품). `group`(`AssetDuplicateGroup*`)이 null이면 모든 쌍이 `v → v`다. 레벨 배치 hook은 PA1f3c까지 null로 부르고 `from`만 쓴다(PA1f3c에서 G9 콜백으로 잇는다).
  - 걷기 일은 복사 표지를 가진다. 뿌리 일(배치 prefab)과 배치 자기 집합의 추가 중첩은 참이다. variant 층이 쌓는 기준과 variant 자기 집합의 추가 중첩은 `표지 && 그 variant가 묶음에 있음`이다. 묶음 밖 층이 쌓는 중첩·중첩 집합의 추가 중첩은 거짓이다.
  - 표지가 참이고 prefab X가 묶음에 있고 variant가 아니면 기록 X(`Record(X, PrefabDuplicateRecordKind)`)의 `entities` 쌍 `e → e'`마다 `Derive(prefix, e) → Derive(prefix, e')`를 더하고 X 아래로 걷지 않는다. 기록이 X의 본문 Actor·중첩 펼친 값·집합 주소 상위 집합을 이미 담는다(X의 기록 hook도 같은 걷기를 묶음과 함께 한다). 층 접두는 바꾸지 않는다: 묶음 밖 층의 틀은 그대로이고 묶음 층은 기록이 덮는다(`Derive`는 접기라 `Derive(F ++ G, m) = Derive(F, Derive(G, m))`).
  - 그 밖의 일은 지금처럼 걷고 `v → v`를 더한다(variant는 기준을 같은 접두로 쌓고 자기 집합 주소를 더한다 — variant 기록은 빈 표이므로 기준 층이 묶음이면 그 기록이 맞춘다).
  - 기록을 얻지 못하면 Error 로그(배치 instanceGuid·prefab id·오류)와 그 오류다.
  - 합치기: `from` 정렬 뒤 같은 쌍은 하나로 둔다. 같은 `from`에 `v → v`(상위 집합 값 — 예: variant 집합 주소가 기준 층 노드를 가리킴)와 `v → v'`(v' ≠ v)가 함께면 바뀐 쪽을 쓴다. 바뀐 값이 서로 다르면 Error 로그와 InvalidArgument다.
  - 중첩 틀 다시 매기기(D3)는 쌍으로 센다: `Derive(옛 틀, v) → Derive(새 틀, v')`. 그래서 본문 SoftEntityId(D4 `deriveExpanded`)·다른 배치를 가리키는 중첩 집합 값(바깥 꼴 `Derive(틀, v)`)·기록 `entities`가 층 대응을 따른다.
  - 중첩 집합 안에서 그 배치 자신을 가리키는 값은 배치 지역 꼴(`v` — 틀 없음)이다(예: 추가 중첩 G 노드를 가리키면 `Derive([G], e)`). 그래서 배치마다 걷기 쌍 중 바뀐 것(층 지역 대응 `v → v'`)을 바깥 대응 표와 합친 표로 그 배치 집합을 고친다(`RemapPrefabCopySets`가 배치별 지역 대응을 받는다). 합친 표에서 `from`이 겹치면(지역 값과 바깥 꼴 값이 같음) Error 로그와 InvalidArgument다(원본에 이미 frame 겹침이 있는 것과 같은 불변식 위반 — 시험 없음). 레벨 배치(PA1f3c)도 같다: 배치 자기 집합의 지역 값은 그 배치 걷기 쌍으로 고친다.
  - 주소 node: 주소 층 찾기 `FindPrefabAddressLayer`(PrefabEditor 안 부품)가 (출발 prefab, 표지, path)에서 그 주소 node가 속한 층 prefab T(기준 사슬 끝의 본문 있는 prefab)와 T의 표지를 찾는다. 표지가 참이고 T가 묶음에 있으면 node → 기록 T `nodes`(없으면 그대로)다.
    - 출발: `nested[i].overrides`는 `nested[i].prefab`, variant 자기 집합은 `base`, `crossReferences[].target`과 노드 별칭 `to`(`toPath`가 있을 때)는 복제하는 prefab 자신(path가 비면 D5가 이미 바꿨으므로 건너뛴다). 표지는 모두 참이다. 그래서 층 찾기의 prefab 찾기에 복제하는 prefab 자신을 넣는다.
    - 차례: 주소 node는 걷기(D3 틀 다시 매기기·variant 값 표)가 원본 주소로 옛 값을 센 뒤에 바꾼다(먼저 바꾸면 상위 집합 값의 `from`이 새 값이 된다).
    - path 한 걸음 g: 지금 층을 기준 사슬 끝 T까지 따라간 뒤(variant를 지날 때 표지 규칙은 걷기와 같다), T의 `nested`에서 instanceGuid g를 찾고, 없으면 사슬 variant 집합·지금 집합의 추가 중첩 인스턴스(추가 node Guid g, 그 주소 path가 지금까지의 path)를 찾는다. 다음 층 표지는 걷기와 같다(본문 있는 층 T의 중첩은 `지금 표지 && T가 묶음에 있음`, 집합의 추가 중첩 후보는 그 집합의 표지 — 배치 자기 집합이면 참).
    - 접두 별칭: g가 T의 `nested`와 후보에 모두 없으면 T의 `pathAliases` 가운데 남은 경로(g부터)의 접두인 가장 긴 `from`(길이 2 이상)을 `[to]`로 바꿔 같은 걸음을 다시 찾는다. 원형 찾기(`PrefabArchetype::FindPathAlias`)와 같은 규칙이다. 별칭마다 경로가 줄어 끝난다. 한 층 풀기 전에 저장된 바깥 집합의 옛 주소 `([N, M] ++ p, X)`가 이 길로 `([M'] ++ p, X)`의 층을 찾는다. 주소 path는 그대로 둔다(node만 바꾼다).
    - 별칭으로도 못 찾으면(원형에서 사라진 가지) node를 그대로 둔다(고아 주소는 저장·적용이 이미 보고한다). 사슬·걸음 도중 prefab이 열려 있지 않으면(구성 대상은 모두 열린 Hard 의존이다 — 걷기 strict와 같다) Error 로그와 NotFound다.
    - 추가 노드 행(`archetypeNodes` 뒤)의 node는 추가 노드 Guid라 바꾸지 않는다. 노드 별칭 `from`도 그대로다(G10).
    - 합치기 충돌(바뀐 값이 서로 다른 같은 `from`)은 원본 구성에 이미 frame 겹침이 있을 때만 생긴다. 저장이 겹침을 거부하므로 정상 prefab으로는 만들 수 없고, 기존 "중첩 배치 펼친 Entity가 같다" 거부와 같은 불변식 위반으로 둔다(시험 없음 — 부품이 PrefabEditor 안이다).
  - variant(본문 없음)도 기준 사슬·자기 집합 주소 층·추가 중첩이 사본 안 묶음 prefab에 닿으면 조기 반환하지 않고 자기 `overrides`를 고친다: 주소 node(위 규칙), SoftEntityId 값(기준을 뿌리 일로 한 걷기 쌍 중 바뀐 것 — 층 지역 값 표, 바깥 값 대응은 없다), 사본 revision(G8).

**G8 — 사본 revision(PrefabEditor).** 사본 `contentRevision`(D6)은 쓰일 값으로 센다.
- 대표 칸은 원본 id로 둔다(writer가 바꾼다 — 칸에 사본 id를 미리 쓰면 writer가 "to가 바꾸지 않은 import id"로 거부한다, A2k 1). 셀 때만 묶음 표·기록을 적용한 임시 구성(기준 id, nested `prefab`·`baseRevision`·틀·집합, `overrides.added` prefab, payload)을 쓴다.
- 정규화(`ComputePrefabNormalizedRevision`)는 self 대신 표를 받는다: 원본 → `PrefabSelfReference`, 다른 묶음 원본 → 그 사본 id다(G3와 같은 표 꼴).
  - 꼴(PA1f3a로 당김): 끝 인자 `Span<const PackageAssetRemap> group = {}`다. 비었으면 지금처럼 `{self → PrefabSelfReference}`다. 있으면 묶음 표를 복사해 `from == self` 행의 `to`를 `PrefabSelfReference`로 바꾼다(self가 표에 없으면 `from` 정렬 자리에 넣는다).
  - 복제 hook은 사본 revision을 셀 때 본문 인코딩과 같은 표(`softTable`)를 넘긴다. 그래서 본문 Soft 값이 묶음의 다른 사본을 가리켜도 사본 revision이 사본을 열어 다시 센 값과 같다(다시 복제할 때 DuplicateStale이 아니다).
- 임시 구성 칸(PA1f3b2): `PrefabCompositionView`의 사본 쪽 칸 중 Soft id인 `base`, `nested[i].prefab`, `overrides.added[k].prefab`, `nested[i].overrides.added[k].prefab`을 묶음 사본 id로 바꾼 사본을 셀 때만 쓴다(칸 자체는 원본 id — writer가 바꾼다). 묶음 밖 id는 그대로다. 본문 있는 길(정규화)과 본문 없는 길(`ComputePrefabContentRevision`) 모두 같다. `baseRevision`은 사본 칸에 바로 쓰므로 임시 구성도 그 값을 센다(PA1f3b3 — G7).
- 그래서 사본을 열어 다시 저장해도 revision이 그대로이고, 사본을 다시 복제할 수 있다. 이 계산은 기준·중첩이 묶음에 없어도 본문 Soft 값·추가 중첩·payload가 묶음을 가리키면 필요하다(variant 조기 반환도 그때는 건너뛰지 않는다).

**G9 — 레벨 사본(LevelAssetsEditor).** 레벨 기록 `LevelDuplicateRecordKind`(`LevelDuplicateRecord` — LevelAssetsEditor 공개)는 `entities`(그 레벨 복제의 Entity 대응 `issued` — Actor D4.2·배치 펼친 값)다. 기록 hook이 원본 레벨에서 센다(prefab 기록만 읽는다).
- 배치 다시 매기기(G7)는 배치 hook API로 한다. `EntityRemapPlacementHook::apply`가 `const EntityRemapAssets*`를 받고, `EntityRemapAssets`에 묶음 조회 콜백(`record(user, AssetId prototype)` — 불투명 user, World는 AssetRuntime을 모른다)을 더한다.
- 다른 레벨 Entity 값(같은 레벨 값이 아닌 SoftEntityId): 대상은 `entityLevels` 행의 `level`이 정한다. 행의 레벨이 묶음에 있으면 값 E를 그 레벨 기록의 대응으로 바꾸고(MapL(E) — 없으면 그대로), `entityLevels`를 바꾼 값으로 다시 만들어 정렬해 `ReplaceFields`로 쓴다(행 `level`은 writer가 쓴다). UE는 경로를 고치고 Actor 이름을 지키므로 참조가 사본 Actor로 이어진다 — 같은 결과다. 행이 묶음 밖이면 지금처럼 그대로다.
- 본문 Soft 값은 G3 묶음 표다.
- 구현 꼴(PA1f3c1 — 레벨 배치):
  - 묶음 조회는 콜백 대신 불투명 포인터 `EntityRemapAssets::group`(`void*` — `AssetDuplicateGroup*`, null이면 평범한 복제)이다. 걷기·주소 층 찾기·기록 읽기가 모두 묶음을 받으므로 콜백 하나로 줄일 수 없고, 기록 형식도 World가 모른다. 레벨 복제 hook이 `context.group`을 넣는다.
  - 배치 hook `derive`: 걷기(`AddPrefabPlacementEntities`)를 묶음과 함께 한다. 표지가 참이고 묶음에 있는 prefab 층(뿌리·가지)을 찾지 못하면(NotFound·null 찾기 결과) Warning(id 유지)이 아니라 Error 로그(배치 instanceGuid·prefab id)와 실패다(G2가 묶음 원본을 열어 두므로 불변식 위반이다 — 미해결 import를 버린 레벨도 여기서 막힌다). 그 밖의 못 찾음은 지금처럼 Warning이다.
  - 배치 hook `apply`(묶음이 있을 때): 차례는 값 → 주소 → `baseRevision`이다(값은 옛 주소로 센 걷기 쌍을 쓴다).
    - 값: 걷기를 다시 해 바뀐 지역 쌍(`v → v'`)을 `table`(레벨 꼴 대응)과 합친 표로 배치 자기 집합을 고친다. 합친 표에서 `from`이 겹치면 Error 로그와 InvalidArgument다(prefab 중첩 배치의 `RemapPrefabCopySets`와 같은 규칙 — 시험 없음).
    - 주소: 집합 주소 node를 주소 층 찾기(출발 = 배치 prefab, 표지 참)로 바꾼다. prefab 복제 hook의 `RemapGroupSetAddresses`·`RemapGroupAddressNode`·`MapGroupPrefabNode`를 PrefabEditor 안 공용 부품(`PrefabPlacementEntities.h`)으로 옮겨 같이 쓴다.
    - `baseRevision`: 배치 prefab P가 묶음에 있고 원본 값이 기록 P의 `sourceRevision`(원본 P의 지금 Editor 해석 키)과 같으면 기록 `resolvedRevision`이다. 다르면(이미 낡음) 그대로다.
  - 기록 `PrefabDuplicateRecord::sourceRevision`(ContentHash)을 더한다. 복제 계산 부품이 묶음이 있을 때 G6 걷기의 뿌리 키(`keys.root`)로 채운다(모든 길 — 조기 반환 포함).
  - 레벨 복제 hook의 묶음 거부 중 값 그래프 Hard 대상 거부와 `assetReferences` null 칸 거부를 없앤다(배치 원형 판정이 배치 hook으로 옮겨 간다). `entityLevels` 묶음 레벨 행 거부는 PA1f3c2까지 둔다.
  - prefab 찾기(리뷰 반영): 레벨 Hard 의존은 배치 `prefab`과 배치 집합의 추가 중첩만 담고 그 기준·중첩 prefab은 담지 않는다(본문 Soft 쓰임에서 만든 직접 의존). 그래서 배치 hook은 걷기·주소 층 찾기에 레벨 찾기에서 닿는 prefab의 Hard 닫힘(PrefabAsset `assetReferences`를 따라감 — prefab 복제의 `CollectPrefabCopyAssets`와 같은 부품, PrefabEditor 안 공용으로 옮김)을 쓴다. 닫힘에 없으면 레벨 찾기 결과 그대로다. 평범한 복제의 걷기도 같은 찾기를 쓴다(중첩·기준 prefab 층이 Warning 대신 다시 매겨진다). 이것이 없으면 배치 집합 주소가 중첩 층을 가리킬 때 주소 층 찾기가 실패하고(묶음과 상관없이), 묶음 variant의 기준을 못 찾아 엄격 걷기가 실패했다.
  - 걷기 한도(깊이·폭·순환) 초과는 묶음 층에서도 Warning이다: 펼치기도 같은 한도에서 그 가지를 펼치지 않으므로 다시 매길 사본 값이 없다.
- 구현 꼴(PA1f3c2 — 레벨 기록·다른 레벨 값):
  - 기록: `LevelDuplicateRecord`(LevelAssetsEditor 공개 `LevelDuplicateRecord.h`, kind `LevelDuplicateRecordKind`)의 `entities`는 원본 레벨 복제의 Entity 대응(Actor·배치 펼친 값 — from (high, low) 정렬)이다. 다른 레벨 값 대응은 담지 않는다.
  - 복제 계산을 쓰기 없는 부품 둘로 나눈다: 원본 칸 읽기(본문 ref·표·`entityLevels` 행 사본·Hard 의존)와 임시 Registry 다시 매기기(더할 대응을 받고, 다시 인코딩은 고를 수 있다). 복제 hook은 sink로, 기록 hook은 `ReadSourceBulk`로 본문을 읽는다. 배치 hook은 둘 다 묶음과 함께 걷는다(같은 값).
  - 기록 hook은 다시 인코딩하지 않고(표 대조도 없다 — 그 레벨 복제가 한다) 다른 레벨 값 대응 없이 센다. 그래서 레벨 기록은 다른 레벨 기록을 찾지 않고 L1↔L2 순환이 없다. 묶음이 없으면 Error 로그와 InvalidArgument, 모르는 kind는 NotFound, 계산 오류는 Error 로그와 그 오류다(prefab 기록 hook과 같다).
  - 복제 hook(묶음이 있을 때 — 리뷰 반영): 다른 레벨 값 대응은 묶음의 다른 레벨(대표가 LevelAsset인 원본 — 복제하는 레벨 자신은 뺀다) 기록 `entities`를 합친 표다(to가 빈 Guid인 항목은 뺀다, from 정렬). 행이 아닌 합친 표로 정하는 까닭: 저장은 리플렉션 값에만 행을 만들어 배치 override payload 안 다른 레벨 Entity 값에는 행이 없다(PA1f3c4) — 행으로만 정하면 같은 값을 가리키는 리플렉션 값이 있을 때만 payload 값이 바뀐다. 원본 대표는 `AssetDuplicateGroup::Source`(묶음 원본의 열린 대표 객체 — 표 밖 InvalidArgument, 찾기 오류 그대로)로 찾고 LevelAsset이 아니면(TypeMismatch) 건너뛴다. 찾기·기록 오류는 Error 로그와 복제 오류다. 합친 표의 from이 겹치면(두 레벨이 같은 Entity — 정상 데이터로는 없다) Error 로그와 InvalidArgument다. 합친 표는 `deriveExpanded`로 다시 매기기에 더한다(리플렉션 SoftEntityId 값과 배치 원소 payload 값이 같은 표로 바뀐다).
  - 행: 행 레벨이 묶음에 있고 복제하는 레벨 자신이 아니면(자기 행은 지역 대응이 바꾼다) 합친 표로 행 entity를 바꾼다. 표에 없는 entity(지워진 Actor — 낡은 행)는 그대로이고 행 레벨은 writer가 사본 id로 쓴다.
  - 비용: 묶음의 레벨마다 기록 하나(본문 해석 한 번)를 더 센다(묶음이 기록을 담아 둔다). 기록 경로는 행을 옮기지 않는다.
  - 행 entity를 바꿨으면 행 표를 (high, low) 순으로 다시 정렬해 `ReplaceFields`로 쓴다(LevelAsset `entityLevels`를 맞바꾸는 칸 — `PrefabCopyFields`와 같은 꼴, Restore 실패는 Error 로그와 Fatal). 행 `level`은 원본 값으로 두고 writer가 묶음 표로 사본 id를 쓴다. 바꾼 행이 없으면 칸을 주지 않는다. 다시 정렬한 행 entity가 겹치면(정상 데이터로는 생기지 않는다) Error 로그와 InvalidArgument다.
  - 미해결 경고는 바꾼 행 표로 센다. `entityLevels` 묶음 레벨 행 거부(Unsupported)를 없앤다. 묶음 없는 복제는 지금과 같다.

- 구현 꼴(PA1f3c4 — 배치 payload Entity 값의 `entityLevels` 행):
  - hook 칸(LevelAssetsEditor — Soft 값 hook N3과 같은 꼴): `LevelPlacementEntityValue{value, placed}`, `LevelPlacementEntityValuesHook::collect(allocator, element, out)`, 확장 종류 `LevelPlacementEntityValuesExtension`, `RegisterLevelPlacementEntityValues(table, elementType, hook)`(0 타입·collect null InvalidArgument, 표의 등록 오류 그대로), `CollectLevelPlacementEntityValues(allocator, table, placements, out)`(빈 원소 건너뜀, hook 없는 타입은 타입마다 Warning(원소 수)과 건너뜀 — 그 payload 값은 행을 얻지 못한다, hook 오류는 Error 로그와 그 오류). `value`는 payload에 담긴 값이고 `placed`는 그 값이 원소가 펼친 노드일 때의 World 값이다(prefab 배치는 `PrefabInstanceEntity(instanceGuid, entityFrame, value)` — 펼치기의 `RemapEntities`가 노드 값만 이 꼴로 바꾸고 나머지는 그대로 두므로 payload 값은 둘 중 하나로 풀린다). 펼침이 없는 원소 타입은 `placed = value`다. 빈 Guid 값은 내지 않는다.
  - PrefabEditor `RegisterPrefabPlacementEntityValues(table)`(`PrefabPlacementEntityValues.h`): 걷는 곳은 `RemapPrefabOverrideSetEntities`와 같다(값 항목 — 끝 필드가 `SoftEntityId::entity`인 wire Guid는 그 값, 아니면 payload 안 SoftEntityId record, key 항목 값, 추가 노드 record — 복제가 바꾸는 값과 저장이 행을 만드는 값이 같은 집합이다). 공용 부품 `CollectPrefabOverrideSetEntities(scratch, set, out)`(`prefab_editor_detail` — payload를 scratch에 복사해 기록 콜백으로 걷는다, 집합은 바꾸지 않는다, 순서·중복 자유. Record를 담을 수 없는 단일 값 wire(Bool·수·Guid·String·Bytes·SoftObjectReference·Text)는 복사하지 않고 건너뛴다 — 끝 필드 Guid는 위 leaf 갈래가 본다, 모르는 tag는 걷기에 넘긴다(리뷰 반영)). 원소가 PrefabPlacement가 아니면 TypeMismatch다. 제품 hook 묶음(`RegisterProductTypeHooks`)이 Soft 값 hook 다음에 건다.
  - 저장(LevelPackage 4.4절 채우기): Soft 값·타입 수집과 같은 Level 접근에서 값을 모은다. 값마다 `placed` Actor가 이 Level에 있으면(배치 지역 값 — 펼친 노드) 뺀다. 아니면 `value` Actor가 이 Level에 있으면(레벨 꼴 같은 Level 값 — 다른 배치의 펼친 Actor 포함) 뺀다. 남은 `value`를 `crossLevelEntities`와 합쳐((high, low) 정렬·중복 없음) 지금의 행 만들기(World 찾기 → 이전 행 → 경고)를 돈다. 그래서 payload 값도 대상이 상주하지 않으면 이전 행을 이어 쓰고, 둘 다 없으면 `unresolvedEntityLevels`에 든다. 경고 문구는 값이 다른 레벨 것이라 단정하지 않는다(리뷰 반영 — 아래 한계의 지역 값도 같은 경고다): "Level {Level} has a reference to entity {Entity} that is not in a loaded level and has no saved level; it resolves only when the level that holds it is loaded".
  - 알려진 한계: 펼치지 못한 배치(실패·한도)의 지역 값과 원형에서 사라진 노드를 가리키는 지역 값은 이 Level에서 찾지 못해 "대상 레벨 모름" 경고에 든다(행은 없다 — 값이 풀리지 않는 것은 배치 실패·고아 경고가 이미 알린다). 펼치지 않고 지역 값을 가르려면 원형 노드 표가 있어야 해서 저장이 prefab 해석에 기대게 된다 — 두지 않는다. UE도 액터 Soft 경로의 대상 맵은 경로 안에 있어 같은 판정이 없다(행은 Rocks 형식의 몫).
  - 쿠킹: 행은 Cooked 본문 `crossLevelEntities` 또는 쿠킹한 배치 원소의 payload 값(`value` — 재인코드가 Soft 값과 함께 같은 hook 표로 모은다, 재인코드 칸 이름은 두 hook에 같이 쓰므로 `LevelRecodePlacements::hooks`다)에 있는 entity만 둔다. 표에 Entity 값 hook이 없는 원소 타입은 저장과 같은 Warning이고 그 payload 값 행은 빠진다. 저장이 행을 다른 Level 값에만 만들었으므로 쿠킹은 같은 Level 판정을 다시 하지 않는다. 쿠킹 재인코드의 값 모으기 오류는 Error 로그와 쿠킹 실패다(Soft 값 모으기와 같다).
  - 복제: 바꾸지 않는다. PA1f3c2 리뷰 반영의 행 바꾸기(묶음 레벨 행 entity를 합친 표로)가 payload 값 행에도 그대로 맞는다. 평범한 복제의 미해결 경고는 지금처럼 다시 인코딩한 리플렉션 값만 센다.

**G10 — 바뀌지 않는 것.**
- 주소 경로(instanceGuid 사슬)·별칭 `from`·`pathAliases`는 그대로다(사본 원형도 주소 경로가 같다 — D2).
- `layerRevisions`(편집기 저장은 빈 값 — 레벨 쿠커만 채운다)와 cooked 칸(편집 패키지는 빈 값, writer가 쿠킹 패키지 복제를 거부)은 바꿀 것이 없다.
- 묶음 밖 대상(레벨 행·원형)은 지금 동작이다. ID 수정(`FixDuplicateId`)은 지금처럼 hook을 부르지 않는다.

#### 16.39.3 단계

- **PA1f3a**: G1(묶음 문맥·필요할 때 기록·기록 hook 칸), G2(원본 열어 두기), G3(Soft 표), G4(집합·서비스 문맥), G5(payload Soft — 평범한 복제의 빈틈 고침 포함, 배치 hook `apply`의 `assets` 인자). 레벨·prefab 본문의 Soft 값이 묶음을 따른다. 아직 다음을 `Unsupported`로 거부한다: 값 그래프 사본이 묶음 prefab·레벨을 Hard 의존으로 가리킴(집합 — PA1f3b·c 전), 레벨 사본의 `entityLevels` 행이 묶음 레벨을 가리킴(레벨 복제 hook과 Error 로그 — 행 대상은 Soft 의존이라 집합이 다른 Soft 값과 가를 수 없다, PA1f3c 전). G8 중 정규화가 표를 받는 부분은 PA1f3a다(리뷰 반영 — 본문 Soft 값이 묶음 사본을 가리키면 사본 revision이 어긋났다). 임시 구성(중첩·기준·추가 중첩·payload를 묶음 기록으로 바꾼 구성)으로 세는 나머지는 PA1f3b다.
- **PA1f3b**: G6·G7(prefab 쪽 — 중첩·variant·추가 중첩 층), G8 나머지. prefab → 묶음 prefab을 받는다. 셋으로 나눈다.
  - **PA1f3b1**: 복제 계산 부품 나누기(`PreparePrefabCopy`), 묶음 원본 bulk 읽기(G1), G6 기록 hook의 `nodes`·`entities`. 집합 거부는 그대로다.
  - **PA1f3b2**: G7 층별 바꾸기(Entity·override 집합 값·override 주소·`crossReferences` node — 중첩 배치·variant 기준 사슬·추가 중첩 층)와 G8 임시 구성 revision. 집합 거부는 그대로다(기록 대응만 시험한다).
  - **PA1f3b3**: G6 `resolvedRevision`, G7 배치 `baseRevision`, 집합이 prefab 사본 → 묶음 prefab Hard 의존을 받는다(레벨 사본 → 묶음 prefab은 PA1f3c까지 거부). 묶음이 있으면 집합 거부를 없애고 레벨 복제 hook이 거부를 맡는다(G4). 걷기의 자식 키 출력(`PrefabChainKeys`)을 더한다.
- **PA1f3c**: G9(레벨 기록·배치·다른 레벨 값). 남은 거부를 없앤다. 셋으로 나눈다.
  - **PA1f3c1**: 레벨 배치가 묶음 prefab 사본을 따른다(배치 hook 묶음 걷기·값·주소·`baseRevision`, 기록 `sourceRevision`). 레벨 복제 hook의 Hard 대상·null 칸 거부를 없앤다.
  - **PA1f3c2**: 레벨 기록과 다른 레벨 값. `entityLevels` 행 거부를 없앤다.
  - **PA1f3c3**: 세션 Advanced Copy 시험(레벨·prefab 묶음, undo·redo).
  - **PA1f3c4**(PA1f3c2 리뷰에서 나온 저장 빈틈): 레벨 저장이 배치 override payload 안의 다른 레벨 Entity 값에도 `entityLevels` 행을 만든다(LevelPackage 4.4절 — 지금은 리플렉션 값만 `crossLevelEntities`에 들어가 payload 값은 행 없이 남고 경고도 없다). 배치 원소 타입 hook이 payload의 Entity 값을 내고(16.39.2절 구현 꼴), 쿠킹이 그 행을 남긴다. 묶음 복제는 PA1f3c2 리뷰 반영으로 행과 상관없이 값을 바꾼다.
  - 레벨 배치 hook은 묶음에 있는 배치 원형을 찾지 못하면 Warning(id 유지)이 아니라 Error 로그와 실패다(묶음 원본은 G2가 열어 둔다 — 못 찾으면 사본이 원본 원형 기준 Entity로 사본 원형을 가리키게 된다).

#### 16.39.4 시험

- AssetRuntime `AssetDuplicateGroup_*`: `CopyOf`, 필요할 때 기록(한 번만 hook), 순환 `Unsupported`, 표 밖 원본 `InvalidArgument`, hook 없음 `NotFound`. `ReadSourceBulk`(PA1f3b1): 표 밖 원본 InvalidArgument, 읽기 길 null NotFound, 읽기 오류 그대로, 성공이면 reader가 준 byte. `Source`(PA1f3c2 리뷰): 표의 원본은 찾기 결과 그대로(닫힌 원본 NotFound), 표 밖·사본 id는 InvalidArgument.
- WorldBody `WorldBody_SoftRewriteTable`: Soft 다시 쓰기 표(여러 항목, 표 밖 값 그대로, 객체 경로 그대로, 결정성).
- Prefab `PrefabOverride_RewriteSoftValues`: 값·key·추가 record payload 안 Soft 값, 표 밖 값 그대로, 손상 payload CorruptData, Soft key 다시 정렬.
- ObjectSerialization `ObjectRecord_RewriteWireSoft*`: Record 안·Set 원소·Map 키 Soft 값을 바꾸고 경로·byte 수는 그대로, remap null InvalidArgument.
- AssetDatabase `AssetDuplicate_Group*`: 묶음 문맥이 hook에 닿는다. `remap`과 묶음 표가 다르면 InvalidArgument. `newId`가 묶음 표의 사본 id와 다르면 InvalidArgument(PA1f3b1 리뷰). 레벨 사본이 묶음의 다른 레벨·일반 에셋을 Soft로 가리키면 사본 본문이 사본 id다. 평범한 prefab 복제의 payload 자기 참조가 사본 id다(G5). 단계별 거부(PA1f3a의 레벨 → 묶음 prefab·묶음 레벨 행은 `Unsupported`, 뒤 단계에서 받음으로 바뀜). PA1f3b3부터 묶음이 있으면 값 그래프 대표 사본을 Hard로 가리켜도 집합이 받는다(hook이 판정 — 시험 hook은 받는다).
- EditorBackend `EditorAssetSession_AdvancedCopyOpensSources`: 닫힌 원본 여럿이 쓰기 동안 열리고 끝에서 닫힌다(성공, 연 뒤 복제 실패, 여는 중 실패 — report.path는 그 원본). 열려 있던 것은 그대로다.
- PrefabEditor `PrefabAsset_GroupDuplicateBodySoft`(PA1f3a): 본문 Actor의 Soft 칸이 B를 가리키는 P와 B를 함께 복사한다. P' 본문은 B'를 가리키고, P' revision이 P' 본문을 다시 정규화해 센 값과 같고, P'를 다시 복제할 수 있다. 평범한 복제 payload 자기 참조(G5)는 `PrefabSoftValues_DuplicateRewritesSelfPayload`다. 사본 revision은 `PrefabSoftValues_*` 시험에서 구성으로 다시 센 값과 맞춘다.
- PrefabEditor `PrefabDuplicateRecord_*`(PA1f3b1): 기록 `nodes`가 사본 nodeInfo와 행마다 맞고(선언 subobject 포함), `entities`가 사본 본문 Actor Entity·중첩 펼친 값과 맞는다(실제 사본에서 읽어 대조 — 본문과 중첩이 함께 있는 prefab 포함). variant는 빈 표다. 본문 없는 prefab은 중첩 펼친 값만이다. 같은 묶음에서 두 번 물으면 hook은 한 번이다. 원본 bulk를 읽을 수 없으면 그 오류다(읽기 길 없음 NotFound, 읽기 오류 CorruptData 그대로).
- PrefabEditor `PrefabGroupRemap_*`(PA1f3b2): 집합이 아직 prefab 사본 → 묶음 prefab Hard 의존을 거부하므로 hook 표 `PrepareDuplicate`를 시험 sink(원본 bulk 읽기·바꾼 bulk·칸 받기)로 부르고, 받은 칸을 원본 대표에 `Write` → 값 확인 → `Restore`한다.
  - O가 I를 중첩하고 O·I가 묶음이다: O 기록 `entities`의 중첩 쌍이 `Derive(옛 틀, e) → Derive(새 틀, MapI(e))`다. O' `nested[0].overrides` 주소 node와 `crossReferences` 대상 node(path [I 인스턴스])가 I' 노드다. 고아 주소(I에 없는 node)는 그대로다. 같은 O를 I 없이 기록하면 지금 값이다.
  - variant V와 기준 B가 묶음이다: V' 자기 집합 주소 node가 B' 노드, SoftEntityId 값이 MapB 값이다. V만 묶음이면 바뀌지 않고 조기 반환한다(payload Soft 없음).
  - 배치 자기 집합이 더한 중첩 X가 묶음이다: 추가 node 아래 주소가 X' 노드이고, 같은 배치 안에서 X 노드를 가리키는 지역 값 `Derive([G], e)`가 `Derive([G], MapX(e))`다. 본문 → X 노드 `crossReferences` 대상 node가 X' 노드다(path는 그대로).
  - O가 I를 중첩하고 같은 배치 안 I 노드끼리 가리키는 값(지역 값 `e`)은 `MapI(e)`다. 본문 SoftEntityId(본문 bulk)가 중첩 I 노드를 가리키면 사본 bulk가 `Derive(새 틀, MapI(e))`다.
  - 사슬 O → I → J: 셋 모두 묶음이면 O 기록이 J 층까지 바뀐 값이다. O·J만 묶음이면 I 층·J 층 모두 지금 값이다(복사 표지).
  - 사본 revision이 임시 구성(중첩 prefab = 사본 id)으로 센 값과 같고, 묶음 없는 복제의 revision과 다르다. variant 사본 revision은 기준 = 사본 id로 센 값과 같다. 본문 있는 길의 revision(정규화 + 임시 구성)은 PA1f3b3이 묶음 사본을 다시 복제해 맞춘다(집합이 받은 뒤).
  - O가 I를 중첩하고 본문 객체 참조(PrefabLinkActor strong)가 I 노드를 가리키면 `crossReferences` 대상 node가 I' 노드다(path [I 인스턴스]는 그대로). I 없이 기록하면 O 기록 중첩 쌍이 `Derive(옛 틀, e) → Derive(새 틀, e)`다.
  - 중첩 배치 prefab이 variant V(기준 B)다: V·B가 묶음이면 그 배치 집합 주소·지역 값이 B' 기준이고, B만 묶음이면(V는 원본 그대로) 그대로다(복사 표지).
  - 접두 별칭: I(중첩 J를 slot으로 두고 `pathAliases {[N, M] → slot}`)를 중첩한 O의 집합 주소가 옛 경로 `[N, M]`이면, O·I·J 묶음에서 node가 J' 노드이고 path는 그대로다. I가 묶음 밖이면 그대로다.
  - 노드 별칭 `to`(toPath [J 인스턴스]): 본문과 중첩 J를 가진 O의 별칭 `to`가 O·J 묶음에서 J' 노드다(`from`·`toPath`는 그대로).
- PrefabEditor `PrefabAsset_GroupDuplicate*`(PA1f3b3 — 집합이 받은 뒤 끝까지):
  - 바깥 O가 안쪽 I를 중첩하고 둘을 함께 복사한다. O' 중첩의 `prefab`은 I', `baseRevision`은 I' 원형의 키(열어 센 값과 같다). O' 본문에서 중첩 안을 가리키는 SoftEntityId와 집합 frame 값이 O'를 놓은 인스턴스의 I' 층 객체를 가리킨다. I' 노드를 주소로 둔 override(값·삭제·추가 parent)가 고아 없이 적용된다. `crossReferences` 대상 node도 I' 노드다.
  - variant V와 기준 B를 함께 복사한다. V' 기준은 B', B 노드 주소·값 override가 B' 노드에 적용된다.
  - 집합이 더한 중첩 X를 함께 복사한다. 그 층 값·주소가 X' 기준이다.
  - 셋 사슬(O → I → J)과 I만 빠진 묶음(O·J — O의 중첩 I는 원본 그대로, I 안의 J도 원본 그대로).
  - O'·V'를 평범하게 다시 복제할 수 있다(복제가 사본 본문·구성으로 revision을 다시 세어 저장 값과 대조한다 — 다시 저장과 같은 계산). 원본 배치 `baseRevision`이 이미 낡았으면 사본도 옛 값이다.
  - 기록 `resolvedRevision`이 사본을 연 뒤 원형 키(편집기 원형 캐시)와 같다. 바꿀 것이 없는 variant 기록의 키는 원본 키와 같다.
- PrefabEditor `PrefabResolve_ChainKeys`(PA1f3b3): 기준과 중첩 둘(같은 prefab 두 번 포함)·추가 중첩을 가진 뿌리를 걸으면 `keys`의 뿌리 키가 원형 조회 키와 같고 자식 행이 키 참조 차례(기준 표지 포함)이며 각 키가 그 prefab의 원형 키다(기준·추가 중첩을 더한 뿌리도 행마다). `nested[i].overrides.added` 중첩이 끝 행이고 뿌리 키가 그 키까지 센 값이다. 걷기 도중 실패(없는 prefab을 추가 중첩)와 공급 없음은 키를 비운다.
- PrefabEditor `PrefabAsset_GroupDuplicateLevelRefused`(PA1f3b3 — PA1f3c1이 지우고 `PrefabPlacement_GroupDuplicateFollowsPrefabCopy`가 맡는다): 레벨이 prefab P를 놓고 둘을 한 묶음으로 복사하면 레벨은 `Unsupported`(Error 로그 한 번)이고 사본이 없다. P 사본은 쓴다. 레벨의 `assetReferences` 칸을 null로 바꾸면(미해결 import를 버린 저장과 같은 꼴) 같은 묶음 복사가 null 칸 Error 로그 한 번과 `Unsupported`다.
- PrefabEditor `PrefabPlacement_GroupDuplicateFollowsPrefabCopy`(PA1f3c1 — PrefabPlacementDuplicateTests): 레벨 L이 P(SubobjectActor·SaveActor 두 root) 인스턴스 A·B와 keeper Actor를 둔다. keeper는 A의 펼친 SaveActor를, A의 SaveActor override는 keeper를, B의 SaveActor override는 B 자신의 SubobjectActor(배치 지역 값)를 SoftEntityId로 가리킨다. L·P를 한 묶음으로 복사해(L 먼저) L'를 열면 배치가 P'를 펼치고(배치 실패 없음, 배치 기록의 `baseRevision`이 P' 키), 펼친 Entity가 `DerivePrefabEntityId(새 A, P' 노드 값)`이며 세 값이 모두 사본 쪽 객체를 가리킨다(override 주소가 P' 노드다). L만 복사하면 A'는 P를 펼친다(지금 동작). 레벨의 P 칸을 null로 바꾸고 묶음 복사하면 배치 hook이 Error 로그 한 번과 NotFound다(사본 없음).
- PrefabEditor `PrefabAsset_GroupDuplicateLevelNested`(PA1f3c1 리뷰): Leaf를 중첩한 Holder H를 레벨에 놓고 배치 집합에 중첩 Leaf 노드 값(leafB → leafC — 주소 경로 [중첩 slot])을 둔다. 레벨만 묶음으로 복사해도 성공한다(주소 층 찾기가 Leaf를 닫힘으로 찾는다). 레벨·H·Leaf를 한 묶음으로 복사해 사본 레벨을 열면 값이 Leaf 사본 층 객체에 닿는다(배치 실패 없음, 걷기 Warning 없음). Leaf의 variant V를 놓고 V 배치 집합에 값(leafB → leafC)을 둔 레벨을 레벨·V·Leaf 묶음으로 복사해도 같다(엄격 걷기가 기준 Leaf를 닫힘으로 찾는다).
- LevelAssetsEditor `LevelEditing_GroupDuplicateSoftAndRows`(PA1f3c2로 바뀜): Other Actor를 가리키는 Row를 Other와 함께 복사하면 성공하고, Row' 값과 행 entity가 `DeriveGuid(DuplicatedEntityDomain, Other', e)`, 행 레벨이 Other'다. 두 사본을 열면 값이 Other' Actor에 닿는다. Other 없이 Row만 묶음으로 복사하면 사본 본문 값·행이 그대로다.
- LevelAssetsEditor `LevelEditing_GroupDuplicateCrossLevelCycle`(PA1f3c2): L1 Actor가 L2 Actor를, L2 Actor가 L1 Actor를 가리킨다(순환). L2 먼저 복사해도 두 사본 값이 서로의 사본 Actor이고 행이 사본 레벨이다. L1의 다른 값이 L2에서 지운 Actor를 가리키는 낡은 행은 entity가 그대로이고 행 레벨이 L2'다(미해결 경고 아님 — 행이 있다). 묶음 밖 레벨 L3 Actor를 가리키는 행은 그대로다. Entity를 고정 값으로 두어 바꾼 행이 묶음 밖 행과 차례를 바꾸게 한다(다시 정렬 길을 결정적으로 지난다). 복사 뒤 원본 L1의 메모리 행은 그대로다(Restore). 기록 `entities`가 사본 Actor Entity와 맞고, 모르는 kind로 찾으면 NotFound다. 묶음 bulk 읽기 길이 없으면 L1 복사가 NotFound(기록 hook과 복제 hook의 Error 로그 하나씩)이고 사본이 없다.
- PrefabEditor `PrefabPlacement_GroupDuplicateCrossLevel`(PA1f3c2 — PrefabPlacementDuplicateTests): L이 P 인스턴스 A를 놓고 둘째 레벨 L2의 Actor가 A의 펼친 SaveActor를 가리킨다. L·L2 묶음이면 L2' 값이 `DerivePrefabEntityId(A', P 노드 값)`이고 행 레벨이 L'다. L·L2·P 묶음이면 P' 노드 값이다. 두 사본을 열면 값이 L' 배치의 펼친 Actor에 닿는다. A의 SaveActor override(payload)가 L2 Actor를 가리키면 L' 펼친 SaveActor 값이 L2' Actor다(리뷰 반영). PA1f3c4부터 L 저장이 그 payload 값에 행(L2 Actor, L2)을 만들고, 묶음 복사 뒤 L' 행이 (L2' Actor, L2')다.
- PrefabEditor `PrefabPlacement_SavePayloadEntityRows`(PA1f3c4 — PrefabPlacementEntityRowTests): L이 P 인스턴스 A·B·C와 keeper Actor를 두고 둘째 레벨 R에 Actor를 둔다. A의 SaveActor override는 R Actor(다른 레벨), B의 SaveActor override는 B 자신의 SubobjectActor(배치 지역 값), C의 SaveActor override는 keeper(같은 레벨 값)를 가리킨다. L 저장의 행은 (R Actor, R) 하나다. R을 열지 않은 새 World에서 L을 다시 저장하면 이전 행을 이어 쓴다(경고 없음). 합치기(리뷰 반영): keeper의 리플렉션 값도 R Actor를 가리키고(본문 `crossLevelEntities`와 payload 값이 겹침) 넷째 인스턴스 D의 SaveActor override가 R의 둘째 Actor를 가리키는 장면에서는 행이 둘이고((high, low) 정렬·같은 entity 하나), R을 열지 않은 World에서 다시 저장해도 둘 다 이어진다(경고 없음). A override를 어느 레벨에도 없는 고정 Entity로 바꿔 저장하면 Warning 한 번·`unresolvedEntityLevels` 1이고 그 값의 행은 없다.
- PrefabEditor `PrefabPlacement_EntityValueHookCollects`(PA1f3c4 — PrefabPlacementEntityRowTests): 배치 Entity 값 hook이 override 집합의 값 셋(다른 레벨·배치 지역·같은 레벨 값 — 저장이 거르기 전)을 내고 `placed`가 `PrefabInstanceEntity(instanceGuid, entityFrame, value)`다. hook 없는 표·null 표는 타입마다 Warning 한 번과 빈 결과다. 같은 표에 두 번 등록은 AlreadyExists, collect null·0 타입은 InvalidArgument다. hook에 PrefabPlacement가 아닌 원소를 주면 TypeMismatch다(리뷰 반영).
- PrefabEditor `LevelCook_PlacementPayloadEntityRowKept`(PA1f3c4 — PrefabPlacementEntityRowTests): 배치 payload 값만 다른 레벨 Actor를 가리키는 레벨(같은 장면)을 쿠킹하면 경고 없이(쿠킹 진단과 hook 없음 로그 둘 다) 성공하고 쿠킹 패키지에 그 행이 남는다 — 남은 행이 R에 Soft 의존을 만든다(Cooked 본문 `crossLevelEntities`에는 그 값이 없다). 쿠킹 패키지의 행 자체는 쿠킹 구성 읽기 시험이 생길 때 직접 본다(지금 쿠킹 시험들과 같이 의존 표로 본다). 음성(리뷰 반영): 표에서 Entity 값 hook을 뺀 뒤 쿠킹하면 hook 없음 Warning 한 번이고 행이 빠져 R Soft 의존이 없다.
- PrefabEditor `PrefabPlacement_EntityValueHookFailureStops`(PA1f3c4 리뷰 반영 — PrefabPlacementEntityRowTests): 표의 Entity 값 hook을 실패하는 hook(CorruptData)으로 바꾸면 `CollectLevelPlacementEntityValues`가 Error 로그 한 번과 그 오류를 돌려주고, 레벨 저장이 실패하며(저장 파일은 그대로), 레벨 쿠킹이 "placement references could not be collected" Error 로그와 함께 실패한다.
- PrefabEditor `PrefabPlacement_FailedPlacementLocalValueWarns`(PA1f3c4 리뷰 반영 — PrefabPlacementEntityRowTests, 16.39.2 알려진 한계를 고정): 저장한 L의 배치 셋을 없는 prefab으로 바꿔 쓴 뒤 열면 셋 다 펼치지 못해 보관된다. 저장하면 B의 지역 값만 대상 레벨 모름 Warning 한 번·`unresolvedEntityLevels` 1이고(A의 R Actor 값은 이전 행, C의 keeper 값은 같은 Level), 행은 (R Actor, R) 하나다.
- EditorBackend `EditorAssetSession_AdvancedCopyLevelPrefab`(PA1f3c3 — EditorAssetSessionGroupTests): 세션 hook 표에 제품 hook(`RegisterProductTypeHooks` — 셸과 같은 등록)을 건다. 디스크 프로젝트에 prefab P(SubobjectActor root)와 P 인스턴스 하나를 놓은 레벨 L을 저장해 닫고, L·P를 한 묶음으로 Advanced Copy한다(L 먼저 — undo가 L'가 가리키는 P'를 먼저 지워 peers 길을 지난다). 기록 하나(Duplicate 둘 — 단계 id가 L'·P' 차례)이고, 열린 패키지 수가 호출 전과 같고, 색인에서 L' Hard 의존이 P' 하나다(원본 L은 P). L'를 편집 World에 열면 배치 실패가 없고 첫 배치의 prefab이 P', `baseRevision`이 P' 원형 revision이다(P 키와 다르다). 대조: P'만 Normal로 지우면 L'가 참조해 `ReferencedBy`로 거부된다(기록 그대로). undo는 두 사본을 지우고(원본 그대로) redo는 같은 id로 되살려 L' → P' 의존과 열기 결과가 같다(열린 패키지 수도 그대로). L만 Advanced Copy하면 사본 Hard 의존은 P다. 레벨 Advanced Copy는 Strata 계획이 거르므로(RocksStrata 36.3절 23 — UE와 같다) 세션 API로만 닿는다. 시험이 세션 쓰기 구간 잠금(`AssetWriteScope::Lock()` — const)으로 prefab을 저장하므로 `SavePrefab`·`PrefabApplyInput`·`PrefabMakeVariantInput`의 잠금을 const로 받는다(저장 `EditorPackageSet::Save`·`SaveLevel`과 같다 — 잠금을 바꾸지 않는다).
