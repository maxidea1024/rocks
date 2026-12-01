## 26. 에디터 견본 탭과 선행 부품(UW4w — 9.1절)

외부 작업(ChatGPT, 2026-11-30 — 커밋하지 않은 채 남김)이 갤러리에 Outliner·Content Browser 견본 탭, 오류 팝업 자동 열기 옵션, 스포이드 "Esc" 안내의 툴팁 이동, 창 작업 영역 가운데 배치를 더했다. 사용자는 실행해 보고 모두 정상 동작한다고 확인했고(2026-12-01), 리뷰(엔진 쪽 2건 + UiDemo 22건) 뒤 "리뷰 지적 다 반영하고 이어서 진행해"라고 정했다. 이 장은 그 반영의 설계다.

리뷰의 큰 줄기는 셋이다.
- 견본 Outliner가 UE `SSceneOutliner`가 아니라 Godot Scene 독을 흉내 냈다(노드 형식 이름·"Filter Nodes"·자식 더하기·장면 인스턴스 링크) — UI는 UE 구조를 따르고 Godot을 배제한다는 결정 위반.
- 두 페이지가 일반 부품(분할 막대·열 머리·검색 상자·경로 표시·제자리 이름 편집·지점 메뉴·트리 키)을 데모 안에서 손으로 만들었다 — 15장에서 UW4c 부품으로 예약한 것들이다. 그리고 `TreeView`가 `Application&`를 생성자에서 받는 한계(16.5절 UW4a2 미완)를 배치 중 트리 다시 만들기로 우회했다.
- 실패를 조용히 삼키는 곳·이름 없는 수치·한 파일 여러 형식·스펙 누락.

그래서 순서는 (1) 외부 작업 원본을 그대로 커밋해 기준을 남기고, (2) 엔진 쪽 지적, (3) UW4a2와 일반 부품을 엔진에 정공법으로 넣고, (4) 두 견본 페이지를 그 부품 위에 UE 구조로 다시 짓는다. 15장의 해당 UW4c 행(분할기·열 머리·검색 상자·경로 표시·제자리 편집)은 이 단계가 먼저 채운다 — UW4c에는 남은 부품만 남는다.

### 26.1 외부 작업 원본(UW4w0)

- 커밋 하나로 그대로 남긴다(빌드·EngineTests UiFramework·PlatformWindow 시험·UiDemo self-test 통과를 확인한 상태). 메시지에 외부 작업임을 적는다.
- 이후 단계는 이 위에서 고친다. 리뷰 원문 번호(엔진 E1–E2, UiDemo D1–D22)를 단계 설명에 적어 추적한다.

### 26.2 엔진 쪽 정리(UW4w1)

- **E1 창 가운데 배치**: `WindowDesc::centerInWorkArea`(Windows — OS가 고른 모니터 작업 영역 가운데, 작업 영역보다 크면 그 축만 줄임, `useDesktopPosition`이 우선)는 19장 창 계약에 적는다. 다른 플랫폼은 무시한다(창 위치를 정할 수 없는 Android, Mac은 backend가 생길 때 같은 뜻으로 구현).
- **E2 스포이드 초기화 인자**: "Esc" 글자를 툴팁으로 옮겨 `Initialize(fontSize)`의 글꼴 크기를 더는 쓰지 않는다 — 인자를 없애 `Initialize()`로 한다(쓰지 않는 인자를 검사하지 않는다).
- 오류 팝업 자동 열기 옵션(`EditableTextBox::SetAutoOpenErrorPopup`)은 22장에 반영돼 있고 시험도 있다 — 그대로 둔다.

### 26.3 Application 찾기(UW4w2 — 16.5절 UW4a2)

- 바꿀 API(16.5절 목록 그대로): `ListView`·`TreeView`·`TileView` 생성자에서 `Application&`를 뺀다. `MenuAnchor::OpenFocused(Application&, user, cause)` → `OpenFocused(user, cause)`. UiWidget `ListViewBaseWidget::SetSource(app, …)`·`CarouselWidget::BeginAutoScrolling(app, …)`·`UserWidget::StartAnimation(…, app)`, UiScreens `ScreenContainer` 생성자도 같은 방식으로 바꾼다.
- 찾기는 쓸 때마다 `Application::Find(*this)`(22.7a절 — 루트의 `UiHostServices` 소유자 표지)다. 요소가 트리에 붙지 않았거나 Application이 없으면 그 동작은 하지 않고 결과를 돌려주는 함수는 `NotReady`, 결과가 없는 함수는 경고 로그(조용히 넘기지 않는다)다. 키 수식자(Shift·Ctrl) 질의는 Application이 없으면 눌리지 않은 것으로 본다 — 사건이 온 이상 Application이 있으므로 실제로는 생기지 않는다.
- 효과: 탭을 다른 창으로 옮긴 목록이 새 창의 Application으로 초점·수식자를 묻는다. 목록을 창보다 먼저 만들 수 있다(갤러리 탭 생성 순서). Outliner의 배치 중 트리 다시 만들기(D4)가 필요 없다.

### 26.4 분할 막대(`Splitter` — UE `SSplitter`, UW4w3)

- 방향(가로·세로), 칸마다 크기 규칙(`FractionOfParent` — 값 비율 / `SizeToContent`), 값(기본 1), 최소 크기, 크기 조절 가능 여부, 칸 크기 바뀜 콜백(UE `OnSlotResized` — 묶이면 값을 바꾸지 않고 알린다, 앱이 값을 들고 있을 때).
- 배치는 UE `ArrangeChildrenForLayout`(150–286행)과 같다: 접힌 칸은 0, 손잡이 공간 = (보이는 칸 − 1) × 손잡이 두께, 내용 크기 칸을 뺀 나머지를 비율로 나누고, 공간이 최소 합보다 크면 최소보다 작은 칸은 앞 칸들에서 빌리고 모자라면 뒤 칸에서 빌린다. 위치는 정수로 반올림해 쌓는다(UE `RoundToInt`).
- 끌기: 손잡이 위 누름(왼쪽 버튼)에서 capture, 이동마다 손잡이 가운데와 포인터 차이를 delta로 앞 칸과 뒤 칸에 나눈다 — 크기 조절 모드 `FixedPosition`(바로 뒤 조절 가능 칸, 기본)·`FixedSize`(마지막 조절 가능 칸)·`Fill`(뒤 조절 가능 칸 모두에 나눔), 최소에 막힌 몫은 다른 칸으로 다시 나눈다(UE `HandleResizingDelta` 686–831행). 끝나면 크기 조절 끝 콜백. 끌기 기준은 **배치된 크기**다(UE와 같다 — 저장된 비율은 끌기가 일어난 칸만 새 값이 된다).
- UE보다 낫게: UE `ClampChild`(858–864행)는 최소 칸 길이(`MinimumSlotHeight` 20)를 둘째 줄이 덮어써 무시한다 — Rocks는 max(최소 칸 길이, 칸 최소)로 자른다.
- 손잡이: 두께 5(`SplitterHandleSize`), 판정 두께 5, 최소 칸 길이 20, 커서 ResizeLeftRight·ResizeUpDown(조절 가능한 손잡이 위·끄는 중). 그리기는 자식 위에 손잡이 brush — 보통 Background, 올림·끄는 중 Secondary(UE "Splitter" 651–654행 — UE 그리기 코드가 두 brush의 색을 엇갈려 곱하는 것은 따라 하지 않는다, 스타일 값 그대로 보통·올림). 스타일 `SplitterStyle`(보통·올림 brush, 두께) 키 "Splitter"와 "SplitterPanel"(Panel·(96,96,96)).
- 두 번 누르기 최대 크기(UE `OnGetMaxSlotSize`)는 묶였을 때만 — 손잡이 앞 칸을 그 크기로 맞춘다.
- 시험: 비율 배치·내용 크기 칸·접힌 칸·최소에서 빌리기·손잡이 판정·세 모드 끌기·최소 막힘 재분배·콜백 모드·커서.

### 26.5 열 머리(`HeaderRow` — UE `SHeaderRow`, UW4w4)

- 열: id(Name), 표시 글자, 툴팁, 너비 규칙(채움 비율 기본 1 / 고정 / 수동 — UE `FillWidth`·`FixedWidth`·`ManualWidth`), 최소 너비, 머리 가로 정렬, 정렬 상태(없음·오름·내림)와 정렬 가능 여부, 정렬 요청 콜백(UE `OnSort` — 누르면 없음→오름→내림→오름 순환, 앱이 정렬하고 상태를 돌려 둔다), 숨김.
- 열 사이 경계는 26.4절 `Splitter` 규칙으로 끈다(UE `SHeaderRow`가 `SSplitter`를 `Fill` 모드·손잡이 1로 쓴다 — `ResizeMode` 기본 Fill). 고정 너비 열은 끌 수 없다.
- 행이 열 너비를 읽는다: `ColumnLayout()`(열마다 x·너비, 숨김 제외)와 바뀜 콜백. 목록 행은 이 값으로 칸을 놓는다(UE `SMultiColumnTableRow` — `TableRowSource`가 열 id별 칸을 만든다). `ListView`·`TreeView`·`TileView` 자체는 바꾸지 않는다 — 열 머리는 목록 위에 두는 별도 Element이고 행 결합은 `TableRowSource` 구현의 몫이다(UE도 열 머리를 목록에 넘기지만 칸 배치는 행이 한다).
- 모양(UE "TableView.Header" 2284–2293행): 바탕 Recessed, 열 Header·올림 Dropdown, 정렬 화살표 12 px(sort-up/down-arrow SVG — 자체 아이콘 `CoreWidgets/TableView/SortUp`·`SortDown`), 경계 두께 1(Recessed), 아래 구분선 2(Recessed), 글자 전경색.
- 열 오른쪽 클릭 메뉴(열 숨기기·보이기 — UE `bCanSelectGeneratedColumn`)는 행 정렬 메뉴와 함께 둔다: 숨길 수 있는 열 목록(체크)만.
- 시험: 너비 규칙 배치·끌기(Fill)·고정 열 고정·정렬 순환과 콜백·숨김·열 배치 값·화살표 그리기.

### 26.6 검색 상자(`SearchBox` — UE `SSearchBox`, UW4w5)

- `EditableTextBox` 위에 왼쪽 돋보기(글자가 비었을 때)·지우기 X 버튼(글자가 있을 때 — UE `GetXVisibility`, 누르면 비우고 바뀜을 바로 알린 뒤 초점을 상자로 돌린다 — 확정은 아니다, UE `OnClearSearch`)을 둔다(UE 스타일: 아이콘 14, 여백 왼쪽 4, 돋보기·지우기 왼쪽 정렬, 힌트 "Search").
- 글자 바뀜 알림은 초점이 있는 동안 0.25초 늦춘다(UE `DelayChangeNotificationsWhileTyping` 기본 켬·0.25초 — `Application::StartTimer`, 시험은 수동 시계). 확정이 오면 대기 중인 바뀜을 먼저 알린다(UE `HandleTextCommitted`). 초점 받을 때 전체 선택(기본 켬), Esc는 되돌림(UE `RevertTextOnEscape`).
- 모양(UE "SearchBox" 1391행): 상자 바탕 Input, 외곽선 보통 Secondary·올림 Hover·초점 Primary, 읽기 전용 Header·InputOutline.
- 검색 결과 이동(위·아래 화살표·"n / m")은 결과 정보가 주어질 때만 보인다 — 이 단계에 둔다(UE `SearchResultData`, Output Log·디테일 검색이 쓴다).
- 시험: 돋보기·X 전환, X가 비우고 바뀜만 알림·초점 상자, 늦춘 알림(시계 0.24 → 없음, 0.25 → 한 번), 확정이 대기 알림을 먼저, 결과 이동 표시·콜백.

### 26.7 경로 표시(`Breadcrumb` — UE `SBreadcrumbTrail`, UW4w6)

- 조각 목록(글자 + 앱 값 번호), 조각 사이 구분 화살표(Common/ChevronRight 16 — UE "BreadcrumbTrail.Delimiter"), 앞 구분 표시(기본 끔), 누르면 그 조각 콜백(UE `OnCrumbClicked`)과 뒤 조각 버리기(UE `PersistentBreadcrumbs` 끔 기본 — 켜면 남김), 구분 화살표 누르면 하위 메뉴(묶였을 때만 — UE `GetCrumbMenuContent`).
- 버튼 모양(UE "BreadcrumbButton" 680–686행): 보통 없음, 올림·눌림 둥근 선택색, 여백 0. 넘치면 앞 조각부터 접어 "…" 메뉴로 둔다(Rocks 보강 — UE는 잘린다).
- 시험: Push·Pop·Clear, 누름 콜백과 뒤 조각 버리기·유지, 구분 메뉴, 넘침 접기.

### 26.8 제자리 이름 편집(`InlineEditableText` — UE `SInlineEditableTextBlock`, UW4w7)

- 보통은 글자 레이블(세로 가운데), 편집 중에는 한 줄 `EditableTextBox`(초점 받을 때 전체 선택)로 바뀐다. 편집기의 Esc 되돌림은 끄고 Esc를 이 요소가 받는다(UE는 Esc가 초점을 지워 `OnCleared` 확정이 된다 — 한 번에 취소).
- 선택 질의(`isSelected`)를 묶으면 선택을 행이 관리한다 — 이 요소는 초점을 받지 않는다(UE `SupportsKeyboardFocus`). 행은 F2 명령에서 `EnterEditingMode(user)`를 부른다.
- 편집 시작(UE 306–386행):
  - F2: 이 요소에 초점이 있을 때.
  - 선택 질의가 있으면: 누름 전에 이미 선택된 항목을 다시 누르고 0.5초(UE `DoubleSelectDelay` 기본 0.5 — `Application::StartTimer`, 수동 시계로 시험). 누름 순간 Ctrl·Shift가 눌려 있으면 예약하지 않는다(다중 선택). 그 사이 두 번 누르기와 끌기(5 px 넘게 움직임 — UE `OnDragOver`)는 예약을 취소한다. 누름은 처리하지 않아 행 선택·끌기가 이어진다. 자식이 먼저 받으므로 질의는 행 선택 전 상태다.
  - 선택 질의가 없으면: 초점이 있을 때 누르기(처음 누름은 처리하지 않아 Application이 초점을 준다 — 두 번째 누름이 시작).
  - 지연이 0이면 위 지연 대신 두 번 누르기(선택 질의가 참이거나, 없으면 초점이 있을 때). 지연이 있으면 두 번 누르기로 시작하지 않는다(UE와 같다 — Outliner·Content Browser의 두 번 누르기는 포커스·열기다).
  - `EnterEditingMode(user)`. 읽기 전용이거나 어떤 포인터 capture가 있으면 시작하지 않는다(UE `HasAnyMouseCaptor` — `Application::HasAnyPointerCapture` 추가). 시작할 때 앞 초점을 기억하고 상자로 옮기며, 시작 글자도 검사한다(UE가 `OnTextChanged`를 다시 부른다).
- 끝(UE 419–470행):
  - Enter: 검사(최대 길이 코드 포인트 수 — UE 문구 "This text is too long. It uses {0} characters of {1} allowed.", 검사 콜백) — 실패하면 상자 오류이고 머문다. 통과하면 끝낸 뒤 확정 콜백(새 글자, Enter).
  - 초점 잃음: 통과하면 확정(새 글자, FocusLost), 아니면 취소하고 확정 콜백(원래 글자, FocusLost).
  - Esc: 취소하고 확정 콜백(원래 글자, `TextCommitReason::Cleared` — UE `OnCleared`, 이 값을 추가하고 Widget 층 미러도 늘린다. 편집기 자체는 보내지 않는다).
  - 바뀜마다 검사해 오류를 바로 보이고 지운다. 끝나면 오류를 지운다. Enter·Esc로 끝나 초점이 아직 상자에 있으면 앞 초점으로 되돌린다(없거나 못 받으면 비우고 로그). 초점 잃음으로 끝나면 되돌리지 않는다.
  - 원래 글자(`GetText`)는 확정 콜백이 `SetText`로 바꿀 때만 바뀐다(UE `Text` 속성 — 모델이 이름을 정하고, 이름 바꾸기를 거절하면 부르지 않는다). 편집 시작·끝 콜백이 있고 순서는 시작 → 끝 → 확정이다. `ExitEditingMode`·`CancelEditMode`는 확정 콜백 없이 끝낸다.
- 시험: F2 진입·초점 상자·전체 선택, 검사 콜백·최대 길이 오류에 머묾, 확정 순서(E·X·C)·초점 복원, 거절하면 원래 글자, 읽기 전용, 초점 잃음 확정·취소, Esc Cleared, 초점 있을 때 누르기, 선택된 다시 누르기 지연(0.49 → 없음, 0.51 → 시작), 두 번 누르기·끌기·Ctrl 취소, 지연 0의 두 번 누르기.

### 26.9 지점 메뉴(UW4w8)

- `MenuAnchor::OpenAt(Vec2 local, user, cause)`: anchor 로컬 지점에 메뉴를 연다(UE `FSlateApplication::PushMenu(..., SummonLocation)` — 오른쪽 클릭 문맥 메뉴). 지금 세 곳이 따로 만든 "보이지 않는 크기 0 anchor를 그 자리로 옮겨 연다"(EditableText 문맥 메뉴, 테마 막대 견본 메뉴, 견본 페이지들)를 이것으로 바꾼다.
- 보이지 않는 anchor 만들기도 부품으로 둔다: `MenuAnchor::MakeContextAnchor(allocator)`(바탕 없음·초점 없음·HitTestInvisible·크기 0). 부모가 자식으로 들고 `OpenAt`을 부른다.
- 배치(구현): 지점을 크기 0 anchor로 보고 anchor의 지금 배치 규칙을 쓴다(기본 Below — 메뉴 왼쪽 위가 지점, 아래가 좁으면 위로 뒤집고 창·작업 영역 안으로 밀어 넣는다). 지점은 열린 동안만 있고 닫히면 잊는다 — 그 뒤 일반 `Open`은 anchor 자리다. 열려 있으면 닫고 새 지점으로 연다. 지점이 유한하지 않으면 InvalidArgument.
- 바꾼 곳(UW4w8): `EditableText` 문맥 메뉴, `ColorThemeBar`의 견본 메뉴·이름 입력 팝업. 데모 페이지(Outliner·Content Browser)는 UW4w10·w11에서 다시 만들 때 바꾼다. 자리 anchor는 부모가 원점에 크기 0으로 배치한다(지점은 `OpenAt`이 준다 — 부모가 따로 지점을 들지 않는다).
- 요소 안 메뉴의 문맥 만들기도 부품으로 둔다: `MenuContext::ForElement(allocator, element, shaper, rootAnchor)`(트리의 Application, 앱 스타일 "Menu", shaper로 셰이핑하는 레이블 factory, `SetRoot`). 편집기·테마 막대 둘·경로 표시가 따로 쓰던 같은 코드를 바꾼다(중복 공용 기능 금지).
- 열 머리 열 선택 메뉴(UE `SHeaderRow` `bCanSelectGeneratedColumn`·`OnGenerateSelectColumnsSubMenu` 1181–1209행): `HeaderRow::SetCanSelectColumns(true)`이면 머리에서 오른쪽 버튼을 놓은 자리에 연다(누름도 받는다 — 머리 칸 버튼은 오른쪽 버튼을 쓰지 않는다). 첫 항목은 모두 보이면 "Select: None", 아니면 "Select: All" 체크 토글(숨길 수 있는 열이 없으면 쓸 수 없음 — UE `CanToggleAllColumns`), 그 뒤 열마다 이름(머리 글자, 없으면 id) 보이기 체크(숨길 수 없는 열은 쓸 수 없음). `ToggleAllColumns`는 모두 보이면 숨길 수 있는 열을 모두 숨기고 아니면 모두 보인다. `OpenColumnMenu(local, user)`는 오른쪽 놓기와 같다(꺼져 있으면 NotReady). 끄면 열린 메뉴를 닫는다.
- 시험: 지점 배치(창 밖 밀어 넣기·위로 뒤집기 포함)·초점 이동·닫힘 뒤 초점 복원·닫힌 뒤 지점 잊음·비유한 지점 거부, 열 머리 오른쪽 놓기 메뉴(꺼짐·켜짐·자리)·모두 토글·끄면 닫힘.

### 26.10 트리 키·펼침(UW4w9)

- `TreeView`가 왼쪽·오른쪽을 처리한다(UE `STreeView::OnKeyDown` 381–470행 — Rocks는 방향키가 navigation으로 오므로 `OnNavigation`에서): 오른쪽 = 자식이 있으면 접혀 있을 때 펼치고, 펼쳐져 있으면 첫 자식으로. 왼쪽 = 자식이 있고 펼쳐져 있으면 접고, 아니면 부모(앞쪽에서 처음 만나는 더 얕은 항목)로. 자식이 없는 항목의 오른쪽은 아무것도 하지 않는다(처리는 한다). Shift와 함께면 그 마디와 모든 자손을 펼치거나 접는다(UE 펼침 화살표 Shift 누름 — `SetExpandedRecursive` 공개). Alt가 눌려 있으면 처리하지 않는다(목록 기본 처리).
- 기준 항목은 키보드 선택 자리(UE `SelectorItem`)다: 초점이 있는 행, 아니면 마지막 키·누름 자리, 아니면 선택한 항목(`ListView::KeyboardAnchor` — 보호 멤버). 펼치기·접기가 목록을 다시 채워도(자리 기록이 지워져도) 선택한 항목으로 이어진다. 다시 채우면 행이 다시 만들어져 초점이 사라지므로, 키로 펼치거나 접은 뒤에는 같은 항목 행으로 초점만 되돌린다(`ListView::FocusIndex` — 선택은 그대로, UE는 항목 행 위젯이 남아 초점이 유지된다). 위·아래 이동도 같은 기준을 쓴다(앞에는 다시 채운 뒤 맨 앞 항목에서 시작했다).
- **행 단추 누름(개정 — 앞 판의 "지금 규칙으로 충분하다"는 틀렸다).** `ListView`가 미리보기 단계(`OnPreviewPointerDown`, 루트 → 잎)에서 골라, 행 안 단추(펼침 화살표·보이기 눈)가 누름을 처리해도 선택이 바뀌었다. UE는 행(`STableRow::OnMouseButtonDown`)이 올라오는 단계에서 고르므로 단추가 먹은 누름은 선택으로 가지 않는다. 그래서 목록도 **올라온 누름**(`OnPointerEvent`)에서 고른다(누름 기록·터치 놓기 선택도 같이 옮긴다). 행에 놓인 누름은 처리함으로 돌려준다(UE `STableRow::OnMouseButtonDown`이 Handled — 조상으로 더 올라가지 않는다). 행 자체가 누름을 처리하는 요소(버튼 행)면 고르지 않는다 — UE에서 목록 항목이 Button이면 선택되지 않는 것과 같다. 견본 행(Outliner)과 UiWidget 목록 행은 누름을 처리하지 않는다. 시험의 버튼 행은 초점만 받는 행으로 바꾼다.
- 시험: 오른쪽·왼쪽 네 경우·자식 없음·부모 이동, Shift 하위 펼치기·접기, Alt 무시, 단추 누름은 선택 그대로·행 다른 자리는 고름.

### 26.11 견본 Outliner(UW4w10 — UE `SSceneOutliner` 액터 보기)

- **구조**(UE `SSceneOutliner` 위에서 아래로): 위 줄 = 검색 상자(`SearchBox`, 힌트 "Search...") + 설정 버튼(⚙ `Common/Settings` — 메뉴: "Sort by Name" 체크·"Show Type Column" 체크), 열 머리(`HeaderRow` — [보이기 눈(고정 24, 글자 없음, 정렬·숨기기 불가)] [Item Label(채움, 정렬)] [Type(고정 120, 정렬, 숨기기)], 열 선택 메뉴 켬), `TreeView`(여러 선택), 바닥 줄. 바닥 줄 문구는 UE `ActorBrowsingMode.cpp` 354–383행 다섯 가지 그대로다: "N actors", "N actors (M selected)", "No matching actors (T total)", "Showing N of T actors (M selected)", "Showing N of T actors". 수는 액터만 센다(World·폴더 제외).
- **견본 데이터**(Rocks 클래스 이름 — 엔진에 있는 액터 클래스만): World "Untitled" 아래 폴더 "Lighting"(DirectionalLight·SkyLight·HeightFog·PointLight), "Gameplay"(PlayerStart·DecalActor), "Geometry"(StaticMeshActor "Floor"·"Cube"·"Sphere"·"Lighthouse"), 빈 폴더 "Empty", World 바로 아래 StaticMeshActor "SM_Rock". 형식 열은 클래스 이름("Folder"·"World" 포함 — UE와 같다). 아이콘: 폴더·펼침·눈·설정은 엔진 공용(`Common/Folder`·`FolderOpen`·`CaretRight`·`CaretDown`·`Visible`·`Hidden`·`Settings`), 액터 종류는 데모 아이콘(26.13 D3 — `UiDemo/` 접두로 옮기는 것은 UW4w12).
- **정렬**: 폴더가 먼저, 그다음 이름(또는 형식) 순(대소문자 무시 — UE `FSortHelper` 기본 Item Label 오름차순). 열 머리를 누르면 그 열·방향으로 바꾸고 다른 열의 표시는 지운다. "Sort by Name"을 끄면 넣은 순서다(열 머리 표시 없음).
- **동작**:
  - 검색: 이름 부분 일치(대소문자 무시, 0.25초 늦춤 — `SearchBox`). 맞는 항목과 그 조상만 보이고 모두 펼친다. 검색을 지우면 검색 전 펼침 상태로 돌아간다(UE와 같다). 검색 결과가 바뀌면 맨 위로 스크롤한다.
  - 보이기 눈: 액터면 그 액터, 폴더·World면 아래 모든 액터를 켜고 끈다. 아래에 액터가 없으면 눈이 없다(D10). 숨은 액터는 이름을 흐리게(불투명도 0.5) 그린다. 눈·화살표 누름은 선택을 바꾸지 않는다(26.10절).
  - 이름 편집(26.8절): F2, 선택된 항목 다시 누르기(0.5초), 문맥 메뉴 Rename. 두 번 누르기는 UE처럼 이름 편집이 아니다 — 폴더면 펼치기·접기, 액터면 아무것도 하지 않는다(UE는 뷰포트 초점 — 견본에 뷰포트가 없다). 그래서 `ListView::SetOnItemDoubleClicked`(UE `STableViewBase` `OnMouseButtonDoubleClick`)를 더한다(올라온 두 번째 누름이 행에 놓이면 고른 뒤 부른다). 검사(UE `FSceneOutlinerHelpers::ValidateFolderName`·`FActorEditorUtils::ValidateActorName`, 앞뒤 공백을 자른 이름): 빈 이름 "Names cannot be left blank", 폴더 이름의 `/`·`\` "Folder names cannot contain / or \.", 형제 폴더와 겹침 "A folder with this name already exists at this level"(자기 이름은 통과). 실패하면 상자 오류로 머문다. 액터 이름은 겹쳐도 된다(UE 액터 레이블).
  - 이름이 바뀌거나 항목이 더해지면 정렬 규칙에 따라 다시 놓이고, 스크롤은 그대로이며 그 항목이 보이게 스크롤한다(D5). 선택은 키로 지킨다.
  - 문맥 메뉴(오른쪽 버튼을 놓은 자리 — `MenuAnchor::OpenAt`, 누른 항목이 선택돼 있지 않으면 그것만 고른다): World = "Create Folder"·"Expand All"·"Collapse All", 폴더 = "Rename"(F2)·"Delete"(Delete)·"Create Sub Folder"·"Expand All"·"Collapse All", 액터 = "Rename"(F2)·"Delete"(Delete)·"Hide"/"Show". 빈 자리 = "Create Folder". 단축키는 표시만 한다(실행은 키 처리).
  - Delete 키·메뉴 Delete: 고른 항목을 지운다(World 제외). 폴더를 지우면 아래 항목은 그 폴더의 부모로 올라간다(UE 폴더 삭제). 지운 뒤 선택은 비운다.
  - Create Folder: 이름 "NewFolder1"(겹치면 "NewFolder2"… — UE `FActorFolders::GetDefaultFolderName`), 고른 항목이 폴더면 그 아래, 아니면 World 아래, 고른 뒤 보이게 스크롤하고 바로 이름 편집을 시작한다(UE `FCreateFolder`).
  - 키: F2·Delete는 Outliner 본체(트리의 조상)가 받는다. 왼쪽·오른쪽은 `TreeView`(26.10절).
- **파일**(D17): `Gallery/Outliner/` — `OutlinerItemKind.h`·`OutlinerActorClass.h`(클래스 이름·아이콘·색 표)·`OutlinerItem.h`·`OutlinerModel.h/.cpp`(항목·부모·이름·숨김·거르기·정렬·셈)·`OutlinerRowSource.h/.cpp`(`TableRowSource`)·`OutlinerRow.h/.cpp`(행 — 열 머리 배치를 따라 칸을 놓는다)·`OutlinerView.h/.cpp`(본체 — 위 줄·머리·트리·바닥 줄·문맥 메뉴·키)·`OutlinerPage.h/.cpp`(진입 — `BuildOutlinerPage`). 옛 `Gallery/OutlinerPage.cpp`는 지운다.
- **self-test 접근자**(D22): `OutlinerView::Tree()`·`Search()`·`Header()`·`FooterText()`·`Model()`·`RowFor(key)`(지금 보이는 행 — 없으면 nullptr)·`ContextMenu()`, `OutlinerRow::EyeButton()`·`ExpanderButton()`·`Label()`. 갤러리 창은 `GalleryWindow::Outliner()`로 본체를 준다.
- Godot 흉내(노드 형식·자식 더하기 버튼·장면 인스턴스 링크·Scene/Import 안쪽 탭·이름으로 고른 링크 아이콘 D11)는 모두 없앤다.

### 26.12 견본 Content Browser(UW4w11 — UE `SContentBrowser`)

- **구조**(UE `SContentBrowser` 위에서 아래로):
  - 도구 막대: "Add"(메뉴 `MenuAnchor` — "New Folder"·그 아래 자산 형식별 "Material"·"Texture"·"Level"·"Prefab"), "Import", "Save All", 뒤로·앞으로(`Common/ChevronLeft`·`ChevronRight` — D20), 경로 표시(`Breadcrumb` 26.7절), 오른쪽 끝 "Settings"(메뉴: 보기 방식 "Tiles"·"List" 라디오).
  - 그 아래 `Splitter`(26.4절, 가로, 왼쪽 0.25): 왼쪽 원본 패널 = 폴더 `TreeView`(D7 — 루트 "All" 아래 "Content"), 오른쪽 자산 보기.
  - 자산 보기: 위 줄 = "Filters" 버튼(메뉴 — 형식마다 체크, 모두 끄면 거르지 않음, D9) + 검색 상자(`SearchBox`, 힌트 "Search " + 지금 폴더 이름 — UE `SContentBrowser` 4939행), 가운데 = 타일(`TileView`) 또는 목록(`ListView` + `HeaderRow` Name·Type·Path), 아래 = 바닥 줄 "1 item"·"N items"·"1 item (M selected)"·"N items (M selected)"(UE `SAssetView::GetAssetCountText` 6020–6045행).
- **자산 형식 이름은 Rocks 용어**다: Material·Texture·StaticMesh·SkeletalMesh·Level·Prefab(UE Blueprint 대응)·Sound·Curve. UE 전용 이름("Blueprint"·"Map Build Data")은 쓰지 않는다(D20). 아이콘은 형식마다 데모 아이콘이 있으면 그것, 없으면 엔진 공용 `Common/File`이다(D3).
- **견본 데이터**: All / Content / StarterContent / {Materials(M_Brick·M_Concrete·M_Marble), Textures(T_Brick·T_Marble·T_Noise), Meshes(SM_Chair·SM_Table·SK_Mannequin), Maps(StarterMap)}, Content / Characters(BP 대신 PF_Character — Prefab), Content / Audio(S_Footstep·S_Wind), Content / Curves(C_Falloff). All은 루트로 자산이 없다.
- **동작**:
  - 이동: 폴더 트리 고르기·자산 보기 폴더 두 번 누르기·경로 조각 누르기·뒤로·앞으로(UE 이력 — 이동마다 앞 이력을 자른다). 지금 폴더는 트리에서 고르고 보이게 스크롤한다.
  - 자산 보기는 지금 폴더의 하위 폴더(먼저)와 자산이다. 검색 중이면 지금 폴더와 그 아래 모든 폴더의 자산 중 이름 부분 일치(대소문자 무시)만 보인다(폴더는 숨긴다 — UE 거르기 중 폴더 숨김). 필터는 체크한 형식만이다(폴더는 거르기 중 숨긴다).
  - 정렬: 목록 보기 열 머리(Name·Type·Path, 폴더 먼저). 타일 보기는 Name 오름차순이다 — 보기를 타일로 바꾸면 Name이 아닌 정렬은 Name 오름차순으로 되돌린다(D14).
  - 선택: 여러 선택(Ctrl·Shift — `ListView`). 이름 편집(26.8절): F2·선택된 항목 다시 누르기·문맥 메뉴 Rename. 검사(앞뒤 공백을 자른 이름, UE `AssetViewUtils`): 폴더 빈 이름 "Please provide a name for this folder."(1190행)·형제 폴더와 겹침 "A folder already exists at this location with this name."(1560행), 자산 형제와 겹침 "An asset already exists at this location with the name '{0}'."(1519행), 자산 빈 이름 "Please provide a name for this asset."(Rocks — UE는 FName 검사라 이 문구가 따로 없다). `/`·`\`는 폴더·자산 모두 "Names cannot contain / or \."(Rocks).
  - 문맥 메뉴(오른쪽 버튼 놓은 자리 — `OpenAt`): 자산 = "Rename"(F2)·"Delete"(Delete)·구분선·"Show in Folder View"·"Copy Reference"·"Copy File Path"(UE `AssetContextMenu` 581–773행), 폴더 = "Rename"·"Delete"·"Save All", 빈 자리 = "New Folder"와 Add 메뉴의 자산 항목.
  - Add: 지금 폴더에 "NewFolder"(겹치면 "NewFolder1"…)·"NewMaterial"(겹치면 "NewMaterial1"…) 등을 만들고, 고른 뒤 보이게 스크롤하고 이름 편집을 시작한다. 새 자산은 저장 전 표시(이름 뒤 " *")다. Import는 지금 폴더에 Texture "NewTexture"(번호 규칙 같음)를 더한다(파일 대화상자는 견본에 없다 — 로그에 적는다). Save All은 모든 저장 전 표시를 지운다.
  - Delete 키·메뉴: 고른 항목을 지운다. 폴더를 지우면 그 아래 전부를 지운다(UE 폴더 삭제 — 자산과 함께). 지금 폴더가 지워지면 부모로 이동한다.
  - 두 번 누르기: 폴더면 그 폴더로 이동, 자산이면 아무것도 하지 않는다(UE는 편집기를 연다 — 견본에 편집기가 없다).
  - 자산 목록은 키 입력마다 요소를 다시 만들지 않는다 — `TileView`·`ListView`의 행 재사용(`TableRowSource`)이다(D7).
- **파일**(D17): `Gallery/ContentBrowser/` — `BrowserAssetType.h`(형식 표)·`BrowserItem.h`·`BrowserViewMode.h`·`BrowserSortColumn.h`·`BrowserModel.h/.cpp`·`BrowserFolderSource.h/.cpp`·`BrowserFolderRow.h/.cpp`·`BrowserAssetSource.h/.cpp`·`BrowserAssetRow.h/.cpp`(타일·목록 공용 — 칸 구성이 같고 배치만 보기 방식으로 다르다)·`BrowserView.h/.cpp`·`BrowserPage.h/.cpp`. 옛 `ContentBrowserPage.cpp`와 `ContentBrowser/` 머리 넷(AssetTile·AssetViewSurface·BrowserColumns·BrowserSplitter)은 지운다. 컬렉션 패널은 이 단계에 두지 않는다(UE에는 있다 — UW4c 뒤 견본 확장).
- **self-test 접근자**(26.14): `BrowserView::FolderTree()`·`AssetView()`(지금 보이는 목록)·`Header()`·`Path()`(Breadcrumb)·`Search()`·`FooterText()`·`CurrentFolder()`·`Model()`·`AssetRowFor(key)`·`ContextMenu()`·`AddButton()`·`ImportButton()`·`SaveAllButton()`·`BackButton()`·`ForwardButton()`·`SetViewMode`·`SetFilter`·`Navigate`. 갤러리 창은 `GalleryWindow::ContentBrowser()`로 준다.

### 26.13 견본 공통(UW4w12)

- 실패는 조용히 버리지 않는다(D8): 견본 빌더는 `Result`를 돌려주고 실패하면 원인과 함께 경고 로그다. 사용자 동작(이름 바꾸기·이동·클립보드)이 실패하면 경고 로그다.
- 초점은 동작한 사용자(사건의 user)에게 준다(D13).
- 수치는 이름 있는 상수(D16, D15 분할 막대 수치는 부품으로 사라진다), 파일은 형식마다 하나(D17 — `Gallery/Outliner/`·`Gallery/ContentBrowser/` 폴더, 페이지 진입 파일은 짧게), 멤버 이름 `_` 꼬리·`explicit`·namespace 주석(D19), namespace 범위 `using` 금지(D6).
- 데모 아이콘(D3): 엔진 공용 아이콘과 같은 그림은 지우고 공용 키(Common/Visible·Hidden·Folder·CaretDown·CaretRight·Ellipsis 등)를 쓴다. 남는 데모 전용 아이콘은 `Programs/UiDemo/Content/Icons/UiDemo/…`에 두어 키가 `UiDemo/…`로 시작하게 한다(엔진 키와 겹치지 않게). 찾기는 엔진 폴더 기준 상대 경로가 아니라 저장소 루트(엔진 폴더의 부모 — `FindEngineDirectory`가 찾은 루트) 아래 이름 있는 상수 경로이고, 실패하면 경로와 원인을 로그로 남긴다. Icons 탭은 엔진 아이콘만 보인다(제목 "ICONS (SVG, Engine/Content/Ui/Icons)" 되돌림) — 데모 아이콘은 견본 탭에서만 쓴다.
- 탭 배치 저장(D2): 갤러리 탭 구성이 바뀌었으므로 `LayoutVersion`을 2로 올리고 옛 배치는 버린다(하위 호환 없음). 시작할 때 닫힌 탭을 다시 여는 코드는 없앤다. 복원 실패는 원인과 함께 경고 로그다.
- 탭 메뉴 항목은 `OpenTab`(닫힌 탭도 다시 연다 — 외부 작업의 변경을 유지).

### 26.14 갤러리·self-test(UW4w12)

- 16.2절 탭 표에 Outliner·Content Browser를 더하고(Icons 다음), 16.7절의 "Content Browser 조각·열 있는 Outliner 트리" 예약 행은 이 탭으로 옮겼다고 적는다.
- self-test 실패 번호: 견본 탭은 190–215(외부 작업 그대로 — 기존 40–67·121–128·141–161·170·180–184와 겹치지 않는다). 번호 표를 16.8절에 둔다(지금까지 문서에 없던 기존 번호 포함).
- self-test는 구조(자식 순서·개수)가 아니라 부품 접근자로 확인한다(D22): 검색 입력 → 바닥 줄 문구, F2 → 편집 상자 초점, Enter → 이름, 눈 누름 → 선택 그대로·숨김, 오른쪽 → 펼침, 폴더 고르기 → 경로 조각, 뒤로·앞으로, 목록 보기 정렬, 문맥 메뉴 Rename. `RouteKey` 결과는 모두 확인한다. 실수 비교는 허용 오차(0.5 px)다.

### 26.15 단계

- **UW4w0**: 외부 작업 원본 커밋.
- **UW4w1**: E1·E2(19장 기록, 스포이드 `Initialize()`).
- **UW4w2**: Application 찾기(26.3절 — 목록·`OpenFocused`·Widget·Screen API).
- **UW4w3**: `Splitter`. **UW4w4**: `HeaderRow`. **UW4w5**: `SearchBox`. **UW4w6**: `Breadcrumb`. **UW4w7**: `InlineEditableText`. **UW4w8**: 지점 메뉴(세 곳 교체). **UW4w9**: 트리 키.
- 부품마다 갤러리 행(Widgets 탭 — 분할 막대·검색 상자·경로 표시·제자리 편집은 Widgets, 열 머리는 Lists 자리가 없으므로 Widgets "Lists" 묶음)과 시험을 같은 단계에 둔다.
- **UW4w10**: 견본 Outliner 다시 짓기. **UW4w11**: 견본 Content Browser 다시 짓기. **UW4w12**: 견본 공통·아이콘·배치 판·self-test·16장.
- 리뷰어 한 명이 UW4w 끝에 교차 검증한다. 그 뒤 원래 순서(UW4r → …)로 돌아간다.
- 진행(2026-12-01): UW4w0–UW4w12 구현·빌드·self-test 통과. UW4w10 0cb7f8662, UW4w11 a24b00615, UW4w12(이 커밋 — 데모 아이콘 `UiDemo/`, 등록 경로 저장소 루트 기준, Icons 탭 엔진 아이콘만, `LayoutVersion` 2, 16.2·16.7·16.8절 표). policy 위반 0. 다음: UW4w 리뷰어 한 명 → 반영.
