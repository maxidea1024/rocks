## 26. 에디터 견본 탭과 선행 부품(UW4w — 9.1절)

- 수명: Outliner·Content Browser 견본 탭은 Rocks Strata ST8·ST9a에서 실제 패널로 옮긴 뒤 갤러리에서 지운다([Rocks Strata](../RocksStrata/12-OtherDocRevisions.ko.md) 12.2). 그때까지 일반 부품(분할 막대·열 머리·검색 상자 등)의 실사용 견본이다. Content Browser 견본은 Rocks Strata ST8a6(2026-12-08)에서 지웠다 — 실제 패널은 `Engine/Source/Editor/AssetBrowser`([Rocks Strata](../RocksStrata/22-AssetBrowser.ko.md) 22장). 26.12절과 그 self-test 서술은 기록으로 남긴다. Outliner 견본은 Rocks Strata ST9a5(2026-12-09)에서 지웠다 — 실제 패널은 `Engine/Source/Editor/LevelEditor`([Rocks Strata](../RocksStrata/24-LevelOutliner.ko.md) 24장). 26.11절과 그 self-test 서술(190–193·204·255·283)도 기록으로 남긴다.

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
- 가로 막대는 폭에 맞춘 높이를 잰다(`MeasureForWidth`). 배치와 같은 규칙으로 나눈 칸 폭에서 자식을 다시 재므로, 칸 안에서 줄을 바꾸는 글만큼 높아진다. 세로 막대는 원하는 크기 그대로다.
- 칸을 만든 뒤 크기 규칙과 최소 크기를 바꾼다: `SetSlotSizing(index, rule, minSize)`(UE `SizeRule`·`MinSize`를 묶은 값 — 펼침 영역이 접히면 내용 크기로, 펼치면 나눈 몫으로). 몫 값은 그대로 남는다. 없는 칸이나 음수·비유한 최소는 InvalidArgument다.
- 두 번 누르기 최대 크기(UE `OnGetMaxSlotSize`)는 묶였을 때만 — 손잡이 앞 칸을 그 크기로 맞춘다.
- 끌기 끝은 놓기·취소(Cancel)·capture 잃음 모두 같은 길이다(`EndResize` — 끝 콜백 한 번, 취소도 capture를 놓는다). 놓으면 그 자리의 손잡이로 올림 표시를 다시 정하고, 취소는 지운다. capture 잃음은 올림 표시를 그대로 둔다(포인터가 아직 그 자리일 수 있다 — 다음 이동이 정한다, R17).
- **독립 모드 `SplitterResizeMode::Independent`**(Rocks 확장 — UE `ESplitterResizeMode`는 FixedPosition·FixedSize·Fill뿐, 사용자 브랜치 2026-12-03·병합 검증 2026-12-04): 크기 콜백이 있는 내용 크기 칸만 자기 끝 손잡이를 갖고(마지막 칸 포함), 끌면 그 칸 길이만 콜백으로 바뀌고 뒤 칸들은 너비 그대로 옮겨 간다(전체 길이가 바뀐다). 비율 칸·콜백 없는 칸·접힌 칸은 손잡이가 없다. 쓰는 곳은 열 머리의 수동 너비 열(26.5절 — 표 열 끝을 끌어 그 열만 넓히는 일반 표 편집기 동작, UE `SHeaderRow`가 Fill로 앞뒤 열을 함께 바꾸는 한계를 고침). 손잡이 위치와 다음 칸 시작은 같은 픽셀 맞춤 길이(`SnappedSlotSpan`)를 쓴다. 시험 `UiFramework_SplitterIndependentResizesOnlyItsOwnSlot`.
- 시험: 비율 배치·내용 크기 칸·접힌 칸·최소에서 빌리기·손잡이 판정·세 모드 끌기·최소 막힘 재분배·콜백 모드·커서.

### 26.5 열 머리(`HeaderRow` — UE `SHeaderRow`, UW4w4)

- 열: id(Name), 표시 글자, 툴팁, 너비 규칙(채움 비율 기본 1 / 고정 / 수동 — UE `FillWidth`·`FixedWidth`·`ManualWidth`), 최소 너비, 머리 가로 정렬, 정렬 상태(없음·오름·내림)와 정렬 가능 여부, 정렬 요청 콜백(UE `OnSort` — 누르면 없음→오름→내림→오름 순환, 앱이 정렬하고 상태를 돌려 둔다), 숨김.
- 열 사이 경계는 26.4절 `Splitter` 규칙으로 끈다(UE `SHeaderRow`가 `SSplitter`를 `Fill` 모드·손잡이 1로 쓴다 — `ResizeMode` 기본 Fill). 고정 너비 열은 끌 수 없다. 경계는 바로 앞 열만 키우거나 줄인다(Rocks — UE는 바로 앞 열이 고정이면 더 앞 열을 키워 경계 쪽 열이 통째로 밀려난다, 사용자 지적 2026-12-02). 바로 앞 열이 고정이면 그 경계는 손잡이가 아니다. 손잡이 판정 띠가 머리 칸과 겹쳐도 누름은 미리보기에서 분할 막대가 먼저 받는다(커서와 끌기 판정 일치). 끄는 동안 손잡이는 누른 자리와의 차이를 유지한다(UE는 손잡이 가운데 기준이라 첫 이동에 뛴다 — 모든 분할 막대에 같다).
- 행이 열 너비를 읽는다: `ColumnLayout()`(열마다 x·너비, 숨김 제외)와 바뀜 콜백(콜백 안의 `ColumnLayout`은 아직 앞 배치 값이다 — 새 값은 다음 배치 뒤에 유효하므로 행은 다시 배치만 요청한다, R18). 목록 행은 이 값으로 칸을 놓는다(UE `SMultiColumnTableRow` — `TableRowSource`가 열 id별 칸을 만든다). `ListView`·`TreeView`·`TileView` 자체는 바꾸지 않는다 — 열 머리는 목록 위에 두는 별도 Element이고 행 결합은 `TableRowSource` 구현의 몫이다(UE도 열 머리를 목록에 넘기지만 칸 배치는 행이 한다).
- 모양(UE "TableView.Header" 2284–2293행): 바탕 Recessed, 열 Header·올림 Dropdown, 정렬 화살표 12 px(sort-up/down-arrow SVG — 자체 아이콘 `CoreWidgets/TableView/SortUp`·`SortDown`), 경계 두께 1(Recessed), 아래 구분선 2(Recessed), 글자 전경색. 열이 머리 글자보다 좁으면 글자를 "…"로 줄이고 정렬 화살표는 그대로 보인다(개정 2026-12-24 — UE 기본 `Clip`은 글자 중간에서 자른다). 줄인 글자의 전체 글 툴팁은 열 툴팁이 없을 때만 띄운다. 시험 `UiFramework_HeaderRowShortensALabelWiderThanItsColumn`.
- 열 오른쪽 클릭 메뉴(열 숨기기·보이기 — UE `bCanSelectGeneratedColumn`)는 행 정렬 메뉴와 함께 둔다: 숨길 수 있는 열 목록(체크)만.
- 열 메뉴 단추(MeshEditor 17.9절 MX9e3 — UE `FColumn::OnGetMenuContent`, `EHeaderComboVisibility::OnHover`): `SetColumnMenu(column, makeMenu)`를 부른 열은 머리 칸 오른쪽 끝에 세로 점 셋(`Common/EllipsisVerticalNarrow`, 폭 14) 단추를 둔다. 머리 칸에 마우스가 있거나 메뉴가 열려 있을 때만 보인다. 누르면 메뉴를 연다. 머리 글자나 요소는 남은 폭을 채운다. 오른쪽 버튼의 열 숨기기 메뉴는 그대로다. 빈 함수를 주면 단추를 없앤다.
- 머리 칸 보강(2027-01-03, UE `SHeaderRow.cpp` 대조):
  - 글자의 좌우 여백은 3.5다. 경계를 끄는 띠 폭에서 나온다(UE `(SplitterHandleDetectionSize + 2) / 2`, 상수 `HeaderCellPadding`).
  - 툴팁을 정하지 않은 열은 열 이름을 툴팁으로 보인다(머리에 요소를 직접 넣은 열은 제외).
  - 정렬 화살표는 머리 글자와 같은 전경색이다.
  - 여러 열 정렬: `SetOnMultiSort`를 묶으면 Shift+누름이 보조 정렬을 요청한다. 이미 정렬한 열은 Shift+누름에서 제 차례를 지키고, Shift 없이 누르면 주 정렬이 된다. 보조 정렬 열의 화살표는 겹이다(`SetSortPriority`, 아이콘 `SortUpTwice`·`SortDownTwice`). 앞 정렬을 지우는 것은 앱 몫이다.
  - 열 선택 메뉴의 전체 항목은 숨길 수 있는 열 가운데 일부만 보이면 미정 표시다(`MenuAction::isUndetermined`).
  - `AddSelectColumnsMenu(menu)`는 열 하나의 메뉴에 "Select Columns" 하위 메뉴를 붙인다.
- 시험: 너비 규칙 배치·끌기(Fill)·고정 열 고정·정렬 순환과 콜백·숨김·열 배치 값·화살표 그리기.
- 막대 칸(LS1 — 38장): `HeaderRow::SetScrollBarReserve(width)`만큼 오른쪽을 비운다(바탕·구분선은 전체 폭 — UE `SetAssociatedVerticalScrollBar`). 보통 `ListView::SetHeaderRow`가 목록 막대 Reserve 칸을 배치 때 맞춘다. 바뀌면 다시 배치하고 열 바뀜 콜백을 부른다.
- 사용자 브랜치 보강(2026-12-03): `HeaderRow::Initialize(fontSize, resizeMode)` — 독립 모드면 수동 열의 오른쪽 끝을 끌어 그 열만 바꾼다(26.4절). 구분선 두 번 누르기 자동 맞춤 `SetOnGetColumnContentWidth`(열 데이터의 최대 폭 질의 — 헤더 글자 폭과 큰 쪽, 질의 실패는 Warning 후 지금 폭 유지; UE `SHeaderRow::OnGetMaxRowSizeForColumn`). 펼침 화살표 연결선(`ExpanderArrow`)은 깊이 0 행에 선을 그리지 않는다 — UE `SExpanderArrow::OnPaint`(89–120행)는 level 0부터 그리지만 그 막대는 x = −3(행 밖)이라 보이지 않는다. Rocks는 보이지 않는 막대를 그리지 않는다(같은 화면, 그리기 명령만 줄임).

### 26.6 검색 상자(`SearchBox` — UE `SSearchBox`, UW4w5)

- `EditableTextBox` 위에 왼쪽 돋보기(글자가 비었을 때)·지우기 X 버튼(글자가 있을 때 — UE `GetXVisibility`, 누르면 비우고 바뀜을 바로 알린 뒤 **누른 사용자**의 초점을 상자로 돌린다 — 확정은 아니다, UE `OnClearSearch`. 누른 사용자는 `Button::ActivatingUser()`(마지막 활성화의 사용자 — 키·포인터 모두)이고 `SearchBox::Clear(user)`가 받는다. 초점을 못 옮기면 경고 로그다, R7)을 둔다(UE 스타일: 아이콘 14, 여백 왼쪽 4, 돋보기·지우기 왼쪽 정렬, 힌트 "Search"). 돋보기·X는 상자 왼쪽 끝에서 4이고 글자 칸은 그 뒤에 상자 글자 여백(왼쪽 8)을 둔다 — 글자 시작 = 4 + 14 + 8(UE SSearchBox 아이콘 칸은 SEditableTextBox 가로 상자의 글자 칸 앞 칸이고 바깥 테두리 여백은 0, 2026-12-08 사람 확인 — 돋보기와 글자가 붙어 있던 것을 고침). 결과 표시(2026-12-08 — UE "SearchBox" 스타일은 bLeftAlignSearchResultButtons·bLeftAlignGlassImageAndClearButton 모두 참, StarshipCoreStyle.cpp 1399–1400행): 결과가 있으면 왼쪽부터 결과 글자 "n / m"(여백 (5, 0, 2, 0)) → 위 단추 → 아래 단추(각 ImagePadding 왼쪽 4 + ContentPadding 좌우 5, 아이콘 14) → 돋보기·X → 글자 칸이다(같은 쪽이면 돋보기가 결과 단추 뒤 — SSearchBox.cpp 59–135행). 오른쪽에는 아무것도 없고 글자 칸 오른쪽 여백은 상자 스타일 그대로다. 결과가 없으면 왼쪽 칸은 돋보기·X뿐이다(위 4 + 14 + 8).
- 글자 바뀜 알림은 초점이 있는 동안 0.25초 늦춘다(UE `DelayChangeNotificationsWhileTyping` 기본 켬·0.25초 — `Application::StartTimer`, 시험은 수동 시계). 확정이 오면 대기 중인 바뀜을 먼저 알린다(UE `HandleTextCommitted`). 초점 받을 때 전체 선택(기본 켬), Esc는 되돌림(UE `RevertTextOnEscape`).
- 모양(UE "SearchBox" 1391행): 상자 바탕 Input, 외곽선 보통 Secondary·올림 Hover·초점 Primary, 읽기 전용 Header·InputOutline.
- 모양은 `SearchBox::SetStyle(SearchBoxStyle)`로 바꾼다. 상자의 바탕, 외곽선, 글 여백과 아이콘의 여백을 정한다. 알약 모양의 찾기 칸처럼 창마다 다른 모양에 쓴다.
- 검색 결과 이동(위·아래 화살표·"n / m")은 결과 정보가 주어질 때만 보인다 — 이 단계에 둔다(UE `SearchResultData`, Output Log·디테일 검색이 쓴다).
- 찾는 중 표시(2027-01-03, UE `SSearchBox` `IsSearching`): `SetSearching(true)`면 맨 앞에 도는 표시가 보인다(툴팁 "Searching..."). 지우기 단추는 초점을 받는다. 그래서 누르면 대기 중인 글자가 FocusLost로 먼저 확정되고, 그다음 비운 것을 알린다.
- 시험: 돋보기·X 전환, X가 비우고 바뀜만 알림·초점 상자, 늦춘 알림(시계 0.24 → 없음, 0.25 → 한 번), 확정이 대기 알림을 먼저, 결과 이동 표시·콜백.

### 26.7 경로 표시(`Breadcrumb` — UE `SBreadcrumbTrail`, UW4w6)

- 조각 목록(글자 + 앱 값 번호), 조각 사이 구분 화살표(Common/ChevronRight 16 — UE "BreadcrumbTrail.Delimiter"), 앞 구분 표시(기본 끔), 누르면 그 조각 콜백(UE `OnCrumbClicked`)과 뒤 조각 버리기(UE `PersistentBreadcrumbs` 끔 기본 — 켜면 남김), 구분 화살표 누르면 하위 메뉴(묶였을 때만 — UE `GetCrumbMenuContent`).
- 버튼 모양(UE "BreadcrumbButton" 680–686행): 보통 없음, 올림·눌림 둥근 선택색, 여백 0. 넘치면 앞 조각부터 접어 "…" 메뉴로 둔다(Rocks 보강 — UE는 잘린다). 접힌 조각(과 접히지 않을 때의 "…")은 폭 0으로 놓고 그 부품만 자른다(UW4e — 자르지 않아 접힌 조각 글자가 첫 보이는 조각 위에 겹쳐 그려졌다. 보이는 부품은 초점 외곽선이 잘리지 않게 자르지 않는다). 크기 0으로 놓인 부품(접히지 않을 때의 "…"·접힌 조각)은 초점을 받지 않고, 구분 화살표는 늘 Tab 정지가 아니다(누르기로만 메뉴 — R16). 보이기를 바꾸지 않는 것은 원하는 크기가 바뀌어 접기가 흔들리기 때문이다.
- 시험: Push·Pop·Clear, 누름 콜백과 뒤 조각 버리기·유지, 구분 메뉴(메뉴 없음 → 사이 화살표 누름 안 받음·마지막 화살표 없음, 묶으면 앞 조각 번호로 연다·초점 없음), 넘침 접기(접힌 조각 초점 없음).

### 26.8 제자리 이름 편집(`InlineEditableText` — UE `SInlineEditableTextBlock`, UW4w7)

- 보통은 글자 레이블(세로 가운데), 편집 중에는 한 줄 `EditableTextBox`(초점 받을 때 전체 선택)로 바뀐다. 편집기의 Esc 되돌림은 끄고 Esc를 이 요소가 받는다(UE는 Esc가 초점을 지워 `OnCleared` 확정이 된다 — 한 번에 취소).
- `multiLine`을 켜면 레이블이 받은 자리 전체를 쓰고 위에서 시작한다(에셋 타일의 이름). 줄바꿈과 넘침은 레이블에 정한다. 편집 상자는 그때도 한 줄이고 자리의 맨 위에 놓인다. 끄면(기본) 위와 같다.
- 선택 질의(`isSelected`)를 묶으면 선택을 행이 관리한다 — 이 요소는 초점을 받지 않는다(UE `SupportsKeyboardFocus`). 행은 F2 명령에서 `EnterEditingMode(user)`를 부른다.
- 편집 시작(UE 306–386행):
  - F2: 이 요소에 초점이 있을 때.
  - 선택 질의가 있으면: 누름 전에 이미 선택된 항목을 다시 누르고 0.5초(UE `DoubleSelectDelay` 기본 0.5 — `Application::StartTimer`, 수동 시계로 시험). 누름 순간 Ctrl·Shift가 눌려 있으면 예약하지 않는다(다중 선택). 그 사이 두 번 누르기와 **누른 채** 끌기(왼쪽 단추를 누른 채 5 px 넘게 움직임 — UE `OnDragOver`는 끌어 놓기 중에만 온다)는 예약을 취소한다. 놓은 뒤 지나가는 이동은 예약을 그대로 둔다 — 행이 누름을 capture해 놓기가 이 요소에 오지 않을 수 있으므로 단추 상태는 `Application::IsPointerButtonDown`(Down에서 켜고 Up·Cancel에서 끔)으로 묻는다(R3). 행이 다른 항목에 다시 묶이면 행이 `CancelPendingEnter`·`CancelEditMode`를 부른다(예약·편집은 앞 항목의 것 — R2). 선택 질의는 **그 항목만** 선택돼 있을 때 참이다(UE `IsSelectedExclusively` — 여러 개를 고른 채 다시 누르면 예약하지 않는다, R4). 누름은 처리하지 않아 행 선택·끌기가 이어진다. 자식이 먼저 받으므로 질의는 행 선택 전 상태다.
  - 선택 질의가 없으면: 초점이 있을 때 누르기(처음 누름은 처리하지 않아 Application이 초점을 준다 — 두 번째 누름이 시작).
  - 지연이 0이면 위 지연 대신 두 번 누르기(선택 질의가 참이거나, 없으면 초점이 있을 때). 지연이 있으면 두 번 누르기로 시작하지 않는다(UE와 같다 — Outliner·Content Browser의 두 번 누르기는 포커스·열기다).
  - `EnterEditingMode(user)`. 읽기 전용이거나 어떤 포인터 capture가 있으면 시작하지 않는다(UE `HasAnyMouseCaptor` — `Application::HasAnyPointerCapture` 추가). 시작할 때 앞 초점을 기억하고 상자로 옮기며, 시작 글자도 검사한다(UE가 `OnTextChanged`를 다시 부른다).
- 끝(UE 419–470행):
  - Enter: 검사(최대 길이 코드 포인트 수 — UE 문구 "This text is too long. It uses {0} characters of {1} allowed.", 검사 콜백) — 실패하면 상자 오류이고 머문다. 통과하면 끝낸 뒤 확정 콜백(새 글자, Enter).
  - 초점 잃음: 통과하면 확정(새 글자, FocusLost), 아니면 취소하고 확정 콜백(원래 글자, FocusLost). 어느 쪽이든 초점은 되돌리지 않는다(이미 다른 곳으로 옮겨 가는 중 — R9). 상자를 원래 글자로 되돌리지 못하면 경고 로그다.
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
- **배치 중 다시 채우기(R1).** 행 묶기·행 배치가 부르는 콜백(제자리 편집 확정 등)이 `Refresh`·`ExpandAll`을 부르면 그 배치가 끝난 뒤로 미룬다(`ListView::IsArranging` — 배치 도중 항목 목록·`visible_`이 바뀌지 않는다). 미룬 다시 채우기는 배치 끝에서 적용되고 `InvalidateLayout`으로 다음 프레임에 다시 배치된다. 행 붙이기는 늘 지금 항목 수로 막는다(콜백이 모델을 줄였을 수 있다). 키 처리의 펼치기·이동 실패는 원인과 함께 경고 로그다(R12).
- **펼침 알림(UW4d3 — 35.11).** `SetOnExpansionChanged(key, expanded)`는 펼침이 바뀐 키마다 한 번 부른다(UE `STreeView` `OnExpansionChanged`): `SetExpanded`·`SetExpandedRecursive`(바뀐 자손마다)·`ExpandAll`(새로 펼친 키만)·`CollapseAll`(접힌 키마다)·키보드 왼쪽·오른쪽·펼침 화살표가 모두 이 하나로 온다. 펼침 저장(디테일 격자 등)은 이것만 보면 된다. `ExpandAll`은 펼침 집합을 바꾸지 않고 더한다(지금 순회에 없는 — 걸러진 — 마디의 펼침이 남는다).
- **선택 알림 까닭(2026-12-12 — Strata 24장 세부 11).** `ListView::SetOnSelectionChanged`는 `Delegate<void(SelectionCause)>`다(UE `SListView` `OnSelectionChanged(item, ESelectInfo)` — Rocks는 항목 대신 `SelectedKeys`를 읽는다). 까닭은 콤보와 같은 `SelectionCause`(`Controls/SelectionCause.h`)를 쓴다.
  - Pointer: 행 누름(Shift 범위·Ctrl 토글 포함 — UE `OnMouseClick`, `SListView.h` 850·874행).
  - Navigation: 방향키·Home·End·`NavigateToIndex`가 옮기며 고른 것(UE `OnNavigation` — 2806행. 트리 왼쪽·오른쪽 부모·자식 이동도 `NavigateToIndex`라 같다).
  - Key: Ctrl+A 모두 고르기(UE `OnKeyPress` — 714행)와 Space 고르기·토글(아래).
  - Direct: 공개 API(`ClearSelection`·`SetItemSelection`·`SelectAll`·`SelectIndex`·`SetSelectionMode`가 줄인 선택)와 다시 채움 정리(항목 목록에서 빠진 키를 선택에서 뺌 — UE `UpdateSelectionSet` 1467행, 알림 1505행).
  - 바깥 선택(문서 선택)을 따라가는 쪽은 Direct를 무시한다(UE `SSceneOutliner::OnOutlinerTreeSelectionChanged` 2004행). 그래서 접기·검색이 숨긴 행이 문서 선택을 지우지 않는다. 앞서 Strata가 둔 `IsSelectionPruning`(정리 중 표지)은 이 까닭으로 바꾸고 지웠다.
  - UiWidget `ListViewBaseWidget::OnSelectionChanged`(`Event<>`)는 그대로다(UMG `OnItemSelectionChanged`에 까닭이 없다).
- **Space 고르기·토글(2026-12-14 — UE `SListView::OnKeyDown_Internal` 668–702행).** `ListView::SetSelectOnSpace(true)`로 켠다. UE `HandleSpacebarSelection`처럼 기본은 꺼짐이고, UMG에는 노출하지 않는다(UE도 Slate 인자뿐). 갤러리 Lists 탭 설정 칸에 "Select On Space" 토글을 둔다.
  - 대상: 키보드 자리 `KeyboardAnchor`(UE SelectorItem)다. 자리가 없으면 처리하지 않는다.
  - Ctrl이 눌렸거나 SingleToggle 모드면 그 항목 선택을 뒤집는다.
  - 그 밖에는 고르지 않은 항목만 고른다(Multi는 더하고 Single은 바꾼다). 이미 골랐으면 처리하지 않아 부모로 올라간다(UE `bWasHandled = false`).
  - 어느 쪽이든 범위 기준(Shift)을 그 항목으로 두고, 행이 만들어져 있지 않으면 보이게 스크롤한다. 알림 까닭은 Key다.
  - None 모드는 처리하지 않는다. 범위 기준·스크롤도 건드리지 않는다. UE는 None이어도 이 갈래에 들어가 범위 기준을 옮기고 스크롤하며, 처리로 치고 바뀌지 않은 선택을 알린다. Rocks는 고를 수 없는 목록에서 아무것도 하지 않는다.
  - UE와 다른 점: UE `Private_SetItemSelection`은 Single 모드에서도 더하기만 해서, Ctrl+Space로 둘을 고른 상태가 될 수 있다. Rocks는 Single이면 바꾼다.
  - UE와 다른 점: 키보드 자리는 초점 행 → 마지막 키·누름 자리 → 고른 항목 순으로 찾는다(`KeyboardAnchor` — 방향키·Home·End와 같은 규칙). UE `Private_SetItemSelection`(1189행)은 Multi 모드의 코드 선택이 SelectorItem을 옮기지 않는다. 그래서 Multi에서 코드로 고른 직후 Ctrl+Space를 누르면, Rocks는 고른 항목 하나를 뒤집고 UE는 아무것도 하지 않는다.
  - Alt가 눌린 키는 Home·End·Ctrl+A·Space 모두 처리하지 않는다(UE 593행 — 방향 navigation은 Application 몫이라 그대로).
- 시험: 오른쪽·왼쪽 네 경우·자식 없음·부모 이동·접힌 맨 위 항목의 왼쪽(그대로), Shift 하위 펼치기·접기, Alt 무시, 단추 누름은 선택 그대로·행 다른 자리는 고름, 배치 중 다시 채우기·ExpandAll 미룸, 펼침 알림·모두 펼치기 합집합.

### 26.11 견본 Outliner(UW4w10 — UE `SSceneOutliner` 액터 보기)

> Rocks Strata ST9a5(2026-12-09)에서 지웠다 — 실제 패널은 `Engine/Source/Editor/LevelEditor`([Rocks Strata](../RocksStrata/24-LevelOutliner.ko.md) 24장). 아래는 기록이다. 확인은 옮겨 간다: 트리·검색·열·제자리 이름 편집·문맥 메뉴·끌어 붙이기는 EditorTests `Outliner*`와 Strata self-test(`OutlinerView::CheckLevelFlow` — 레벨 만들기부터 다시 열기까지), 펼침 화살표 Shift 재귀(255)는 EngineTests `EditorBasicsTests`, 행 hover 바탕(283)은 견본 행 전용 칠하기(갤러리 불투명도 상수)라 견본과 함께 은퇴했다. 견본 전용 이름 표(`SampleNames`)와 아이콘(`Icons/UiDemo/Outliner`)도 지웠다.

- **구조**(UE `SSceneOutliner` 위에서 아래로): 위 줄 = 검색 상자(`SearchBox`, 힌트 "Search...") + 설정 버튼(⚙ `Common/Settings` — 메뉴: "Sort by Name" 체크·"Show Type Column" 체크), 열 머리(`HeaderRow` — [보이기 눈(고정 24, 글자 없음, 정렬·숨기기 불가)] [Item Label(채움, 정렬)] [Type(고정 120, 정렬, 숨기기)], 열 선택 메뉴 켬), `TreeView`(여러 선택), 바닥 줄. 바닥 줄 문구는 UE `ActorBrowsingMode.cpp` 354–383행 다섯 가지 그대로다: "N actors", "N actors (M selected)", "No matching actors (T total)", "Showing N of T actors (M selected)", "Showing N of T actors". 수는 액터만 센다(World·폴더 제외).
- **견본 데이터**(Rocks 클래스 이름 — 엔진에 있는 액터 클래스만): World "Untitled" 아래 폴더 "Lighting"(DirectionalLight·SkyLight·HeightFog·PointLight), "Gameplay"(PlayerStart·DecalActor), "Geometry"(StaticMeshActor "Floor"·"Cube"·"Sphere"·"Lighthouse"), 빈 폴더 "Empty", World 바로 아래 StaticMeshActor "SM_Rock". 형식 열은 클래스 이름("Folder"·"World" 포함 — UE와 같다). 아이콘: 폴더·펼침·눈·설정은 엔진 공용(`Common/Folder`·`FolderOpen`·`CaretRight`·`CaretDown`·`Visible`·`Hidden`·`Settings`), 액터 종류는 데모 아이콘(26.13 D3 — `UiDemo/` 접두로 옮기는 것은 UW4w12).
- **정렬**: 폴더가 먼저, 그다음 이름(또는 형식) 순(대소문자 무시 — UE `FSortHelper` 기본 Item Label 오름차순). 열 머리를 누르면 그 열·방향으로 바꾸고 다른 열의 표시는 지운다. "Sort by Name"을 끄면 넣은 순서다(열 머리 표시 없음).
- **동작**:
  - 검색: 이름 부분 일치(대소문자 무시, 0.25초 늦춤 — `SearchBox`). 맞는 항목과 그 조상만 보이고 모두 펼친다. 검색을 지우면 검색 전 펼침 상태로 돌아간다(UE와 같다). 검색 결과가 바뀌면 맨 위로 스크롤한다.
  - 보이기 눈: 액터면 그 액터, 폴더·World면 아래 모든 액터를 켜고 끈다. 아래에 액터가 없으면 눈이 없다(D10). 숨은 액터는 이름을 흐리게(불투명도 0.5) 그린다. 눈·화살표 누름은 선택을 바꾸지 않는다(26.10절).
  - 이름 편집(26.8절): F2, 선택된 항목 다시 누르기(0.5초), 문맥 메뉴 Rename. 두 번 누르기는 UE처럼 이름 편집이 아니다 — 폴더면 펼치기·접기, 액터면 아무것도 하지 않는다(UE는 뷰포트 초점 — 견본에 뷰포트가 없다). 그래서 `ListView::SetOnItemDoubleClicked`(UE `STableViewBase` `OnMouseButtonDoubleClick`)를 더한다(올라온 두 번째 누름이 행에 놓이면 고른 뒤 부른다). 검사(UE `FSceneOutlinerHelpers::ValidateFolderName`·`FActorEditorUtils::ValidateActorName`, 앞뒤 공백을 자른 이름): 빈 이름 "Names cannot be left blank", 폴더 이름의 `/`·`\` "Folder names cannot contain / or \.", 형제 폴더와 겹침 "A folder with this name already exists at this level"(대소문자 무시 — UE `FName` 비교, R6. 자기 이름·대소문자만 바꾸기는 통과). World는 이름을 바꾸지 않는다(읽기 전용). 실패하면 상자 오류로 머문다. 액터 이름은 겹쳐도 된다(UE 액터 레이블).
  - 이름이 바뀌거나 항목이 더해지면 정렬 규칙에 따라 다시 놓이고, 스크롤은 그대로이며 그 항목이 보이게 스크롤한다(D5). 선택은 키로 지킨다. 확정은 행 배치 중(초점 잃음)에도 오므로 보이기는 다시 채운 다음 프레임에 한다 — 미룬 일(보이기·새 항목 이름 편집)은 프레임 타이머(`StartFrameTimer`) 하나가 프레임마다 보고, 이름 편집은 행이 생길 때까지 최대 3프레임 기다린 뒤 경고 로그다(1 ms 타이머 대신 — R13).
  - 문맥 메뉴(트리 영역에서 오른쪽 버튼을 놓은 자리 — `MenuAnchor::OpenAt`, 누른 항목이 선택돼 있지 않으면 그것만 고른다. 검색 줄·열 머리·바닥 줄에서는 열지 않는다 — 열 머리는 제 열 선택 메뉴다, R19): World = "Create Folder"·"Expand All"·"Collapse All", 폴더 = "Rename"(F2)·"Delete"(Delete)·"Create Sub Folder"·"Expand All"·"Collapse All", 액터 = "Rename"(F2)·"Delete"(Delete)·"Hide"/"Show". 빈 자리 = "Create Folder". 단축키는 표시만 한다(실행은 키 처리).
  - Delete 키·메뉴 Delete: 고른 항목을 지운다(World 제외). 폴더를 지우면 아래 항목은 그 폴더의 부모로 올라간다(UE 폴더 삭제). 지운 뒤 선택은 비운다.
  - Create Folder: 이름 "NewFolder1"(겹치면 "NewFolder2"… — 대소문자 무시 비교, UE `FActorFolders::GetDefaultFolderName`), **메뉴를 연 항목**이 폴더·World면 그 아래, 아니면(빈 자리) World 아래(UE `FCreateFolder`가 메뉴 대상 폴더에 만든다 — 선택이 아니다, R5), 고른 뒤 보이게 스크롤하고 바로 이름 편집을 시작한다(UE `FCreateFolder`).
  - 키: F2·Delete는 Outliner 본체(트리의 조상)가 받는다. 왼쪽·오른쪽은 `TreeView`(26.10절).
- **파일**(D17): `Gallery/Outliner/` — `OutlinerItemKind.h`·`OutlinerActorClass.h`(클래스 이름·아이콘·색 표)·`OutlinerItem.h`·`OutlinerModel.h/.cpp`(항목·부모·이름·숨김·거르기·정렬·셈)·`OutlinerRowSource.h/.cpp`(`TableRowSource`)·`OutlinerRow.h/.cpp`(행 — 열 머리 배치를 따라 칸을 놓는다)·`OutlinerView.h/.cpp`(본체 — 위 줄·머리·트리·바닥 줄·문맥 메뉴·키)·`OutlinerPage.h/.cpp`(진입 — `BuildOutlinerPage`). 옛 `Gallery/OutlinerPage.cpp`는 지운다.
- **self-test 접근자**(D22): `OutlinerView::Tree()`·`Search()`·`Header()`·`FooterText()`·`Model()`·`RowFor(key)`(지금 보이는 행 — 없으면 nullptr)·`ContextMenu()`, `OutlinerRow::EyeButton()`·`ExpanderButton()`·`Label()`. 갤러리 창은 `GalleryWindow::Outliner()`로 본체를 준다.
- Godot 흉내(노드 형식·자식 더하기 버튼·장면 인스턴스 링크·Scene/Import 안쪽 탭·이름으로 고른 링크 아이콘 D11)는 모두 없앤다.

### 26.12 견본 Content Browser(UW4w11 — UE `SContentBrowser`)

> Rocks Strata ST8a6(2026-12-08)에서 지웠다 — 실제 패널은 `Engine/Source/Editor/AssetBrowser`([Rocks Strata](../RocksStrata/22-AssetBrowser.ko.md) 22장). 아래는 기록이다. 일반 부품 확인은 EngineTests가 맡는다: 문맥 메뉴 자리 `MenuTests`, 열 머리 끌기 `HeaderRowTests`, 두 번 누르기 맞춤 `SplitterTests`(분할 막대)·`HeaderRowTests` `UiFramework_HeaderRowBoundaryDoubleClickFitsColumnToContent`(열 머리 폭 질의 연결 — 화면 밖 행까지 재는 질의, 정렬 유지, 손으로 바꾼 뒤 같은 폭으로 돌아옴, 질의 실패면 폭 유지 — ST8a6 리뷰에서 더함), 스크롤 막대·휠 `ListViewTests`, Details `PropertyGridTests`(+ 갤러리 Editor Parts Details 검사), 안쪽 도킹 탭 끌기·닫기는 갤러리 Layout 탭 검사, 외부 끌기는 `DragDropTests`·갤러리 끌기 견본 파일 칸. 보기 전환 뒤 선택 유지(273)는 Strata Asset Browser self-test(`CheckViewFeatures`)로 옮겼고, 행 교대 바탕(274)은 기계 확인 없이 Strata 사람 확인으로 남긴다(Rocks Strata 22.8절).

- **구조**(UE `SContentBrowser` 위에서 아래로):
  - 도구 막대: "Add"(메뉴 `MenuAnchor` — "New Folder"·그 아래 자산 형식별 "Material"·"Texture"·"Level"·"Prefab"), "Import", "Save All", 뒤로·앞으로(`Common/ChevronLeft`·`ChevronRight` — D20), 경로 표시(`Breadcrumb` 26.7절), 오른쪽 끝 "Settings"(메뉴: 보기 방식 "Tiles"·"List" 라디오).
  - 그 아래 `Splitter`(26.4절, 가로, 왼쪽 0.25): 왼쪽 원본 패널 = 폴더 `TreeView`(D7 — 루트 "All" 아래 "Content"), 오른쪽 자산 보기.
  - 자산 보기: 위 줄 = "Filters" 버튼(메뉴 — 형식마다 체크, 모두 끄면 거르지 않음, D9) + 검색 상자(`SearchBox`, 힌트 "Search " + 지금 폴더 이름 — UE `SContentBrowser` 4939행), 가운데 = 타일(`TileView`) 또는 목록(`ListView` + `HeaderRow` Name·Type·Path), 아래 = 바닥 줄 "1 item"·"N items"·"1 item (M selected)"·"N items (M selected)"(UE `SAssetView::GetAssetCountText` 6020–6045행).
- **자산 형식 이름은 Rocks 용어**다: Material·Texture·StaticMesh·SkeletalMesh·Level·Prefab(UE Blueprint 대응)·Sound·Curve. UE 전용 이름("Blueprint"·"Map Build Data")은 쓰지 않는다(D20). 아이콘은 형식마다 데모 아이콘이 있으면 그것, 없으면 엔진 공용 `Common/File`이다(D3).
- **견본 데이터**: All / Content / StarterContent / {Materials(M_Brick·M_Concrete·M_Marble), Textures(T_Brick·T_Marble·T_Noise), Meshes(SM_Chair·SM_Table·SK_Mannequin), Maps(StarterMap)}, Content / Characters(BP 대신 PF_Character — Prefab), Content / Audio(S_Footstep·S_Wind), Content / Curves(C_Falloff). All은 루트로 자산이 없다.
- **동작**:
  - 이동: 폴더 트리 고르기·자산 보기 폴더 두 번 누르기·경로 조각 누르기·뒤로·앞으로(UE 이력 — 이동마다 앞 이력을 자른다). 폴더를 지우면 이력에서 지운 폴더를 빼고 이웃한 같은 폴더를 합친다. 뒤로·앞으로는 없는 폴더를 건너뛴다(R11). 지금 폴더는 트리에서 고르고 보이게 스크롤한다.
  - 자산 보기는 지금 폴더의 하위 폴더(먼저)와 자산이다. 검색 중이면 지금 폴더와 그 아래 모든 폴더의 자산 중 이름 부분 일치(대소문자 무시)만 보인다(폴더는 숨긴다 — UE 거르기 중 폴더 숨김). 필터는 체크한 형식만이다(폴더는 거르기 중 숨긴다).
  - 정렬: 목록 보기 열 머리(Name·Type·Path, 폴더 먼저). 타일 보기는 Name 오름차순이다 — 보기를 타일로 바꾸면 Name이 아닌 정렬은 Name 오름차순으로 되돌린다(D14).
  - 선택: 여러 선택(Ctrl·Shift — `ListView`). 이름 편집(26.8절): F2·선택된 항목 다시 누르기·문맥 메뉴 Rename. 검사(앞뒤 공백을 자른 이름, UE `AssetViewUtils`): 폴더 빈 이름 "Please provide a name for this folder."(1190행)·형제 폴더와 겹침 "A folder already exists at this location with this name."(1560행), 자산 형제와 겹침 "An asset already exists at this location with the name '{0}'."(1519행), 자산 빈 이름 "Please provide a name for this asset."(Rocks — UE는 FName 검사라 이 문구가 따로 없다). `/`·`\`는 폴더·자산 모두 "Names cannot contain / or \."(Rocks).
  - 문맥 메뉴(오른쪽 버튼 놓은 자리 — `OpenAt`): 자산 = "Rename"(F2)·"Delete"(Delete)·구분선·"Show in Folder View"·"Copy Reference"·"Copy File Path"(UE `AssetContextMenu` 581–773행), 폴더 = "Rename"·"Delete"·"Save All", 빈 자리 = "New Folder"와 Add 메뉴의 자산 항목.
  - Add: Add 버튼을 누른 사용자(`ActivatingUser`)가 새 항목의 이름 편집 초점을 받는다(R8). 지금 폴더에 "NewFolder"(겹치면 "NewFolder1"…)·"NewMaterial"(겹치면 "NewMaterial1"…) 등을 만들고, 고른 뒤 보이게 스크롤하고 이름 편집을 시작한다. 새 자산은 저장 전 표시(이름 뒤 " *")다. Import는 지금 폴더에 Texture "NewTexture"(번호 규칙 같음)를 더한다(파일 대화상자는 견본에 없다 — 로그에 적는다). Save All은 모든 저장 전 표시를 지운다.
  - 고정 폴더(All·Content — `BrowserModel::IsFixed`)는 이름을 바꾸거나 지울 수 없다: 이름 칸은 읽기 전용, 문맥 메뉴 Rename·Delete는 꺼짐, F2·Delete 키는 건너뛴다(R10).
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

### 26.16 UW4w 리뷰 반영(R1–R23)

UW4w 끝 리뷰어 한 명의 지적 23건을 모두 반영한다(코드 위치는 위 절에 적었다).

| 번호 | 지적 | 반영 |
|---|---|---|
| R1 | 행 묶기 콜백의 `Refresh`가 배치 도중 목록을 바꾼다 | 배치 중 다시 채우기·`ExpandAll`을 배치 뒤로 미룸, 행 붙이기를 지금 항목 수로 막음(26.10) |
| R2 | 행이 다른 항목에 다시 묶여도 앞 항목의 예약·편집이 남는다 | `InlineEditableText::CancelPendingEnter` 공개, 견본 행 `Bind`가 키가 바뀌면 예약·편집 취소(26.8) |
| R3 | 놓은 뒤 지나가는 이동이 예약을 취소한다 | 왼쪽 단추를 누른 채일 때만 — `Application::IsPointerButtonDown`(26.8) |
| R4 | 여러 개 선택 중 다시 누르기가 이름 편집을 예약한다 | 견본 행 선택 질의 = 그 항목만 선택(UE `IsSelectedExclusively`)(26.8) |
| R5 | Create Folder가 메뉴 대상이 아니라 선택을 본다 | `CreateFolder(target, user)` — 메뉴를 연 항목(26.11) |
| R6 | 폴더 이름 겹침이 대소문자를 구별한다 | 대소문자 무시 비교(26.11) |
| R7 | 검색 X가 늘 사용자 0에게 초점을 준다 | `Button::ActivatingUser`, `SearchBox::Clear(user)`, 초점 실패 로그(26.6) |
| R8 | Add 메뉴가 사용자 0 고정 | Add 버튼의 `ActivatingUser`(26.12) |
| R9 | 검사 실패한 초점 잃음이 초점을 되돌린다 | 되돌리지 않음(26.8) |
| R10 | All·Content 이름 바꾸기·지우기가 메뉴에 열려 있다 | 읽기 전용 이름 칸, 메뉴 꺼짐, 키 건너뜀(26.12) |
| R11 | 지운 폴더가 이력에 남는다 | 이력 정리, 뒤로·앞으로 건너뛰기(26.12) |
| R12 | `(void)`로 버린 결과 | 견본·트리 키·열 머리 메뉴·제자리 편집 되돌림의 실패를 원인과 함께 경고 로그(D8) |
| R13 | 1 ms 타이머로 "다음 프레임"을 흉내 낸다 | 프레임 타이머 하나가 미룬 일을 프레임마다 본다(26.11) |
| R14 | 행 높이 상수 중복, 익명 이름 겹침 위험 | 행 높이는 행 머리(`OutlinerRowHeight`·`BrowserFolderRowHeight`), 이름 고유화(`OutlinerFolderExistsError`·`BrowserFolderExistsError`·`OutlinerSettingsIcon`), 앞서 있던 `PagePadding`·`RgbaBytes`·`StageRadius` 겹침도 파일 접두로 |
| R15 | self-test가 `RouteKey`·`RoutePointer` 결과를 버린다 | 누름 도우미·Ctrl 수식자 결과 확인(26.14) |
| R16 | 크기 0 부품·구분 화살표가 Tab 정지다 | 초점 끔(26.7) |
| R17 | 분할 막대 취소가 끝 콜백·capture 놓기를 빠뜨린다 | `EndResize` 공통, 놓기 뒤 올림 다시 정함(26.4) |
| R18 | 열 바뀜 콜백 안의 배치 값 시점이 문서에 없다 | 다음 배치 뒤 유효라고 적음(26.5) |
| R19 | Outliner 문맥 메뉴가 트리 밖에서도 열린다 | 트리 영역에서만(26.11) |
| R20 | 빈 줄 높이 측정 실패를 프레임마다 다시 잰다 | 실패도 그 글꼴 크기로 기억(22.5) |
| R21 | TSF·IMM 호출마다 Debug 로그 | Trace로 낮춤(22.13) |
| R22 | 배치 파일 이름에 판("v1")이 있다 | `GalleryLayout.json`(판은 파일 안), 읽기·쓰기 실패를 `ErrorCodeName`과 함께 로그 |
| R23 | 시험 빈칸 | Breadcrumb 구분 메뉴·초점, 목록 배치 중 다시 채우기·ExpandAll, 제자리 편집 `CancelPendingEnter`·누른 채 끌기만 취소·초점 잃음 초점 그대로, 분할 막대 취소 끝 콜백, 검색 Esc 되돌림·X 누른 사용자 초점, 트리 맨 위 왼쪽 |

### 26.15 단계

- **UW4w0**: 외부 작업 원본 커밋.
- **UW4w1**: E1·E2(19장 기록, 스포이드 `Initialize()`).
- **UW4w2**: Application 찾기(26.3절 — 목록·`OpenFocused`·Widget·Screen API).
- **UW4w3**: `Splitter`. **UW4w4**: `HeaderRow`. **UW4w5**: `SearchBox`. **UW4w6**: `Breadcrumb`. **UW4w7**: `InlineEditableText`. **UW4w8**: 지점 메뉴(세 곳 교체). **UW4w9**: 트리 키.
- 부품마다 갤러리 행(Widgets 탭 — 분할 막대·검색 상자·경로 표시·제자리 편집은 Widgets, 열 머리는 Lists 자리가 없으므로 Widgets "Lists" 묶음)과 시험을 같은 단계에 둔다.
- **UW4w10**: 견본 Outliner 다시 짓기. **UW4w11**: 견본 Content Browser 다시 짓기. **UW4w12**: 견본 공통·아이콘·배치 판·self-test·16장.
- 리뷰어 한 명이 UW4w 끝에 교차 검증한다. 그 뒤 원래 순서(UW4r → …)로 돌아간다.
- 진행(2026-12-01): UW4w0–UW4w12 구현·빌드·self-test 통과. UW4w10 0cb7f8662, UW4w11 a24b00615, UW4w12(이 커밋 — 데모 아이콘 `UiDemo/`, 등록 경로 저장소 루트 기준, Icons 탭 엔진 아이콘만, `LayoutVersion` 2, 16.2·16.7·16.8절 표). policy 위반 0. 다음: UW4w 리뷰어 한 명 → 반영.
- 진행(2026-12-01): engine-runtime 병합·push c497bb928(UiDemo policy 위반 7건 해소 — rocks-72·73·06 회신). 리뷰 R1–R23 반영(26.16절).
