## 29. Inspector(ST6 상세 설계)

ST6(09장)의 기준이다. 선택한 객체의 리플렉션 필드를 UiToolkit 35장 `PropertyGrid`(ToolElements — 겉모습)에 행으로 보이고, 편집을 18장 편집 명령(Transaction 하나)으로 보낸다. 상태: 개정 13(2026-12-11 — ST6b3c2 Optional 행, ST6b3b4 미룸). 교차검증은 리뷰어 한도로 12-15 뒤에 받는다(받으면 개정으로 반영).

### 29.1 확인한 사실

- UE 5.8(로컬 클론 `C:\github\UnrealEngine`, 경로는 `Engine/Source/Editor/` 아래, 접두 `PE` = `PropertyEditor`):
  - 보기와 원본: `IDetailsView`(`PE/Public/IDetailsView.h`) — `SDetailsView::SetObjects`(`PE/Private/SDetailsView.cpp` 609–631행)가 객체 목록을 받아 `FObjectPropertyNode` 트리를 짓는다. 여러 객체의 기준 클래스는 공통 조상이다(`FObjectPropertyNode::SetBestBaseClass` — `PE/Private/ObjectPropertyNode.cpp` 877–905행: 첫 객체 클래스에서 시작해 다음 객체가 자식이 아니면 부모로 올라간다).
  - 값 읽기·쓰기는 `IPropertyHandle`(`PE/Public/PropertyHandle.h`)이다. 대상마다 값이 다르면 `FPropertyAccess::MultipleValues`이고 글자는 "Multiple Values"(`PE/Private/PropertyHandleImpl.cpp` 154·227행). 쓰기는 모든 대상에 같은 글자를 넣는다(`FPropertyValueImpl::ImportText` 320–700행).
  - Transaction: 값이 바뀔 때만 `"Edit {0}"`(속성 표시 이름 — 553–555행)를 연다. 끌기는 `EPropertyValueSetFlags::InteractiveChange`로 첫 걸음에서 열고 끝 걸음(InteractiveChange 없음)에서 닫는다(369–370·545–570·678행). 되돌리기 "Reset to Default"(1173행), 배열 "Add Child"(1272행)·"Clear Children"(1487행)·"Insert Child"(1672행)·"Delete Child"(1776행)·"Duplicate Child"(2358행).
  - 기본값: `FPropertyNode::GetDiffersFromDefault`(`PE/Private/PropertyNode.cpp` 2574–2760행)가 archetype(템플릿·CDO) 값과 비교하고, 되돌리기는 archetype 값을 쓴다.
  - 사용자 정의 등록: `FPropertyEditorModule::RegisterCustomClassLayout`(클래스 이름 → `IDetailCustomization::CustomizeDetails` — `PE/Public/PropertyEditorModule.h` 284행, `IDetailCustomization.h` 20행)·`RegisterCustomPropertyTypeLayout`(struct 이름 → `IPropertyTypeCustomization::CustomizeHeader`·`CustomizeChildren` — 301행, `IPropertyTypeCustomization.h` 41·50행). 단일 속성 view `CreateSingleProperty`(400행), 헤드리스 행 생성기 `IPropertyRowGenerator`.
  - 레벨 편집기 Details 탭 `LevelEditorSelectionDetails`(`LevelEditor/Private/LevelEditor.cpp` 69행)는 `SActorDetails`(`LevelEditor/Private/SActorDetails.cpp`)다 — 위에 구성 요소 트리(`SSubobjectInstanceEditor`), 아래 디테일. Actor를 고르면 루트 구성 요소의 Transform이 Actor 디테일의 첫 범주로 나온다.
- Rocks 지금:
  - 겉모습: `PropertyGrid`·`PropertyGridSource`·`PropertyGridItem`(UiToolkit 35장 — 범주·고급·배열 머리·원소·편집 조건 세 상태·되돌리기 열·검색·보기 설정·복사 붙여넣기·HighlightItem). 원본은 호출자가 구현한다(갤러리 견본·프로젝트 설정 견본이 표 기반 원본).
  - 편집 명령(18장 18.6절): `EditCommands::SetProperty(header, targets, path, value, conflictValues)`(제목 "Set Property"), 끌기 `BeginInteractive`·`UpdateInteractive`·`CommitInteractive`·`CancelInteractive`, 묶음 `BeginTransaction`·`EndTransaction`. 검증 1–8단계가 노출(`Edit`)·쓰기 가능·`canEdit` hook·편집 위치(`WrongScope`)·`EnableIf`(False만 `Disabled`)·형식·범위(`User`는 `ClampToEditRange`로 자름)·문서 규칙·revision을 본다. 컨테이너 구조 변경 명령은 없다.
  - 경로: `PropertyPath`(필드 → struct 멤버 → 원소 `[i]` → Map 키), `PathRead`·`PathWrite`·`PathCount`·`PathInsertElement`·`PathRemoveElement`·`PathClear`·`PathInsertKey`·`PathEraseKey`·`PathEmplaceOptional`·`PathResetOptional`·`PathSetInstancedType`·`PathRestoreValue`(`ObjectRuntime/Object/PropertyPath.h`). 값은 `FieldValue`(단일 값 종류 — `ValueKind`)이고 struct·배열·Map·Set·정적 배열·InstancedStruct는 aggregate(통째 FieldValue가 없다 — 멤버·원소 경로).
  - 편집 메타(EditorMetadata 4.2절 — CU1a–CU1f 끝): `EditorMetaOf`, `EffectiveSliderRange`, `ClampToEditRange`, `EvaluateEditCondition`(여러 대상 — Indeterminate), `CallEditOptions`, `FieldDisplayName`·`FieldHelpText`·`FieldCategoryText`, `MergeTypeCategories`, `DisplayUnit`.
  - 기본값: 클래스 기본값 레코드(`AcquireClassDefaults`)·노드 기준(`AcquireNodeBaseline` — 선언 subobject는 소유 클래스의 subobject 기본값), 다른 위치 모으기 `FindChangedFields`(저장 차이와 같은 같음 — `ObjectSerialization/ClassDefaults.h`). 경로 하나의 기준 값을 읽는 함수는 없다.
  - 선택·통지: `SelectionSet`(`Elements`·`Serial`·`SelectionListener`), `EditDocument::Revision`·`DocumentListener::OnRevisionChanged`, 셸 `EditorLevelSession`(`Document`·`Commands`·`EditorLevelSessionListener`). Outliner는 Actor만 행으로 보인다(24장).
  - 값 부품: UiFramework `CheckBox`·`NumericEntryBox`·`VectorInputBox`·`RotatorInputBox`·`ComboBox`·`EditableTextBox`, ToolElements `ColorPickerButton`·`TransformInputBox`(35.6절 행별 API)·`ResetToDefaultButton`·`SearchableComboBox`.

### 29.2 결정

| ID | 결정 | 대안 | 상태 |
|---|---|---|---|
| STD107 | **모듈과 패널.** Editor 모듈 `Inspector`(`Engine/Source/Editor/Inspector` — 04장)가 리플렉션 → 격자 원본·값 칸 공장·등록부를 갖는다. 셸 패널 "Inspector"(ID `Inspector`, UE Details 탭)는 Inspector 모듈이 셸 확장으로 등록하고 기본 배치는 Outliner 아래다(UE 기본 오른쪽 아래). 패널은 열린 레벨 문서의 선택을 따른다(`EditorLevelSession` — 레벨이 바뀌면 다시 묶는다) | LevelEditor 모듈 안에 둔다 — 에셋 편집기·프로젝트 설정도 같은 Inspector를 쓴다(UE PropertyEditor가 따로인 것과 같다) | 확정(권장안) |
| STD108 | **보기 객체.** `InspectorView`(Element — `PropertyGrid`를 담는다)와 `InspectorSource`(`PropertyGridSource` 구현)로 나눈다. 원본은 대상 목록(같은 Registry·문서의 `ObjectHandle` 여럿)을 받아 행 마디 표를 짓는다. 기준 타입은 대상 타입들의 가장 깊은 공통 조상이고(UE `SetBestBaseClass`), 그 타입이 선언한 필드만 보인다. 대상이 없으면 빈 문구 "Select an object to view details."(UE `SDetailNameArea.cpp` 196행과 같은 문구) | 대상마다 따로 보이기 | 확정(권장안) |
| STD109 | **`FieldHandle`.** 행 하나의 값 연결이다: 원본·마디 번호·`PropertyPath`(기준 타입 기준)·잎 스키마·편집 메타. 읽기 `Read(out)` → 하나(`FieldValue`)·여럿 다름(`MultipleValues`)·읽기 실패, 쓰기 `Set(value)`·`BeginDrag`·`UpdateDrag(value)`·`CommitDrag(value)`·`CancelDrag`, 컨테이너 `Add`·`Clear`·`Insert(i)`·`Delete(i)`·`Duplicate(i)`, `ResetToDefault`, `DiffersFromDefault`. 값 칸 공장·사용자 정의가 이것만 쓴다(행 Element는 handle을 값으로 쥐고, 부를 때 원본이 마디를 다시 찾는다 — 35.11.36) | 값 칸이 경로·명령을 직접 다룬다 | 확정(권장안) |
| STD110 | **쓰기는 편집 명령만.** 값 바꿈은 `SetProperty`(Transaction 제목 "Edit {Name}" — UE와 같다, 18장 명령에 제목 인자를 더한다), 끌기(숫자 끌기·색 끌기·벡터 축 끌기)는 `BeginInteractive`·`UpdateInteractive`·`CommitInteractive`(제목 같음, Esc는 `CancelInteractive`). 컨테이너 구조 변경은 새 명령 `EditContainer(header, targets, path, op)`(op: Add·Clear·Insert·Delete·Duplicate, 제목 UE와 같음 — "Add Element"·"Clear Elements"·"Insert Element"·"Delete Element"·"Duplicate Element"으로 원소 낱말만 Rocks 식). Optional 켜기·끄기는 `SetOptional`(제목 "Set Optional"·"Clear Optional"), InstancedStruct 형 바꾸기는 `SetInstancedType`(제목 "Set Struct")이다(UE와 같은 제목 — 형 인자가 있어 `ContainerOp`에 넣지 않는다, ST6b3c 세부 2). 되돌리기는 `ResetToDefault(header, targets, path)`(제목 "Reset to Default"). 모두 18.6절 검증과 범위 규칙을 그대로 쓴다. 대상 문서 revision은 원본이 마지막으로 읽은 값이다(다르면 `Conflict` → 다시 읽고 Warning) | Inspector가 `EditObjects`를 직접 부른다 — 검증이 둘로 갈린다 | 확정(권장안) |
| STD111 | **행 생성 규칙.** 노출(`Edit`·`DisplayOnly`)만 보인다(`DisplayOnly`는 읽기 전용 행). 범주는 `FieldCategoryText`(경로 "A\|B"는 묶음 — 35장 Group)와 타입 단위 `MergeTypeCategories`(Hide·Show·AutoExpand·Prioritize) 순서, 범주 안은 선언 순서와 `DisplayAfter`. 고급은 `Advanced`, 숨김은 `ShowIf`(모든 대상 False면 숨김 — Indeterminate는 보임), 편집 조건 체크 상자는 `InlineToggle`. struct는 펼침 마디(멤버가 자식 — `FlattenStruct`면 바깥 마디 없이 멤버를 그 자리에, UE `ShowOnlyInnerProperties`), 배열·정적 배열·Set은 머리 + 원소, Map은 머리 + 원소(이름 칸 = 키 글자, 값 칸 = 값), Optional은 UE처럼 unset이면 "Set to Value" 단추·set이면 안쪽 값 + 지우기 단추(ST6b3c 세부 3), InstancedStruct는 형 콤보 + 담긴 struct 멤버, Event 필드는 보이지 않는다 | — | 확정(권장안) |
| STD112 | **값 칸 공장 등록부.** `InspectorValueEditors`: `ValueKind`마다 기본 공장(bool `CheckBox`, 정수·실수 `NumericEntryBox` — 끌기 범위·`Units`·`Step`, 문자열·Name `EditableTextBox`, Text 글자 상자, enum `ComboBox`(`Options` 함수가 있으면 그 목록), Guid 읽기 전용 글자, AssetId·Soft 참조 에셋 고르기, 객체 참조 객체 고르기, ClassRef 클래스 고르기)와 struct `TypeId`마다 사용자 정의 공장(Vector·Rotator·Transform·Color·LinearColor — UE `RegisterCustomPropertyTypeLayout`). 클래스 `TypeId`마다 배치 사용자 정의(`InspectorClassLayout` — UE `RegisterCustomClassLayout`: 범주 순서·숨김·행 더하기·한 행 전체 공장). 등록은 모듈 이름을 owner로 두고 모듈이 내릴 때 함께 지운다(셸 확장 등록과 같은 lease) | 값 칸을 원본 switch로 고정 | 확정(권장안) |
| STD113 | **다시 읽기.** 원본은 문서 `OnRevisionChanged`와 선택 `OnSelectionChanged`를 듣는다. 선택이 바뀌면 대상·기준 타입을 다시 짓고 `Refresh`, revision만 바뀌면 컨테이너 원소 수·Optional·InstancedStruct 형이 바뀐 마디가 있으면 `Refresh`, 아니면 `UpdateItemStates`(값 칸은 다음 그리기에서 자기 handle을 다시 읽는다 — 값 칸이 초점·편집 중이면 그 칸은 바꾸지 않는다, UE와 같다). 끌기 중에는 자기 끌기의 revision 변화를 무시한다 | 프레임마다 전부 다시 읽기 | 확정(권장안) |
| STD114 | **기본값.** "다름"과 되돌리기 값은 저장 차이와 같은 기준이다(노드 기준 — `AcquireNodeBaseline`, 프리팹 인스턴스는 Prefab 13.4절 override 기준). 다름은 대상마다 `FindChangedFields` 결과에 그 경로(또는 그 조상 경로)가 있는지이고, 되돌리기는 기준 값을 경로에 다시 쓴다. 선행: ObjectSerialization에 경로 하나의 기준 값을 읽는 `ReadBaselineValue(registry, access, object, path, DetachedValue&)`(노드 기준 레코드 decode — SP-RF9, 29.6절) | UE처럼 archetype 객체를 둔다 — Rocks는 살아 있는 기본 객체가 없다(A5a) | 확정(권장안) |
| STD115 | **편집 위치.** 원본은 문서가 주는 편집 문맥(레벨 = 배치 인스턴스, 프리팹·variant 편집 = 원형 — UiToolkit 7.3 (a))으로 문맥 밖 필드를 숨긴다. 쓰기 거부는 명령 6단계 `WrongScope`가 한다(숨김과 같은 규칙 — 두 곳이 같은 판정 함수를 쓴다) | 숨기지 않고 비활성 | 확정(권장안) |
| STD116 | **Actor 배치.** Actor 대상이면 Actor 배치 사용자 정의(Inspector 모듈 기본 등록)가 루트 구성 요소의 `relativeTransform`을 Transform 범주 맨 위 세 행(`TransformInputBox` 행 API — 35.6절)으로 넣는다(대상 handle은 루트 구성 요소 — UE Actor 디테일과 같다). 구성 요소 트리(UE `SSubobjectInstanceEditor`)는 ST9b(viewport·구성 요소 선택)와 함께 한다 — 그 전에는 구성 요소 필드를 루트 Transform 말고는 보이지 않는다 | 구성 요소 트리를 ST6에서 | 확정(권장안) |
| STD117 | **복사·붙여넣기.** 단일 값 행은 값 글자(`FieldValueParse` 왕복 — 리플렉션 텍스트 형식)를 클립보드에 두고 붙여넣기는 그 글자를 파싱해 `SetProperty`다(UE `ExportText`·`ImportText`). struct·컨테이너 행·범주 복사는 ST6c 뒤(경로별 텍스트 형식이 정해지면) | — | 확정(권장안) |
| STD118 | **헤드리스 행 생성.** `InspectorSource`는 Element 없이 행 마디·`FieldHandle`을 만든다(EditorTests가 창 없이 행·쓰기를 본다 — UE `IPropertyRowGenerator`). 값 칸 공장만 UI를 만든다 | — | 확정(권장안) |

### 29.3 구조

- 모듈 `Engine/Source/Editor/Inspector`(이름공간 `rocks::editor`, 의존 EditorBackend·EditorFramework·ToolElements·ObjectRuntime·ObjectSerialization·MetaSchema). 공개 헤더는 `Inspector/` 아래 — 다른 Editor 모듈이 사용자 정의를 등록한다.
- 공개: `InspectorModule`(모듈 객체 — 등록부 소유, 셸 패널 등록), `InspectorValueEditors`·`InspectorClassLayout`(등록부와 공장 인자), `FieldHandle`, `InspectorTargets`(대상 목록·문서·Registry·편집 문맥), `InspectorView`.
- private: `InspectorSource`(원본), `InspectorNode`(행 마디 — 종류·부모·경로·스키마·메타·자식 범위), `InspectorBuilder`(대상 → 마디 표 — 범주·고급·ShowIf·사용자 정의 적용), `InspectorValues`(대상마다 읽기·같음·Multiple), 값 칸 `Editors/`(종류마다 파일 하나), `InspectorPanel`(셸 패널 — 레벨 세션·선택 연결).
- EditorBackend 추가(18장 개정): `SetProperty`·`BeginInteractive`의 제목 인자, `EditContainer`, `SetOptional`·`SetInstancedType`, `ResetToDefault`. ObjectSerialization 추가: `ReadBaselineValue`(SP-RF9).

### 29.4 세부

1. **대상.** `InspectorTargets`: 문서(`EditDocument*` — 명령 header용), Registry, handle 목록(중복 제거·선택 순서), 편집 문맥. 대상 handle이 풀리지 않으면(삭제) 그 대상을 빼고 다시 짓는다(모두 빠지면 빈 문구). 대상 수 상한 `InspectorMaxTargets`(1024 — 넘으면 앞 1024개만, Warning 한 번).
2. **마디 표.** 마디 키는 원본 안 번호가 아니라 경로 해시(기준 타입 TypeId + 경로 단계 + 원소 번호 — 다시 지어도 같은 자리는 같은 키, 펼침이 이어진다). `persistId`는 "타입 도구 이름/범주/필드/멤버" 글자(펼침 저장 — 35.10.7). 마디 수 상한 `InspectorMaxNodes`(100000 — 넘으면 자르고 Warning, 배열 원소가 많으면 `InspectorMaxElementRows`(1000)개만 보이고 마지막 행 "{Count} more elements"(읽기 전용)).
3. **읽기.** 마디마다 대상 수만큼 `PathRead`해 같음을 `FieldValueSame`로 본다. 다르면 `undetermined`(값 칸은 Multiple 모양 — 숫자·글자 칸 빈 글자 + 힌트 "Multiple Values", 체크 상자 미정, 콤보 "Multiple Values"). 컨테이너 머리는 원소 수가 다르면 "Multiple Values"이고 원소 행은 보이지 않는다(UE와 같다). 읽기 실패한 대상이 있으면 그 행은 읽기 전용 + 값 글자 "(unreadable)" + Warning 한 번(마디·오류마다).
4. **값 칸.** 공장은 `(FieldHandle, PropertyGridItem, Allocator)`를 받는다. 공장이 만든 칸은 값 바꿈을 handle로만 보낸다. 숫자 칸 끌기 시작·끝은 `BeginDrag`·`CommitDrag`, 글자 확정(Enter·초점 잃음)은 `Set`. 읽기 전용·편집 조건 꺼짐은 격자가 흐리고 칸은 입력을 받지 않는다.
5. **명령 header.** `requestId`는 원본이 늘리는 번호, `document`는 대상 문서, `expectedRevision`은 마지막 다시 읽기의 revision, `origin` User. 결과가 `Conflict`면 다시 읽고(Refresh) Warning "The value changed while editing; the Inspector shows the current value", `Rejected`·`Failed`는 Warning(이유 이름)이다. `clamped`면 다시 읽어 잘린 값을 보인다.
6. **편집 조건.** `EnableIf`는 `EvaluateEditCondition`(모든 대상)으로 False면 `enabled = false`, Indeterminate는 켜짐(35.12). `InlineToggle` 필드는 그 bool 필드를 `editConditionToggle`로 보이고 누름은 그 bool 필드 `SetProperty`(Indeterminate → true — 35.12)다. `ShowIf` False인 행은 마디를 만들지 않는다(revision 변화 때 다시 판정 — 결과가 바뀌면 Refresh).
7. **범위·단위.** 숫자 칸은 `EffectiveSliderRange`의 끌기 범위·`Min`·`Max`·`Step`·`SliderExponent`를 받고, `Units`가 있으면 표시 단위로 환산해 보이고 입력 식을 파싱한다(DisplayUnit). 쓰기 전 자르기는 명령이 한다(29.4.5).
8. **사용자 정의 적용 순서.** 기준 타입부터 조상으로 올라가며 처음 찾은 클래스 배치 하나(UE도 가장 가까운 등록 하나 — 여러 등록 합치기는 후속), 그 뒤 필드마다 struct 사용자 정의(필드 타입 TypeId), 없으면 `ValueKind` 기본 공장.
9. **패널.** Inspector 패널은 열린 레벨 문서의 선택을 따르고 레벨이 없으면 빈 문구 "No level is open"(Outliner와 같은 문구 — ShellText), 선택이 없으면 STD108 빈 문구. 잠금(UE 자물쇠 — 선택을 따르지 않음)·여러 Inspector 탭은 ST6d.
10. **행 순서와 범주(ST6b1 구현).** 스키마 필드는 안정 ID 순이라 선언 순서는 편집 메타 `TypeEditorMeta::fieldOrder`(EditorMetadata 개정 16 — 자기 선언 필드만)로 되살린다. 클래스는 공통 조상부터 기준 타입까지 각 타입 목록을 잇고, 목록에 없는 필드는 그 뒤에 스키마 순서로 둔다. struct 멤버도 그 struct 목록을 따른다. 범주 순서는 `PrioritizeCategories` 목록 먼저, 그 뒤 첫 등장 순서다. 범주가 빈 필드는 그 필드를 선언한 타입의 표시 이름 범주에 둔다(UE `FObjectEditorUtils::GetCategoryFName`과 같다). `FlattenStruct` 멤버는 자기 범주가 있고 struct 표시 이름과 다르면 그 범주, 아니면 바깥 필드 범주에 둔다(EditorMetadata 2.2절). `DisplayAfter`는 같은 범주·같은 부모 안에서만 옮긴다. 고급은 최상위 행만 표시한다(struct 멤버의 고급은 ST6c1 보기 설정과 함께).
11. **읽기 실패 알림(ST6b1 구현).** 다시 읽기 한 번에 읽지 못한 행을 모아 Warning 하나로 낸다 — "The Inspector could not read {Count} rows of the selection, first {Field} ({Error}); the rows are read-only". 같은 (첫 행, 오류)는 다시 알리지 않는다(행마다 내면 1만 행 선택이 로그를 덮는다). 값 칸 공장(`MakeValueElement`)은 ST6b2까지 `Unsupported`이고 컨테이너 행은 ST6b3에서 만든다.
12. **값 칸(ST6b2b 구현).** 공장은 함수 포인터 `InspectorValueFactory(const InspectorValueArgs&)`이고 인자는 handle·격자 서술·행 allocator·UI 문맥(`InspectorUiContext` — 셰이퍼·플랫폼·글자 크기 `InspectorValueFontSize`)이다. 기본 공장 18개(bool·숫자 10·String·Name·enum·Text·Guid·AssetId·Digest256). 숫자 끌기는 시작 값으로 끝나면 기록 없이 취소한다(SpinBox Esc도 시작 값으로 끝난다). 글자 상자는 Esc(Cleared)와 처음 글자 그대로 초점 잃음을 쓰지 않는다. `Set`은 모든 대상이 이미 그 값이면 명령을 부르지 않는다(UE도 값이 바뀔 때만 Transaction — 빈 undo가 쌓이지 않는다). 공장 없는 종류(참조·컨테이너 — ST6b3)는 빈 칸 + 종류마다 Warning 한 번이다.
13. **보기·패널·다시 읽기(ST6b2c 구현).** 공장은 값 칸과 다시 보이기 위임을 함께 돌려준다(`InspectorValueCell{element, sync}` — `InspectorValueSync(Element&, const InspectorValueArgs&)`, 기본 공장 다섯 모두 위임이 있다). 원본은 위임이 있는 칸을 약한 참조로 기억하고(같은 행의 앞 칸은 바꾼다, 격자가 버린 칸은 다음 다시 보이기에서 뺀다), `SyncCells(focus)`가 초점 잎을 담은 칸과 끌기 중인 행의 칸 말고 모두 다시 보인다 — 위임은 사용자 편집 사건을 내지 않는다(체크·숫자 setter, 글자 `SetText`, 콤보는 번호가 바뀔 때만 `Direct` 고름). 실패한 칸은 다시 보이기 한 번에 Warning 한 줄이다. `InspectorView`(공개 Element — 격자 + 가운데 안내 글)는 대상 문서 revision 통지마다 다음 프레임에 한 번(창 밖이면 바로) 다시 읽는다: 자기 끌기 중이면 건너뛰고, 지워진 대상이 있으면 빼고 다시 짓고(`DropMissingTargets` — 모두 빠지면 STD108 안내), 아니면 `ReadValues` → `UpdateItemStates` → `SyncCells`다. `ShowMessage`는 대상을 비우고 그 글을 보이고, `ForgetDocument`는 이미 사라진 문서를 풀지 않고 잊는다. 패널 `InspectorPanel`(private)은 레벨 세션·선택을 듣고 선택이 바뀔 때마다 `SetTargets`(세션 편집 명령), 레벨이 없으면 "No level is open"이다. 모듈 객체가 등록부(기본 공장)를 갖고 패널을 등록한다(Outliner 아래 `DockSide::Bottom` 몫 0.6, 셸 배치 판 5 — 20장 STD32, 호스트 기능 모듈 목록에 Inspector). 셸 패널 검사 문맥에 캡처 함수(`PanelSelfCheckContext::capture` — 프레임을 그려 주 창을 `Saved/RocksStrata/{파일}`에 PPM으로 쓴다)를 더했다.
14. **struct 값 칸(ST6b3a 구현).** Core 값 타입 미러(CoreTypeBindings `CoreValueTypes.h`)의 멤버는 모두 `Edit`로 노출한다(UE `NoExportTypes.h`의 `EditAnywhere`와 같다 — 노출이 없으면 `IsShownField`가 멤버 행을 만들지 않아 struct 행이 빈 채로 남는다). 범주는 Rocks 타입 이름(Vec2·Vec3·Vec4·Quat·Rotator·Color·LinearColor·IntVec2·IntVec3·Box·Transform·FrameRate)이다 — 엔진 모듈 노출 필드 범주 규칙(RMC3403)이고, UE도 멤버마다 `Category=Vector` 같은 범주를 단다. struct 멤버 행은 범주로 묶지 않으므로 표에는 보이지 않는다. `MemberKey`는 struct 마디 자식 중 `internalName`(필드 도구 이름)이 같은 행이다. `SetMembers`는 명령 전에 멤버 행을 모두 검증하고(값 없음 InvalidArgument, 멤버 행의 읽기 전용·읽기 실패 PermissionDenied), 같은 값 멤버를 뺀 뒤 `BeginTransaction`(읽은 revision) → 멤버마다 `SetProperty`(앞 결과 revision, 같은 Transaction 번호·제목) → `EndTransaction`이다. 멤버 쓰기나 `EndTransaction`이 Success가 아니면 `CancelTransaction`이고, 취소가 안 되면(다른 쪽 Transaction 안 중첩) Warning 뒤 범위만 닫는다. 공장 14개는 TypeId로 등록한다(기본 공장 32개). 벡터 성분 수는 앞에서부터 이어진 x·y·z·w 멤버 수, 성분 칸 형식은 첫 멤버 값 종류(정수 벡터는 정수 칸)다. 성분 편집 상태 `InspectorComponentEdits`는 성분마다 숫자 칸 끌기 상태(`InspectorNumericEdit`)를 멤버 handle에 묶는다. Quat 확정은 지금 보이는 Euler와 같으면 쓰지 않는다(Euler ↔ quaternion 왕복 오차로 빈 undo가 쌓이지 않게). 색 편집 상태 `InspectorColorEdit`는 선택기 반영을 `pending`에 두고 닫힘(`ColorPicker::NotifyClosed` → onClosed)에 쓴다 — 취소는 onCancelled가 먼저 와 `pending`을 지우므로 쓰지 않고, 확인·바깥 누름 닫기는 쓴다(UE와 같다). 견본이 보일 수 없는 값(읽기 실패·영 quaternion)은 빈 칸·기본 색으로 행을 만들고 Warning이다.

### 29.5 시험

- EditorTests(창 없음, 리플렉션 시험 fixture — 모든 `ValueKind`·struct·배열·Map·Set·Optional·InstancedStruct·편집 메타 지정자를 가진 fixture 클래스 둘(부모·자식)):
  - 행 생성: 노출만, 범주 순서·묶음·고급·`ShowIf`·`DisplayOnly` 읽기 전용, struct·컨테이너 자식, 공통 조상 기준 타입(부모·자식 대상 → 부모 필드만), Event 없음, 상한 자르기.
  - 읽기: 한 대상 값, 여럿 같음·다름(Multiple), 컨테이너 원소 수 다름, 읽기 실패 행.
  - 쓰기: 종류마다 `Set`이 Transaction 하나("Edit {Name}")이고 undo로 돌아감, 끌기가 Transaction 하나, 컨테이너 op마다 Transaction 하나·undo, Optional·InstancedStruct op, 되돌리기, `Conflict` 뒤 다시 읽기, 범위 자르기, 편집 조건 False 거부(명령)·숨김, `WrongScope` 숨김.
  - 다시 읽기: revision 변화 → `UpdateItemStates`, 원소 수 변화 → `Refresh`, 선택 변화 → 다시 짓기, 대상 삭제 → 뺌.
  - 등록부: struct 사용자 정의가 기본보다 먼저, 클래스 배치 가장 가까운 것, 모듈 내림이 등록을 지움.
- 셸 self-test: Inspector 패널이 레벨의 선택 Actor를 보이고(Transform 세 행), 값 칸에 값을 넣으면 Actor 값이 바뀌고 Edit 메뉴 Undo 제목이 "Edit {Name}", Undo로 돌아감, 캡처(Inspector.ppm).
- 갤러리(ST6e): Strata 부품 갤러리 패널에 fixture 객체 Inspector.

### 29.6 선행

| ID | 내용 | 소유 | 단계 |
|---|---|---|---|
| SP-RF9 | `ReadBaselineValue` — 경로 하나의 노드 기준 값(클래스 기본값 레코드·선언 subobject 기본값 decode, 프리팹 인스턴스는 Prefab 13.4절 기준) | ObjectSerialization(이 세션이 더한다 — 작은 변경) | ST6c2 |
| — | 18장 명령 추가(제목 인자·`EditContainer`·`ResetToDefault`) | EditorBackend(이 세션) | ST6b1·ST6b3·ST6c2 |

### 29.7 한계와 후속

- 구성 요소 트리(STD116)·여러 Inspector 탭·잠금은 ST6d·ST9b. Property Matrix·즐겨찾기·Keyable 거르기(35.7 미룸)는 후속.
- struct·컨테이너·범주 복사 붙여넣기(STD117)는 ST6c 뒤.
- Set 원소·Map 키 편집은 원소 삭제·추가만(키 글자 바꾸기는 후속 — UE도 키 칸이 따로다).
- 여러 클래스 배치 합치기, 사용자 정의의 자식 행 공장(UE `CustomizeChildren` 전체 — 지금은 머리 행 공장과 멤버 숨김만)은 후속.
- Quat 행에서 대상마다 회전이 다를 때 각 하나만 확정하면 쓰지 않고 Warning이다(ST6b3a) — 대상마다 자기 회전에 그 각을 넣어 따로 합치기(UE `FMathStructProxyCustomization`)는 Transform 묶음 끌기와 함께 ST6d.
- Text 값 칸은 읽기 전용 글자다(ST6b2b) — 편집은 현지화 키·namespace 문맥(UE `STextPropertyEditableTextBox`)이 필요해 후속. enum 콤보는 대상 값이 다르면 고름 없음(빈 머리)이다 — 머리 글자 "Multiple Values"는 `TextComboBox`에 빈 고름 글자가 생기면 붙인다(InstancedStruct 형 콤보도 같다).
- InstancedStruct 형 콤보의 형 고정 메타(UE `StructTypeConst`)·후보 숨김 메타·검색 목록(UE struct viewer)은 후속(ST6b3c 세부 4).

### 29.8 단계

| 단계 | 내용 | 검증 |
|---|---|---|
| ST6b1 | Inspector 모듈 골격, `InspectorTargets`·`InspectorBuilder`·`InspectorSource`(행 생성 — 단일 값 종류·struct·범주·고급·읽기 전용, 읽기·Multiple), `FieldHandle::Read`, 18장 `SetProperty`·끌기 제목 인자 | EditorTests |
| ST6b2a | `FieldHandle` 쓰기(`Set`·끌기 네 단계·`IsEditable`), `InspectorTargets.commands`(없으면 읽기 전용), 명령 header(읽은 revision)·결과 Warning·충돌 다시 읽기, 끌기 하나·대상 바꿈 취소, 18장 이름 함수 | EditorTests |
| ST6b2b | 값 칸 등록부(`InspectorValueEditors`)와 기본 공장(bool·수·문자열·Name·Text·enum), `MakeValueElement` | EditorTests |
| ST6b2c | `InspectorView`·Inspector 패널(레벨 선택), 다시 읽기(revision·선택 통지 — STD113) | EditorTests, self-test·캡처 |
| ST6b3a | struct 값 칸(벡터·정수 벡터·Rotator·Quat·색 — 아래 세부), `FieldHandle::Child`·`SetMembers` | EditorTests |
| ST6b3b1 | 18장 `EditContainer`(Add·Clear·Insert·Delete·Duplicate — 아래 세부 2) | EditorTests |
| ST6b3b2 | 배열·정적 배열 행(머리·원소·원소 수 다름·원소 상한), `FieldHandle` 컨테이너 op·원본 격자 hook, 원소 수 변화 → `Refresh` | EditorTests |
| ST6b3b3 | Set·Map 행(키 행 이름·Map 값 칸·Set 키 글자) | EditorTests, self-test |
| ST6b3b4 | struct 원소 Duplicate(코어 경로 값 복사 — STD117 struct 복사와 같이 쓴다). **미룸(2026-12-11)**: Core 경로 연산 `PathDuplicateElement`(Array<E> 원소를 `ValueCopy`로 깊게 복사해 다음 자리에 넣기 — 경로 실행기의 IndexRequired·구조 바뀜·FixedLength·staged·external·setter·검증 hook 규칙을 Insert와 같이)가 먼저다(리플렉션 몫). 그때까지 명령은 NotEditable(Unsupported), 메뉴는 꺼진다 | EditorTests |
| ST6b3c1 | 18장 `SetOptional`·`SetInstancedType`(아래 ST6b3c 세부 2) | EditorTests |
| ST6b3c2 | Optional 행(모양 질의·`Optional` 마디·단추·다름 콤보·안쪽 값 칸 — 세부 3) | EditorTests |
| ST6b3c3 | InstancedStruct 행(`Instanced` 마디·담긴 struct 멤버·형 콤보 — 세부 4) | EditorTests, self-test |
| ST6b3d | 참조 고르기(객체·에셋·Soft 참조·클래스) | EditorTests, self-test |
| ST6c1 | 편집 조건·`ShowIf`·`InlineToggle`, 범위·단위, 편집 위치 숨김, 검색·보기 설정 연결 | EditorTests |
| ST6c2 | 기본값 다름·되돌리기(SP-RF9, `ResetToDefault`), Show Only Modified, 복사·붙여넣기(단일 값) | EditorTests, self-test |
| ST6d | 클래스 배치 등록(`InspectorClassLayout`), Actor 배치(STD116), 단일 속성 view | EditorTests, self-test·캡처 |
| ST6e | 부품 갤러리 패널에 Inspector | 캡처 |

**ST6b3a 세부(struct 값 칸 — UE `FMathStructCustomization`·`FColorStructCustomization`).**

1. 확인한 사실: Core 값 타입은 CoreTypeBindings 미러(`ROCKS_STRUCT(Binds = ...)`)로 리플렉션된다 — Vec2·Vec2d·Vec3·Vec3d·Vec4·Vec4d(x·y·z·w), IntVec2·IntVec3, Rotator·Rotatord(pitch·yaw·roll), Quat·Quatd(x·y·z·w), Color(r·g·b·a uint8)·LinearColor(r·g·b·a float), Transform(rotation Quatd·translation·scale). `Atomic`은 차이 저장 단위일 뿐 경로 접근은 멤버 단위 그대로다. `FieldValue`는 스칼라만 담는다 — struct 통째 쓰기는 멤버 쓰기 여럿을 `BeginTransaction`·`EndTransaction`으로 묶는다(18장).
2. `FieldHandle::Child(member)`: struct 행의 자식 중 필드 도구 이름이 member인 행의 handle이다(없으면 IsValid 거짓). 값 칸이 멤버 단위로 읽고 쓴다(대상마다 다른 멤버는 그 성분만 "Multiple Values").
3. `FieldHandle::SetMembers(Span<const InspectorMemberValue>)`(`{member, value}`): struct 행 하나의 여러 멤버를 Transaction 하나("Edit {struct 행 이름}")로 쓴다. 모든 대상이 이미 그 값인 멤버는 건너뛰고, 모두 같으면 명령 없이 성공이다. 멤버 쓰기가 거부·실패하면 Transaction을 취소하고(`CancelTransaction`) 그 결과를 돌려준다(Warning은 `Set`과 같다). 오류는 `Set`과 같고 없는 멤버는 NotFound다.
4. 기본 struct 공장(Inspector 모듈 기본 등록): 벡터 여덟(Vec2·Vec2d·Vec3·Vec3d·Vec4·Vec4d·IntVec2·IntVec3)은 `VectorInputBox`(성분 X·Y·Z·W, 축 색, 정수 벡터는 정수 칸) — 성분 확정은 그 멤버 `Set`, 성분 끌기는 그 멤버 끌기(`Child(member)`의 끌기 — Transaction 제목은 멤버 행 이름, UE 자식 handle과 같다). Rotator·Rotatord는 `RotatorInputBox`(Roll·Pitch·Yaw)로 같은 규칙이다. Quat·Quatd는 `RotatorInputBox`에 Euler로 보이고(UE FQuat 사용자 정의와 같다) 확정은 새 quaternion 네 멤버 `SetMembers`다 — 끌기는 성분 하나가 멤버 넷을 바꾸므로 ST6d(Transform 행 묶음 끌기)까지 끈다(입력만). LinearColor·Color는 `ColorPickerButton`(Color는 sRGB 바이트 ↔ 선형 변환, 알파 사용)이고 확정은 네 채널 `SetMembers`, 선택기 실시간 반영은 끝에 한 번 쓴다(취소는 쓰지 않는다). 다르면 첫 대상 색을 보이고 툴팁에 "Multiple Values"다.
5. struct 행은 값 칸과 함께 자식 행(멤버)을 그대로 펼칠 수 있다(UE 벡터 행과 같다). Transform 필드는 머리 값 칸이 없고 자식 행(rotation·translation·scale)이 위 공장을 쓴다 — UE Location·Rotation·Scale 순서·이름과 Actor Transform 묶음은 ST6d(STD116)다.
6. 다시 보이기(sync)는 멤버마다 다시 읽는다. 시험: 성분 확정·끌기가 Transaction 하나·제목, 다른 성분 다름, Quat Euler 왕복, 색 `SetMembers` 하나·같은 색 생략·멤버 실패 시 취소.

**ST6b3b 세부(컨테이너 — UE `FPropertyHandleArray`·`Set`·`Map`, `SPropertyEditorArray`).**

1. 확인한 사실(UE 5.8 `PropertyHandleImpl.cpp`·`PropertyEditorHelpers.cpp`): 범위 제목은 "Add Child"·"Clear Children"·"Insert Child"·"Delete Child"·"Duplicate Child"이고 Duplicate는 배열만이다. Set·Map 추가는 기본 키 원소가 이미 있으면 거부한다("Cannot add a new element to the set while an element with the same value exists"). 고정 길이 배열(C 배열)은 추가·지우기 단추가 없다. 머리 글자는 "{n} Array element(s)"·"Set"·"Map"이고 대상마다 원소 수가 다르면 "Multiple Values"다. Rocks 코어: 경로 연산 `PathInsertElement`·`PathRemoveElement`·`PathClear`·`PathInsertKey`·`PathEraseKey`·`PathContains`·`PathCount`가 있고, 기록부는 편집 항목마다 최상위 필드를 통째로 잡으므로(`TransactionRecorder`) 명령의 쓰기 함수가 이 연산을 불러도 undo가 된다. `PathDetach`는 원소를 대상으로 받지 않아 struct 원소를 깊게 복사하는 공용 연산이 없다(ST6b3b4).
2. **`EditContainer(header, targets, path, op, title)`**(18장 개정 14 — 18.6절 명령 표). op는 `ContainerOp` Add·Clear·Insert·Delete·Duplicate다. path는 Add·Clear면 컨테이너 필드 경로(끝 단계 선택자 없음), Insert·Delete·Duplicate면 원소 경로(배열은 Index, Set·Map Delete는 Key)다. 검증은 18.6절 1–6단계의 필드 몫(컨테이너 필드 경로로 — 원소 경로면 끝 선택자를 뗀다)과 8단계이고 7단계 `CheckEdit`는 값 검사라 보지 않는다. 모양 검사: 컨테이너가 아니거나 op·선택자가 그 종류에 맞지 않으면(Set·Map의 Insert·Duplicate, 배열의 Key 선택자) `TypeMismatch`, 정적 배열·struct 원소 Duplicate(ST6b3b4까지)는 `NotEditable`(원인 Unsupported), 대상마다 원소 번호가 원소 수 이상 `InvalidValue`(InvalidArgument), 원소 수가 상한(`maxElements`)이면 Add·Insert·Duplicate가 `InvalidValue`(CapacityExceeded), Set·Map Add에 기본 키가 이미 있으면 `InvalidValue`(AlreadyExists), Set·Map Delete에 그 키가 없으면 `InvalidValue`(NotFound)다. 거부한 대상 색인을 결과에 둔다. 적용은 자기 범위(제목 title, 비면 "Add Element"·"Clear Elements"·"Insert Element"·"Delete Element"·"Duplicate Element" — STD110) 안 `EditObjects` 한 번이고 편집 항목은 컨테이너 경로 + 종류(ElementAdded·Cleared·ElementAdded·ElementRemoved·ElementDuplicated)다. 대상마다: 배열 Add는 끝에 기본 원소, Insert는 그 번호 앞에 기본 원소, Delete는 그 원소 지움, Duplicate는 그 원소 값을 읽어 다음 자리에 넣음, Clear는 비움(이미 빈 대상은 바뀌지 않음), Set Add는 기본 키, Map Add는 기본 키 + 기본 값(값 struct는 `PathInsertKey`, 단일 값은 키 경로 `PathWrite`), Set·Map Delete는 `PathEraseKey`다. 기본 값은 UE처럼 영(0·false·빈 글자·Name None·null 참조·영 Guid)이고 enum은 값 0 열거자가 있으면 그것, 없으면 첫 열거자다(Rocks 경로 쓰기는 열거자가 아닌 값을 받지 않는다 — UE는 영 메모리라 0).
3. 배열·정적 배열 행(ST6b3b2): 머리 값 칸은 "{Count} Array element(s)"(다르면 "Multiple Values"), 원소 행 이름은 번호("0"·"1" — UE와 같다), 원소 행은 원소 수가 모든 대상에서 같을 때만 만든다. `InspectorMaxElementRows`(1000)개 뒤는 "{Count} more elements" 읽기 전용 행이다. 격자 머리 단추(추가·지우기)와 원소 메뉴(Insert·Delete·Duplicate)는 원본 hook이 `FieldHandle` 컨테이너 op를 부르고, 정적 배열은 단추·메뉴가 없다(격자 `fixedCount` — UiToolkit 35.14). 결과 원소 수가 바뀌면 원본이 `Refresh`(STD113). 구현 모양:
   - 마디 종류 `Container`(머리)·`More`(남은 원소 글자 행)를 더하고, 마디에 값 형식 `value`(필드는 `field.value`, 원소 행은 `field.element`), 원소 번호 `element`, 지을 때 본 원소 수 `count`·`countKnown`을 둔다. 원소 행의 `field`는 컨테이너 필드다(메타 — 범위·단위·노출은 컨테이너 필드 것, UE도 배열 원소 메타는 배열 속성 것을 본다). 원소 행은 struct 원소면 `Struct`(멤버가 자식 — 중첩 컨테이너도 같은 규칙), 아니면 `Value`다.
   - 짓기는 원소 수를 원본에 묻는다(짓는 쪽 `InspectorCounter` — 대상마다 `PathCount`, 정적 배열은 고정 수). 모두 같으면 원소 행, 다르거나 읽지 못하면 원소 행 없음이다. 원소 마디 키는 머리 키 씨앗 + 번호, `persistId`는 머리 것 + "/" + 번호다.
   - `FieldHandle::Type()`은 행 값 형식이다(원소 행은 원소 형식 — 값 칸 공장은 이것으로 고르고 읽는다). 등록부 `Find`도 값 형식을 받는다. `FieldHandle::EditContainer(op)`는 머리 handle이면 Add·Clear, 원소 handle이면 Insert·Delete·Duplicate를 18장 `EditContainer`로 보낸다(제목은 기본 — "Add Element" 등, UE도 행 이름 없는 고정 제목). 오류: 없는 키 NotFound, 컨테이너·원소 행이 아니거나 op가 그 행에 맞지 않음 Unsupported, 읽기 전용·명령 없음·정적 배열 PermissionDenied, 끌기 중 Busy.
   - 다시 읽기(`ReadValues`)는 머리마다 대상별 원소 수를 읽어 다름이면 `undetermined`, 지을 때와 다르면 `StructureChanged()`를 켠다(이때 원소 행 읽기 실패 Warning은 내지 않는다 — 다시 짓는다). 원본 `Rebuild()`는 같은 대상으로 표를 다시 짓는다. 격자 hook(`OnArrayAdd` 등)은 명령 뒤 바뀌었으면 `Rebuild()`(격자가 hook 뒤 `Refresh`를 부른다 — 35.10.1), 보기 `Reread`는 바뀌었으면 `Rebuild()` 뒤 격자 `Refresh`다(undo·다른 쪽 편집).
   - `CanArrayInsert`·`CanArrayDuplicate`는 원소 수가 상한 미만이고(Duplicate는 struct 원소가 아니고 — ST6b3b4) 행이 쓰기 가능할 때다.
4. Set·Map 행(ST6b3b3): 원소 경로 키는 마디 표가 소유한다(경로 해시에 키 wire). Map 원소 행 이름은 키 글자, 값 칸은 값 종류 공장이다. Set 원소 행은 키 글자 읽기 전용 칸이다(키 바꾸기는 29.7절 후속). Insert·Duplicate 메뉴는 없다. 구현 모양:
   - 머리 헤더 문구는 격자 `containerKind`(Set·Map — "{n} Set element(s)"·"{n} Map element(s)")이고 원소 행도 같은 `containerKind`다. 격자는 Map 원소 이름을 원본 `displayName`(키 글자)으로, Set 원소 이름을 배열처럼 번호로 보이고 Set·Map 원소 메뉴는 Delete만 둔다(UiToolkit 35.15 — UE도 Insert·Duplicate는 배열만).
   - 짓는 쪽 질의(`InspectorCounter`)는 Set·Map이면 키도 묻는다(`InspectorElements` — 원소 수와 삽입 순서 키 wire). 원본은 대상마다 `PathCount`·`PathReadKeys`로 읽고 키를 `AppendValuePathKey`(ObjectRuntime 공용 — ReflectionText와 같은 함수)로 wire로 바꿔, 모든 대상의 수와 키 byte(순서 포함)가 같을 때만 원소 행을 만든다. 다르면 머리가 "Multiple Values"다.
   - 표는 키마다 자기 wire 버퍼(`keyWires` — 바깥 배열이 자라도 버퍼 주소가 그대로)와 마디별 경로 키 복사(`keys` — 마디 `keyStart`·`keyCount`)를 쥐고 `PathOf`가 단계와 키를 함께 돌려준다. 짓기 Frame은 경로 키와 단계별 원소 순번을 지니며, 원소·멤버 키 씨앗과 persistId는 순번이다(".../slots/0/weight" — 배열과 같은 모양).
   - Map 원소는 값 종류대로 `Value`·`Struct` 마디(값 struct는 멤버가 자식 — 경로 끝 단계가 Key), Set 원소는 `Key` 마디다(값 칸은 지을 때 만든 키 글자 레이블 — 경로로 읽을 값이 없다, `CanWrite` 거짓, 원소 메뉴는 머리의 읽기 전용 상태를 따른다). 키 글자는 `AppendScalarText`(enum은 열거자 도구 이름 — 이름 없는 값은 정수와 Warning), Name None·null ClassRef·null Soft 참조는 "None", ClassRef는 클래스 표시 이름, Soft 참조는 객체 경로다.
   - 다시 읽기는 Set·Map 머리마다 수와 키를 다시 읽어 수가 다르거나 보이는 원소 행 키 byte가 다르면 `StructureChanged()`(지우고 다른 키를 넣은 undo·다른 쪽 편집 — 같은 수라도 다시 짓는다).
   - `FieldHandle::EditContainer`는 Set·Map 원소 행에서 Delete만 받고(Insert·Duplicate Unsupported) `CanArrayInsert`·`CanArrayDuplicate`는 거짓이다. 머리 Add는 기본 키(18장 — 이미 있으면 AlreadyExists 거부).

**ST6b3c 세부(Optional·InstancedStruct — UE `SPropertyEditorOptional`·`SInstancedStructPicker`).**

1. 확인한 사실:
   - UE Optional(`PE/Private/UserInterface/PropertyEditor/SPropertyEditorOptional.cpp`): 모든 대상이 unset이면 값 칸이 "Set to Value" 단추다(툴팁 "Set Optional to default value." — `PE/Private/PropertyCustomizationHelpers.cpp` 230행). 모든 대상이 set이면 행이 안쪽 값 마디만 보이고(`FDetailPropertyRow`의 `bForceShowOnlyChildren` — `DetailPropertyRow.cpp` 34–63행) 속성 단추 자리에 X 단추가 붙는다(`EPropertyButton::OptionalClear` — 툴팁 "Clear Optional", 아이콘 `Icons.X` = `Common/close`, `PropertyEditorHelpers.cpp` 896–900행). 대상마다 다르면 콤보 "Multiple States"·"Set all to Value"·"Set all to None"이다(43–45행 — "Set all to Value"는 모두 지운 뒤 기본 값으로 set). 값 칸 폭은 170이다. Transaction 제목은 "Set Optional"(`PropertyHandleImpl.cpp` 5793행)·"Clear Optional"(5963행)이다.
   - UE InstancedStruct(`StructUtilsEditor/Private/SInstancedStructPicker.cpp`): 콤보 단추 글자는 담긴 struct 표시 이름, 비면 "None", 대상마다 다르면 "Multiple Values"다(237–256행). 고르기 목록은 Base struct 자신과 파생만이고(107–113행) 메타 `StructTypeConst`면 형을 바꾸지 못한다(151행). 고르면 Transaction "Set Struct"(401행)로 모든 대상을 그 형 기본 값으로 만든다(`InitializeAs` — 같은 형이어도). 담긴 struct 멤버는 자식 행이다.
   - Rocks 코어: 단일 값 Optional은 `PathRead`·`PathWrite`의 `FieldValue::present`다(`SetProperty`가 이미 받는다 — 18장 ST4e2b2 시험). Optional<값 struct>는 `PathEmplaceOptional`·`PathResetOptional`·`PathIsOptionalSet`, InstancedStruct는 `PathSetInstancedType`·`PathClearInstanced`·`PathReadInstancedType`이다(담기 조건 `detail::CheckInstancedStructContent`, Base 파생, 위치 깊이 + struct 깊이 ≤ `MaxStructDepth`). 등록 타입 전체 목록은 `TypeRegistry::ListTypeVersions`(TypeId 순)다.
2. **명령(18장 개정 15 — 18.6절 명령 표).**
   - `SetOptional(header, targets, path, set, title)`: path는 Optional 필드다(끝 선택자 없음). 검증은 1–6단계 필드 몫과 8단계이고, 필드가 Optional이 아니거나 끝 선택자가 있으면 `TypeMismatch`다. set이면 모든 대상을 기본 값으로 set한다(이미 set인 대상도 기본 값 — UE "Set all to Value"와 같다). 단일 값은 기본 값(`EditContainer` 기본 원소 값 규칙 — 영, enum은 값 0 열거자)을 present로 `PathWrite`, 값 struct는 `PathEmplaceOptional`이다. set이 아니면 set인 대상만 unset으로 만든다(단일 값은 present = false `PathWrite`, 값 struct는 `PathResetOptional` — 이미 unset인 대상은 바뀌지 않는다). 편집 항목은 path + `Committed`(UE `ValueSet`)다. 범위 이름은 title이다(비면 "Set Optional"·"Clear Optional").
   - `SetInstancedType(header, targets, path, type, title)`: path 끝은 InstancedStruct 값이다(필드·struct 멤버, 배열·정적 배열 원소 Index, Map 값 Key). 필드 몫은 끝 선택자를 뗀 필드 경로로 본다(`EditContainer`와 같다). 값 형식(끝 선택자가 없으면 `field.value`, 있으면 `field.element`)이 InstancedStruct가 아니면 `TypeMismatch`다. type이 0이면 비우기이고(이미 빈 대상은 바뀌지 않는다), 아니면 쓰기 전에 형을 본다: 등록되지 않음 `InvalidValue`(NotFound), struct가 아님·담을 수 없음(`CheckInstancedStructContent`)·Base 자신이나 파생이 아님 `InvalidValue`(InvalidArgument). 원소 경로면 대상마다 원소 번호(원소 수 미만)·키 존재를 쓰기 전에 본다(`InvalidValue` — InvalidArgument·NotFound, 대상 색인). 적용은 모든 대상을 그 형 기본 값으로 만든다(같은 형이어도 — 코어·UE와 같다). 깊이 합 위반은 쓰기에서 `Failed`다(위치 깊이는 경로 실행기가 안다). 편집 항목은 path + `Committed`, 범위 이름은 title(비면 "Set Struct")이다.
   - 둘 다 7단계 `CheckEdit`(값 검사)는 보지 않는다. 기본 값 함수(`DefaultEnumValue`·`MakeDefaultValue`·`AppendDefaultKey`)는 명령 공용 내부 파일(`Private/Commands/CommandDefaults`)로 옮긴다.
3. **Optional 행(ST6b3c2).**
   - 짓는 쪽 질의는 `InspectorQueries`다(`InspectorCounter`를 바꾼다 — 원소 질의 `count`와 모양 질의 `shape`). 모양 질의는 Optional이면 모든 대상의 set 여부(단일 값은 `PathRead`의 present, 값 struct는 `PathIsOptionalSet`), InstancedStruct면 담긴 형이 같은지와 그 lease를 답한다(`InspectorShape` — `state` Same·Different·Unreadable, `set`, `type`).
   - Optional 필드는 마디 종류 `Optional`이다(값 형식 `value`는 안쪽 형식 `field.element`, 모양은 마디에 둔다). 모두 set이고 안쪽이 단일 값이면 이 마디가 값 행이다(읽기·쓰기·끌기가 `Value`와 같다 — 읽은 값의 present는 참, 쓰기는 `SetProperty`). 모두 set이고 안쪽이 값 struct면 멤버가 자식이다(경로 `opt.member`). unset·다름이면 자식이 없다. 읽지 못하면 그 행은 읽기 전용이고 읽기 실패 Warning 규칙(29.4절 11)을 따른다.
   - 값 칸은 원본이 만든다(모양이 원본 몫이라 등록부 밖 — 안쪽 칸만 등록부): 모두 unset이면 "Set to Value" 단추(툴팁 "Set Optional to default value."), 다르면 `TextComboBox` "Multiple States"(고름 0)·"Set all to Value"·"Set all to None", 모두 set이면 안쪽 형식 공장(등록부 `Find(field.element)` — 단일 값 종류·struct 사용자 정의)의 칸 뒤에 X 단추(`icons::CloseSmall`, 툴팁 "Clear Optional"), 공장이 없으면(일반 값 struct) X 단추만이다. 다시 보이기는 안쪽 칸 위임을 그대로 부르고, 다름 콤보는 고름을 0으로 되돌린다.
   - `FieldHandle::Shape()`(모양), `FieldHandle::SetOptional(set)`(18장 `SetOptional`, 제목 기본). 오류: Optional 행이 아님 Unsupported, 읽기 전용·읽지 못함·명령 없음 PermissionDenied, 끌기 중 Busy. 모두 unset인데 지우기면 명령 없이 성공이다(빈 undo가 쌓이지 않게).
   - 다시 읽기(`ReadValues`)는 `Optional`·`Instanced` 마디마다 모양을 다시 읽어 지을 때와 다르면 `StructureChanged()`다(STD113 — set·unset이 바뀌면 자식이 바뀐다, 다시 짓는다).
   - 구현 기록(ST6b3c2): 값 행·멤버 부모 판정은 마디 공용 함수 `IsValueNode`(`Value`, 또는 단일 값 안쪽의 Same·set `Optional`)·`HasMemberNodes`(`Struct`, 또는 값 struct 안쪽의 Same·set `Optional`)이고 읽기·쓰기·`CanWrite`·멤버 키가 이것을 쓴다. 모양 질의 함수는 `InspectorShapeFunction`(경로·값 종류·struct 안쪽 여부 → 모양·lease)이고 원본 몫은 `InspectorSourceShapes.cpp`다(InstancedStruct 모양은 ST6b3c3까지 Unsupported). 다름 모양의 `set`은 거짓이고, 다름 행은 미정(`undetermined`)이 아니다(콤보가 다름을 보인다 — set 값 행의 값 다름만 미정). Optional 칸은 `Editors/OptionalValueEditor.cpp`(`MakeOptionalValue` — 원본 `MakeValueElement`가 안쪽 공장과 함께 부르고, 칸 등록은 공용 `KeepCell`)다. 시험 `InspectorOptional_SingleValueRows`·`_StructMembers`·`_DifferentTargets`·`_ReadOnlyRows`·`_ValueCells`(EditorTests). 화면 확인은 Optional 필드를 가진 에디터 컴포넌트가 아직 없어 ST6e 갤러리 캡처 때 한다.
4. **InstancedStruct 행(ST6b3c3).**
   - InstancedStruct 값(필드·멤버·배열 원소·Map 값)은 마디 종류 `Instanced`다(값 형식은 그 InstancedStruct 형식 — type은 Base, 0이면 제한 없음). 모두 같은 형이고 비어 있지 않으면 그 struct 멤버가 자식이다. 표가 그 형 lease를 쥔다(`InspectorTable::leases` — 멤버 스키마 수명).
   - 값 칸은 등록부 기본 공장(값 종류 InstancedStruct — 기본 공장 33개)이다: `TextComboBox` "None" + 후보 표시 이름이고, 고름은 지금 형이다(다르면 고름 없음 — enum 콤보와 같은 한계, 29.7절). 고르면 `FieldHandle::SetInstancedType(type)`(18장 `SetInstancedType`, "None"은 0)이다.
   - 후보는 `FieldHandle::StructChoices(out)`다: `ListTypeVersions`의 struct 가운데 담을 수 있고 Base 자신이나 파생인 것을 표시 이름 순으로 둔다(`InspectorStructChoice{type, displayName}`). 오류는 Shape·SetOptional과 같은 규칙이다.
   - 범위 밖(29.7절 후속): 형 고정 메타(UE `StructTypeConst`)·후보 숨김 메타·검색 목록(UE struct viewer).

### 29.9 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-11 | 설계: 확인한 사실(UE `SDetailsView`·`IPropertyHandle`·Transaction 제목·기본값·사용자 정의 등록·`SActorDetails`, Rocks 격자·편집 명령·경로·편집 메타·기본값·선택), STD107–STD118, 구조·세부·시험·선행 SP-RF9·한계, 단계 ST6b1–ST6e |
| 2 | 2026-12-11 | ST6b1 구현 기록(29.4절 10·11항): 선언 순서는 기반 변경 `TypeEditorMeta::fieldOrder`(EditorMetadata 개정 16)로, 빈 범주는 선언 타입 표시 이름, `FlattenStruct` 멤버 범주, 읽기 실패 Warning 묶음, 값 칸·컨테이너 행은 ST6b2·ST6b3 |
| 3 | 2026-12-11 | ST6b2를 ST6b2a(쓰기)·ST6b2b(값 칸 공장)·ST6b2c(보기·패널·다시 읽기)로 나눔. ST6b2a: 쓰기 오류(NotFound·Unsupported·PermissionDenied·Busy·WrongContext)와 명령 결과는 성공 안의 `CommandResult`, Rejected 말고는 쓴 뒤 다시 읽기, 끌기 갱신은 그 행만 다시 읽기 |
| 4 | 2026-12-11 | ST6b2b 구현 기록(29.4절 12항): 값 칸 공장 형식·기본 공장 18개·끌기 취소·글자 상자 쓰기 조건·같은 값 Set 생략·공장 없는 종류 Warning, 29.7절 Text 편집·enum 다름 머리 글자 후속 |
| 5 | 2026-12-11 | ST6b2c 구현 기록(29.4절 13항): 공장 결과 `InspectorValueCell`(값 칸 + 다시 보이기 위임), 원본 `SyncCells`(초점·끌기 칸 제외)·지워진 대상 빼기, `InspectorView` 다시 읽기 순서·안내 글, `InspectorPanel`·모듈 등록·셸 배치 판 5, 패널 검사 캡처 함수. self-test: 레벨을 만들어 Actor를 고르고 Enabled를 바꿔 "Edit Enabled"·캡처(Inspector.ppm)·Undo·선택 비움·레벨 닫기 |
| 6 | 2026-12-11 | ST6b3을 a(struct 값 칸)·b(컨테이너·`EditContainer`)·c(Optional·InstancedStruct)·d(참조 고르기)로 나눔, ST6b3a 세부(Core 값 타입 미러, `Child`·`SetMembers`, 기본 struct 공장, Quat 끌기는 ST6d, Transform 머리 없음) |
| 7 | 2026-12-11 | ST6b3a 구현 기록(29.4절 14항): Core 값 타입 미러 멤버 `Edit`·범주 노출, `SetMembers` 순서·취소, 기본 공장 32개, 성분·색 편집 상태, Quat 같은 Euler 확정 생략, 29.7절 Quat 다른 회전의 각 하나 확정은 ST6d |
| 8 | 2026-12-11 | ST6b3b를 b1(`EditContainer`)·b2(배열 행)·b3(Set·Map 행)·b4(struct 원소 Duplicate)로 나눔, ST6b3b 세부(UE 확인 사실·명령 검증과 적용·기본 원소 값·행 모양) |
| 9 | 2026-12-11 | ST6b3b2 구현 기록(ST6b3b 세부 3항): 노드 Container·More 종류와 값 타입·원소 번호·원소 수, 원소 행 1000개 상한과 More 행, 원소 수 다름은 머리 행만, `FieldHandle::Type()`·`EditContainer`, 구조 바뀜 재구성, 격자 `fixedCount`(UiToolkit 35장 개정 7) |
| 10 | 2026-12-11 | ST6b3b3 구현 기록(ST6b3b 세부 4항): 표 경로 키(`keyWires`·`keys`), 질의 `InspectorElements`(수 + 키 wire, 모든 대상 byte 같음), Key 마디(Set 키 글자 칸), Map 키 글자 이름(None·ClassRef·Soft·enum 규칙), 키 바뀜 다시 짓기, Set·Map 원소 Delete만, ObjectRuntime `AppendValuePathKey`(ReflectionText 중복 제거), 격자 Set·Map 원소 모양(UiToolkit 35장 개정 8) |
| 11 | 2026-12-11 | ST6b3b4 미룸: Core 경로 원소 복사 연산(`PathDuplicateElement`)이 먼저(리플렉션 경로 실행기 몫) — 다음은 ST6b3c |
| 12 | 2026-12-11 | ST6b3c 세부와 ST6b3c1–3 나눔: UE Optional·InstancedStruct 확인 사실, 18장 `SetOptional`·`SetInstancedType`(STD110 — `ContainerOp` 확장 대신 명령 둘), Optional 행은 UE 단추 모양(STD111 — 체크 상자 대신), 모양 질의·`Optional`·`Instanced` 마디, 형 콤보 후보 |
| 13 | 2026-12-11 | ST6b3c2 구현 기록(ST6b3c 세부 3항): `IsValueNode`·`HasMemberNodes`, 모양 질의 함수와 원본 파일, 다름 행은 미정 아님, `OptionalValueEditor`·`KeepCell`, 시험 다섯, 화면 확인은 ST6e |
