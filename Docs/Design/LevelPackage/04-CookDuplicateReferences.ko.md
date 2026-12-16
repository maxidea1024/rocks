# 레벨 패키지 — 4. 쿠킹·복제·참조 규칙

[목차](README.ko.md)

## 4.1 쿠킹

`LevelAsset` 쿠킹 처리기가 본문을 **Cooked 구성으로 다시 인코딩**한다(LP-D11 — 프리팹 cooked 본문과 같은 목적, Prefab 3.6절).

1. 에디터 패키지를 쿠커의 에셋 Registry로 읽는다(Hard 대상도 함께). 쿠킹 대상 걷기는 에디터 패키지의 Dependencies로 한다(10.2절) — Hard는 따라가고 EditorOnly는 따라가지 않는다(2.4절).
2. 본문을 정책 없는 임시 Registry(names pool 있음, Sparks 클래스가 있으면 `LevelScriptRegistryBinder`로 runtime을 묶는다 — 3.7절)로 해석한다(`BeginLevelBody`(Editor) → `ValidateWorldBody` → `CommitLevelBody`, 편입하지 않는다). 임시 Registry는 처리 뒤 버린다.
3. 레벨 저장 검증을 Cooked로 한다(6장 규칙 — 실패는 쿠킹 오류, 진단 이름은 AS 4.6절).
4. `StripEditorOnlyLevelObjects`(6.2절 — 임시 Registry 전처리)가 **EditorOnly 클래스** 객체(`ROCKS_CLASS(EditorOnly)` 상속 — UE `AActor::IsEditorOnly`. 판정은 클래스 플래그 하나 — LP-W5)와 그 부분 트리를 빼고, 그것을 담던 소유 배열(`actors`·`components`)을 원소를 뺀 값으로 고친다(null 원소를 남기지 않는다). 그 뒤 노드는 Include 발견(Cooked)이다.
   - 빠진 객체를 가리키던 weak 참조는 null이 된다. 레벨마다 그 수를 쿠킹 로그 한 줄(Display)로 남긴다.
   - 빠진 객체를 강한 참조로 가리키는 일(소유 배열 밖)이나 EditorOnly가 아닌 Component가 EditorOnly 부모에 붙은 일, EditorOnly Component가 root인 일은 6장 저장 검증이 막는다(그대로 쿠킹하면 `attachParent`가 null이 되어 Transform이 바뀐다 — 편집기 저장에서 먼저 오류로 알린다).
   - Rocks의 EditorOnly는 클래스 단위다. UE의 인스턴스 단위 `bIsEditorOnlyActor`는 없다(1.4절).
5. `EncodeLevelBody`(Cooked): EditorOnly 필드를 쓰지 않고 Cooked 클래스·subobject 기본값 레코드 대비 차이로 쓴다.
6. 의존 표를 다시 만든다(2.4절 표 — EditorOnly 쓰임은 이미 빠졌으므로 `editorAssetReferences`는 비고, 쿠킹 패키지에는 EditorOnly 필드가 없다). 대상이 없으면 쿠킹 경고 `MissingDependency`(2.4절과 같다).
7. 쿠킹 `LevelAsset`을 쓴다. 본문 bulk 배치는 3.4절 표다. `bodyTypes`·`bodySubobjects`는 Cooked 지문이다.

- **Hard 폐포**: `assetReferences`가 import라 쿠커의 대상 걷기(Hard)가 레벨이 쓰는 에셋을 따라간다. 그 대상이 쿠킹 제외(neverCook·EditorOnly 클래스·`/Engine/Editor` — AS 10.5절)면 `NeverCookReferenced` 오류다. EditorOnly 쓰임은 1단계 걷기에서부터 EditorOnly 의존이라 오류가 아니다.
- **cookKey**: 처리기 정체성 판에 더해, 본문 bulk의 콘텐츠 해시와 Cooked `bodyTypes`·`bodySubobjects` 목록을 키 입력에 넣는다. 클래스·subobject 기본값이나 스키마가 바뀌면 그 타입을 쓰는 레벨이 다시 쿠킹된다. 쿠커 키는 색인만 보므로(AS 10.2절 결정 5 — 패키지를 열지 않는다) 본문 타입 목록을 색인 태그로 낸다: `LevelAsset` 태그 hook이 `bodyTypes` 행마다 `Level.BodyType` = 타입 Guid 표준 문자열 태그 하나를 쓰고(Bundle 태그와 같은 꼴), 처리기 `WriteDerivedKey`가 그 태그의 타입마다(Guid 순, 중복 하나) 현재 등록의 스키마 버전·Cooked 클래스 기본값 지문·선언 subobject 기본값 지문(소유 타입 표 순)을 쓴다. 스키마는 쿠커 타입 표 digest도 덮지만 기본값은 export 타입만 덮으므로 이 입력이 필요하다. 미등록·지문 실패 타입은 키를 막지 않고 표지(상태 값과 오류 코드)로 쓴다 — 쿠킹 자체가 그 진단으로 실패한다. 처리기는 지문을 명령 동안 타입별로 기억한다(레벨마다 다시 만들지 않는다).
- **결정성**: 같은 에디터 패키지·같은 타입 등록에서 같은 cooked byte다(시험: 두 번 쿠킹 byte 비교, 다른 프로세스, 편집 World 저장 본문을 임시 Registry로 읽어 Strip → Cooked 인코딩한 결과와 쿠커 결과가 같다).
- **cooked 로드 재검사**: LevelScript LD5(`levelScript` 일관성)는 cooked 로드도 다시 본다(`CorruptPackage` — 출시 빌드도 끄지 않는다). `LevelLoader`가 편입 전에 6장 검증 함수의 cooked 몫을 부른다(3.3절 5단계).
- **배치 참조 행**: Prefab D22의 행(`expandedReferences` — Prefab 14.8절)은 인코딩이 만들고 참조 주체를 graph weak 값(`WeakObjectRef`)으로 담는다(6.11절). 쿠킹은 Strip 뒤 다시 인코딩하므로 번호가 그 인코딩에서 매겨지고, Strip이 뺀 주체·EditorOnly 경로의 행은 Strip이 버린다. 쿠킹 시험(EditorOnly 노드 뒤의 배치 참조가 맞게 풀림)을 둔다.
- **프리팹 배치**: 1차는 배치 기록을 그대로 둔다(Prefab D9 (a)). 배치의 `prefab` Soft 값은 `assetReferences`에 들어가 레벨과 함께 상주한다.
- **PrimaryAsset**: 레벨은 `CookSettings`의 alwaysCook·PrimaryAsset 규칙(타입 `Level`)으로 쿠킹 대상이 된다. 다른 레벨로의 `softReferences`·`entityLevels`는 `cookSoftReferences` 규칙으로 따라간다.
- **LP4a 구현**(2026-12-04): `LevelAssetsEditor/LevelCook.h` `LevelCookProcessor`(`RegisterLevelCookProcessor` — `LevelAsset`에 등록). 에디터 본문을 에디터 Registry의 타입·이름 pool을 쓰는 정책 없는 임시 Registry에 세 단계로 해석해 `EncodeLevelBody(Cooked)`로 다시 인코딩하고, Soft 쓰임을 쿠킹 색인으로 다시 분류해(`ClassifyWorldBodyReferences(LevelReferenceRules())`) Hard 대상은 쿠커 의존 열기(`CookDependencyOpener`)로 연 패키지의 객체로 `assetReferences`(import)에, Soft는 `softReferences`에 둔다. 없는 대상은 쿠킹 경고 `MissingDependency`(Required 쓰임이면 오류). `entityLevels`는 Cooked 본문에 남은 행만, 본문 bulk는 `CookChainedBulkSource`의 Sidecar 배치(sidecar 출력이 없으면 패키지 안). 쓰기는 에디터 객체 필드를 쿠킹 값과 이동으로 맞바꾸고 쓴 뒤 성공·실패 모두 되돌린다. LP4b(2026-12-04): 위 cookKey 항목의 `Level.BodyType` 태그·`WriteDerivedKey`·`WorldTypeFingerprints`. LP4c(2026-12-04): 쿠킹 쓰기의 `WorldObjectSoftReference`(4.3절). LP4d(리뷰 반영, 2026-12-04):
  - **의존 부분집합**: 쿠킹 결과의 의존은 에디터 패키지 Dependencies(색인 항목)의 부분집합이어야 한다 — Hard 행 대상은 에디터 Hard 의존에, Soft 행 대상은 에디터 Hard·Soft 의존에 있어야 한다. 아니면(저장 뒤 대상이 새로 생기는 등 저장한 의존 표가 낡음) 쿠킹 오류 `MissingDependency`(related = 그 대상)와 "레벨을 다시 저장하라"는 오류 로그다. 까닭: 쿠커 대상 걷기·Hard 전파·cookKey는 색인의 에디터 의존만 보므로, 쿠킹이 새 의존을 더하면 그 대상이 매니페스트에 빠지거나 낡은 쿠킹 결과가 재사용된다.
  - **hook 표 하나**: 분류는 쿠킹 문맥 `CookContext::hooks`(실행기가 에디터 패키지 집합의 hook 표로 채움 — 저장·쓰기 검사와 같은 표)를 쓴다. 없으면 `InvalidArgument`다.
  - **되돌리기 실패**: 에디터 객체 되돌리기가 실패하면(관찰자 Registry의 참조 API 할당 실패) 오류 로그를 내고 그 오류를 쓰기 오류보다 앞세워 돌려준다(조용히 넘기지 않는다).
  - **타입 등록소**: 처리기는 할당자만 받고, 등록(`RegisterLevelCookProcessor`)이 처리기 표의 `TypeRegistry`를 건다(제품 commandlet 묶음이 등록 전에는 등록소를 모른다).
  - **제품 등록**: 제품 hook 묶음(`ProductAssetHooks`)이 `LevelAsset` hook을, 제품 쿠킹 처리기 묶음(`ProductCookProcessors`)이 쿠킹 처리기를 등록한다.
  - LP4e(2026-12-04): sidecar 본문 Zstd(02 2.6절 본문 codec — 측정으로 확정).
  - LP4f(2026-12-04 — LP2w 뒤): 해석과 인코딩 사이에 `StripEditorOnlyLevelObjects`(EditorOnly 클래스 Actor·Component를 소유 배열에서 순서를 지키며 뺀다 — 실패는 쿠킹 오류). 쿠킹 저장 검증(3단계 — LP3w 나머지 뒤 2026-12-04): `RecodeBody`가 Commit 뒤·Strip 전에 `ValidateLevelForSave(Cook)`를 돌려 위반이면 위반마다 Error 로그, 쿠킹 진단 = 첫 위반의 같은 이름 `AssetDiagnosticCode`, detail = 위반 수, `InvalidArgument`다. Strip도 같은 검증을 다시 돌려 거부한다(6.2절 — 다른 호출자 보호). 시험 `LevelCook_RejectsCookCheckViolations`(저장 검증을 거치지 않은 본문의 EditorOnly 강한 참조).

## 4.2 복제 — Entity Guid 결정적 다시 매기기

에셋 Duplicate(`EditorPackageSet::Duplicate` — AS 7.1절 17 A2e3b)는 원본 메모리 그래프를 두고 writer 복제 옵션으로 새 파일을 쓴다. writer는 본문 bulk 안을 모르므로, `LevelAsset`의 **복제 hook**이 본문을 새로 만든다(WE-D17, LP-D10).

- **hook 표 확장**: `AssetTypeHookTable`에 복제 hook 칸을 더한다 — `Result<void> (*duplicate)(const AssetTypeHookContext&, AssetId newAsset, AssetDuplicateSink&)`. `AssetDuplicateSink`는 원본 bulk 읽기(`ReadBulk`)와 **복사본에 쓸 bulk 바꾸기**(`ReplaceBulk(ref, raw)` — 원본 패키지·메모리 객체는 바뀌지 않는다), 진단을 준다. Duplicate 서비스가 writer 복제 옵션으로 쓰기 직전에 부른다. hook이 없는 타입은 지금과 같다.
- **LP7a 구현**(2026-12-04): hook 칸 `AssetTypeHooks::duplicate`(`AssetTypeHookTable::PrepareDuplicate` — base 사슬의 가장 가까운 hook), `AssetDuplicateSink`(`ReadBulk` 원본 bulk, `ReplaceBulk(original, raw)` — 같은 bulk 두 번은 InvalidArgument), writer 옵션 `PackageBulkReplacement`(원본 ref 자리에 대체 ref를 쓴다 — 복제 쓰기만, 아니면 InvalidArgument). `EditorPackageSet` 복제 쓰기(ID 수정 제외)가 hook을 부르고 대체 byte를 메모리 원본에 두어 writer에 넘긴다. `LevelAsset` hook 본체(LP7)는 LP7w `RemapEntities` 뒤다.
- **`LevelAsset` hook**:
  1. 본문을 정책 없는 임시 Registry로 해석한다(Editor).
  2. Actor마다 `entityGuid`를, 프리팹 배치(`PrefabPlacement`)마다 `instanceGuid`를 `DeriveGuid(World::DuplicatedEntityDomain, newAsset, 옛 값)`로 바꾼다(`World::DuplicatedEntityDomain = "Rocks.World.DuplicatedEntity.v1"` — `LevelInstanceEntityDomain`과 같은 꼴). 펼친 프리팹 노드의 Entity ID는 `DeriveGuid(instanceGuid, 노드 주소)`라(WorldEditing 2.2절) 배치 Guid를 바꾸면 따라 바뀐다. 옛 값 → 새 값 대응표를 만든다.
  3. 본문의 모든 `SoftEntityId` 값(배열·struct·Map·Optional 안 포함 — 리플렉션 값 방문)을 본다. `entity`가 대응표에 있으면(같은 Level 안 원래 값 — WE-D19) 새 값으로 바꾼다. 다른 Level 값(Entity ID)은 그대로다. `subPath`는 그대로다.
  4. **펼친 프리팹 노드의 파생 값**: 펼친 노드는 Transient라 본문에 없으므로 2단계 대응표에 들어가지 않는다. 같은 Level 값이 펼친 Actor를 가리키면 entity는 파생 값 `DeriveGuid(instanceGuid, 노드 주소)`다(WorldEditing 2.2절). hook은 배치마다 그 프리팹의 노드 주소를 열거해(`PrefabAsset` nodeInfo — 배치의 `prefab`은 `assetReferences`로 이미 읽혀 있다) 옛 파생 값 → 새 파생 값(새 배치 Guid로 다시 계산)을 대응표에 더한다. 프리팹을 읽을 수 없으면(대상 없음) 그 배치의 파생 값은 고치지 못하므로 경고(값 수)를 낸다. 펼친 노드 참조 행(`expandedReferences` — Prefab D22·14.8절)의 대상은 같은 `SoftEntityId` 값이라 3단계·이 단계가 함께 바꾼다.
  5. Editor 구성으로 다시 인코딩해 `ReplaceBulk`로 바꾼다. 타입 표·의존 표는 그대로다(타입·대상이 같다).
- 본문 안 `SoftObjectRef`와 `entityLevels`가 원본 레벨 자신의 AssetId를 가리키면 새 id로 바꾼다(writer 복제 옵션의 규칙을 본문에도 적용).
- **결정성**: 같은 원본·같은 새 id면 같은 byte다. 서로 가리키는 두 Actor는 복제본 안에서 새 쌍끼리 풀린다.
- **한계**: 대상이 이미 지워진 같은 Level 값은 대응표에 없어 옛 값으로 남는다. 원본 레벨이 함께 상주하면 World 색인 대체 조회로 원본의 Actor에 풀릴 수 있다. hook이 그런 값을 경고(값 수)로 알린다.
- **LP7 구현**(2026-12-04): `RegisterLevelAssetHooks`가 `hooks.duplicate`를 단다(`LevelAssetsEditor.cpp` `DuplicateLevel`). 본문 codec이 None이 아니면 `Unsupported`(에디터 본문만), `ReadBulk` → 원본 Registry의 이름 풀을 쓰는 임시 Registry에 `BeginLevelBody`(Editor, `keepUnresolvedEventBindings`, 모르는 타입은 건너뛰지 않는다 — 복제가 데이터를 잃지 않게) → Validate → Commit → `RemapEntities`(노드 = `WorldBodyStage::Nodes()`, issue = `DeriveGuid(DuplicatedEntityDomain, 사본 id, 옛 값)`) → `EncodeLevelBody(..., WorldBodySoftRewrite{원본 id, 사본 id})`(인코딩이 쓰는 Soft 값의 원본 자기 id를 사본 id로 — 쓰임 표 `softUses`는 바꾸기 전 값) → 임시 Registry Shutdown → `ReplaceBulk`. 타입·subobject 지문 표와 `entityLevels`는 대표 에셋 필드라 writer 복제가 옮긴다.
  - **표 일치**: 대표 에셋 필드(`bodyTypes`·`bodySubobjects`·`objectCount`)는 writer 복제가 원본 그대로 옮기는데 본문은 지금 등록으로 다시 인코딩한다. 저장 뒤 클래스 배치(선언 subobject 추가)나 기본값이 바뀌어 다시 인코딩한 설명(`encoded.description`)이 원본 표와 다르면 사본이 열리지 않으므로(Validate `CorruptPackage`) 복제를 `Unsupported`와 오류 로그("원본을 다시 저장하라")로 거부한다. 사본 필드까지 바꾸는 sink 확장은 하지 않는다(다시 저장이 UE 흐름과 같다).
  - **경고**: 다시 인코딩한 `crossLevelEntities` 가운데 원본 `entityLevels` 행이 없는 값(지워진 같은 Level Actor·대상 레벨을 모르는 다른 Level 값 — 둘은 본문만으로 가를 수 없다)의 수를 `AssetDuplicateSink::Warn(UnresolvedEntityReference, 값 수)`와 Warning 로그로 낸다. `AssetDuplicateSink`에 `Warn`을 더했고(경고 아닌 코드 `InvalidArgument`), `EditorPackageSet` 복제는 `EditorWarningKind::DuplicateWarning`(asset = 사본 id)으로 모았다가 교체가 성공한 뒤 경고 목록에 옮긴다(만들지 못한 사본의 경고가 남지 않게 — 자리는 `Warn`이 미리 잡는다). `AssetDiagnosticCode::UnresolvedEntityReference`는 경고다.
  - **프리팹 배치**(2단계 `instanceGuid`·4단계 펼친 노드 파생 값): Prefab PF5g1([Prefab 14.9절](../Prefab/11-Pf5Placement.ko.md), 2026-12-09)이 구현했다. `EntityRemapCallbacks`에 `issueInstance`(배치 Guid — `DeriveGuid(DuplicatedPlacementDomain, 사본 id, 옛 값)`)·`placement`(원소 타입별 `EntityRemapPlacementHook` — AssetTypeHooks 확장 `LevelPlacementRemapExtension`, PrefabEditor `RegisterPrefabPlacementRemap`)·`assets`(원본 레벨이 연 Hard 의존)를 두고 `deriveExpanded`는 `(user, out)`으로 줄였다. hook 없는 배치 원소 타입은 NotFound다. 시험 `PrefabPlacement_DuplicateReissuesInstanceAndDerivedIds`가 그 몫이다.
  - 시험 `LevelEditing_DuplicateRemapsEntities`: 원본·사본 둘(다른 id)을 한 World에 함께 열기(`AlreadyExists` 없음), 사본 Entity ID = 파생 값, 같은 Level 값은 새 쌍, 다른 Level 값(행 있음)은 그대로, 자기 id Soft 값은 사본 id, 행 없는 값 경고 1(sink·`EditorWarning` 둘 다), 같은 사본 id로 hook 두 번이면 같은 byte, 원본 메모리 본문 ref 그대로, 원본 표 지문이 어긋나면 복제 실패·사본 없음·hook 경고 없음.
- **시험**(LP7): 복제본과 원본을 한 World에 함께 편입해도 `AlreadyExists`가 없다(프리팹 배치가 있는 레벨 포함), 새 id가 다르면 Guid가 다르다, 같은 id로 두 번 복제하면 byte가 같다, 상호 참조 쌍과 펼친 노드 참조가 복제본 안에서 풀린다, 다른 Level을 가리키는 값은 그대로다, 원본 패키지·메모리 그래프는 바뀌지 않는다, 자기 id Soft 값이 새 id가 된다, 대상 없는 같은 Level 값 경고.

## 4.3 World 객체를 가리키는 `SoftObjectRef` 금지

World 객체 참조 형식은 `SoftEntityId` 하나다(WorldEditing 2.5절 "형식 하나", LP-D8).

- **정적 거부**: MetaCompiler가 `SoftObjectRef<T>`의 T가 WorldOnly 클래스(상속 포함)인 필드를 거부한다(새 RMC 코드, 영어 메시지 — 예 `SoftObjectRef<T> cannot target WorldOnly class 'Actor'; use SoftEntityId`). 배열·Set 원소·Map 키와 값도 같다(`Optional<SoftObjectRef>`는 원래 형식이 없다 — RMC2306. RMC2213 — LP1 구현). MetaCompiler를 지나지 않는 등록(Sparks host 필드·손 함수표)의 같은 규칙은 TypeRegistry 등록 검사로 둘지 후속에서 정한다.
- **값 거부**: 형식 없는 `SoftObjectRef<Object>` 값이 레벨 패키지 안을 가리키면(대상 AssetId의 대표 타입이 `LevelAsset`이고 객체 경로가 비어 있지 않음 — 본문 객체는 export가 아니라 풀리지 않는다) 오류 `WorldObjectSoftReference`로 거부한다. **모든 에셋 저장**(레벨 본문만이 아니라 데이터 에셋 등)과 쿠킹이 본다. 대표 타입은 AssetIndex 항목으로 판정한다 — writer는 색인을 모르므로 `EditorPackageSet` 저장 단계와 쿠커 대상 걷기가 본다(WorldEditing 2.5절의 "PackageWriter 진단"은 이 자리로 바뀐다). 진단 코드는 `AssetDiagnosticCode` 끝에 붙였다(`SubstrateLimitExceeded` 뒤). LP3a 구현(2026-12-04): writer 옵션 `PackageSoftReferenceCheck`(Soft 값마다 부르고 거부하면 그 진단·related로 실패), hook 표지 `AssetTypeHooks::valueGraphRepresentative`(레벨·prefab 대표 타입 — base 사슬, `IsValueGraphRepresentative`), 에디터 저장(`EditorPackageSet`)이 색인 항목 타입과 표지로 판정한다. `LevelAsset`의 표지 등록은 LP3 `LevelAssetsEditor`다. LP4c(쿠커 쪽): 검사는 AssetDatabase 공개 클래스 `WorldObjectSoftReferenceCheck`(색인 + hook 표)이고, 쿠킹 문맥 `CookContext::softReferenceCheck`를 쿠킹 실행기가 채워(색인과 에디터 패키지 집합의 hook 표가 있을 때) 기본 쓰기 `WriteCookedPackage`가 writer 옵션으로 넘긴다 — 쿠킹 쓰기가 저장과 같은 진단(`WorldObjectSoftReference`, related = 대상 에셋)으로 그 대상의 쿠킹을 실패시킨다. 대상 걷기 단계가 아니라 쓰기에서 보는 까닭: 값은 쓰기 때 writer Soft 수집이 이미 하나씩 방문한다(패키지를 두 번 걷지 않는다).
- 경로가 빈 값(`LevelAsset` 자체 — "이 레벨을 연다")은 정상 참조다. 본문 안에서는 Soft 의존이다(2.4절).

## 4.4 다른 Level을 가리키는 `SoftEntityId`의 대상 레벨 — `entityLevels`

WorldEditing 2.5절이 이 문서에 넘긴 결정이다(LP-D9). `SoftEntityId` 형식은 바꾸지 않는다(WE-D10 — `EntityRef`와 같은 값).

- **표**: `LevelAsset.entityLevels`는 본문에서 다른 Level을 가리키는 `SoftEntityId` 값마다 (entity, 대상 레벨) 한 행이다(entity 정렬, 같은 entity는 하나). 안의 `SoftObjectRef<LevelAsset>`이라 writer Soft 수집이 Soft 의존으로 쓰고(로드 대조와 맞다), 쿠킹은 `cookSoftReferences` 규칙으로 따라가며(UE 액터 Soft 경로가 맵 패키지를 따라가는 것과 같은 효과), 레벨을 함께 읽지는 않는다.
- **채우기**(저장 5단계): `EncodeLevelBody`가 다른 Level 값의 entity 목록(`crossLevelEntities`)을 낸다. 저장이 entity마다 World에서 대상 Actor를 찾아(Entity ID 색인) 그 Level의 레벨 패키지 AssetId(편입이 남긴 값 — 6장)를 담는다. 대상이 상주하지 않으면 이전 `entityLevels`의 같은 entity 행을 이어 쓴다. 둘 다 없으면 행을 두지 않고 경고(대상 레벨을 모름 — 값 수)를 낸다.
  - 배치 원소 payload 안 `SoftEntityId` 값(인코딩이 보지 못한다 — 2026-12-15, Prefab 16.39절 PA1f3c4): 배치 Entity 값 hook(`LevelPlacementEntityValuesExtension`, 원소 타입 모듈이 등록)이 (`value`, `placed`)를 낸다. `placed` 또는 `value` Actor가 이 Level에 있으면 같은 Level 값이라 빼고, 나머지 `value`를 `crossLevelEntities`와 합쳐 위 규칙으로 행을 만든다. 쿠킹은 Cooked 본문 `crossLevelEntities`나 쿠킹한 배치 payload 값에 남은 entity의 행만 둔다. hook이 없는 원소 타입은 타입마다 경고다.
- **정체성이 아니다**: `World::Resolve`는 보지 않는다. 대상 Actor를 다른 레벨로 옮겨 표가 낡아도 풀기는 맞다 — 낡은 행은 쿠킹 폐포·편집기 "대상 레벨 열기"에만 영향이고, 대상이 상주한 채 다시 저장하면 고쳐진다. 저장은 World를 바꾸지 않는다.
- **검증**: 행의 레벨 대표 타입이 `LevelAsset`이 아니면 저장 `TypeMismatch`다(색인 판정). LP6 구현(2026-12-04): `SaveLevel`이 행마다 색인 항목 타입을 보고(아직 색인에 없는 새 레벨은 건너뛴다 — 그 레벨을 저장한 뒤의 저장에서 본다) 틀리면 오류 로그와 `TypeMismatch`(related = 그 대상)다.
- **범위**: 데이터 에셋(에셋 Registry 객체)의 `SoftEntityId` 필드는 이 표가 없다 — 그 에셋 저장은 World를 모른다. 데이터 에셋에서 다른 레벨 Actor를 가리키는 쓰임이 생기면(게임 데이터 단계) 같은 꼴의 표를 그 에셋 저장 hook이 채운다.
- 버린 대안: `SoftEntityId`에 힌트 칸(`level`) — bulk 본문 안이라 writer Soft 수집이 보지 못하고(`PackageWriter.cpp:1576`은 `LevelAsset` 필드만 본다), `EntityRef`와의 `Assign`·`ToRef`에서 사라져 WE-D10과 어긋난다.
