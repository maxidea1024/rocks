## 41. 편집 거르기·알림·모달과 UI 머티리얼(UW4u — 15장 G4–G6, 9장 UW4u)

- 상태: 개정 2(2026-12-05 — a1 구현·리뷰 반영 완료, 41.5절). 개정 1은 설계. 이 장이 UW4u의 기준이다.
- 범위: 15장 빈칸 G4(필터 식·필터 칩·검색 콤보)·G5(알림 toast)·G6(모달·대화상자)와 9장 UW4u(UI 머티리얼 연결)다.
- 나눔:
  - UW4u-a는 머티리얼이 필요 없는 편집 부품이다(ToolElements). a1 거르기, a2 알림, a3 모달·대화상자.
  - UW4u-b는 머티리얼 연결이다. 머티리얼 `UserInterface` 영역 번역·쿠킹은 MaterialSystem MS2·MS3에서 끝났다(15장 MS7 행). b는 UI 그리기 쪽이고, 세부 설계는 b 착수 때 41.4에 쓴다.

### 41.1 UW4u-a1 거르기(G4)

1. **텍스트 필터 식**(UE `FTextFilterExpressionEvaluator`, `TextFilterExpressionEvaluator.cpp`)
   - ToolElements `TextFilterExpression`은 식을 한 번 해석해 두고 항목마다 평가한다. 해석 방식은 `TextFilterMode` Basic(글자·논리만)·Complex(키 비교·수 낱말 — 기본)다(UE `ETextFilterExpressionEvaluatorMode`).
   - 문법(UE와 같다):
     - 나란한 낱말은 AND다. 연산자는 대문자 `AND`·`&&`·`&`, `OR`·`||`·`|`, `NOT`·`!`이다. `AND`·`OR`·`NOT`은 뒤에 공백이나 `(`가 올 때만 연산자다(소문자·끝의 `OR`는 글자).
     - 괄호로 묶는다.
     - 낱말 글자: 기본 Partial(포함), 앞 `+` Exact, 앞 `...` EndsWith, 뒤 `...` StartsWith, 그다음 앞 `-`는 뒤집기다(UE `ETextFilterTextComparisonMode` — `TextFilterTextMode`).
     - `"…"`·`'…'`는 공백·연산자를 담는 한 낱말이고 안의 `\"`·`\\`는 글자다. 낱말 전체가 따옴표 구일 때만 따옴표를 떼고, 낱말 중간의 구는 따옴표째 글자로 남는다(UE `ConsumeTextImpl`). 따옴표 구도 Partial이다.
     - Complex: `키 연산 값` — `=`·`==`·`:`(Equal), `!=`·`!:`(NotEqual), `<`, `<=`·`<:`, `>`, `>=`·`>:`(UE `ETextFilterComparisonOperation` — `TextFilterComparison`). 값은 글자 낱말이고 그 비교 방식(`+`·`...`)과 뒤집기(`-`)가 붙는다. 낱말 전체가 수(`-12.5`)면 부호를 뒤집기로 읽지 않는다(UE `ConsumeNumber`).
     - 함수: `AddFunction(이름, delegate)`로 등록한 이름 바로 뒤의 `(…)`는 호출이고 괄호 안 글자를 넘긴다(UE `AddFunctionTokenCallback`).
     - 연산자만 있고 글자 낱말이 없으면 식 전체를 글자 하나로 찾는다(UE `SetFilterText`).
   - 평가 입력은 `TextFilterTarget`이다.
     - `bool TestText(StringView value, TextFilterTextMode)`: 기본 글자(이름 등) 비교(UE `TestBasicStringExpression`).
     - `bool TestKey(StringView key, StringView value, TextFilterComparison, TextFilterTextMode)`: 키 비교. 모르는 키는 거짓이고 NOT은 뒤집는다(UE).
     - 도우미 `TextFilterCompareText`·`TextFilterCompareValue`(UE `TextFilterUtils` — 양쪽이 수면 수 비교, 아니면 Equal·NotEqual만 글자 비교, 크기 비교는 거짓). 대소문자는 ASCII만 접는다(Core `StringView` 비교).
   - 빈 식(공백 — 전각 공백·NBSP 포함)은 모두 맞는다.
   - 해석 오류(닫히지 않은 따옴표, 짝 없는·빈 괄호, 피연산자 없는 연산자, 키·값 없는 비교, 괄호·NOT 깊이 `TextFilterMaxDepth` 초과)는 InvalidArgument와 byte 자리다. 실패한 식은 어떤 항목도 맞지 않는다(UE `TestTextFilter`). 검색 상자가 오류를 보인다(22장 `SetError`).
2. **검색 콤보**(UE `SSearchableComboBox`, `SSearchableComboBox.cpp`)
   - ToolElements `SearchableComboBox`는 `ComboBox` 펼침 목록 위에 `SearchBox`를 둔다.
   - 펼치면(누름·키 모두) 검색 상자에 초점이 간다(UE `SetMenuContentWidgetToFocus`).
   - 글자가 바뀌면 공백으로 나눈 낱말이 모두 이름에 든 항목만 남기고(UE `RefreshOptions` — 낱말마다 Contains, 대소문자 무시) 거른 첫 항목을 강조한다. Enter는 강조 항목을 고르고(남은 항목이 없으면 고르지 않는다), ↑↓는 거른 목록을 오가며, Escape는 닫는다.
   - 고른 항목 번호는 원본 번호다.
   - 엔진 확장(UiFramework — 검색 콤보만의 사본을 두지 않는다):
     - `ComboBox::Args::makeHeader`: 펼침 목록 위에 둘 Element 공장이다(펼칠 때마다 부른다. null·부모 있음은 InvalidArgument로 펼치기 실패). 머리가 있으면 `MenuAnchor::SetFocusMenuOnOpen`을 켠다.
     - `SetOptionFilter(Delegate<bool(usize)>)`·`RefreshOptionFilter(highlightFirst)`: 거른 행은 접힌다. highlightFirst면 첫 보이는 행을 강조하고, 아니면 강조가 거른 행일 때만 옮긴다. 보이는 행이 없으면 강조 없음(-1)이다. 강조 행 스크롤은 다음 배치의 미룬 요청이다(23.2절).
     - `MoveHighlight(int32 step)`·`SelectHighlighted(SelectionCause)`: 머리가 받은 ↑↓·Enter를 목록으로 넘긴다. 보이는 행만 오가고 끝에서 멈춘다.
     - `MenuAnchor::SetFocusMenuOnOpen(bool)`: 눌러서 열어도 메뉴 안 첫 초점 요소로 초점을 옮긴다.
   - 검색 상자는 늦춤 없이 바로 거른다. 펼칠 때(onOpening) 검색 글자를 비운다.
3. **필터 막대**(UE `SBasicFilterBar`·`SFilter`, `SBasicFilterBar.h`)
   - ToolElements `FilterBar`는 켤 수 있는 필터 칩 줄이다.
   - 앞의 깔때기 아이콘 단추(UE `MakeAddFilterButton` — `Icons.Filter`, 툴팁 "Open the Add Filter Menu to add or manage filters.")가 추가 메뉴를 연다.
     - 맨 위 "Reset Filters"(칩을 모두 지움, 칩이 없으면 쓸 수 없음 — UE `PopulateCommonFilterSections`).
     - 범주 묶음마다 체크 항목: 고르면 칩을 더하고 켜며, 체크된 것을 고르면 칩을 지운다(UE `FrontendFilterClicked`).
   - 칩은 색 띠 + 이름이다(UE `SFilter`).
     - 누름은 켬·끔, Ctrl+누름은 모두 켬, Alt+누름은 모두 끔, 두 번 누름은 이것만 켬, 가운데 단추는 지움이다(UE `FilterCtrlClicked`·`FilterAltClicked`·`FilterDoubleClicked`·`FilterMiddleButtonClicked`).
     - 오른쪽 단추·Shift+F10 문맥 메뉴(UE 5.8 `GetRightClickMenuContent`): "Filter Options" — `Remove: 이름`·`Enable Only This: 이름`, "Bulk Filter Options" — `Enable All Filters`·`Disable All Filters`·`Remove All Filters`·`Remove All But This: 이름`. 항목 툴팁은 UE 글자다.
     - 접근성은 체크 상자(켜짐이 Checked — UE `SFilterCheckBox`)다.
   - 칩 집합이나 켬이 바뀌면 동기로 알린다. 같은 범주는 OR, 다른 범주는 AND다(UE `FFilterCategory` — 앱이 판정한다).
4. **갤러리**: Editor Parts 탭 "Filtering" 묶음.
   - 필터 식 검색 상자 + 필터 막대 + 결과 목록(견본 자산 30개 — 이름·Type·Size 키).
   - 검색 콤보(항목 60개).
5. **시험**
   - 식: 나란한 AND·연산자 별칭·소문자 or·끝의 OR·우선순위·괄호·OR 셋 이상, 글자 변형·따옴표 구(공백·NOT·Exact·낱말 중간·이스케이프·빈 따옴표)·끝의 `-`·`--x`, 키 비교 별칭·값 변형·NOT 비교·수 비교·모르는 키, Basic 방식, 함수, 연산자만 있는 식, 유니코드 공백, 긴 낱말 줄, 오류 자리(한글 byte 포함)와 실패 상태·깊이 한도.
   - 검색 콤보: 키로 펼치기·마우스로 펼치기 초점, 거르기·낱말 AND·첫 일치 강조·원본 번호·Enter·↑↓·끝 멈춤·빈 결과 Enter·Escape.
   - 콤보 확장(UiFramework): 머리 공장 오류, 일반 콤보 거르기·여러 칸 이동·양 끝·int32 끝값, 닫힌 콤보 ↑↓, 강조 없음 확인 키, 머리 초점.
   - 필터 막대: 추가 메뉴(Reset·범주 제목·체크·더하기·지우기), 칩 누름·Ctrl·Alt·두 번·가운데, 문맥 메뉴 항목 전부(오른쪽 단추·Shift+F10), 꺼진 칩 모양·접근성, 알림.
   - self-test 1건.

### 41.2 UW4u-a2 알림(G5)

UE `FSlateNotificationManager`·`SNotificationList`·`SNotificationItem`(`NotificationManager.h`, `SNotificationList.h`)을 따른다.

- ToolElements `NotificationManager`는 창마다 하나다. 창 오른쪽 아래에 알림 목록(쌓임 — 새 것이 아래)을 둔다.
  - 창 내용 위 overlay 층이다. 입력은 알림 상자만 받는다.
- `AddNotification(NotificationInfo) → SharedPtr<NotificationItem>`. `NotificationInfo`는 다음을 담는다.
  - 글자, 보조 글자
  - 아이콘(없으면 상태 아이콘)
  - 지속(`expireDuration` — 기본 5초, 0이면 수동)
  - `fadeIn`·`fadeOut`(0.15초·1초 — UE 기본)
  - 완료 상태 사용 여부
  - 단추들(글자·콜백·보일 상태)
  - 하이퍼링크
  - 닫기 단추 여부
  - 접힘 체크 상자(`Don't show again`)
- `NotificationItem`
  - `SetCompletionState(Pending·Success·Fail)`: Pending은 throbber, Success는 녹색 체크, Fail은 빨간 X다.
  - `SetText`, `ExpireAndFadeout`, `Fadeout`
  - 사라짐 알림(`OnExpired`)
- 시간은 Application 프레임 시계다(20.3절 — self-test는 수동 시계). 알림이 없으면 타이머가 없다.
- 갤러리: Editor Parts 탭 "Notifications" 묶음 — 보통·Pending → Success·Fail·단추 둘·하이퍼링크·수동 닫기.
- 시험: 쌓임 순서·지속 뒤 사라짐·fade 불투명도·상태 아이콘·단추 콜백·수동 닫기·창 크기 바뀜 뒤 자리. self-test 1건.

### 41.3 UW4u-a3 모달·대화상자(G6)

1. **모달 창**(UE `FSlateApplication::AddModalWindow`, `SlateApplication.cpp` `AddModalWindow`)
   - UiWindowHost `UiWindowSet::AddModalWindow(desc, content, owner) → UiWindow*`.
   - 모달 창은 owner 위에 뜬다(가운데, OS owner 관계).
   - 열려 있는 동안 집합의 다른 창은 입력을 받지 않는다. 다른 창을 누르면 모달 창을 앞으로 가져오고, 제목 막대를 반짝이며(39.1 `FlashTitleBar` — UE도 반짝인다) 작업 표시줄 주의를 끈다.
   - 모달은 쌓인다(맨 위만 입력). 닫히면 아래 것이나 owner가 앞이다.
   - 이벤트 루프는 하나다. UE는 모달 루프를 따로 돌지만, Rocks는 결과를 콜백으로 받는다(비동기). 차단 대기는 게임 lane을 멈추므로 두지 않는다.
2. **대화상자 부품**(ToolElements)
   - `CustomDialog`(UE `SCustomDialog`): 제목, 아이콘, 내용 Element, 단추 줄(글자·기본·취소 표지)이다. 단추를 누르면 결과 번호를 알리고 닫는다.
     - Enter는 기본 단추, Escape는 취소 단추(없으면 닫기 = 취소 번호)다.
     - 창 크기는 내용에 맞춘다(최소·최대).
   - `MessageDialog`(UE `FMessageDialog`·`SMessageDialog`): 메시지 + 표준 단추 묶음(`Ok`·`OkCancel`·`YesNo`·`YesNoCancel`·`YesNoYesAllNoAll` 등 — UE `EAppMsgType`)이고, 결과는 `AppReturnType`이다.
     - 아이콘은 정보·경고·오류다.
     - 메시지는 고를 수 있는 글자이고, 복사 단추가 있다(UE "Copy Message").
   - `CheckBoxList`(UE `SCheckBoxList`): 머리 "모두" 체크(세 상태) + 항목 체크 목록이고, 고른 항목 집합을 낸다.
3. **갤러리**: Editor Parts 탭 "Dialogs" 묶음.
   - Message(OK·YesNoCancel·오류)·Custom(내용 + 단추 셋)·CheckBoxList 대화상자 열기 단추와 결과 글자.
   - 모달 동안 갤러리 창은 입력을 받지 않는다.
4. **시험**
   - 모달 입력 차단(다른 창 누름 무시·모달 반짝임 요청), 쌓임, 닫힌 뒤 복원.
   - 대화상자 결과(단추·Enter·Escape)·CheckBoxList 세 상태.
   - self-test 1건(가짜 창 — UiWindowHost 시험과 같은 방식).

### 41.4 UW4u-b UI 머티리얼(9장 UW4u)

착수 때 쓴다(머티리얼 실행 API·UI 정점 입력 타입·UiRender 파이프라인 경로 조사 뒤). 범위는 9장 UW4u 문단 (1)–(6)이다.

### 41.5 a1 구현 중 정한 것(개정 2)

1. **공용 대소문자 비교**: Core `StringView`의 `Contains`·`StartsWith`·`EndsWith`(기본 ASCII 대소문자 무시)와 `EqualsIgnoringAsciiCase`를 쓰고, 정렬용 `CompareIgnoringAsciiCase`를 `StringView.h`에 더했다. 명령 표(`CommandBindingTable`)와 SparksCompiler `CheckPackages.cpp`의 사본은 지웠다.
2. **식 구조**: 해석은 임시 배열에 하고 성공했을 때만 바꾼다(할당 실패·해석 오류면 실패 상태 — 반쯤 해석한 식을 남기지 않는다). AND·OR는 n항 노드라 긴 낱말 줄도 재귀 깊이가 늘지 않고, 재귀는 괄호·NOT 깊이(`TextFilterMaxDepth` 64)로 묶인다.
3. **UE와 다른 점(개선)**:
   - 우선순위는 NOT > AND > OR다(UE는 AND·OR가 같은 단계에서 왼쪽부터 — `a OR b c`가 `(a OR b) AND c`).
   - NOT은 비교 전체에 붙는다(`NOT type=x` — UE는 `!type`을 먼저 평가해 식이 실패한다).
   - 키 앞 `-`도 비교를 뒤집는다(UE는 조용히 버린다).
   - 닫히지 않은 따옴표는 오류다(UE는 그 구를 조용히 버린다). 대신 홑따옴표는 글자(영숫자·비ASCII) 바로 뒤에서는 구를 열지 않는다(`Player's`는 글자 — `-'a b'`는 구).
   - 연산자만 있는 식의 앞뒤 공백은 다바이트 공백(전각·NBSP)도 뗀다.
   - 함수는 이름과 `(` 사이에 공백이 없고 등록한 이름일 때만이다(UE는 `rock (a)`도 함수 `rock`으로 읽는다).
   - 수 낱말은 낱말 전체가 수일 때만이다(UE는 `5abc`를 `5 AND abc`로 나눈다).
4. **검색 콤보**: 낱말 나누기는 필터 식과 같은 공백 판정(`Private/Filtering/FilterText.h` — 전각 공백·NBSP 포함)이다. 눌러서 펼치면 초점 원인은 Pointer, 키로 펼치면 Navigation이다(`Button::ActivatingCause`). 빈 콤보 누름(NotReady)은 Debug 로그다.
5. **검색 콤보 키**: 검색 상자의 키 미리보기(`EditableText::SetOnKeyPreview`)가 ↑↓·Enter·Escape를 편집기보다 먼저 받는다. 보이는 행이 없을 때 Enter는 고르지 않고 Debug 로그다. 콤보 키 처리의 선택 실패는 Warning 로그다.
6. **필터 막대 배치**: 칩 줄은 `WrapStack` `UseAllottedSize`(UE `SWrapBox`)다. 배치 전 첫 측정은 넓은 한도(`FilterBarFirstMeasureExtent`)로 한 줄이다(한도 0이면 첫 프레임이 칩마다 줄을 바꿔 높다). 꺼진 칩은 불투명도 0.45다. 칩 문맥 메뉴는 막대 원점의 문맥 anchor(26.9절)에서 연다. 칩 누름·놓기는 Button이 다루고(capture·밖에서 놓기), 두 번째 누름의 활성화가 EnableOnly다. 칩을 줄에서 떼지 못하면 Error 로그와 NotFound이고 상태는 그대로다.
7. **명령 표 검색은 따로 둔다**: `CommandBindingTable`의 `keybind:`·`context:`·`unbound` 토큰은 UE 단축키 편집기 규칙(34.7절 — 따옴표면 정확 일치)이라 필터 식과 의미가 다르다. 해석기를 합치지 않는다.
8. **아직 없는 것**: 추가 단추의 켜짐 배지(`Icons.BadgeModified`)·저장된 검색·사용자 정의 텍스트 필터(15장 G4 — Strata 콘텐츠 브라우저 단계).
9. **갤러리**: Editor Parts 탭 "Filter Search"(검색 상자 — 늦춤 없음, 필터 막대 — Mesh·Sound 칩이 꺼진 채 있다, 개수 글자, 자산 30개 목록, 오류 글자는 글자 번호), "Searchable Combo"(`T_<재질>_<채널>` 60개, 고른 항목 글자).
10. **시험**: `ToolElements_TextFilterExpression*`(4건), `ToolElements_SearchableComboBox*`(2건), `UiFramework_ComboBox*` 거르기 3건(`ComboFilterTests.cpp`), `ToolElements_FilterBar*`(3건), self-test 290 `FilteringFailed`(친 식·OR·키 비교·수 비교·칩 OR/AND·오류 표시와 빈 목록·검색 콤보 Enter). ToolElements 시험의 같은 글꼴 대역 7개는 `ToolElementsTestShaper.h` 하나로 합쳤다.
