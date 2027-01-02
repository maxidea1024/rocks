## 38. 목록 스크롤 막대(LS1 — 9장 UWM 후속)

- 상태: 개정 4(2027-01-03 — 오른쪽 단추로 끌어 스크롤, 38.8절). 개정 3(2026-12-04 — 리뷰 반영 12건, 38.6). 개정 2는 구현 완료(구현 중 정한 것 38.5), 개정 1은 설계. 이 장이 LS1의 기준이다.
- 문제: 가상 목록(`ListView`·`TileView`·`TreeView`)에 스크롤 막대가 없어 쓰는 쪽이 각자 막대를 달고 배선한다.
  - UiDemo `BrowserScrollPanel`(Content Browser 자산 보기)
  - `WebImageGrid`
  - PropertyGrid의 `body_`·`scrollBar_`·`SyncScrollBar`(35.11)
  - OL1 Output Log
- 목표: UE `STableViewBase`처럼 목록이 막대를 갖게 한다(`SListView::FArguments` `ExternalScrollbar`·`ScrollbarVisibility`·`ScrollBarStyle`, STableViewBase.cpp `ConstructChildren` — 막대는 행 영역 오른쪽).

### 38.1 API(ListView — TileView·TreeView가 물려받는다)

ScrollView(23.6)와 같은 이름·뜻이다. 쓰는 쪽이 두 부품에서 같은 말을 쓴다.

- `SetShowScrollbar(bool)`: 기본 켬(UE 목록은 막대가 있다). 끄면 막대 칸·그리기가 없다(UE `ScrollbarVisibility` Collapsed).
- `SetScrollBarVisibility(ScrollBarVisibility)`: 기본 Auto(넘칠 때만)다. Always는 넘치지 않아도 보인다(손잡이가 트랙 전체). HideWhenNotInUse·OnHover는 흐려짐 정책이라 ScrollView 전용이다 — 목록에서는 InvalidArgument(38.5).
- `SetScrollBarPlacement`: 기본 Reserve다(막대 칸만큼 행 폭이 준다 — UE SHorizontalBox 오른쪽 칸). Overlay는 행 위에 겹친다.
- `SetScrollbarThickness(float)`·`SetScrollbarPadding(Vec4)`·`GetScrollbarPadding`: 두께 기본은 앱 스타일 "Scrollbar" 두께다. 여백은 막대 둘레(왼·위·오른·아래)이고 기본은 사방 `ListScrollBarDefaultPadding` 2다(UE `SScrollBar::DefaultUniformPadding` — 막대 칸은 두께 + 4, STableViewBase.cpp 189행). Reserve 칸은 두께 + 왼·오른 여백이다. 음수·유한하지 않은 값은 InvalidArgument.
- `SetExternalScrollBar(SharedPtr<ScrollBar>)`(UE `ExternalScrollbar`): 주면 안쪽 막대를 쓰지 않고 그 막대의 상태(손잡이 위치·크기)를 목록이 맞추며, 그 막대의 끌기가 목록을 스크롤한다. 비우면 안쪽 막대로 돌아간다. 막대 배치·보이기는 쓰는 쪽 몫이다(`IsScrollbarVisible`을 따른다 — `SetShowScrollbar(false)`면 거짓). 목록은 막대를 강하게 잡고 `OnScrolled`를 덮어쓰며, 바꾸거나 비우거나 목록이 사라지면 비운다. 한 막대는 한 목록에만 준다.
- `SetHeaderRow(SharedPtr<HeaderRow>)`(UE `SHeaderRow::SetAssociatedVerticalScrollBar`): 안쪽 막대의 Reserve 칸만큼 열 머리 오른쪽을 비워 열과 행 칸을 맞춘다(`HeaderRow::SetScrollBarReserve` — 바뀌면 머리를 다시 배치하고 열 바뀜 콜백을 부른다). 머리는 약하게 잡는다. 바깥 막대면 칸이 0이다(UE도 안쪽 막대만 연결한다).
- `GetScrollBar()`: 지금 막대(안쪽 또는 바깥 — 안쪽은 첫 배치 때 만든다)다. `IsScrollbarVisible()`·`RowAreaWidth()`는 지금 보임과 행 영역 폭이다(시험·쓰는 쪽 배치).
- `RowCount()`: 만들어 둔 행 수다. 행은 자식 0..RowCount()−1이고 그 뒤 자식은 막대다 — 행을 도는 쪽(PropertyGrid·시험)은 `ChildCount()` 대신 이것을 쓴다.

### 38.2 동작

- 안쪽 막대는 목록의 자식이다. 행 재사용·가상화·초점·hit에서 행과 섞이지 않는다(행 목록 밖 마지막 자식 — 행 순회는 행 수만큼).
- 손잡이 크기는 보이는 높이 ÷ 전체 높이다. 전체 높이는 Measured 행 높이(35.2)의 추정을 쓴다. 위치는 지금 스크롤 ÷ 전체다.
- 막대를 끌면 `SetScrollOffset`이고, 휠·키보드 스크롤·`ScrollIntoView`는 막대를 다시 맞춘다(배치 때).
- Auto에서 넘치지 않으면 막대는 그리지도 누르지도 않는다. Reserve면 그때 칸도 두지 않는다(23.6 규칙 — 넘침이 바뀌면 행 폭이 바뀐다).
- 스타일은 앱 스타일 "Scrollbar"(ScrollBarStyle — 23장)다.

### 38.3 옮길 곳

- PropertyGrid: 자기 막대(`scrollBar_` + `SyncScrollBar` + `scrollSlot_` + 표 여백 바꾸기)를 지우고 트리 목록 막대를 쓴다(35.13). 표시 결과는 같다 — 두께 8 막대를 여백 4·4로 16 칸 가운데에 둔다(UE SBox WidthOverride 16).
- UiDemo `BrowserScrollPanel`: 타일 보기는 목록 막대를 쓴다. 목록 보기는 목록이 가로 스크롤 뷰(열 머리) 안이라 안쪽 막대가 가로로 밀려나므로, 패널이 가로 스크롤 뷰 밖 오른쪽에 막대를 두고 `SetExternalScrollBar`로 넘긴다(손잡이·끌기는 목록 몫, 보임은 `IsScrollbarVisible`). 드롭 표시(36.10)는 그대로다. `WebImageGrid`는 막대 배선을 지우고 TileView 막대를 쓴다.
- OL1 Output Log: 목록 막대를 쓴다(37.3).

### 38.4 시험

- 막대 보임 규칙: Auto 넘침·안 넘침, Always, Show 끔.
- Reserve 행 폭.
- 손잡이 크기·위치.
- 막대 끌기 → 스크롤.
- 휠·ScrollIntoView 뒤 막대 상태.
- 바깥 막대 연결·해제.
- 행 재사용이 막대를 건드리지 않음.
- TreeView 펼침 뒤 손잡이.
- PropertyGrid 기존 막대 시험(35장)은 목록 막대로 같은 결과.
- 두께·여백(PropertyGrid 16 칸).

### 38.5 구현 중 정한 것(개정 2)

1. **보임 정책은 Auto·Always만.** HideWhenNotInUse·OnHover는 손잡이 흐려짐 타이머와 hover 추적이 필요한 ScrollView 정책이다. 목록 막대는 자식 `ScrollBar`라 그 상태가 없어, 받으면 조용히 Auto로 바꾸지 않고 InvalidArgument다. `ResetScrollBarPlacement`도 OnHover 기본(Overlay)이 없어 두지 않는다.
2. **`RowCount()`.** 막대가 마지막 자식이 되면서 `ChildCount()`로 행을 돌던 곳(PropertyGrid `RowElement`·시험·갤러리 self-test)이 막대를 행으로 읽어 범위를 넘었다. 행 순회는 `RowCount()`로 바꿨다.
3. **두께·여백 API.** PropertyGrid 16 칸(막대 8 가운데)을 목록 막대로 그대로 내려고 ScrollView의 `SetScrollbarThickness`·`SetScrollbarPadding`을 같은 뜻으로 목록에 더했다.
4. **Reserve 칸이 바뀌면 같은 배치에서 행을 한 번 더 놓는다.** Measured 행은 폭이 바뀌면 높이가 바뀔 수 있어 넘침이 다시 바뀔 수 있다 — 한 번이면 멈추고, 넘침이 또 바뀌었으면 `InvalidateLayout`으로 다음 배치에서 다시 본다(한 배치 안에서 오가며 돌지 않게).
5. **타일 폭 시험**은 막대 칸을 빼고 재므로 막대를 끄고 본다(`SetShowScrollbar(false)`).
6. **시험**: `UiFramework_ListScrollBarFollowsOverflowAndScrolls`(Auto·Reserve 폭·손잡이 크기·위치·끝으로 옮김·끌기·Overlay·Always·끔·OnHover 거부·RowCount), `UiFramework_ListExternalScrollBar`(연결·상태·끌기·해제), `UiFramework_ListScrollBarFollowsWheelAndExpansion`(휠 뒤 손잡이·TreeView 펼침 뒤 보임·손잡이·막대가 마지막 자식), `UiFramework_ListScrollBarThicknessAndPadding`(칸·막대 자리·잘못된 값 거부), `ToolElements_PropertyGridScrollBarRowFocusAndFactories`(16 칸·막대 8 가운데·스크롤 따라옴).

### 38.6 리뷰 반영(개정 3)

1. **행 수로 도는 곳 하나 더**: UiDemo `WebImageRows::UpdateVisibleRange`가 `ChildCount()`로 마지막 행을 읽어 막대를 행으로 보던 것을 `RowCount()`로(빈 목록에서 `ItemAtRow(0)`도 막는다). Outliner·Content Browser 열 바뀜 콜백도 `RowCount()`로 돈다.
2. **바깥 막대 수명**: 목록 소멸자가 바깥 막대의 `OnScrolled`를 비운다(막대가 목록보다 오래 살면 해제된 목록을 부르던 것). 공개 주석에 소유·덮어쓰기·한 목록 규칙을 적었다.
3. **마무리는 마지막 행 배치 뒤 한 번**: `FinishArrangement`(요청 항목 알림·초점)를 `ArrangeRows`·`ArrangeMeasured`에서 빼고 `Arrange` 끝에서 부른다. Reserve 칸이 바뀌어 다시 놓을 때 요청 항목을 새 열 수·행 높이로 다시 맞춘다(전에는 첫 배치에서 요청을 써 버려 TileView 열이 줄면 요청 항목이 화면 밖으로 밀렸다).
4. **열 머리 막대 칸**: `HeaderRow::SetScrollBarReserve`·`ListView::SetHeaderRow`(위 38.1). Outliner가 연결한다(넘치면 "Type" 열 글자가 막대 밑에 깔리던 것).
5. **막대 스타일을 두께 읽기 전에**: 배치 중에 붙인 막대는 그 프레임 Prepass를 지나지 않아 첫 프레임 두께가 기본값이었다 — `EnsureScrollBar`가 막대 `Prepass`를 부른다.
6. **보임 상태**: 안쪽 막대가 없어도 `!inner`면 보임·칸을 지운다(바깥 막대를 비우고 끈 뒤 `IsScrollbarVisible`이 참으로 남던 것).
7. **바깥 막대도 `SetShowScrollbar(false)`를 따른다**(`IsScrollbarVisible` 거짓).
8. **막대 위 누름·선택 바탕**: 보이는 안쪽 막대 위 누름은 행을 고르지 않는다(Overlay·손잡이가 트랙 전체라 막대가 받지 않을 때). Overlay면 선택 바탕을 막대 왼쪽에서 자른다.
9. **PropertyGrid 두께**: 두께를 8로 박지 않고 앱 스타일 두께 막대를 16 칸 가운데에 둔다(35.13).
10. **기본 여백 2**: UE 목록 막대 칸(두께 + 4, 막대 위아래 2)을 따른다(38.1).
11. **UiWidget 목록 위젯**: `ListViewBaseWidget`에 `showScrollbar`·`scrollbarVisibility`(Auto·Always)·`scrollbarPlacement`·`scrollbarPadding` 속성과 접근자(UE `UListViewBase::SetScrollbarVisibility`·`UListView` `ScrollBarPadding`). 저장값이 범위 밖이면 Warning 뒤 기본이다.
12. **시험 보강**: 손잡이 끌기(Move), 바깥 막대 끌기·끊은 뒤 끌기 무시·목록 소멸 뒤 끌기, 안쪽 → 바깥 전환, 막대 전 끄기·다시 켜기, 열 머리 칸, Overlay 막대 위 누름, 막대 켠 TileView 열·요청 항목(`UiFramework_ListScrollBarToggleHeaderAndOverlayPress`·`UiFramework_TileScrollBarColumnsAndRequestedItem`), 위젯 속성(`UiWidget_ListScrollBarProperties`).

### 38.7 맨 아래 따라가기와 보던 자리(2026-12-31)

채팅과 로그처럼 뒤에 붙는 목록에 쓴다. 지금은 쓰는 쪽마다 스크롤을 다시 맞추는 코드를 가졌고, 행 높이가 다르면 한 프레임 늦거나 끝까지 닿지 않았다. 목록이 배치하는 자리에서 맞춘다.

- `SetFollowsEnd(bool)`(기본 거짓). 켜면 맨 아래를 보는 동안 항목이 늘거나 행이 커져도 맨 아래에 머문다. 사용자가 위로 올리면 멈추고, 맨 아래(4 이내. 위로 올리는 중이면 0.5 이내)로 돌아오면 다시 따라간다. `ScrollToEnd()`는 곧바로 따라가게 한다. `SetScrollOffset`과 `ScrollIndexIntoView`는 놓인 자리로 다시 정한다.
- `IsFollowingEnd()`가 지금 상태이고 `SetOnFollowingEndChanged(Delegate<void(bool)>)`가 배치 끝에서 바뀐 것을 알린다("맨 아래로" 단추를 보이고 숨길 때 쓴다).
- `GetPlace()`는 보이는 첫 항목의 키와 그 항목의 위 끝에서 보이는 위 끝까지의 거리다(`ListPlace`). `SetPlace(place)`는 다음 배치에서 그 자리를 보인다. 항목이 없으면 지금 자리다. 아직 재지 않은 행이 앞에 있어도 항목 기준이라 맞다. Measured에서만 쓴다.
- `HoldPlace()`는 다음 배치 한 번 동안 따라가지 않고 보던 첫 항목을 지킨다. 사용자가 행을 펼치거나 접을 때 부른다. 누른 자리가 움직이지 않는다. 그 배치 뒤에도 맨 아래면 다시 따라간다.
- `SetEstimatedRowHeight(Optional<float>)`: 잰 행이 하나도 없을 때 쓰는 추정 높이다. 비면 지금처럼 `rowHeight`다. 최소 높이와 추정 높이가 같으면 첫 배치에서 행을 너무 많이 만든다.
- `SetWheelStep(Optional<float>)`: 휠 한 칸이 옮기는 거리다. 비면 행 높이의 세 배다. 행마다 높이가 크게 다르면 추정 높이가 바뀔 때마다 휠의 빠르기도 바뀌므로 정해 둔다.
- 화면 높이보다 적게 옮기는 `SetScrollOffset`은 보던 행을 기준으로 옮긴다. 위로 올릴 때 새로 나온 행이 추정과 다른 높이여도 보던 글은 옮긴 만큼만 움직인다.
- `SetScrollOffset(0)`은 맨 위로 가라는 뜻이다. 위의 행이 추정보다 높아도 보던 행을 기준으로 하지 않고 첫 행에 닿는다.
- 행의 높이는 `MeasureForWidth`로 재므로, 폭에 따라 높이가 바뀌는 자식을 담는 요소는 이것을 재정의한다. `Frame`, `StackPanel`, `Splitter`, `SizeBox`, `Overlay`, `WrapStack`(가로이고 `SetUseAllottedSize`일 때)이 그렇게 한다. 가로 `StackPanel`은 Fill 칸을 그 칸이 받을 폭으로 다시 잰다.
- 배치마다 끝을 다시 구한다(잰 높이가 바뀌면 최대 세 번). 세 번 안에 끝나지 않으면 한 번 더 맞추고 다음 배치를 요청한다.
- 보던 행(맨 위의 행)의 높이가 바뀔 때 그 행 안의 자리: 폭이 바뀐 것이면 높이의 비율로 옮긴다. 글의 줄 수가 달라졌기 때문이다. 폭이 그대로면(글이 늘거나 펼침이 바뀜) 거리를 그대로 두고, 행이 그보다 낮아졌으면 행의 끝에 맞춘다.
- `SetRevealInsets(top, bottom)`: 목록 위에 떠서 가리는 띠다. Tab으로 옮긴 초점과 `ScrollIndexIntoView`가 이 띠를 피한 자리에 보인다. 기본은 0이다.
- 시험: 붙이기·행이 커지기·행이 줄기에서 끝에 머묾, 위로 올리면 멈춤, 돌아오면 이어짐, `HoldPlace`로 끝의 행을 펼치면 그 행의 위 끝이 그대로, 자리 저장과 되찾기(앞이 재지 않은 채, 항목이 없어진 채), 행 5,000개에서 만든 행 수가 보이는 수에 비례.

### 38.8 오른쪽 단추로 끌어 스크롤(2027-01-03)

UE `STableViewBase`와 같다. 목록, 트리, 타일 보기에 모두 있고 기본으로 켜져 있다.

- 오른쪽 단추를 누른 채 세로로 5픽셀 넘게 움직이면 내용을 잡아 끈다. 그때부터 커서를 숨기고 잡은 손을 그린다. 놓으면 커서는 손이 있던 자리로 간다. 누름을 행이 처리했어도 끌 수 있다.
- 문턱을 넘기 전에는 포인터를 잡지 않는다. 그래서 짧은 누름의 놓음은 행과 패널에 그대로 가서 문맥 메뉴가 열린다. 끌기 시작하면 목록이 포인터를 잡고 놓음을 먹으므로 메뉴는 열리지 않는다. 메뉴를 여는 쪽이 따로 물을 것이 없다. 메뉴는 누를 때가 아니라 놓을 때 연다. PropertyGrid의 행 메뉴와 Shift+오른쪽 복사도 놓을 때로 옮겼다(UE `SDetailTableRowBase::OnMouseButtonUp`).
- 놓으면 미끄러지다 멈춘다(`InertialScroll`). 최근 0.1초의 속도에서 시작해 1초에 속도의 2배와 100픽셀만큼 줄인다. 누름, 휠, 코드가 정한 스크롤은 곧바로 멈춘다.
- UE와 다른 점: 넘치지 않는 목록은 끌리지 않고 메뉴가 늘 열린다. UE는 그런 목록에서도 움직인 양을 세고 누를 때 지우지 않아, 조금씩 움직인 뒤에는 목록을 벗어날 때까지 메뉴가 열리지 않는다. 결함으로 보고 따르지 않는다.
- 아직 없는 것: 끝을 지나 당겨졌다 돌아오는 효과(UE `FOverscroll`). 끝에서는 멈춘다.
