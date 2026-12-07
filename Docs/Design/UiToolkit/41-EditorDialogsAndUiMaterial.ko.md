## 41. 편집 거르기·알림·모달과 UI 머티리얼(UW4u — 15장 G4–G6, 9장 UW4u)

- 상태: 개정 8(2026-12-07 — b 설계 교차 검증 반영, 41.9절). 개정 7은 b 설계(41.4절), 개정 6은 a3b 구현(41.8절), 개정 5는 a3b 설계 구체화(41.3절 a3b), 개정 4는 a3a 구현(41.7절), 개정 3은 a2(41.6절), 개정 2는 a1(41.5절), 개정 1은 설계. 이 장이 UW4u의 기준이다.
- 범위: 15장 빈칸 G4(필터 식·필터 칩·검색 콤보)·G5(알림 toast)·G6(모달·대화상자)와 9장 UW4u(UI 머티리얼 연결)다.
- 나눔:
  - UW4u-a는 머티리얼이 필요 없는 편집 부품이다(ToolElements). a1 거르기, a2 알림, a3 모달·대화상자.
  - UW4u-b는 머티리얼 연결이다. 머티리얼 `UserInterface` 영역 번역·쿠킹은 MaterialSystem MS2·MS3에서 끝났다(15장 MS7 행). b는 UI 그리기 쪽이고 설계는 41.4절이다(b1–b7).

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

UE `FSlateNotificationManager`·`SNotificationList`·`SNotificationItemImpl`·`SNotificationBackground`(Runtime/Slate — `NotificationManager.cpp`, `SNotificationList.cpp`, `SNotificationBackground.cpp`)을 따른다. UE처럼 런타임 층(UiFramework `Notifications/`)에 둔다(게임 UI도 쓴다).

1. **목록**: UiFramework `NotificationList`는 창마다 하나다. 앱이 창 루트 Overlay 맨 위에 둔다. 창 Application 트리에 붙지 않은 목록의 `AddNotification`은 NotReady다(움직이지 못하는 알림을 남기지 않는다).
   - 창 오른쪽 아래에서 위로 쌓는다. 새 알림이 맨 아래이고 앞의 것은 위로 밀린다(UE `FRegionalNotificationList::Arrange` — 마지막부터 아래). 모서리 여백은 UE `NotificationOffset`(15, 20)이다.
   - 목록 자신은 입력을 받지 않고 알림 상자만 받는다(SelfHitTestInvisible). 창 위로 넘친 알림은 숨긴다(UE HideWindow). 목록이 사라지면 남은 알림은 끊긴다(목록 포인터·타이머 — UE MyList TWeakPtr).
   - `Application::SetNotificationList`·`NotificationList::Find(element)`로 트리 어디서나 찾는다(UE `FSlateNotificationManager::Get()` 대응 — 전역 없이 창의 Application).
   - UE는 알림마다 작업 영역 모서리의 OS 창을 띄운다. Rocks는 창 안 층이다(게임·편집 같은 경로, OS 창 없는 플랫폼) — 41.6절.
2. **`NotificationInfo`**(UE `FNotificationInfo` — 기본값도 UE와 같다)
   - `text`(굵게 12)·`subText`(보통 글자 — 비면 접힘)
   - `image`(비우면 Rocks 로고 — UE `UnrealCircle.Thick`), 32×32
   - `fadeInDuration` 0.5초·`fadeOutDuration` 2초·`expireDuration` 1초
   - `useThrobber` 참·`useSuccessFailIcons` 참·`useCopyToClipboard` 거짓
   - `widthOverride` 320(0이면 내용 폭)
   - `fireAndForget` 참(더하자마자 ExpireAndFadeout)
   - `defaultState`(None이 아니면 더한 뒤 그 상태)
   - `buttons`: 글자·툴팁·콜백·보일 상태(한 상태 — UE `FNotificationButtonInfo` 생성자 1) 또는 상태별 보임·사용 가능 delegate(생성자 2)
   - `checkBoxText`·`checkBoxState`·`onCheckBoxChanged`(콜백이 있을 때만 보인다)
   - `hyperlinkText`(기본 "Show Log")·`onHyperlink`(있을 때만 보인다)
3. **`NotificationItem`**(UE `SNotificationItem`)
   - `SetText`·`SetSubText`·`SetHyperlink`·`SetExpireDuration`·`SetFadeInDuration`·`SetFadeOutDuration`
   - `SetCompletionState(None·Pending·Success·Fail)`: Pending은 도는 throbber(1초 한 바퀴 — 40×40 고리, 41.6절 3번), Success는 초록 체크 원, Fail은 빨간 X 원(UE `Icons.SuccessWithColor.Large`·`ErrorWithColor.Large`). 단추 보임·사용 가능이 상태를 따른다.
   - `ExpireAndFadeout`(나타난 뒤 expire가 지나면 사라짐)·`Fadeout`(바로 사라짐)·`Pulse(색)`
   - 나타남: 불투명도 0→1(fadeIn), 원하는 크기 배율 Y 0→1(0–0.2초)·X(0.2–0.5초, QuadOut) — 내용은 제 크기이고 잘려 드러난다(UE SBorder DesiredSizeScale·ClipToBounds). 사라짐: 불투명도 1→0(fadeOut). 사라짐이 끝나면 목록에서 빠지고 `onFadedOut`을 알린다.
   - glow: UE 5.8 표준 알림(`SNotificationItemImpl`)은 glow 곡선(완료 상태·Pulse 0.75초, 나타남 0.5–0.55초)을 계산하지만 그리지 않는다(`GetGlowColor`는 사용자 내용 알림 `SNotificationItemExternalImpl`의 테두리만 쓴다). Rocks는 표준 알림 바탕 외곽선 색으로 그린다(Success 초록, Fail 빨강, 그 밖은 Pulse 색 — 알파 1→0). 완료 상태·Pulse glow가 시작되면 나타남 glow로 돌아가지 않는다(UE GlowCurve 핸들 교체) — 41.6절.
   - 배치(UE `ConstructInternals`): 바탕(`SNotificationBackground` — Notifications 색 둥근 상자 5, 검정 외곽선 1, 왼쪽 위 (4, 4)에 로고 워터마크 크기 clamp(높이×2.5, 130, 220)·색 Notifications×1.15, 안 여백 (16, 8)). 그 안: 아이콘 칸(throbber·상태 아이콘·기본 아이콘 겹침, 위 정렬), 10 떨어져 글자 열 — 글자(+복사 단추), 보조 글자·하이퍼링크·체크 상자(위 10·아래 2), 단추 줄(위 5, 오른쪽 정렬, 단추마다 오른쪽 4 — 단추가 없어도 빈 줄). 하이퍼링크·체크 상자·단추는 글자 툴팁이다. 글자는 `widthOverride − 50`에서 줄바꿈한다.
   - 복사 단추(UE "Copy to Clipboard"): 글자와 보조 글자를 줄바꿈으로 이어 클립보드에 쓴다.
4. **시간**: 알림마다 Application 프레임 타이머(`StartFrameTimer`)로 움직인다. 움직일 것(나타남·지속·사라짐·throbber·glow)이 없으면 타이머를 놓는다. 시험·self-test는 수동 시계다.
5. **갤러리**: Editor Parts 탭 "Notifications" 묶음 — 단추 넷으로 띄운다: Info(UE 기본 — 1초 지속), Pending(throbber — 안의 Complete는 Success 뒤 사라짐, Fail 뒤에는 Retry·Dismiss), Details(보조 글자·하이퍼링크·체크 상자·복사), Manual(사라지지 않음 — Dismiss로 Fadeout). 아래 글자에 마지막 사건을 남긴다.
6. **시험**: 쌓임 순서·자리(창 크기 바뀜 뒤), 나타남·지속·사라짐 시간과 불투명도·크기 배율, 상태 아이콘·throbber, 단추 보임(상태)·콜백, 하이퍼링크·체크 상자·복사, Fadeout·Pulse 외곽선, 사라짐 뒤 목록에서 빠짐·onFadedOut, 움직임 없으면 타이머 없음, Find. self-test 1건.

### 41.3 UW4u-a3 모달·대화상자(G6)

a3a(모달 창 기반)와 a3b(대화상자 부품)로 나눈다. 단계마다 리뷰·커밋이다.

#### a3a 모달 창(UE `FSlateApplication::AddModalWindow`·`ShouldProcessUserInputMessages`·`ProcessWindowActivatedEvent`)

1. **플랫폼**(PlatformWindow)
   - `WindowDesc::owner`(const Window*): OS owner 관계다(Windows `CreateWindowEx` hWndParent — owner 위에 늘 있고, owner와 함께 최소화되며, 작업 표시줄 단추가 없다). `WindowDesc::centerOnOwner`: owner 창 가운데에 놓는다(작업 영역 안으로 밀어 넣는다).
   - `Window::SetClientSize(width, height)`·`Window::CenterOn(const Window& other)`: 내용에 맞춘 창(UE `ESizingRule::Autosized`)이 첫 배치 뒤 크기를 정하고 owner 가운데로 옮긴다. Win64만, 그 밖은 Unsupported다.
2. **서비스**(UiCore `ModalWindowService` — UiHostServices 칸, 39.1 `WindowAttentionService`와 같은 방식)
   - `OpenModal(ModalWindowRequest&&, const SharedPtr<Element>& content) → Result<ModalWindowId>`: 요청한 요소의 창이 owner인 모달 창을 연다. 요청은 제목, 크기(0이면 내용에 맞춤), 최소·최대 크기, 크기 조절 여부, 닫기 요청 콜백(창 X·Alt+F4 — 대화상자는 취소로 본다)이다.
   - `CloseModal(ModalWindowId)`: 닫는다(없으면 NotFound).
   - UiFramework `OpenModalWindow(element, request, content)`·`CloseModalWindow(element, id)`가 element 창의 서비스를 찾는다(없으면 NotReady — 헤드리스·창 밖).
3. **창 집합**(UiWindowHost `UiWindowSet`)
   - `AddModalWindow(ModalWindowRequest&&, content, UiWindow& owner) → Result<ModalWindowId>`: 창 공장(`SetWindowFactory` — 기본 `platform::Window::Create`, 시험은 가짜 창)으로 owner·가운데 놓기 창을 만들고 직접 그린 테두리(제목 막대)를 단다. 크기 0이면 숨긴 채 만들어 첫 배치에서 내용 원하는 크기(최소·최대로 자름)로 맞추고 owner 가운데로 옮긴 뒤 보인다.
   - 모달 스택: 맨 위 모달만 입력을 받는다(모달 안에서 연 비모달 창도 막힌다 — 그 창이 필요하면 모달로 연다). 다른 창의 입력(키·글자·마우스·휠·터치)은 버린다(UE `ShouldProcessUserInputMessages`). 막힌 창에서 누름(마우스·터치·제목 막대)이 오면 맨 위 모달을 앞으로 가져오고(`ShowAndActivate`) 제목 막대를 반짝인다(UE `ProcessWindowActivatedEvent` — BringToFront·FlashWindow). 막힌 창의 닫기 요청(X·Alt+F4)은 지운다. UE와 다른 개선이다: UE는 막힌 창을 OS로 끄지 않고(`WindowsApplication.cpp` — "effectively disables a window without actually disabling it natively", `EnableWindow`는 `ExternalModalStart`에서만) 막힌 창의 WM_CLOSE도 `OnWindowClose`로 보낸다. Rocks는 모달 동안 주 창이 닫히지 않게 지운다.
   - 모달이 닫히면(CloseModal·창 X) 스택에서 빠지고 아래 모달이나 owner가 앞으로 온다.
   - 창마다 Application에 서비스를 단다(Add·AddModalWindow).
   - 이벤트 루프는 하나다. UE는 모달 루프를 따로 돌지만 Rocks는 결과를 콜백으로 받는다(비동기 — 차단 대기는 게임 lane을 멈추므로 두지 않는다).
4. **시험**: 가짜 창 공장(UiWindowHost 시험 방식 — 이벤트를 넣는 가짜 창): 모달 열기(owner·가운데·자동 크기), owner 입력 차단과 누름 시 앞으로·반짝임, 키·글자 차단, 막힌 창 닫기 요청 지움, 쌓임(맨 위만 입력), 닫힌 뒤 아래·owner 복원, 모달 창 X는 닫기 요청 콜백, 서비스 경로(OpenModalWindow·CloseModalWindow·없으면 NotReady).

#### a3b 대화상자 부품(ToolElements `Dialogs/`)

근거는 UE 5.8 `Engine/Source/Developer/ToolWidgets/{Public,Private}/Dialog/SCustomDialog`·`SMessageDialog`·`DialogUtils`, `SCheckBoxList`, `Engine/Source/Editor/UnrealEd/Private/Dialogs/Dialogs.cpp`(`SChoiceDialog` — 에디터 `FMessageDialog::Open`이 쓰는 대화상자), `GenericPlatformMisc.h`(`EAppMsgType`·`EAppReturnType`·`EAppMsgCategory`)다.

1. **값 형식**(파일마다 하나):
   - `AppMessageType`(UE `EAppMsgType`): Ok, YesNo, OkCancel, YesNoCancel, CancelRetryContinue, YesNoYesAllNoAll, YesNoYesAllNoAllCancel, YesNoYesAll.
   - `AppReturnType`(UE `EAppReturnType` — 같은 순서): No, Yes, YesAll, NoAll, Cancel, Ok, Retry, Continue.
   - `AppMessageCategory`(UE `EAppMsgCategory` — 같은 순서): Warning, Error, Success, Info.
   - `CustomDialogButtonRole`(UE `SCustomDialog::EButtonRole`): Custom, Cancel, Confirm.
2. **`CustomDialog`**(UE `SCustomDialog`): 모달 창 안 내용이다(창 자체는 a3a 모달 창 — UE는 SWindow를 상속하지만 Rocks는 창 호스트가 창을 만든다).
   - `CustomDialogButton`: 글자(`Text`)·툴팁·누름 콜백·역할·`primary`(UE `SetPrimary` — `PrimaryButtonStyle`)·`focus`(UE `SetFocus`)·`enabled`. 단추마다 `SetButtonEnabled(index, enabled)`로 나중에 바꾼다(UE `TAttribute<bool>` 대신).
   - 인자(UE 기본값): 제목, 내용 Element, 단추 목록, 아이콘(`VectorImageKey` — 비면 없음, 크기 `iconSize` 0이면 아이콘 원래 크기 대신 24), `beforeButtons`(단추 앞 왼쪽 칸 — UE `BeforeButtons`), `rootPadding` 4, `buttonAreaPadding` (20,16,0,0), `contentAreaPadding` 0, `useScrollBox` 참·`scrollBoxMaxHeight` 300, `autoCloseOnButtonPress` 참, `clientSize`(0이면 내용에 맞춤 — UE `ESizingRule::Autosized`), `minButtonWidth` 0(메시지 대화상자는 80 — UE `StandardDialog.MinDesiredSlotWidth`), `uniformButtons` 거짓(참이면 모든 단추 폭이 가장 넓은 단추와 같다 — UE `SChoiceDialog` `SUniformGridPanel`), 단추 사이 8(UE `StandardDialog.SlotPadding` 왼쪽 8).
   - 배치(UE `Construct`·`CreateContentBox`·`CreateButtonBox`): 테두리(바탕 `ToolPanel.GroupBorder` = 테마 Panel, 여백 rootPadding) 안에 세로로 [아이콘 | 내용(scrollBoxMaxHeight를 넘으면 세로 스크롤)] 줄(채움)과 [beforeButtons | 빈 칸 | 단추들(오른쪽)] 줄(buttonAreaPadding)이다. 단추가 없으면 단추 줄도 없다.
   - 결과: 단추를 누르면 `LastPressedButton`에 번호를 남기고, autoClose면 창을 닫은 뒤 단추 콜백을 부른다(UE `OnHotkeyPressed` 순서). 창이 닫히면 `onClosed(result)`를 한 번 부른다 — result는 누른 단추 번호, 단추 없이 닫혔으면 `CustomDialogClosed`(-1 — UE `INDEX_NONE`).
   - 키(UE `FDialogCommands` Confirm=Enter·Cancel=Escape): Enter는 Confirm 역할 단추(마지막 것 — UE "the last with that role"), Escape는 Cancel 역할 단추다. 초점 단추가 Enter를 먼저 받는다(UE `SButton`이 먼저 처리). Escape에 Cancel 단추가 없으면 창을 닫는다(결과 `CustomDialogClosed` — UE는 아무것도 하지 않는다; Rocks는 모든 대화상자를 Escape로 닫을 수 있게 한다).
   - 창 X·Alt+F4: 닫는다(결과 `CustomDialogClosed` — UE도 창 닫힘이 `OnClosed`이고 `LastPressedButton`은 -1이다).
   - 처음 초점(UE `CreateButtonBox` 규칙): `focus` 단추가 있으면 마지막 것, 없으면 마지막 primary 또는 Confirm 단추, 없으면 마지막 단추다. 열 때 그 단추에 초점을 준다(UE `SetWidgetToFocusOnActivate`).
   - 열기: `Show(from, onClosed)` — from이 붙은 창 위 모달로 연다(`OpenModalWindow` — 제목·clientSize, 크기 조절 없음, 창 X는 위 규칙). 이미 열려 있으면 AlreadyExists, 모달 서비스가 없으면 NotReady(`OpenModalWindow`와 같다). `Close(result)`로 코드에서 닫는다.
3. **`MessageDialog`**(UE 에디터 `SChoiceDialog` — `FMessageDialog::Open`): `CustomDialog`로 만든다.
   - 인자: 범주(`AppMessageCategory`, 기본 Warning — UE `OpenMsgDlgInt`), 형식(`AppMessageType`), 메시지(`Text`), 제목, `wrapMessageAt` 512.
   - 단추(UE `SChoiceDialog` switch — 첫 단추가 primary·Confirm): Ok=[Ok], YesNo=[Yes, No], OkCancel=[Ok, Cancel], YesNoCancel=[Yes, No, Cancel], CancelRetryContinue=[Continue, Retry, Cancel], YesNoYesAllNoAll=[Yes, No], YesNoYesAllNoAllCancel=[Yes, No, Cancel], YesNoYesAll=[Yes, No, YesAll]. Cancel 단추는 Cancel 역할이다. 글자는 UE `FDialogButtonTexts`(Loc 키 `ToolElements.Dialog.Yes` 등 — "No"·"Yes"·"Yes All"·"No All"·"Cancel"·"OK"·"Retry"·"Continue").
   - "Apply to All" 체크 상자(UE `SChoiceDialog` — YesNoYesAllNoAll·YesNoYesAllNoAllCancel만 보임, 다른 형식은 자리만 차지하고 숨음): 켜고 Yes·No를 누르면 결과가 YesAll·NoAll이다. 툴팁 "Make your choice of Yes or No apply to all remaining items in the current operation".
   - 결과 `onClosed(AppReturnType)`: 누른 단추의 값이다. Escape·창 X는 Cancel이다(UE `SChoiceDialog` — `Response` 초기값 Cancel, `OnKeyDown` Escape → Cancel; Cancel 단추가 없는 형식도 같다).
   - 배치(UE 값): rootPadding 16, 아이콘 24(위 정렬), 메시지 왼쪽 16, 내용 최대 높이 550(UE `MaxHeight(550)` — 넘으면 스크롤), 단추 줄 위 32, 단추 최소 폭 80·같은 폭. 메시지 글꼴은 Normal(UE `StandardDialog.LargeFont` = Normal).
   - 아이콘(UE `FDialogUtils::GetMessageCategoryIcon` — `*WithColor.Large`): Warning·Error는 경고 삼각형(`icons::Warning`)에 Warning·Error 색, Success는 `icons::Success`에 Success 색, Info는 `icons::Info`에 Foreground다.
   - 복사(UE "Copy Message"): 단추 줄 왼쪽 SimpleButton(`icons::Copy`, 툴팁 "Copy the text in this message to the clipboard (CTRL+C)")과 Ctrl+C(macOS Cmd+C)가 메시지를 클립보드에 쓴다(`Platform::writeClipboardText` — 없으면 Unsupported를 Warning 로그). 메시지는 고를 수 없는 글자다(UE `STextBlock`와 같다 — 복사 단추·Ctrl+C로 대신한다).
4. **`CheckBoxList`**(UE `SCheckBoxList`): 머리 줄([모두 체크 상자 | 항목 열 글자]) + 체크 목록(ListView, 선택 없음)이다.
   - 인자: 항목 열 글자(`itemHeaderLabel`), `includeGlobalCheckBoxInHeaderRow` 참(거짓이면 머리 체크 상자를 숨기고 자리는 둔다 — UE Hidden), 바뀜 콜백(항목 번호, 머리 체크면 -1 — UE `OnItemCheckStateChanged`).
   - 항목: `AddItem(Text, checked)`·`AddItem(Element, checked)` → 번호, `RemoveItem(index)`, `RemoveAll()`, `IsItemChecked(index)`(범위 밖은 거짓), `Values(out)`(UE `GetValues`), `Count()`.
   - 머리 체크 상태(UE `UpdateAllChecked`): 켠 것·끈 것이 섞이면 Indeterminate, 모두 켜짐이면 Checked, 그 밖(빈 목록 포함)은 Unchecked. 머리를 누르면 Checked가 아니면 모두 켜고 Checked면 모두 끈다(UE `SCheckBox` 토글 — Indeterminate → Checked).
   - 열: 체크 열 고정 폭 23(UE `CheckBoxColumnWidth`), 항목 열 채움. 머리 칸 안 체크 상자를 위해 `HeaderColumnArgs::content`(UE `SHeaderRow::Column` `HeaderContent`)를 더한다 — 열 머리 칸이 글자 대신 그 요소를 담는다.
5. **갤러리**: Editor Parts 탭 "Dialogs" 묶음 — Message 단추 셋(Ok 정보, YesNoCancel 경고, YesNoYesAllNoAll 오류), Custom 단추(내용 글자 + 단추 셋 "Save"(primary·Confirm)·"Don't Save"·"Cancel"(Cancel)), Check List 단추(CheckBoxList 대화상자 — OK·Cancel)와 마지막 결과 글자. 모달 동안 갤러리 창은 입력을 받지 않는다(a3a).
6. **시험**: `CustomDialog` 결과(단추 번호·Enter=Confirm·Escape=Cancel·Cancel 없는 Escape·창 X=-1, 처음 초점 규칙, autoClose 끔, 이미 열림, 서비스 없음 NotReady, 단추 끄기), `MessageDialog` 형식별 단추·결과 값·Apply to All·Escape·X=Cancel·복사(단추·Ctrl+C·클립보드 없음), `CheckBoxList` 세 상태·머리 토글·추가·빼기·콜백 번호, HeaderRow 머리 칸 내용. 시험의 모달 서비스는 가짜(내용을 두 번째 Application 루트로 두고 닫힘을 센다)다. self-test 292 `DialogsFailed`(갤러리 Dialogs 단추로 열고 단추·키로 닫아 결과 글자 확인 — self-test Application에 가짜 모달 서비스를 달아 내용을 갤러리 위 Overlay 층에 둔다).

### 41.4 UW4u-b UI 머티리얼(9장 UW4u)

범위는 9장 UW4u 문단 (1)–(6)이다. UE 기준은 다음이다.

- Slate 머티리얼 그리기: `SlateRHIRenderingPolicy.cpp`·`SlateMaterialShader.cpp`·`SlateElementPixelShader.usf`·`SlateVertexShader.usf`
- `FSlateBrush` 머티리얼 resource
- `UImage::GetDynamicMaterial`
- `URetainerBox`

교차 검증 결과는 개정 8에서 반영했다(41.9절).

#### UE 방식(확인한 것)

- **셰이더 타입.** Slate 머티리얼 셰이더 `FSlateMaterialShaderVS·PS`는 정점 팩토리가 없는 `FMaterialShader`다. 거르기는 `MaterialDomain == MD_UI` 하나다(`SlateMaterialShader.cpp:28–31, 47–50`).
- **픽셀 셰이더 순열.** Slate 셰이더 종류마다 있다(`ChooseMaterialShaderTypes` — Default·Border·RoundedBox·글자·선·Custom).
- **정점 위치.** `WorldPosition = (px, py, 0)`이다(화면 픽셀, `SlateVertexShader.usf:22, 38`).
- **정점 UV 채널**(`SlateVertexShader.usf:51–56`):

  | 채널 | 내용 |
  |---|---|
  | 0 | brush uv |
  | 1 | tiling |
  | 2 | 0 |
  | 3 | 픽셀 크기 |
  | 4 | `MaterialTexCoords`(로컬 위치 / 로컬 크기) |

- **픽셀 TexCoord**(`SlateElementPixelShader.usf:163–182, 531–546`):
  - TC0은 `MeshUVs`다. Default·RoundedBox는 uv × tiling, Border는 테두리 uv다.
  - TC1은 원래 uv, TC2는 tiling이다.
  - TC3부터는 위 정점 채널 표 번호를 그대로 쓴다(머티리얼 UV가 4개 이상일 때).
- **색.**
  - Substrate 경로(`:222–244`): 알파는 블렌드별이다.

    | 블렌드 | 픽셀 출력 |
    |---|---|
    | Translucent·AlphaComposite | (휘도, coverage) |
    | Additive | (휘도, 1) |
    | Modulate | (투과, 0) |
    | AlphaHoldout | (0, coverage) |

  - 비-Substrate 경로(`:247–253`)는 (emissive, opacity)이고, Additive면 (emissive × opacity, 0)이다.
  - 그 결과에 정점 색을 곱하고, Additive면 정점 알파를 한 번 더 곱한다(`:299–322`).
- **블렌드 표**(`GetMaterialBlendState`, `SlateRHIRenderingPolicy.cpp:550–582`).

  | 블렌드 모드 | 블렌드 상태 |
  |---|---|
  | Opaque·Masked | 블렌드 없음 |
  | Translucent | SrcAlpha·InvSrcAlpha, 알파는 One·InvSrcAlpha |
  | Additive | One·One |
  | Modulate | RGB만 Zero·SrcColor |
  | AlphaComposite | One·InvSrcAlpha |
  | AlphaHoldout | Zero·InvSrcAlpha |

- **대체.** 셰이더가 없으면 proxy fallback(영역 기본 머티리얼)으로 내려간다. 끝까지 없으면 그리지 않는다(`:1157–1175`). UI 영역 기본 머티리얼은 Surface 기본과 같은 에셋이다(`Material.cpp:581–597`). 그런데 그 에셋은 MD_UI 필터 때문에 Slate 셰이더가 없어 실제로는 그리지 못한다.
- **동적 머티리얼·retainer.**
  - `UImage::GetDynamicMaterial`은 brush resource가 머티리얼이면 `UMaterialInstanceDynamic`을 만들어 brush에 다시 넣는다(`Image.cpp:392–412`).
  - `URetainerBox`는 effect material의 텍스처 파라미터(기본 이름 `Texture`, `RetainerBox.cpp:13`)에 retained 표면을 넣는다.

#### Rocks 결정

1. **정점 입력 축이 없다**(9장 (2) 개정).
   - UI 머티리얼 pass는 UE처럼 정점 입력 타입이 없는 머티리얼 셰이더 타입이다. 표지는 `ShaderTypeMaterialShader`만 있고 `ShaderTypeVertexInputAxis`는 없다. 쿠킹·라이브러리·`FindMaterialEntry(bundle, type, NoVertexInputType)`가 이미 이 조합을 지원한다(검증 — 41.9절).
   - UI 정점 형식은 셰이더 원문이 고정한다.
   - MaterialSystem 5장 표와 16장 MUT1은 이 결정으로 고쳤다.
2. **기본 머티리얼도 UI pass를 컴파일한다.**
   - 거르기는 `domain == UserInterface || engineDefaultMaterial`이다.
   - 엔진 기본 머티리얼이 모든 머티리얼 pass 타입을 컴파일하는 Rocks 규칙(MaterialSystem 11.3절 EC3, Renderer 21.4절)을 따른다. `DefaultMaterialComplete`는 축 없는 타입도 `NoVertexInputType` 하나로 요구한다.
   - 그래서 UE의 "UI 기본 = Surface 기본"이 실제로 그려진다(Rocks 개선).
3. **색은 UE Substrate 경로를 따른다.**
   - Rocks 머티리얼 lowering이 UE `SubstrateCreateUIMaterial`과 같은 Unlit BSDF다. UI Additive emissive에는 lowering이 이미 opacity를 곱했다(`LowerSurface.cpp:778–788`).
   - 픽셀 출력은 블렌드별로 다음과 같고, 그 뒤 × 정점 색, Additive면 × 정점 알파다(UE와 같다).

     | 블렌드 | (색, 알파) |
     |---|---|
     | Opaque·Masked | (emissive, 1) |
     | Translucent·AlphaComposite | (emissive, saturate(opacity)) |
     | Additive | (emissive, 1) |
     | Modulate | (emissive, 0) |
     | AlphaHoldout | (0, saturate(opacity)) |

   - Masked는 `clip(OpacityMask − MATERIAL_OPACITY_MASK_CLIP)`이다.
   - Surface 기본 머티리얼도 emissive를 쓴다(UE와 같은 식). 격자가 보이려면 결정 6의 위치가 필요하다.
4. **머티리얼 셰이더는 쿠킹한 Project 셰이더 집합에서만 온다**(RenderBase `EngineRenderResources::ProjectShaders`).
   - 런타임 머티리얼 컴파일은 없다.
   - 라이브러리는 실행 파일 셰이더 타입 집합 해시가 같아야 열린다(`ShaderSet.cpp:279` TypeSetMismatch). 그래서 쿠킹을 여는 프로그램은 Commandlet과 같은 셰이더 타입 모듈을 싣는다.
5. **TexCoord는 UE 채널 그대로다.**

   | TexCoord | 값 |
   |---|---|
   | TC0 | 정점 uv(brush uv — Rocks 정점 uv에는 tiling이 이미 곱해져 있다) |
   | TC1 | 같은 uv |
   | TC2 | (1, 1) |
   | TC3 | 요소 픽셀 크기 |
   | TC4 | 로컬 uv(로컬 위치 / 로컬 크기) |
   | TC5 이상 | 0 |

   - 차이: UE TC1은 tiling 전 uv이고 TC2는 tiling 값이다. Rocks 정점은 tiling 전 uv를 따로 싣지 않는다. tiled brush에서 TC1·TC2를 읽는 UE 머티리얼만 다르게 그려진다(41.9절 기록).
   - 정점 단계 UV 채널(`MaterialVertexInputs`)도 같은 번호다.
6. **위치와 VIEW 값.**
   - world·translated world·local 위치는 (px, py, 0)이다(대상 픽셀 좌표, UE와 같다).
   - 카메라 위치는 0이고 변환은 단위 행렬이다.
   - 화면 위치는 (SvPosition.xy / 대상 크기, 0, 1)이다. viewSize는 대상 크기다.
   - 시간 셋(time·realTime·deltaTime)은 `UiMaterialPass` 상수다.
   - 나머지 VIEW·VERTEX 값은 UE 기본값이다(MaterialContext가 공급하지 않는 값과 같다). 값별 표는 b1에서 `UiMaterialSupply.rsh` 머리에 쓴다.
   - USER_INTERFACE `FontSignedDistanceData`는 0이다(UI 머티리얼 글자는 제외 목록).

#### 모듈 의존

| 모듈 | 더하는 의존 | 까닭 |
|---|---|---|
| MaterialRuntime | ShaderCore | `MaterialCapabilityTierOf`(RendererShaders에서 옮김 — 형식 사실 → 머티리얼 등급) |
| RendererShaders | MaterialRuntime | 옮긴 등급 함수 사용(하위 호환 없음) |
| UiRender | MaterialRuntime | 거르기·판정·상수 평가. MaterialSchema·NodeGraph·ObjectRuntime까지 딸려 오지만 순환은 없다(무게만 늘어난다) |
| UiCore | 없음 | `UiMaterialDesc`는 머티리얼 타입을 전방 선언 Span으로 받는다(RenderData `RenderMaterialDesc`와 같은 방식) |
| UiFramework | MaterialRuntime | `DynamicMaterialInstance`를 쥐는 `MaterialBrush` |
| UiDemo | RendererShaders(모든 구성) | 쿠킹 라이브러리의 타입 집합 해시를 맞춘다(결정 4) |

- UiRender가 RendererShaders에 의존하지 않는 까닭: 의존하면 엔진 호스트가 아닌 UI 프로그램(Lens 등)도 렌더러 셰이더 타입을 등록·컴파일하게 된다. 형식 등급 판정만 필요하므로 판정 함수를 옮긴다.

#### 하위 단계

순서는 b1 → b7이고, 단계마다 리뷰어 하나다.

##### b1 셰이더 타입·쿠킹

1. UiRender가 기존 `ShaderTypeModuleRegistration`으로 두 타입을 등록한다.
   - 타입: `UiMaterialVertex`·`UiMaterialPixel`, 원문 `/Engine/Private/Ui/UiMaterial.rsf`.
   - 픽셀 순열 차원 `UI_MATERIAL_SHAPE`: Default, RoundedBox(UE `ST_RoundedBox` 머티리얼 순열 — 둥근 상자 덮임률 × 머티리얼 색, 외곽선은 정점 색).
   - 거르기: 결정 2, 그리고 `MaterialCapabilityTierOf(format) ≥ traits.minimumTier`다.
   - traits는 `ReadMaterialShaderTraitsFixed`로 읽는다. 실패는 Error와 false다(RendererShaders `ReadTraits`와 같은 계약).
2. `UiMaterialSupply.rsh`를 둔다. `MATERIAL_SUPPLY_VIEW`·`VERTEX`·`USER_INTERFACE`를 정의하고 결정 5·6의 값을 공급한다. `MaterialPassSupply.rsh`는 GpuScene·렌더 경로를 요구하므로 쓰지 않는다.
3. 픽셀 식은 결정 3이다.
4. 쿠커(Commandlet)는 이미 UiRender를 싣는다. 그래서 UI 영역 머티리얼 묶음에 두 타입이 들어가고, 기본 머티리얼 완결 검사도 두 타입을 요구한다.
5. **쿠킹 무효화.** 셰이더 타입 집합 해시가 바뀐다. 그래서 다음 쿠킹을 전부 다시 해야 한다. 렌더·에셋 세션에 공지한다.
   - 엔진 쿠킹
   - 모든 프로젝트 쿠킹(Sandbox TestContent, CI 쿠킹)
   - UiDemo Release·iOS 번들
6. 시험:
   - UiRender: 거르기 진리표 — UI 영역·기본 머티리얼·Surface·tier 미달·traits 손상.
   - MaterialCook: 열거에 UI 영역 머티리얼 두 타입(순열 둘)이 들어가고 Surface 머티리얼에는 없다. 기본 머티리얼 완결에 두 타입이 필요하다.
   - 엔진 쿠킹(`asset-cook --engine`): 기본 머티리얼 UI pass가 형식마다 컴파일되는지 본다(셰이더 원문 컴파일 확인).

##### b2 UiCore 자료(그래픽·머티리얼 정의 없음)

1. `UiMaterialId`(SlotHandle)와 `UiMaterialDesc`를 둔다.
   - 칸은 `RenderMaterialDesc`와 같다: parameters·artifacts·formatArtifacts 빌림(전방 선언), referencedTextureCount, parameterCollectionCount.
   - 텍스처는 `Span<const UiTextureId>`다. 순서는 referencedTextures 순 + 런타임 텍스처 칸(b4 규칙)이다.
2. `UiRenderer`에 다음을 더한다.
   - `CreateMaterial(desc)`
   - `UpdateMaterial(id, parameters, textures)` — 수는 추가 때와 같아야 한다. 런타임 칸 수는 바꿀 수 있다.
   - `ReleaseMaterial(id)`
   - `SetDefaultMaterial(id)`

   수명은 텍스처와 같다. 빌린 칸은 부르는 쪽 lease가 ReleaseMaterial 뒤 그 프레임 GPU 완료까지 살린다.
3. `Brush`에 `material`(UiMaterialId)을 더한다(UE `FSlateBrush` resource object).
   - 머티리얼이 있으면 `resource`·`vectorImage` 대신 쓴다.
   - tint는 정점 색으로 간다.
   - Image·Box 9분할·Border·RoundedBox·PillBox가 받는다.
4. `DrawVertex`에 `Vec4 material`(로컬 uv xy, 요소 픽셀 크기 zw — UE `MaterialTexCoords`·`PixelSize`)을 더한다.
   - 모든 정점이 싣는다(UE와 같다). 32 → 48 byte다.
   - 기존 파이프라인 attribute 표는 0–2번만 읽어 영향이 없다. stride만 `sizeof(DrawVertex)`를 따라간다.
5. `DrawCommand`에 `material`을 더하고, 같은 머티리얼끼리만 묶는다. 파라미터는 머티리얼 id의 revision이라 명령 키에 없다.
6. `NullUiRenderer`는 id만 발급한다.
7. 시험:
   - DrawBatch 머티리얼 경계 분할
   - `material` 칸: Image·Box·Border·RoundedBox
   - 해제 id

##### b3 UiRender 그리기

1. 게임 lane `LaneUiRenderer`가 머티리얼을 렌더 lane `UiMaterialTable`로 넘긴다. 표는 다음 순서로 판정한다.
   - `ValidateCookedMaterial`
   - artifact 고르기: (장치 형식, 품질)로 고른다. 공유 함수 `material::SelectMaterialArtifact`를 MaterialRuntime에 새로 두고 Renderer `RenderMaterialTable`도 쓰게 한다(중복 금지). 품질은 호스트가 `UiRenderer` 판정 문맥으로 준다(엔진 호스트는 렌더러와 같은 값, 독립 UI 프로그램은 None).
   - `MakeMaterialRenderState`·`EvaluateMaterialConstants`
   - 텍스처 slot(`MaterialTextureReference` + 런타임 칸)
   - Project 집합의 `FindMaterialEntry(bundleId, UiMaterialVertex·Pixel, NoVertexInputType)`
2. 파이프라인.
   - 키는 (묶음, 순열, 블렌드, 대상 형식)이다. 블렌드는 UE 표 그대로다.
   - 상수는 기존 화면 변환 + `UiMaterialPass`(시간 셋·대상 크기)와 머티리얼 상수 블록이다.
   - 텍스처·샘플러 slot은 이름으로 찾는다. Renderer `OpenMaterialPass`와 같은 이름 규칙이고, 이름 상수는 공유 자리로 옮긴다(RenderBase — b3 착수 때 자리 확인).
   - 오프스크린 대상(retained·캡처)은 AlphaBlend 알파식(One·InvSrcAlpha) 때문에 premultiplied 결과다(`PipelineStatePresets.h:31–39`). 머티리얼 블렌드도 같은 알파식을 쓴다.
3. 판정과 대체(Renderer 23.6절 `ChooseSectionMaterial`과 같은 뜻, 조용한 대체 금지).

   | 상태 | 그리는 것 | 로그 |
   |---|---|---|
   | 자기 머티리얼 Draw | 자기 머티리얼 | 없음 |
   | 자기 머티리얼 Wait(텍스처 첫 업로드 중) | 그리지 않는다 | 없음(Renderer Wait와 같다) |
   | 자기 머티리얼 Skip(셰이더 없음·형식 artifact 없음·손상·텍스처 실패) | `SetDefaultMaterial`의 머티리얼 | 머티리얼마다 원인마다 Warning 한 번 |
   | Project 집합은 있는데 기본 머티리얼을 그릴 수 없음 | tint 단색 | Error 한 번(아래) |
   | Project 집합이 아예 없음(개발 공급자 실행) | tint 단색 | 첫 머티리얼 명령에서 Warning 한 줄: "UI materials need a cooked project shader library; material brushes draw as their tint" |

   - 기본 머티리얼을 그릴 수 없는 경우는 EC3 계약 위반이다. 그래도 Error로 두는 까닭: UI는 에디터·도구 화면이라 Renderer의 Fatal(`MissingDefault`) 대신 보이는 대체를 그린다.
   - `SetDefaultMaterial`은 호스트가 부른다. 엔진 호스트는 엔진 기본 머티리얼(/Engine EC4 — Renderer가 쓰는 같은 에셋)을 적재해 넣고, UiDemo는 b7이 넣는다.
   - UE는 끝까지 없으면 그리지 않는다. Rocks는 보이는 대체에 로그를 남긴다 — 9장 (6).
4. 시험: UiRender CPU 시험이다.
   - 판정 표 각 행
   - 로그 한 번
   - revision 갱신
   - 품질 고르기

   장치 시험은 b7 쿠킹 self-test다.

##### b4 동적 파라미터·런타임 텍스처

1. MaterialRuntime에 MaterialSystem 9.6절 `DynamicMaterialInstance`를 구현한다.
   - 부모 파라미터 표를 복사한다.
   - `FindSlot(ParameterKey)`, `SetScalar`·`SetVector`·`SetTexture(slot, 참조 번호)`, `Version()`을 둔다.
   - static 값 변경은 `UnsupportedSetting`이다.
2. **런타임 텍스처 규칙**(UE MID의 임의 텍스처 — 기본값이 null인 파라미터, 같은 텍스처를 나누는 파라미터도).
   - 참조 번호 `≥ referencedTextureCount`는 소유자가 붙인 런타임 칸이다(`referencedTextureCount + k`).
   - `ValidateCookedMaterial`은 쿠킹 데이터만 검사한다. 인스턴스는 `SetTexture` 때 번호 < 소유자가 알린 전체 수를 검사한다(아니면 InvalidArgument).
   - UI는 런타임 칸에 UiTextureId를 둔다. 월드 렌더러가 MID 런타임 텍스처를 쓸 때도 같은 규칙이다(MaterialSystem 9.6절에 적는다).
3. UiFramework `MaterialBrush`를 둔다. 얇은 소유자로, 인스턴스·UiMaterialId·런타임 텍스처 표를 쥔다. `UpdateMaterial`은 프레임에 한 번 묶어 보낸다.
4. `Image::DynamicMaterial()`은 UE `GetDynamicMaterial`과 같다. brush가 머티리얼이면 인스턴스를 만들어 brush에 넣고, 아니면 nullptr이다.
5. 시험:
   - 슬롯 찾기·값 바꿈·version
   - static 거부
   - 런타임 칸 번호·범위 밖
   - 프레임당 한 번 갱신

##### b5 Widget 층·애니메이션

1. UiWidget `ImageWidget`에 같은 API를 둔다.
2. `WidgetAnimationTrack`에 머티리얼 파라미터 채널을 더한다.
   - 채널: `MaterialScalar`·`MaterialVectorR/G/B/A` + 파라미터 이름.
   - 대상 위젯의 동적 머티리얼에 값을 넣는다(UE Widget material parameter 트랙 — 5.6절).
3. 머티리얼·텍스처 에셋을 Widget 속성으로 고르는 asset brush는 아직 없다. 지금 UiWidget brush는 런타임 `SetBrush`로 잇는다. 쿠킹 Texture 에셋(BC·mip)을 UiTexture(RGBA8만 — `UiTexture.h:16`)로 바꾸는 길도 없다. 둘은 이 단계 밖이다: 이 단계 UI 머티리얼은 에셋 텍스처 없이 쓰거나 런타임 칸에 UiTexture를 넣는다.
4. 시험: 트랙 평가가 파라미터를 바꾸고 version이 오른다.

##### b6 `RetainedPanel` effect material

1. `SetEffectMaterial(MaterialBrush)`·`SetTextureParameter(name = "Texture")`를 둔다(UE `URetainerBox`).
2. 표면 합성 명령은 머티리얼 명령이 된다. retained 표면 UiTextureId는 그 파라미터의 런타임 칸 값이다(b4 규칙).
3. 파라미터가 없으면 Warning을 남기고 표면을 그대로 합성한다.
4. retained 표면은 premultiplied다(`DrawBatchRenderer.cpp:53–55`).
   - effect material은 AlphaComposite를 쓴다(UE 문서 권장과 같다).
   - 다른 블렌드면 그대로 그리되 Warning을 한 번 남긴다. 가장자리 알파가 두 번 곱해지기 때문이다(UE도 같다).
5. 시험: 파라미터 연결, 없는 이름, 블렌드 Warning.

##### b7 갤러리·확인

1. UiDemo 갤러리 콘텐츠 프로젝트 `Programs/UiDemo/GalleryContent`를 둔다.
   - UI 영역 머티리얼 셋: 시간 그라디언트, 파라미터 진행 막대, retainer 물결(AlphaComposite) — 에셋 텍스처 없음.
   - `asset-cook --project`로 쿠킹한다.
2. 쿠킹 루트가 있으면 UiDemo가 Sandbox처럼 다음을 한다.
   - 쿠킹 셰이더 라이브러리를 붙인다. 엔진 셰이더도 쿠킹본에서 오므로 셰이더를 고치면 다시 쿠킹해야 한다.
   - 머티리얼과 엔진 기본 머티리얼을 EngineAssets로 읽고 `SetDefaultMaterial`을 부른다.

   UiDemo는 모든 구성에서 RendererShaders를 싣는다(결정 4). 개발 공급자의 첫 실행 비용(렌더러 타입 컴파일)을 재고, 크면 쿠킹이 있을 때만 적재하는 길(ModuleLoader 선택 적재)을 b7에서 정한다.
3. Effects 탭에 "UI Material" 묶음을 둔다(머티리얼 brush·동적 파라미터 애니메이션·retainer effect). 쿠킹이 없으면 "cook the gallery content" 안내 글자를 보인다.
4. self-test:
   - 쿠킹이 있으면 픽셀을 확인한다(머티리얼 색·파라미터 변화·retainer).
   - 없으면 대체 경로를 확인한다. 코드로 만든 시험 머티리얼 desc(Renderer `TestMaterial`과 같은 방식)가 tint로 그려지고 Warning이 한 번 남는지 본다.
5. 스냅샷은 `Gallery-UiMaterial.ppm`이고 push 전에 직접 본다.

#### 제외(이 단계 밖)

- UI 머티리얼 글자(UE 글꼴 머티리얼 — SDF 데이터)와 선 순열
- UE Custom 셰이더 종류(사용자 정점)
- 에셋 brush·Texture 에셋 → UiTexture(b5 3항)
- 런타임 머티리얼 컴파일·편집 미리보기(Strata 머티리얼 편집기 몫)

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

### 41.6 a2 구현 중 정한 것(개정 3)

1. **자리**: `NotificationList`·`NotificationItem`·`NotificationInfo`·`NotificationButtonInfo`·`NotificationCompletionState`는 UiFramework `Notifications/`다(UE Slate 런타임). 목록은 `Application::SetNotificationList`로 약하게 달고 `NotificationList::Find(element)`가 찾는다(창에 목록이 없으면 nullptr — 부르는 쪽이 경고한다).
2. **창 안 층**: UE는 알림마다 작업 영역 모서리의 OS 창이다. Rocks는 창 내용 위 층이다. 갤러리는 창 내용 Overlay에 독 영역과 목록을 겹친다(`GalleryWindow::MakeNotificationList`). 창 호스트(UiWindowSet)가 창마다 자동으로 두는 것은 Strata 셸 단계다(15장 G5).
3. **throbber**: Rocks `Common/Throbber.svg`(열린 고리 — `icons::Throbber`)를 40×40으로 돌린다(1초 한 바퀴). 아이콘 키는 CoreIcons(`RocksLogo`·`Success`·`Error`·`Throbber`·`Copy`)다. 아이콘 칸은 늘 40×40이고 32×32 아이콘을 가운데에 둔다(UE는 32 칸에 throbber가 보일 때만 왼쪽 −6 — 칸 폭이 2 다르다).
4. **glow**: 표준 알림 바탕 외곽선 색을 glow 색 × 알파로 그린다(평소 검정 — 41.2절). `GlowColor`·`GlowAlpha`로 시험한다.
5. **배율**: 크기 배율(나타남)은 원하는 크기에만 곱하고 내용은 제 크기로 놓으며, 알림이 경계에서 잘라 드러낸다(UE SBorder DesiredSizeScale·SNotificationBackground ClipToBounds). 다시 재는 것은 배율이 바뀌는 0.5초뿐이다.
6. **빈 글자**: 빈 글자는 run 없이 셰이핑한다(길이 0 run은 셰이퍼가 거부한다 — 문단 글꼴이 줄 높이를 준다). 빈 보조 글자는 접힌다.
7. **글자**: 표시 글자는 `Text`다(하이퍼링크 기본 `Loc("UiFramework.Notification.ShowLog", "Show Log")`, 복사 단추 툴팁 `Loc("UiFramework.Notification.CopyToClipboard", "Copy to Clipboard")`). Text는 만들 때 한 번 풀어 셰이핑한다 — 언어가 바뀌면 다시 풀지 않는다(현지화 LZ2의 UI API Text 전환 때 따라간다).
8. **수명·단추**: `Fadeout`은 fadeOut 0이면 그 호출 안에서 목록에서 빠진다 — 끝날 때까지 자기를 붙잡는다. 단추 delegate(isVisible·isEnabled)는 상태가 바뀔 때와 움직이는 프레임마다 묻고, 멈춘 알림은 `RefreshButtons`로 다시 묻는다. 갤러리 견본의 단추는 알림마다 자기 대상(WeakPtr 홀더)을 잡는다.
9. **스냅샷**: `--snapshot`이 `Gallery-Notifications.ppm`도 찍는다(Editor Parts 탭 위 Details·Pending·Info — 나타남이 끝난 0.8초 뒤, `CaptureNotifications`).
10. **시험**: `UiFramework_Notification*`(6건 — 쌓임·자리·창 크기·넘침 숨김, 나타남·지속·사라짐, 시간 0·나중 ExpireAndFadeout·Fadeout 다시 시작, 상태 아이콘·throbber 끔·아이콘 끔, glow 색·Pulse, 단추 visibleIn·isEnabled·RefreshButtons, 하이퍼링크·체크 상자·복사·SetText 뒤 복사·빈 보조 글자, 폭 0·줄바꿈, 목록 소멸 뒤 쥔 알림, 미부착 목록 NotReady, Find, 구성 오류), self-test 291 `NotificationsFailed`(Info 사라짐, Pending Complete·Fail·Retry·Dismiss, Pending 둘의 단추 대상, Details 하이퍼링크·체크 상자, Manual Dismiss).

### 41.7 a3a 구현 중 정한 것(개정 4)

1. **서비스 경로**: UiCore `ModalWindowService`(UiHostServices `ModalWindows` 칸)·`ModalWindowRequest`·`ModalWindowId`, UiFramework `OpenModalWindow`·`CloseModalWindow`(Window/ModalWindow.h), `Application::SetModalWindowService`. UiWindowHost는 창마다 `UiWindowModalService`(그 창이 owner)를 단다.
2. **창 집합 API**: `SetWindowFactory`, `AddModalWindow(request, content, owner) → ModalWindowId`, `CloseModalWindow(id)`(다음 Step에서 뺀다 — 단추 콜백 안에서 부르므로 `removePending_`), `ActiveModalWindow`, `FindModalWindow`, `IsInputBlocked`. 모달 몫은 `UiWindowSetModal.cpp`다.
3. **막는 입력**: 키·글자·마우스(이동 포함)·휠·게임패드·터치·제목 막대 누름은 버리고, 포커스 잃음·capture 잃음·IME 기록·마우스 나감은 둔다(상태 정리용). 누름(마우스·터치·제목 막대)이면 맨 위 모달을 `ShowAndActivate`하고 제목 막대를 반짝인다(직접 그린 막대가 없으면 Debug 로그).
4. **내용에 맞춤**: 크기 0이면 첫 크기(최소 크기, 없으면 400×200)로 숨긴 채 만들고, 첫 Step 배치 뒤 루트(제목 막대 포함 테두리 또는 내용) 원하는 크기를 최소·최대로 잘라 `SetClientSize`·`CenterOn(owner)`·`ShowAndActivate`한다. 크기를 준 모달은 보인 채 만들고 바로 앞으로 온다.
5. **내용 검사**: 이미 트리에 있는 내용(부모 있음·다른 창의 루트)은 InvalidArgument다.
6. **닫기**: 모달 창 X·Alt+F4는 `onCloseRequested`(비면 바로 닫기)다. 막힌 창의 닫기 요청은 지우고 모달을 앞으로 가져온다(주 창이 모달 동안 닫히지 않는다). owner가 빠지면 그 모달도 닫는다. 맨 위가 닫히면 아래 모달이나 owner가 앞으로 온다.
7. **플랫폼**: `WindowDesc::minimizable`·`maximizable`(모달은 끔 — 직접 그린 제목 막대의 최소화·최대화 단추도 끈다, UE `SWindowTitleBar` `IsEnabled(HasMinimizeBox)` — 단추는 남는다), `WindowDesc::owner`·`centerOnOwner`, `Window::SetClientSize`·`CenterOn`은 Win64만 구현했다(그 밖은 Unsupported — 내용에 맞춤은 Warning을 남기고 첫 크기로 보인다). 다른 플랫폼 owner는 무시한다.
8. **시험**: `UiWindowHost_ModalWindowBlocksOwnerInputAndStacks`(창 공장 설정·내용에 맞춤·owner 입력·키·닫기 차단·누름 시 앞으로·쌓임·X 콜백·닫힌 뒤 앞으로·다시 입력), `UiWindowHost_ModalWindowServiceOpensFromElements`(서비스 경로·이미 트리에 있는 내용·창 밖 NotReady).

### 41.8 a3b 구현 중 정한 것(개정 6)

1. **자리**: 값 형식·`CustomDialogButton`·`CustomDialog`·`MessageDialog`는 ToolElements `Dialogs/`, `CheckBoxList`는 `Controls/`다(UE `SCheckBoxList`도 `Dialog/` 밖 — 대화상자 밖에서도 쓴다). 체크 목록 행은 비공개 `CheckBoxListRow`(열 머리 `ColumnLayout` 자리에 체크 상자·항목 요소를 둔다)다.
2. **MessageDialog는 CustomDialog를 상속한다**: `Initialize(Args)`·`Show(from, ResultCallback)`가 바탕의 같은 이름을 가린다(결과는 단추 번호를 `AppReturnType`으로 바꿔 알린다 — 바탕 포인터로 부른 `Show`는 번호다). Ctrl/Cmd+C는 `OnKeyEvent` 재정의다. `Platform`은 값으로 쥔다(갤러리·편집기가 지역 값을 넘긴다).
3. **Enter**: 메시지 대화상자도 첫 단추가 Confirm이라 Enter가 그 단추다(UE `SChoiceDialog`는 초점 단추만 Enter를 받는다 — 처음 초점이 첫 단추라 보통 같다).
4. **Apply to All**: 결과를 바꿀 때 체크 상자가 보이는지도 본다(숨은 형식에서 코드로 켠 상태는 무시 — UE는 형식으로 본다, 결과가 같다).
5. **스크롤 상자**: `useScrollBox`면 내용을 `ScrollView` 안에 두고 `SizeBox` 최대 높이로 감싼다. 체크 목록처럼 제 높이를 가진 내용은 `useScrollBox = false`로 둔다(갤러리 Check List).
6. **단추 칸**: `uniformButtons`면 `UniformGrid`(칸 왼쪽 8, 최소 칸 폭 `minButtonWidth`), 아니면 `HorizontalStack`(단추마다 앞 8·최소 폭). 칸은 단추 줄 남은 폭의 오른쪽 끝이다. `beforeButtons`는 왼쪽 제 폭 칸이다. 메시지 대화상자의 `beforeButtons`는 [복사 단추 | 16 | Apply to All](숨은 형식은 자리만)이다.
7. **체크 상태 묶음**: 머리·행 체크 상자는 `CheckBox::BindState`로 모델을 따른다(UE `IsChecked` 속성) — 누르면 바뀔 값만 알리고 모델이 바뀌면 다음 속성 갱신에서 따라온다. 행은 항목 키(더한 순서로 커지는 수 — 이분 탐색)로 항목을 찾는다. `SetItemChecked`(Rocks 추가 — 콜백 없음)를 더했다. 행 높이는 `Measured`(최소 20)다.
8. **수명**: `CustomDialog::Finish`·`PressButton`은 자기를 붙잡고 창 닫기 → 단추 콜백 → `onClosed` 순서로 부른다(콜백 안에서 대화상자를 놓아도 된다 — 닫힌 창이 다음 프레임에 빠질 때 풀린다). 창 요청의 콜백은 대화상자를 약하게 잡는다. 열 때마다 `LastPressedButton`을 비운다. 처음 초점은 열 때 한 번 `Application::Find(*this)`(모달 창 Application)로 준다 — 없으면 Debug 로그(UE는 창이 활성이 될 때마다 준다 — 모달은 열린 동안 앞에 있으므로 한 번으로 둔다).
11. **닫힌 뒤 입력**: 창은 다음 프레임에 빠지므로 같은 입력 묶음의 누름·키가 닫힌 대화상자에 더 올 수 있다. 닫힌 대화상자의 `PressButton`은 NotReady(단추 누름이면 Debug 로그), 키는 처리하지 않는다 — 단추 콜백은 한 번만 불린다.
12. **키 조합**: Enter·Escape는 수식 키 없는 첫 누름만이다(UE `FDialogCommands`는 수식 키 없는 조합, 명령은 반복 없음). 키를 누른 채 새 대화상자가 떠도 자동 반복이 바로 확정하지 않는다. 꺼진 단추는 단축키로도 눌리지 않는다(UE `OnHotkeyPressed`는 enabled를 보지 않는다 — Rocks는 꺼진 단추를 누를 수 없게 맞춘다). Cancel 단추가 꺼져 있으면 Escape로 닫히지 않는다(창 X는 닫는다).
13. **다시 열기**: 닫은 창이 빠지기 전(같은 프레임, `onClosed` 안 포함)에는 내용이 아직 그 창에 붙어 있어 `Show`가 InvalidArgument다(창 호스트 내용 검사 — 41.7절 5). 다음 프레임부터 다시 연다.
14. **호스트가 뺀 창**: `ModalWindowRequest::onRemoved`를 더했다 — `CloseModal` 없이 창이 빠지면(owner 창이 빠짐·창 집합 정리) 한 번 부른다(UiWindowSet `OnWindowRemovedForModal` — 닫는 중이던 창은 부르지 않는다). `CustomDialog`는 단추 없이 닫힌 것(`CustomDialogClosed`)으로 알린다(UE 창 닫힘 `OnClosed`는 사유와 무관).
15. **실패한 Initialize**: 반쯤 만든 단추 상태(단추·역할·처음 초점, MessageDialog의 값·복사 단추·Apply to All)를 되돌린다. 바탕·여백은 남지만 자식이 없어 보이지 않는다.
16. **체크 목록 항목**: 다른 트리에 있는 요소(부모 있음·다른 Application 루트)는 `AddItem`이 InvalidArgument다(조용히 떼어 오지 않는다). 행은 다른 체크 목록 행에 묶였던 항목만 떼어 온다.
17. **스크롤 칸**: 스크롤 상자 경로도 내용 칸이 남은 폭을 채운다(UE `SHorizontalBox` 슬롯 기본이 FillWidth(1) — 스크롤 없는 경로의 명시 FillWidth와 같다).
9. **갤러리**: Editor Parts 탭 "Dialogs" 행(Message Info·Message Warning·Message Error·Custom·Check List 단추와 "Last result:" 글자). Custom은 경고 아이콘을 단다. Check List는 `Rock_*` 넷(번갈아 켬)이고 결과에 켠 수를 남긴다.
10. **시험**: `ToolElements_CustomDialog*`(11건 — 단추 번호·제목·다시 열기, Enter·Escape·초점, Cancel 없는 Escape·창 X·같은 프레임 다시 열기·Close(값), autoClose 끔, 꺼진 단추, 처음 초점 규칙, 서비스 없음·초기화 오류, 콜백 안 놓기와 다음 프레임 해제, 닫힌 뒤 누름·키, 반복·수식 키, 호스트가 뺀 창), `UiWindowHost_ModalWindowCallbacksSizesAndOwnerRemoval`의 `onRemoved`(owner 제거는 부름·CloseModal은 안 부름), `ToolElements_MessageDialog*`(5건 — 형식별 단추·값·Apply to All 보임, Apply to All 결과, Escape·X=Cancel·Enter, 복사 단추·Ctrl+C·클립보드 없음, 초기화 오류), `ToolElements_CheckBoxList*`(4건 — 세 상태·추가·빼기·값, 머리 토글, 행 토글 번호·머리 숨김, 오류·다른 트리 요소·머리 칸 내용). 시험 공용 틀은 `DialogTestBench.h`(가짜 모달 서비스 — 닫힌 내용은 다음 프레임에 뗀다). self-test 292 `DialogsFailed`(Info OK, Warning Escape=Cancel·처음 초점, Error Apply to All=Yes All, Custom Enter=Save, Check List 머리 체크 뒤 OK=4 of 4 — `SelfTestModalService`가 내용을 갤러리 Overlay 층 2에 둔다).

### 41.9 b 설계 교차 검증 반영(개정 8)

리뷰어 한 명이 코드·UE와 대조했다. 맞다고 확인된 것:

- 정점 입력 축 없는 머티리얼 타입이 처음부터 끝까지 지원된다(`ShaderLibraryContents.cpp:37–45`, `ShaderLibraryCook.cpp:800`, `MaterialShaderBundles.cpp:94–102·218`).
- 기본 머티리얼 거르기가 `DefaultMaterialComplete`와 맞는다.
- UE 거르기·블렌드 표·대체·`GetDynamicMaterial`·retainer 근거가 맞다.
- `DrawVertex` 확장은 기존 attribute 표에 영향이 없다.
- 모듈 의존에 순환이 없다.

반영한 것:

1. **쿠킹을 여는 프로그램의 타입 집합 해시**(`ShaderSet.cpp:279`): 결정 4, UiDemo는 모든 구성에서 RendererShaders.
2. **쿠킹 무효화 범위**: 엔진·모든 프로젝트 쿠킹·Release 번들(b1 5항). 처음 초안의 "옛 쿠킹으로도 장면은 그대로"는 틀렸다.
3. **TexCoord**: 처음 초안의 "TC1 = 로컬 uv"를 UE 채널 표(결정 5)로 바꾸고 차이를 적었다.
4. **색 식**: UE Substrate 경로(결정 3). Additive opacity는 lowering이 이미 곱한다.
5. **UiCore 의존 없음**(전방 선언 Span)과 모듈 의존 표.
6. **런타임 텍스처 칸 규칙**(b4 2항). Texture 에셋 → UiTexture 길은 이 단계 밖이라고 명시했다(b5 3항).
7. **premultiplied 합성**: retained 표면은 AlphaComposite + Warning(b6 4항). 오프스크린 대상은 premultiplied 결과다(b3 2항).
8. **대체 표**: Wait는 그리지 않고 로그를 남기지 않는다. 기본 머티리얼을 못 그리는 경우는 EC3 위반으로 Error와 tint다. `SetDefaultMaterial`은 호스트가 부른다(b3 3항).
9. **위치·VIEW 값**(결정 6): 기본 머티리얼 격자가 위치를 읽기 때문이다.
10. **작은 것**: 품질 출처, AlphaHoldout, RoundedBox 순열(UE `ST_RoundedBox`), MaterialRuntime 무게, 쿠킹 없는 self-test의 시험 머티리얼.
