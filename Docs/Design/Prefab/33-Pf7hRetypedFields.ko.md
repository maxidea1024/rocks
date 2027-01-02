# prefab 설계 — 형이 바뀐 저장 필드(PF7h)

[목차](README.ko.md)

### 16.41 PF7h 상세(개정 177, 설계 리뷰 반영 개정 178, 구현 개정 179, 원 World 거부 PF7h2 개정 180)

클래스 필드의 형이 바뀌면(Sparks `var Score: int` → `float`, 같은 FieldId) 저장 본문의 그 값은 지금 형으로 읽을 수 없다. Sparks EI6f3c([ScriptRuntime 39장](../ScriptRuntime/39-EI6f3c.ko.md) 32.131절, 개정 384)가 Core decode 정책 `RetypedFieldPolicy`(`Reject` 기본·`SkipAndReport`)를 더했다. 그 단계는 레벨 편집 열기만 `SkipAndReport`로 바꿨다. 형이 바뀐 값은 클래스 기본값으로 두고, 레벨은 읽기 전용과 Warning 한 줄로 연다. prefab 편집 열기는 "같은 꼴 — 후속"(c2-D4·c2-D10)으로 남겼다. 이 절이 그 후속이다. 39장 c2-D10은 이 절을 가리키도록 고쳤다(Sparks 2dd8d5689).

#### 16.41.1 지금 동작(EI6f3c 뒤, 코드로 확인)

- prefab 본문은 spawn 때 해석한다(`PrefabGraphStage::Begin`이 그래프마다 `BeginWorldBody`·`ValidateWorldBody`, `PrefabGraphStage.cpp:50-66`). spawn 옵션(`PrefabSpawn.cpp:756-768`)은 `retypedField`를 주지 않으므로 Reject다. 형이 바뀐 필드를 만나면 `TypeMismatch`로 실패하고 c2-D9 원인 Error 한 줄을 남긴다(`WorldBody.cpp:866-873`, label "Prefab body" — asset id가 없다). 원형 해석(`ResolvePrefabArchetype`)은 표만 판정하고 본문을 풀지 않으므로 이 실패는 spawn에서 처음 드러난다.
- prefab 패키지의 객체 필드(대표 `PrefabAsset`의 칸 — 본문 byte가 아님)는 에디터 패키지 로드가 이미 `SkipAndReport`이고 그 패키지를 읽기 전용으로 둔다(`PackageLoad.cpp:30-37, 149-152`). 이 절은 본문만 다룬다.
- 레벨 배치(`PrefabLevelPlacements::OnSpawn`, `PrefabLevelPlacements.cpp:231-275`): 실패한 배치는 보관해 저장 sync가 그대로 다시 낸다(16.6a절). 원인 Error와 `PrefabPlacementSpawnFailed` Error를 남긴다. `RetryFailedPrefabPlacements`(95-133행)로 다시 펼친다. 값은 잃지 않는다.
- prefab 편집 열기(`OpenPrefabAssetForEditing` → `OpenAsset` → `PlaceBody` → `PlacePrefabArchetype`, `PrefabEditSession.cpp:364-427, 964-977`)는 `TypeMismatch`로 실패한다. 편집기 안에서는 옛 형으로 되돌리는 것 말고 그 prefab을 열 길이 없다.
- Apply to source(`PrefabApply.cpp:473` → `SavePrefabApplyLayers`, `PrefabApplyFinish.cpp:236-286`)와 Make variant(`PrefabMakeVariant.cpp:278`)도 `OpenPrefabAssetForEditing`을 거친다. variant 열기의 기준은 `SpawnPrefab`으로 spawn한다(`PrefabEditSession.cpp:571-602`).
- override 부분 Record(`ApplyPartialRecord`)에는 hook이 없어 늘 Reject다. `TypeMismatch`는 `ApplyRecordResult` → `PrefabOverrideTypeMismatch` 진단이 된다. 편집기에서는 진단만 남기고, 항목은 적용하지 못한 표(16.6절)로 옮겨 다시 저장해도 남는다. Cooked에서는 spawn 실패(`InvalidArgument`, 13.6.4절)다. 그래서 prefab 배치 override의 형 바꿈은 열기를 실패시키지 않는다.
- override 수집(`PrefabOverrideCollect.cpp:1846-1870`)은 원형 단위의 wire와 인스턴스 단위의 wire가 다르거나 원형 단위가 없으면 그 단위를 통째 값으로 기록한다(`AddValue`). 그래서 형이 바뀐 원형 값을 기본값으로 읽은 인스턴스를 수집하면 그 기본값이 override로 굳는다.

#### 16.41.2 결정

| ID | 결정 | 근거 |
|---|---|---|
| H1 | `SkipAndReport`는 **사용자가 prefab을 편집하려고 여는 열기의 자기 본문 놓기에만** 쓴다. 호출자가 정책을 명시로 고른다(H6). 나머지는 Reject 그대로다. 게임·Tryout·레벨 배치 spawn, 전파(제자리 갱신·재생성), 펼치기(`PrefabExpander`), Apply to source, Make variant, Unpack, 복제 hook, 쿠킹 평탄화가 여기에 든다. Apply·Make variant는 `OpenPrefabAssetForEditing`을 거치지만 정책을 주지 않으므로 Reject다(리뷰 M1). | 본문을 다시 인코딩하거나(복제·Apply·Unpack) 인스턴스 값을 모으는 길(배치 저장 수집)에서 기본값을 진짜 값처럼 읽으면 옛 값이 조용히 사라진다. 레벨 열기도 같은 이유로 opt-in이다(c2-D4). Apply가 SkipAndReport로 열면 원본이 부수 효과로 읽기 전용이 되거나 기본값이 저장된다(M1). |
| H2 | 정책이 `SkipAndReport`이고 놓기의 RetypedField 수가 0보다 크면, `OpenPrefabAssetForEditing`이 `EditorPackageSet::MarkReadOnly(asset)`로 읽기 전용을 건다. Warning 한 줄을 남긴다: "Prefab {Prefab} opened read-only: {N} stored field values changed type; they were reset to the class defaults; restore the old field types to keep them". 세션 수는 `RetypedFields()`로 본다. 수가 0이면 읽기 전용을 걸지 않는다. | 레벨 열기(c2-D4)와 같은 꼴이다. 다만 아래 H9 이유로 Warning 문구에서 "clear read-only and save" 탈출로를 빼고 지금 있는 길만 적는다. |
| H3 | 레벨 배치 spawn은 Reject다. 지금 동작(16.41.1절 셋째 항목)을 그대로 둔다. 형을 되돌리면 `RetryFailedPrefabPlacements`가 펼친다. | 배치 저장은 override만 쓰지만, 수집(16.41.1절 마지막 항목)이 형이 바뀐 원형 단위의 기본값을 override로 굳힌다. 그러면 prefab을 고친 뒤에도 배치가 기본값에 묶인다. 배치 spawn을 `SkipAndReport`로 하려면 수집에 "원형 단위 wire가 지금 필드 형과 다르면 명시 단위가 아닐 때 기록하지 않음" 규칙이 함께 있어야 한다 — 후속(H7). |
| H4 | override 항목(부분 Record·key 항목)의 형 바꿈은 지금 규칙 그대로다. 편집기에서는 `PrefabOverrideTypeMismatch` 진단을 내고 항목을 보존한다. Cooked에서는 spawn 실패다. 레벨 열기도 prefab 편집 열기도 실패하지 않는다. 단, Unpack은 적용하지 못한 항목을 Warning과 함께 버린다(`PrefabUnpack.cpp:393-404` — 조용한 손실은 아니다). | 3.7절 충돌 표 그대로다. 항목을 보존하므로 옛 형으로 되돌리면 값이 돌아온다. |
| H5 | 편집 열기의 variant 기준 spawn과 중첩 배치 spawn은 남의 본문이라 Reject다. 그 본문에 형이 바뀐 값이 있으면 열기가 실패한다. 이미 spawn한 것은 파괴 요청하고 out을 비운다(15.29.10절). 원인을 알 수 있도록 `OpenAsset`이 실패한 중첩·기준 spawn마다 Error 한 줄을 더한다: "Prefab {Prefab} could not be opened: its {nested prefab \| variant base} {Other} (or one of its nested layers) could not be spawned ({Error}, {Code})". `failure->asset`은 지금처럼 그 중첩·기준 asset이다. 한계(구현 리뷰 S1): 층 원형(추가 중첩 G를 붙인 원형)은 그래프마다 asset을 두지 않으므로, 형이 바뀐 본문이 G에 있어도 이름과 `failure->asset`은 기준이다. 문구의 "(or one of its nested layers)"가 그 경우를 말하고, 원인 그래프의 asset 보고는 H7 후속이다. 그러므로 variant 세션의 `RetypedFields()`는 늘 0이다(기준은 Reject, 자기 override는 H4). | 기준·중첩 본문의 기본값은 바깥 prefab 저장에서 override로 수집되어 굳는다(H3과 같은 이유). 중첩을 SkipAndReport로 풀고 바깥을 읽기 전용으로 여는 길도 안전하지만, 고칠 대상(N)이 아닌 P가 읽기 전용이 되어 혼란스럽다(리뷰 S3). c2-D9 label에는 asset이 없어 원인 prefab을 알 수 없다. |
| H6a | **조합 가드**(구현 리뷰 사소 8): `PrefabEditOpenInput`에 `apply`나 `variantBase`가 있는데 `retypedField`가 SkipAndReport면 `OpenAsset`이 아무것도 하기 전에 `InvalidArgument`와 Error 한 줄로 거부한다. | H1을 호출자 실수로부터 지킨다. |
| H6 | API: `PrefabPlaceOptions::retypedField`(`RetypedFieldPolicy`, 기본 Reject)와 `PrefabSpawnResult::retypedFields`(`uint32`, 놓기가 성공했을 때 받은 RetypedField 보고 수 — **놓기 전용**, 일괄 spawn은 hook을 chunk가 함께 써서 인스턴스별 수가 아니므로 채우지 않는다)를 더한다. spawn hook `SpawnRequiredHooks`가 RetypedField를 센다(Validate만 기록 중이고 Commit은 `SetRecording(false)`라 그래프 여럿의 합이 맞다 — `GraphApply.cpp:19`). `PrefabEditOpenInput::retypedField`(기본 Reject)와 `OpenPrefabForEditing`의 `RetypedFieldPolicy` 인자(기본 인자 없음)를 더한다. `PrefabEditSession::RetypedFields()`는 마지막 열기의 수다(`Clear`가 0으로 둔다). | 정책은 놓기 하나의 입력이다. 결과 수로 세션이 읽기 전용과 저장 거부(H8)를 정한다. |
| H7 | 후속(이 단계 밖): 배치 spawn `SkipAndReport`와 수집 규칙(H3 — 인스턴스별 수는 Begin 앞뒤로 hook 수를 떠서 얻는다, `PrefabSpawn.cpp:856-859`), Sparks manifest가 아는 의도한 형 바꿈 받아들이기(c2-D5, Strata RM2), 숫자 변환(UE `ConvertFromType`). | c2-D5와 같은 경계다. |
| H8 | **세션 저장 거부**: `PrefabSaveInput`에 `retypedFields`(세션 `SaveInput`이 채운다)를 더한다. `SavePrefab`은 이것이 0이 아니면 패키지를 바꾸기 전에 `Unsupported`·`NewerVersion` 진단과 Error 한 줄로 거부한다("Prefab {Prefab} cannot be saved from a session that opened {N} stored field values with a changed type"). 대상 asset이 세션 asset이 아니어도 같다. 그래서 다른 asset에 저장해도(선택에서 prefab 만들기 등), 집합 없이 연 `OpenPrefabForEditing` 세션이어도 기본값이 저장되지 않는다. | 읽기 전용(H2)은 패키지 단위 보호라 세션 World의 Actor를 다른 asset에 쓰는 길과 집합 없는 열기를 막지 못한다(리뷰 S1). 레벨 c2-D4에도 같은 한계가 있다(Sparks에 알림). |
| H9 | **풀림과 탈출로**: 읽기 전용은 패키지가 열려 있는 동안 계속된다(`EditorPackageSet.cpp:1568-1575`). `OpenAsset`은 이미 열린 패키지를 다시 쓰므로(`PrefabEditSession.cpp:746-756`) 다시 열기 전에 호출자(Strata prefab 탭 닫기)가 `set.Close(asset)`로 닫아야 풀린다. 지금 있는 탈출로는 옛 형으로 되돌린 뒤 닫고 다시 여는 것뿐이다. 잃음을 받아들이고 저장하는 명령(읽기 전용 풀기)은 아직 없다 — 39장 32.131절과 같은 후속이다. | 리뷰 S2. c2-D9 원인 Error의 "open it in the editor and save it to accept the reset"도 같은 이유로 지금은 할 수 없다(39장 문구 — Sparks에 알림). |
| H10 | Apply의 저장 순서(안쪽부터 저장하고 첫 실패에서 멈춤, `PrefabApply.cpp:458-490`)는 바꾸지 않는다. | H1로 Apply가 Reject라 PF7h가 새 부분 저장을 만들지 않는다. 형이 바뀐 대상의 열기 실패는 EI6f3c 전에도 같은 자리에서 났다. |

**모르는 형식의 값**(2027-01-02): 등록되지 않은 struct·enum을 쓰는 `InstancedStruct`·`PropertyBag` 값도 H1과 같은 자리에서만 비우고 `retypedFields`에 함께 센다(H2·H8·H9 그대로). 게임 spawn은 저장하지 않으므로 그 값만 비우고 계속한다([2.5절](../LevelPackage/02-PackageFormat.ko.md)). 그 밖의 편집기 spawn과 쿠킹은 `NotFound`로 거부한다. 클래스에서 없어진 선언 subobject가 같은 본문에 함께 있으면 편집으로도 열리지 않는다. 여는 길이 본문을 먼저 다시 쓰고(`RefreshVanishedPrefabInput`), 다시 쓰기는 거부하기 때문이다. 값은 파일에 그대로 남고, 없어진 형식을 되돌리면 열린다.

#### 16.41.3 UE 5.8 대조

로컬 클론 `release` f45729c0b, `CUO/Private/UObject/Class.cpp`:

- 이진 로드 `UStruct::SerializeVersionedTaggedProperties`(1577행부터, 1821–1853행)는 저장 tag마다 `FProperty::ConvertFromType`을 부른다. `Converted`·`Serialized`면 변환해 읽는다. `UseSerializeItem`인데 tag 형(`Tag.Type`)이 지금 property ID와 다르면 Warning "Type mismatch in {Tag} of {Struct} - Previous ({Old}) Current({New}) in package: {Archive}"만 남기고 읽지 않는다. `CannotConvert`도 읽지 않는다. 그래서 그 자리에는 로드 전에 채운 값(archetype·CDO에서 온 값)이 남고, 로드는 실패하지 않는다. 텍스트 로드 `LoadTaggedPropertiesFromText`(1422–1449행)도 같은 꼴이다.
- 편집기 데이터 빌드는 형이 다른 tag의 경로를(이진 경로에서는 `Converted` 값도 — 1825–1827행) `bTrackUnknownProperties`일 때 `FUnknownPropertyTree`에 기록한다(1866–1885행). `FPropertyBagRepository::RequiresFixup`(`PropertyBagRepository.cpp:705-727`)이 그 기록으로 고칠 객체를 찾는다 — UE의 Instance Data Object 보존 경로다. 읽지 않은 값 자체를 어디에 담아 두는지는 이 절에서 확인하지 않았다(미확인).
- 위 함수들은 패키지를 읽기 전용으로 만들지 않는다.

Rocks는 레벨 열기(c2-D4)와 같이 읽기 전용과 저장 거부로 잃음을 드러낸다(Rocks 결정 — 조용한 대체 금지). UE의 변환(`ConvertFromType` — 숫자 넓히기 등)은 H7 후속이다.

#### 16.41.4 시험(PF7h — 구현 개정 179)

시험 파일은 `PrefabEditor/Tests/PrefabRetypedTests.cpp`다. 형 바꿈은 패키지 본문 bulk의 `SaveActor::score` 저장 wire tag를 I64 → F64로 바꾸고 `EditorPackageSet::StageBulk`로 다시 staging해 만든다(스키마는 그대로 int — `WorldBodyRetypedTests`와 같은 방법). 바꾼 본문은 메모리에만 있으므로, 패키지를 닫고 다시 열면 디스크의 옛 본문이 된다.

- `PrefabRetyped_EditOpenReadOnlyAndSaveRefused`(H1·H2·H8·H9):
  - Reject 열기는 `TypeMismatch`이고 `failure.asset`이 그 prefab이다. 원인 Error가 하나, Warning이 0이고 읽기 전용이 아니다.
  - SkipAndReport 열기는 성공한다. `RetypedFields() == 1`, 읽기 전용, score는 기본값 0, caption은 저장 값이고 Warning이 하나다.
  - 세션 `SaveInput`은 `retypedFields == 1`을 싣는다. 그 asset과 다른 asset 모두에 대한 `SavePrefab`이 `Unsupported`·`NewerVersion`이고, 거부 Error가 둘이며 두 패키지 모두 그대로다.
  - 세션 Actor만 지우고 닫지 않은 채 다시 열면 수 1과 읽기 전용이 남고 Warning이 하나 더 나온다(H9).
  - `variantBase`와 SkipAndReport를 함께 주면 `InvalidArgument`다(H6a).
  - 세션 Actor를 지우고 `set.Close` 뒤 다시 열면 읽기 전용이 아니고, `RetypedFields() == 0`이며 score는 저장 값이다.
- `PrefabRetyped_OpenForEditingSessionRefusesSave`(H6·H8): `OpenPrefabForEditing`을 Reject로 열면 `TypeMismatch`다. SkipAndReport로 열면 수가 1이고 패키지는 읽기 전용이 아니다(집합이 없다). 그 세션 저장은 `Unsupported`·`NewerVersion`이다. `Clear`는 수를 0으로 둔다.
- `PrefabRetyped_SpawnAndPlacementReject`(H1·H3): 비추적·추적 `SpawnPrefabArchetype`과 `SpawnPrefabPlacement`가 모두 `TypeMismatch`이고 원인 Error가 셋(형 바꿈 때문임), Warning이 0이며 Settle 뒤 남은 Actor가 없다.
- `PrefabRetyped_NestedAndVariantBaseFailOpen`(H5): 형을 바꾸기 전에는 variant 세션이 열리고 수가 0이다. 형을 바꾼 뒤에는 Retyped를 중첩한 Outer와 Retyped를 기준으로 한 variant를 SkipAndReport로 열어도 둘 다 `TypeMismatch`이고, 실패마다 원인 Error가 하나다. `failure.asset`은 Retyped이고 H5 Error가 하나씩이다. Settle 뒤 남은 Actor가 없고 둘 다 읽기 전용이 아니다. Retyped 자체를 열면 수 1과 읽기 전용이다.
- `PrefabRetyped_ApplyRejected`(H1·H10, 리뷰 M1): P 본문의 형이 바뀌면 Apply는 `TypeMismatch`와 원인 Error 하나다. P는 바뀌지 않고 읽기 전용이 아니며 Warning은 0이고, I는 살아 있다.

시험하지 않는 것과 그 이유:
- 실제 Sparks 형 바꿈으로 하는 끝단 시험. 형 바꿈의 출처(Sparks 스키마나 바꾼 wire)와 무관하게, 판정은 Core 같은 자리(`SkipRetypedField`)에서 한다. Sparks가 레벨 끝단 시험(`ShellSparksEndToEnd_RetypedFieldOpensReadOnly`)으로 그 길을 덮는다.
- 배치 보관과 Retry, 그리고 override 부분 Record의 형 바꿈(H3·H4). 둘 다 바꾸지 않은 지금 동작이고, 16.6a절과 13.6.4절 시험이 덮는다.

완료 조건: 위 다섯 시험과 EngineTests Prefab·Level·ScriptLevel 전부가 통과한다.

#### 16.41.5 PF7h2 — 형이 바뀐 값을 읽은 원 World의 Apply·Make variant 거부(개정 180)

Sparks c2-D11 (a)([ScriptRuntime 39장](../ScriptRuntime/39-EI6f3c.ko.md))의 prefab 쪽이다. 읽기 전용(H2, 레벨 c2-D4)은 패키지 단위 보호다. 그래서 형이 바뀐 값을 클래스 기본값으로 읽은 World에서 인스턴스 I의 값을 다른 asset에 쓰는 길은 막지 못한다. Apply to source는 I의 값을 P나 안쪽 목표 T에 저장하고, Make variant는 새 variant V에 저장한다. 둘 다 적용 전용 World에서 목표를 Reject로 열고 그 세션의 `SaveInput`으로 저장하므로 H8의 `retypedFields`는 늘 0이다. 원 World의 사정은 저장 입력에 실리지 않는다.

| ID | 결정 | 근거 |
|---|---|---|
| J1 | API: `PrefabApplyInput::sourceRetypedFields`와 `PrefabMakeVariantInput::sourceRetypedFields`(`uint32`, 기본 0)를 더한다. 원 World에 연 레벨들의 RetypedField 보고 수 합이다(레벨마다 `LevelOpenResult::retypedFields` — World 단위로 센다, c2-D11의 "그 World"와 같은 단위). I가 세션 원소여도 같은 World의 레벨 수를 준다. 레벨이 없으면 0이다. 편집기(레벨 쪽 — Sparks c2-D11)가 채운다. | 원 World를 연 쪽만 그 수를 안다. prefab은 레벨 열기 결과를 보지 않는다. World 단위인 까닭은 J2와 같다(한 World의 Actor는 어느 인스턴스 아래에도 붙을 수 있다). |
| J2 | 판정 수 = `sourceRetypedFields` + `input.sessions`(원 World에 열린 세션 전부 — Apply·Make variant 계약) 각각의 `RetypedFields()`다. I를 담았는지와 무관하게 센다. | I의 값은 I 원형 spawn(Reject — H3·H5), I의 override 부분 Record(늘 Reject — H4. 적용하지 못한 항목은 수집에서 carried로 남아 P에 굳지 않는다 — `PrefabApplyPlan.cpp:930-934`), 그리고 I 아래에 더한 Actor(추가 노드 — `capture.addedRoots`)에서 온다. 셋째는 같은 World의 어느 본문 Actor든 될 수 있다: 레벨 본문이든, I를 담지 않은 세션 본문이든(리뷰 S1 — 같은 Level에 연 세션 Actor를 I 아래에 붙이면 그 기본값이 P에 저장된다). 그래서 World 단위로 보수적으로 센다. 버린 대안: I를 담은 세션만 세고 addedRoots·부착 자손에 다른 세션 Actor가 없음을 검사(검사가 넓고 레벨 본문 Actor는 막지 못해 결국 World 단위가 필요하다). |
| J3 | 판정 수가 0이 아니면 입력 검사(1단계)에서 거부한다. 다시 모으기·열기·저장 전이므로 아무것도 바뀌지 않는다. 오류는 H8과 같이 `Unsupported`·`NewerVersion` 진단이고, `failure.asset`은 Apply면 plan의 P(`plan.asset` — 목표가 안쪽 T여도 P), Make variant면 V다. Error 한 줄을 남긴다. Apply: "Prefab {Prefab} apply from instance {Instance} is refused: its world opened {Retyped} stored field values with a changed type; restore the old field types before applying". Make variant: "Prefab variant {Variant} cannot be made from instance {Instance}: its world opened {Retyped} stored field values with a changed type; restore the old field types before making it". | 저장 입력의 `retypedFields`에 더해 H8로 거부하면, 사이 층을 미리 뺀 뒤 첫 저장에서 멈춘다. 그때까지 적용 World 열기는 헛일이고, 문구도 "session"이라 원 World를 가리키지 못한다. 탈출로는 H9와 같다(옛 형으로 되돌리고 다시 열기, 또는 형 바뀐 세션을 닫기). |
| J4 | 범위 밖: Unpack·Revert는 같은 World 안에서만 바꾸고, 그 패키지는 읽기 전용이다(c2-D4·H2). 전파(`RebasePrefabWorldInstances`)와 `DuplicatePrefabPlacement`(같은 Level)는 다른 asset에 쓰지 않는다. 고른 Actor로 prefab을 만드는 저장(`MakePrefabBodySaveInput`)은 호출자가 `PrefabSaveInput::retypedFields`에 그 World의 수를 채워 H8로 거부한다: 레벨 World면 레벨 수(레벨 쪽 — Sparks c2-D11), prefab 세션 World면 그 세션의 `RetypedFields()`(`PrefabEditing.h`의 `retypedFields` 주석과 같다). | 다른 asset에 쓰는 prefab 쪽 길은 Apply·Make variant·SavePrefab 셋뿐이다(`set.Save`는 `SavePrefabImpl` 한 곳, `SavePrefab`의 내부 호출자는 `SavePrefabApplyLayers` 하나 — 리뷰 확인). |

UE 대응: UE는 형이 다른 값을 읽지 않고 기본값으로 둔 채 패키지를 쓸 수 있게 둔다(16.41.3절). 그래서 이런 거부가 없다. Rocks는 조용한 대체를 금지하므로 거부한다.

시험(`PrefabRetypedTests.cpp`) — `PrefabRetyped_ApplyAndMakeVariantRefuseRetypedSource`(J1–J3, 리뷰 반영):
- 장면: `AppliedScene`에 더해, 본문 SaveActor(score 7)와 P 중첩 하나를 가진 Holder를 저장한다. Holder 본문의 score wire를 바꾸고, 원 World에서 Holder를 SkipAndReport로 연다(수 1, 중첩 N 하나).
- 레벨 I(J1): `sourceRetypedFields = 1`이면 Apply와 Make variant가 모두 `Unsupported`이고 진단은 `NewerVersion`이다. `failure.asset`은 Apply면 P, Make variant면 V다. Error는 하나씩이고, P·V·I는 그대로다.
- 세션 N(J2): `sessions = {Holder}`이면 `sourceRetypedFields = 0`이어도 N에서의 Apply와 Make variant가 모두 `Unsupported`이고, P·V·N은 그대로다.
- 레벨 I와 Holder(J2 — 리뷰 S1): `sessions = {Holder}`이고 `sourceRetypedFields = 0`이면 Holder가 I를 담지 않아도 I의 Make variant가 `Unsupported`다.
- 대조: 세션도 수도 없으면 I의 Make variant는 성공하고 I는 V 인스턴스다(거부 원인은 Holder의 수뿐이다). Holder는 끝까지 읽기 전용이다.
