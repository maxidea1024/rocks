#pragma once
#include <UiFramework/Scrolling/GrabScroll.h>
#include <UiFramework/Scrolling/InertialScroll.h>
#include <UiFramework/Scrolling/ScrollAlignment.h>
#include <UiFramework/Scrolling/ScrollBarPlacement.h>
#include <UiFramework/Scrolling/ScrollBarVisibility.h>

#include <Core/Containers/HashMap.h>
#include <Core/Optional.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Lists/ListPlace.h>
#include <UiFramework/Lists/ListRowPainting.h>
#include <UiFramework/Lists/ListViewStats.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class HeaderRow;
class ScrollBar;

enum class ListSelectionMode : uint8 {
    None,
    Single,
    SingleToggle,
    Multi
};

// 행 높이 방식이다(Docs/Design/UiToolkit 35.2절 d3a0). Fixed는 모든 행이 SetRowHeight 높이,
// Measured는 보이는 행을 그 폭으로 재서(MeasureForWidth) 놓고 아직 재지 않은 행은 추정 높이(잰 행
// 평균 — 없으면 SetRowHeight)로 스크롤 범위를 잡는다. Measured에서 SetRowHeight는 최소 높이다. 한
// 열 목록만 쓴다.
enum class ListRowHeightMode : uint8 {
    Fixed,
    Measured
};

// 가상화한 목록이다(보이는 행만 원본이 만들고 묶는다). 소스는 뷰보다 오래 살아야 한다.
// 초점·수식자(Shift·Ctrl)는 쓸 때마다 붙은 트리의 Application으로 묻는다(Docs/Design/UiToolkit
// 26.3절 — 다른 창으로 옮겨도 그 창의 Application을 본다).
class ROCKS_UIFRAMEWORK_API ListView : public Element {
    ROCKS_UI_ELEMENT(ListView, Element)

public:
    AccessibleRole GetAccessibleRole() const noexcept override;
    // 고를 수 있는 목록이면 여럿을 고를 수 있는지를 알린다.
    AccessibleState GetAccessibleState() const noexcept override;
    // 행의 접근성 정보와 고르기를 목록이 맡는다(Docs/Design/UiToolkit 53.14.3절): 역할(행이 정하지
    // 않았으면 ListItem), 골랐는지, 전체 중 순서, 고르는 동작. 두 번 누름이나 누름을 듣는 목록의
    // 행은 Invoke도 받는다(고른 뒤 그 콜백을 부른다). 선택 바뀜 까닭은 Key다.
    void DescribeAccessibleChild(const Element& child,
                                 AccessibleItem& item) const noexcept override;
    bool PerformAccessibleChildAction(Element& child, AccessibleAction action,
                                      const AccessibleArgument& argument) noexcept override;
    bool RevealDescendant(const SharedPtr<Element>& child) noexcept override;
    ListView(Allocator& allocator, TableRowSource& source) noexcept;
    // 공유 소스를 넘기면 뷰가 마지막 행을 반납할 때까지 모델을 붙잡는다.
    ListView(Allocator& allocator, const SharedRef<TableRowSource>& source) noexcept;
    ~ListView() noexcept override;
    // 보이는 행을 모두 원본에 돌려준다(TableRowSource::ReleaseRow — UE HandleRowReleased). Widget의
    // 명시 해제가 부른다. 다음 배치에서 행을 다시 만든다(소멸자는 원본을 부르지 않는다 — 21.4절).
    void ReleaseAllRows() noexcept;
    Result<void> SetRowHeight(float height) noexcept;
    // 행 높이 방식을 바꾼다(다시 배치). Measured는 한 열 목록만 — 여러 열(TileView)은 배치가
    // InvalidArgument다. 잰 높이는 항목 키로 기억하고 Refresh 뒤에도 같은 키면 다시 쓴다.
    //
    // 사용 예:
    //   view->SetRowHeightMode(ListRowHeightMode::Measured);
    //   (void)view->SetRowHeight(26);   // 최소 높이
    void SetRowHeightMode(ListRowHeightMode mode) noexcept;
    ListRowHeightMode RowHeightMode() const noexcept;
    // Measured의 아직 재지 않은 행에 쓰는 추정 높이다(잰 행 평균, 없으면 SetEstimatedRowHeight,
    // 그것도 없으면 SetRowHeight).
    float EstimatedRowHeight() const noexcept;
    // 잰 행이 하나도 없을 때 쓸 추정 높이다. 최소 높이가 보통 행보다 훨씬 낮은 목록에서 정한다.
    // 정하지 않으면 첫 배치가 행을 너무 많이 만든다. 비우면 SetRowHeight를 쓴다. 0 이하이거나
    // 유한하지 않으면 InvalidArgument다.
    Result<void> SetEstimatedRowHeight(Optional<float> height) noexcept;
    // 잰 높이를 잊는다(행 내용이 높이를 바꿀 만큼 바뀌었을 때 — 다음 배치에서 다시 잰다).
    void InvalidateRowHeights() noexcept;
    // 놓을 자리를 정한다. 0은 늘 첫 행의 위 끝이다.
    Result<void> SetScrollOffset(double offset) noexcept;
    double ScrollOffset() const noexcept;
    double MaxScrollOffset() const noexcept;
    // 마지막 배치에서 아래로 더 넘길 수 있는 거리다(UE STableViewBase::GetScrollDistanceRemaining).
    // 배치 전이면 0이다. 항목을 더한 뒤에도 다음 배치까지는 앞 배치의 값이다.
    //
    // 사용 예(맨 아래를 보고 있을 때만 새 줄을 따라간다):
    //   const bool following = view.ScrollDistanceRemaining() <= 1.0;
    //   AppendLines();
    //   view.RefreshItems();
    //   if (following) { (void)view.ScrollToEnd(); }
    double ScrollDistanceRemaining() const noexcept;
    // 맨 아래를 보는 동안 항목이 늘거나 행이 커져도 맨 아래에 머문다(채팅과 로그 — 38.7절). 기본은
    // 거짓이다. 사용자가 위로 올리면 멈추고 맨 아래로 돌아오면 다시 따라간다. ScrollToEnd는 곧바로
    // 따라가게 한다.
    //
    // 사용 예:
    //   view.SetFollowsEnd(true);
    //   view.SetOnFollowingEndChanged(Delegate<void(bool)>::CreateLambda(
    //       [&](bool following) noexcept { toEndButton.SetVisibility(...); }));
    //   AppendLines();
    //   view.RefreshItems();   // 맨 아래를 보고 있었으면 새 줄이 보인다
    void SetFollowsEnd(bool follows) noexcept;
    bool IsFollowingEnd() const noexcept;
    // IsFollowingEnd가 바뀌면 배치가 끝난 뒤 부른다.
    void SetOnFollowingEndChanged(Delegate<void(bool)>&& callback) noexcept;
    // 다음 배치 한 번은 따라가지 않고 보던 첫 항목을 제자리에 둔다. 사용자가 행을 펼치거나 접을 때
    // 부르면 누른 자리가 움직이지 않는다.
    void HoldPlace() noexcept;
    // 보던 자리를 적어 두었다가 되찾는다(탭을 옮겼다 돌아올 때 — 38.7절). SetPlace는 다음 배치에서
    // 그 항목을 찾는다. 항목이 없으면 지금 자리다. Measured에서만 쓴다(Fixed는 ScrollOffset).
    ListPlace GetPlace() const noexcept;
    void SetPlace(const ListPlace& place) noexcept;
    void SetPointerScrolling(bool enabled) noexcept;
    // 오른쪽 단추로 내용을 잡아 끄는 스크롤이다(Docs/Design/UiToolkit 38.8절 — UE
    // bEnableRightClickScrolling, 기본 켬). 넘칠 때만 끌린다. 끌기 시작하면 목록이 포인터를 잡으므로
    // 바깥 패널은 오른쪽 놓음을 받지 않는다. 그래서 놓을 때 문맥 메뉴를 여는 패널은 따로 물을 것이
    // 없다. SetPointerScrolling(false)면 이것도 꺼진다.
    void SetRightDragScrolling(bool enabled) noexcept;
    // 지금 오른쪽 단추로 끌고 있는지다(문턱을 넘은 뒤부터 놓을 때까지).
    bool IsRightDragScrolling() const noexcept;
    void SetSelectOnNavigation(bool enabled) noexcept;
    // 여러 열(타일) 배치에서 줄 끝의 좌우 이동이 앞뒤 줄로 넘어가는지다(UE UTileView
    // bWrapHorizontalNavigation — 기본 거짓). 거짓이면 줄 끝의 좌우는 처리하지 않아 초점이 목록
    // 밖으로 나간다. 한 열 목록에는 영향이 없다(좌우는 늘 목록 밖으로).
    //
    // 사용 예: tiles.SetWrapHorizontalNavigation(true);
    void SetWrapHorizontalNavigation(bool enabled) noexcept;
    // Space 키로 키보드 자리 항목을 고르게 한다(UE SListView HandleSpacebarSelection — 기본
    // 거짓, Docs/Design/UiToolkit 26.10절). 켜면 Ctrl+Space·SingleToggle 모드는 그 항목 선택을
    // 뒤집고, 그 밖에는 고르지 않은 항목만 고른다(이미 골랐으면 처리하지 않아 부모로 올라간다).
    // 선택 바뀜 까닭은 Key다. None 모드와 Alt가 눌린 키는 처리하지 않는다.
    //
    // 사용 예:
    //   list.SetSelectionMode(ListSelectionMode::Multi);
    //   list.SetSelectOnSpace(true);   // 방향키로 옮기고 Ctrl+Space로 하나씩 더한다
    void SetSelectOnSpace(bool enabled) noexcept;
    bool IsSelectOnSpace() const noexcept;
    Result<void> SetWheelMultiplier(float multiplier) noexcept;
    // 휠 한 칸이 옮기는 거리(논리 픽셀)다. 비우면 WheelScrollStep이다. 0 이하이거나 유한하지 않으면
    // InvalidArgument다.
    Result<void> SetWheelStep(Optional<float> step) noexcept;
    // 목록 위에 떠서 위와 아래를 가리는 높이다(논리 픽셀, 기본 0). ScrollIndexIntoView와 키보드로
    // 옮긴 초점이 이 띠를 피한 자리에 보인다. 스크롤 범위는 바뀌지 않으므로 맨 처음과 끝 행의
    // 여백은 쓰는 쪽이 둔다. 음수나 유한하지 않은 값은 0으로 본다.
    //
    // 사용 예(위에 유리 제목 줄이 떠 있는 목록):
    //   list.SetRevealInsets(TitleHeight, 0);
    void SetRevealInsets(float top, float bottom) noexcept;
    Result<void> SelectIndex(uint32 index) noexcept;
    Result<void> SetItemSelection(uint64 key, bool selected) noexcept;
    // 목록 스크롤 막대다(Docs/Design/UiToolkit 38장 LS1 — UE STableViewBase 막대, ScrollView 23.6과
    // 같은 이름). 기본은 켬·Auto·Reserve(막대 칸만큼 행 폭이 준다)다. 막대는 행 영역 오른쪽이고,
    // 끌면 스크롤하며 휠·키·ScrollIntoView 뒤에는 배치 때 손잡이를 맞춘다. 스타일은 앱 스타일
    // "Scrollbar"다. SetShowScrollbar(false)면 막대 칸·그리기가 없다(UE ScrollbarVisibility
    // Collapsed).
    void SetShowScrollbar(bool show) noexcept;
    bool IsScrollbarShown() const noexcept;
    // Auto(넘칠 때만)·Always(늘 — 넘치지 않으면 손잡이가 트랙 전체)다. HideWhenNotInUse·OnHover는
    // 흐려짐 정책이라 ScrollView 전용이다(목록에서는 InvalidArgument — 38.1절).
    Result<void> SetScrollBarVisibility(ScrollBarVisibility visibility) noexcept;
    ScrollBarVisibility GetScrollBarVisibility() const noexcept;
    void SetScrollBarPlacement(ScrollBarPlacement placement) noexcept;
    ScrollBarPlacement GetScrollBarPlacement() const noexcept;
    // 막대 두께(논리 픽셀)와 막대 둘레 여백(왼·위·오른·아래)이다(ScrollView와 같은 이름). 두께를
    // 정하지 않으면 앱 스타일 "Scrollbar" 두께, 여백은 비우면 테마 키 "ScrollBar.Padding"(사방 —
    // UE 목록 막대 SScrollBar::DefaultUniformPadding 2, STableViewBase.cpp 189행)이다.
    // Reserve 칸은 두께 + 왼·오른 여백이다(예: PropertyGrid는 여백으로 UE 16 칸을 낸다). 음수·유한
    // 하지 않은 값은 InvalidArgument다.
    Result<void> SetScrollbarThickness(float logicalPixels) noexcept;
    Result<void> SetScrollbarPadding(Optional<Vec4> padding) noexcept;
    Vec4 GetScrollbarPadding() const noexcept;
    // 바깥 막대를 쓴다(UE ExternalScrollbar — 안쪽 막대를 쓰지 않고 그 막대의 상태를 맞추며, 그
    // 막대의 끌기가 이 목록을 스크롤한다). 비우면 안쪽 막대로 돌아간다.
    // - 막대의 배치와 보이기는 쓰는 쪽 몫이다(IsScrollbarVisible을 따른다 — SetShowScrollbar(false)
    //   면 거짓).
    // - 목록은 막대를 강하게 잡고 그 OnScrolled를 덮어쓴다. 바꾸거나 비우거나 목록이 사라지면
    //   OnScrolled를 비운다.
    // - 한 막대는 한 목록에만 준다(두 목록이 OnScrolled·손잡이 상태를 서로 덮어쓴다).
    void SetExternalScrollBar(SharedPtr<ScrollBar> bar) noexcept;
    // 막대 칸을 따라 오른쪽을 비울 열 머리다(UE SHeaderRow::SetAssociatedVerticalScrollBar — 안쪽
    // 막대의 Reserve 칸만큼 머리 오른쪽을 비워 열과 행 칸이 맞는다). 머리는 약하게 잡는다. 비우면
    // 연결을 끊고 머리 칸을 0으로 돌린다.
    void SetHeaderRow(const SharedPtr<HeaderRow>& header) noexcept;
    // 지금 막대다(바깥 막대가 있으면 그것, 없으면 안쪽 막대 — 아직 배치 전이면 nullptr).
    ScrollBar* GetScrollBar() const noexcept;
    // 막대가 지금 보이는지(넘침·정책 반영)와 행 영역 폭이다(시험·쓰는 쪽 배치).
    bool IsScrollbarVisible() const noexcept;
    float RowAreaWidth() const noexcept;
    // 지금 행 영역 폭(RowAreaWidth)으로 한 줄에 놓는 항목 수다(목록 1, 타일은 폭에 맞춘 수 — 1
    // 이상). 고정 높이 줄의 스크롤 위치를 항목 번호로 바꾸는 쓰는 쪽용이다(Asset Browser 스크롤
    // 되찾기).
    uint32 ItemsPerLine() const noexcept;
    // 행이 없는 빈자리를 왼쪽 단추로 누르면 고른 것을 모두 푼다(UE SListView ClearSelectionOnClick
    // — 기본 참). Shift나 Ctrl을 누른 채면 그대로다. 까닭은 Pointer다. 늘 하나가 골라져 있어야 하는
    // 목록(폴더 트리, 설정 절)에서 끈다.
    //
    // 사용 예: folders.SetClearsSelectionOnEmptyPress(false);
    void SetClearsSelectionOnEmptyPress(bool clears) noexcept;
    // 모든 항목을 고른다(Multi 모드만 — Ctrl+A와 같다, 선택 바뀜 알림은 한 번). 다른 모드면
    // InvalidArgument, 할당 실패는 그 오류다. 항목이 없으면 아무것도 하지 않는다.
    Result<void> SelectAll() noexcept;
    void SetSelectionMode(ListSelectionMode mode) noexcept;
    // 목록이 행의 바탕과 글자색을 어디까지 맡을지다(기본 Styled — ListRowPainting, Docs/Design/
    // UiToolkit 53.16.3절). 다시 그리기만 요청한다.
    //
    // 사용 예(선택 바탕을 스스로 칠하는 행):
    //   view.SetRowPainting(ListRowPainting::TextColor);
    void SetRowPainting(ListRowPainting painting) noexcept;
    ListRowPainting GetRowPainting() const noexcept;
    // 행 모양이다(UE STableRow의 Style). 부르지 않으면 활성 앱 스타일의 "TableView.Row"를 따른다.
    //
    // 사용 예(메뉴 안 목록 — 메뉴가 바탕을 이미 칠했다):
    //   view.SetRowStyle(DefaultSimpleTableRowStyle());
    //
    // 사용 예(줄무늬가 있는 목록):
    //   view.SetRowStyle(DefaultAlternatingTableRowStyle());
    void SetRowStyle(const TableRowStyle& style) noexcept;
    const TableRowStyle& GetRowStyle() const noexcept;
    Span<const uint64> SelectedKeys() const noexcept;
    // 범위 선택(Shift)의 기준 항목 키다(UE SListView RangeSelectionStart). 같은 항목을 보이는 다른
    // 보기(목록 ↔ 타일 전환)로 기준을 옮길 때 쓴다. 기준이 없으면 빈 값이다.
    Optional<uint64> RangeAnchorKey() const noexcept;
    // 기준을 그 키의 항목으로 둔다. 지금 항목에 그 키가 없으면 NotFound이고 기준은 그대로다.
    Result<void> SetRangeAnchorKey(uint64 key) noexcept;
    bool IsSelected(uint64 key) const noexcept;
    bool IsItemVisible(uint64 key) const noexcept;
    Result<uint32> FindIndex(uint64 key) noexcept;
    // 지금 목록의 항목(접힌 가지 밖)이 모두 골라져 있는지다. 빈 목록이면 거짓이다.
    bool IsEveryItemSelected() const noexcept {
        return ItemCount() != 0 && SelectedKeys().Size() == ItemCount();
    }
    void SetOnItemClicked(Delegate<void(uint64)>&& callback) noexcept;
    // 행에서 두 번 누르면(올라온 왼쪽 누름의 clickCount 2 이상) 고른 뒤 부른다(UE STableViewBase
    // OnMouseButtonDoubleClick — Docs/Design/UiToolkit 26.11절, Outliner 폴더 펼치기·접기). 묶지
    // 않았고 OnItemClicked도 없으면 TreeView는 자식이 있는 행의 펼침을 뒤집는다.
    void SetOnItemDoubleClicked(Delegate<void(uint64)>&& callback) noexcept;
    // 행 끌기 처리기다(누른 항목 키와 문턱을 넘은 이동 — reply의 beginDrag로 끌기를 시작한다).
    using RowDragHandler = Delegate<PointerReply(uint64, const PointerEvent&)>;
    // 행 끌기를 켠다(UE STableRow::OnDragDetected — Docs/Design/RocksStrata 22.5절 ST8a5c 1):
    // 묶으면 마우스 왼쪽 행 누름이 끌기 감지를 원하고, 문턱을 넘으면 누른 항목 키로 handler를
    // 부른다. Multi 모드에서 여럿 고른 중 고른 항목을 수식 키 없이 누르면 선택 바꾸기를 놓을 때로
    // 미룬다 — 끌기가 시작되면(beginDrag) 고른 것을 그대로 둔다(UE bChangedSelectionOnMouseDown).
    // 빈 delegate면 끈다.
    //
    // 사용 예:
    //   list.SetOnRowDragDetected(ListView::RowDragHandler::CreateLambda(
    //       [this](uint64 key, const PointerEvent& event) noexcept { return BeginDrag(key, event);
    //       }));
    void SetOnRowDragDetected(RowDragHandler&& handler) noexcept;
    // 선택이 바뀌면 까닭과 함께 부른다(UE SListView OnSelectionChanged(item, ESelectInfo) —
    // Docs/Design/UiToolkit 26.10절). 바뀐 선택은 SelectedKeys로 읽는다. 까닭:
    // - Pointer: 행 누름(Shift 범위·Ctrl 토글 포함)과 빈자리를 눌러 풂.
    // - Navigation: 방향키·Home·End·PageUp·PageDown·NavigateToIndex가 옮기며 고름.
    // - Key: Ctrl+A 모두 고르기와 Space 고르기·토글(SetSelectOnSpace).
    // - Direct: 공개 선택 API(ClearSelection·SetItemSelection·SelectAll·SelectIndex·
    //   SetSelectionMode)와 다시 채움 정리(항목 목록에서 빠진 키를 선택에서 뺌).
    // 바깥 선택(문서 선택)을 따라가는 쪽은 Direct를 무시한다(UE SSceneOutliner — 접기·검색으로 숨은
    // 행이 문서 선택을 지우지 않는다). 빈 delegate면 끈다.
    //
    // 사용 예:
    //   view.SetOnSelectionChanged(Delegate<void(SelectionCause)>::CreateLambda(
    //       [this](SelectionCause cause) noexcept {
    //           if (cause != SelectionCause::Direct) {
    //               PushSelection(view.SelectedKeys());
    //           }
    //       }));
    void SetOnSelectionChanged(Delegate<void(SelectionCause)>&& callback) noexcept;
    void SetOnItemScrolledIntoView(Delegate<void(uint64)>&& callback) noexcept;
    void SetScrollIntoViewAlignment(ScrollIntoViewAlignment alignment) noexcept;
    void CancelScrollIntoView() noexcept;
    bool IsRefreshPending() const noexcept;
    // 가상화 진단 횟수다(ListViewStats — 예산 측정·시험).
    const ListViewStats& Stats() const noexcept;
    void ResetStats() noexcept;
    void ClearSelection() noexcept;
    Optional<uint64> SelectedKey() const noexcept;
    // 아직 표시되지 않은 행은 다음 배치에서 생성한다. 키보드 이동은 사용자의 포커스를 함께 옮긴다.
    Result<void> ScrollToEnd() noexcept;
    Result<void> ScrollIndexIntoView(uint32 index) noexcept;
    // 이번 한 번만 SetScrollIntoViewAlignment 대신 alignment로 맞춘다.
    // 사용 예: tiles.ScrollIndexIntoView(top, ScrollIntoViewAlignment::Start);
    Result<void> ScrollIndexIntoView(uint32 index, ScrollIntoViewAlignment alignment) noexcept;
    Result<void> NavigateToIndex(uint32 index, uint32 user) noexcept;
    bool SupportsKeyboardFocus() const noexcept override;
    // 행 바탕을 행보다 먼저 칠한다(Styled일 때).
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    // 오른쪽으로 끄는 동안 잡은 손을 그린다.
    Result<void> OnPaintOverlay(PaintList& list, int32 layer) const noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    PointerReply OnPreviewPointerDown(const PointerEvent& event) noexcept override;
    void OnChildHoverChanged(Element& child) noexcept override;
    void OnFocusReceived(uint32 user) noexcept override;
    void OnFocusLost(uint32 user) noexcept override;
    PointerReply OnTouchPan(const PointerEvent& move, Vec2 origin) noexcept override;
    void OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept override;
    void OnPointerReleaseInPath(const PointerEvent& event) noexcept override;
    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;
    NavigationBoundary OnNavigation(uint32 user, FocusDirection direction) noexcept override;
    // 항목을 다시 읽도록 표시한다. 배치 중(행 묶기·행 배치 콜백 안)에 부르면 그 배치가 끝난 뒤로
    // 미룬다 — 배치 도중 항목 목록이 바뀌지 않는다(Docs/Design/UiToolkit 26.10절).
    virtual void Refresh() noexcept;
    // 항목 목록이 바뀌었음을 알리되 붙은 행을 키로 유지한다(UE STableViewBase::RequestListRefresh —
    // Refresh는 UE RebuildList다). 다음 배치가 보일 범위의 항목마다 같은 키의 붙은 행을 찾아 그대로
    // 쓰고(찾기는 붙은 행 수만큼), 없는 항목만 새로 묶는다. 같은 키인데 TableItem(목록 번호·깊이·
    // 펼침 등)이 다르면 TableRowSource::UpdateRow를 부른다. 같은 키의 내용이 바뀌어 다시 묶어야
    // 하면 Refresh를 쓴다. 상태는 키로 이어 간다(UE는 항목 자체를 쥔다 — RangeSelectionStart·
    // SelectorItem): 요청 항목·키보드 자리·범위 기준은 그 키의 새 번호로 옮기고(빠진 키면 지운다),
    // 누르고 있는 행 기록은 남은 행의 것을 둔다. 고정 높이 목록은 보던 맨 위 남은 항목이 같은
    // 자리에 오게 스크롤 위치를 옮긴다(요청 항목이 없을 때 — 앞 항목이 빠져도 글이 밀리지 않는다).
    // 키로 다시 찾는 일은 LocateItem이다(기본 원본은 항목 수 비례 — 큰 원본은
    // TableRowSource::FindRootIndex를 재정의한다). 다음 배치 전에 온 입력도 붙은 행의 키로 번호를
    // 낸다.
    // 배치 중이면 배치 뒤로 미룬다(Refresh가 함께 걸리면 Refresh가 이긴다).
    //
    // 사용 예(로그 끝에 줄을 덧붙임):
    //   AppendLines();
    //   view.RefreshItems();
    //   (void)view.ScrollToEnd();
    virtual void RefreshItems() noexcept;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    PointerReply OnDragDetected(const PointerEvent& event) noexcept override;
    Result<void> TryAddChild(const SharedPtr<Element>& child) noexcept override;
    bool RemoveChild(Element& child) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    // 행을 생성하지 않고 현재 표시 중인 항목만 조회한다(row < RowCount()).
    TableItem ItemAtRow(usize row) const noexcept;
    // 지금 만들어 둔 행 수다(행은 자식 0..RowCount()−1 — 그 뒤 자식은 목록 막대다, 38장).
    usize RowCount() const noexcept;

protected:
    // 파생 보기의 항목 수 비례 다시 만들기를 센다(TreeView::RebuildHierarchy — ListViewStats).
    void NoteHierarchyRebuild() noexcept;
    // 막대 여백 테마 값을 받는다. 파생 뷰가 재정의하면 먼저 이것을 부른다.
    void ApplyStyles(const UiHostServices& host) noexcept override;
    // 키보드 선택 자리다(UE SelectorItem — Docs/Design/UiToolkit 26.10절): 초점이 있는 행, 아니면
    // 마지막 키·누름 자리, 아니면 선택한 항목. 없으면 비어 있다. 다시 채움(Refresh) 뒤에도 선택한
    // 항목으로 이어진다.
    Optional<uint32> KeyboardAnchor(uint32 user) noexcept;
    // index 행으로 user 초점만 옮긴다(선택은 그대로 — 트리 펼치기·접기가 다시 채운 뒤 같은 항목으로
    // 초점을 되돌린다, 26.10절). 범위 밖은 InvalidArgument다.
    Result<void> FocusIndex(uint32 index, uint32 user) noexcept;
    // child가 붙은 행이면 그 행 번호다(막대 등은 빈 값).
    Optional<usize> FindRow(const Element& child) const noexcept;
    // Arrange 안(행 묶기·배치 콜백 포함)이면 참이다. 파생 뷰는 이때 항목 목록을 바꾸지 않는다.
    bool IsArranging() const noexcept;
    // OnItemDoubleClicked와 OnItemClicked 콜백이 모두 없을 때 두 번 누른 행이다. 기본은 아무것도
    // 하지 않는다.
    virtual void OnItemDoubleClicked(const TableItem& item) noexcept;
    // 고른 것이 바뀌었다(행 표시를 맞추기 전에 부른다). 기본은 아무것도 하지 않는다.
    virtual void OnSelectionUpdated() noexcept;
    // 고르지 않은 key 행을 TableRowStyle::highlighted로 칠할지다. 그릴 때마다 묻는다. 기본은
    // 거짓이다.
    virtual bool IsItemHighlighted(uint64 key) const noexcept;
    virtual uint32 Columns(float width) const noexcept;
    virtual float ColumnWidth(float availableWidth, uint32 columns) const noexcept;
    virtual Result<void> PrepareItems() noexcept;
    virtual uint32 ItemCount() const noexcept;
    virtual TableItem ItemAt(uint32 index) const noexcept;
    // PrepareItems 뒤 항목 목록에서 key의 번호를 찾는다(없으면 빈 값). 기본은
    // TableRowSource::FindRootIndex다 — 평탄화한 목록을 쓰는 파생 보기(TreeView)가 재정의한다.
    virtual Optional<uint32> LocateItem(uint64 key) const noexcept;
    TableRowSource& source_;
    Allocator& allocator_;

private:
    // 붙은 행 row의 선택 여부를 적고 그에 맞는 글자색을 물려준다. 그릴 때는 적어 둔 값을 읽는다
    // (올림이 바뀔 때마다 고른 키 전체를 훑지 않게).
    void SyncRowSelection(usize row) noexcept;
    // 행 모양이 바뀌었다: 모든 행의 글자색을 맞추고 다시 그린다.
    void RowLookChanged() noexcept;
    // 붙은 행 row의 바탕이다(UE STableRow::GetBorder). focused는 목록에 초점이 있는지다.
    const StyleBrush& RowBrush(usize row, bool hovered, bool focused) const noexcept;
    // 키 하나로 선택·초점을 옮긴다(방향키·Home·End·PageUp·PageDown·Ctrl+A). 이 목록에 해당 없으면
    // 비어 있고(한 열의 Left·Right 등), 해당하면 옮겼는지다.
    Optional<bool> ApplyNavigationKey(uint32 user, input::Key pressed) noexcept;
    // Space 고르기·토글이다(26.10절). 처리했으면 참, 부모로 넘길 때는 거짓이다.
    bool ApplySpaceSelection(uint32 user, bool control) noexcept;
    // 올라온 왼쪽 누름이 놓인 행을 키보드 자리·누름 기록으로 두고 고른다(터치는 놓을 때). 행에
    // 놓였으면 참이다.
    bool PressRow(const PointerEvent& event) noexcept;
    // 오른쪽 끌기 스크롤의 사건 처리다. 이 목록이 먹을 사건이 아니면 handled가 거짓이다.
    PointerReply DragScroll(const PointerEvent& event) noexcept;
    void ResetGrab() noexcept;
    // 끄는 동안과 놓은 뒤 미끄러지는 동안 도는 프레임 타이머다.
    void StartGlideTimer() noexcept;
    void AdvanceGlide(double seconds) noexcept;
    void StopGlide() noexcept;
    // 빈자리 왼쪽 누름이면 고른 것을 풀고 참이다(SetClearsSelectionOnEmptyPress).
    bool ClearSelectionFromEmptyPress(const PointerEvent& event) noexcept;
    Result<void> RequestIndex(uint32 index, Optional<uint32> focusUser,
                              bool updateSelection = true) noexcept;
    Result<void> ReplaceSelection(uint64 key, SelectionCause cause) noexcept;
    // SetItemSelection의 몸체다(까닭을 받는다 — 공개 API는 Direct, 행 누름 토글은 Pointer).
    Result<void> ChangeItemSelection(uint64 key, bool selected, SelectionCause cause) noexcept;
    void SelectionChanged(SelectionCause cause) noexcept;
    void SelectFromPointer(uint32 index, uint64 key, uint32 user) noexcept;
    // 붙은 트리의 Application에 묻는 수식자다(없으면 눌리지 않은 것 — 26.3절).
    bool IsShiftDown(uint32 user) const noexcept;
    bool IsControlDown(uint32 user) const noexcept;
    Result<void> SelectRange(uint32 first, uint32 last, SelectionCause cause) noexcept;
    Result<void> AttachRow(uint32 index, bool prepend) noexcept;
    // 항목 index의 행을 자식 자리 position에 붙인다(first_는 바꾸지 않는다).
    Result<void> AttachRowAt(uint32 index, usize position) noexcept;
    // RefreshItems 뒤 첫 맞추기다: [start, end) 항목에 같은 키의 붙은 행을 다시 쓰고(순서가
    // 바뀌었으면 자식 자리를 옮긴다) 나머지는 반납·새로 붙인다.
    Result<void> KeepRows(uint32 start, uint32 end) noexcept;
    // 붙은 행 from을 자식 자리 to로 옮긴다(행 기록·KeepRows 번호도 같이 — 떼지 않는다).
    void MoveRow(usize from, usize to) noexcept;
    // 반납 행을 붙은 행 수만큼만 남긴다.
    void TrimSpareRows() noexcept;
    // 반납 행 앞 count개를 원본에 알리고 버린다(TableRowSource::DiscardRow).
    void DiscardSpareRows(usize count) noexcept;
    // key 항목을 고를 수 있는지다(원본 IsItemSelectable — 목록에 없는 키는 참).
    bool IsKeySelectable(uint64 key) noexcept;
    // index부터 step 간격으로 고를 수 있는 첫 항목이다(index 포함, 범위를 벗어나면 빈 값 —
    // UE OnIsItemSelectableOrNavigable이 거짓인 항목은 navigation이 건너뛴다).
    Optional<uint32> FindSelectableFrom(int64 index, int64 step) const noexcept;
    // [from, end)에서 key 항목을 찾는다(붙은 행 순서라 보통 바로 찾는다).
    Optional<uint32> FindKeyFrom(uint64 key, uint32 from, uint32 end) const noexcept;
    // 번호로 쥔 상태를 키와 함께 둔다(RefreshItems 뒤 ReanchorIndices가 키로 번호를 다시 찾는다).
    void SetRangeAnchor(uint32 index, uint64 key) noexcept;
    void SetNavigationIndex(uint32 index, uint64 key) noexcept;
    void ResetIndexState() noexcept;
    // RefreshItems가 걸렸으면 키로 쥔 상태의 번호를 새 항목 목록에서 다시 찾는다(빠진 키는 지운다).
    // 항목 준비가 실패하면 다음 기회로 미룬다.
    void ReanchorIndices() noexcept;
    // 고정 높이 배치에서 RefreshItems 전 맨 위에 보이던 남은 항목이 같은 자리에 오게 offset_을
    // 옮긴다(요청 항목이 있으면 하지 않는다).
    void KeepTopItemInPlace(uint32 columns) noexcept;
    // 붙은 행 row의 지금 항목 번호다. 다시 채움이 걸려 있으면(배치 전 — 붙은 행이 옛 항목 목록
    // 기준) 키로 찾고, 빠졌으면 빈 값이다.
    Optional<uint32> RowIndex(usize row) noexcept;
    Result<void> ArrangeRows(const Geometry& geometry) noexcept;
    // 막대 위치(전체를 1로 둔 비율)로 스크롤한다(막대 끌기).
    void ScrollToFraction(float fraction) noexcept;
    // 안쪽 막대를 만들고(마지막 자식으로 — 처음 배치 때) 스타일을 적용한다(두께를 읽기 전에 —
    // 배치 중에 붙인 자식은 그 프레임 Prepass를 지나지 않았다).
    Result<void> EnsureScrollBar(float scale) noexcept;
    // 막대 칸이 바뀌었으면 연결된 열 머리에 알린다.
    void SyncHeaderReserve() noexcept;
    // 보이는 안쪽 막대가 지점을 덮는가(막대 아래 행을 누르지 않게).
    bool IsOverInnerBar(Vec2 position) const noexcept;
    // 지금 위치·넘침으로 막대 상태를 맞춘다.
    void SyncScrollBar(const Geometry& geometry) noexcept;
    // [start, end) 항목의 행이 붙어 있게 한다(바깥 행 반납·모자란 행 붙임 — Refresh 뒤면 모두
    // 다시).
    Result<void> SyncRows(uint32 start, uint32 end) noexcept;
    // 배치 뒤 공통 마무리다(선택 다시 그리기, 요청 항목 알림·초점).
    Result<void> FinishArrangement() noexcept;
    // 요청 항목(top·bottom)이 보이게 offset_을 맞춘다(정렬 규칙 — ScrollIntoViewAlignment).
    void AlignRequested(double top, double bottom, float viewHeight) noexcept;
    // 행 안의 child가 보이도록 가장 적게 옮긴다.
    bool RevealInRow(const Element& child) noexcept;
    void AlignInView(double top, double bottom, float viewHeight) noexcept;
    // Measured 배치다(보이는 행을 재고 앞 행 기준으로 스크롤 위치를 지킨다).
    Result<void> ArrangeMeasured(const Geometry& geometry, uint32 count) noexcept;
    // Measured에서 키 key 항목의 높이(잰 값 또는 추정)다. 번호 대신 키로 찾아 배치 중 원본이 줄어도
    // 원본을 읽지 않는다.
    float MeasuredHeight(uint64 key, float estimate) const noexcept;
    // 위치 누적 트리 둘을 항목 count개로 다시 만든다(O(N) — 잰 높이 표에서 항목마다 찾는다).
    Result<void> RebuildTops(uint32 count) noexcept;
    // 항목 index의 잰 높이가 heightDelta만큼 바뀌었다(newlyMeasured면 처음 잰 것 — 잰 수도 늘린다).
    void UpdateTop(uint32 index, double heightDelta, bool newlyMeasured) noexcept;
    // 항목 index의 위 y다(앞 항목 높이 합 — 잰 높이 합 + 추정 × 안 잰 수, O(log N)).
    double TopOf(uint32 index, float estimate) const noexcept;
    // 이번 배치가 맨 아래에 붙는지다.
    bool IsPinnedToEnd() const noexcept;
    // 배치가 정한 자리로 IsFollowingEnd를 다시 정한다.
    void SettleFollowing() noexcept;
    // 휠과 끌기로 옮긴다. 가까우면 보던 행이 옮긴 만큼만 움직인다.
    Result<void> MoveScrollOffset(double offset) noexcept;
    // 앞 p개의 높이 합이 limit 이하(strict면 미만)인 가장 큰 p다(0..항목 수 — 트리 내림 O(log N)).
    uint32 CountWithinTop(double limit, float estimate, bool strict) const noexcept;
    // 붙은 행과 같은 종류의 반납 행을 찾는다(없으면 spare_.Size()).
    usize FindSpare(uint32 kind) const noexcept;
    void RecycleRow(usize row) noexcept;
    // 떼어 낸 행을 반납 보관에 넣는다(보관에 실패하면 원본에 버림을 알린다). key는 마지막으로 보인
    // 항목이다.
    void ReturnRow(SharedPtr<Element> row, uint32 kind, uint64 key) noexcept;
    SharedPtr<TableRowSource> retainedSource_;
    Array<TableItem> items_;
    // 붙은 행마다의 종류와 선택 여부다(items_와 같은 순서).
    struct RowRecord {
        uint32 kind = 0;
        bool selected = false;
    };
    // 반납 행의 마지막 항목 키와 종류다(spare_와 같은 순서).
    struct SpareRecord {
        uint64 key = 0;
        uint32 kind = 0;
    };
    Array<RowRecord> rows_;
    Array<SharedPtr<Element>> spare_;
    Array<SpareRecord> spareRecords_;
    ListRowHeightMode heightMode_ = ListRowHeightMode::Fixed;
    // Measured: 항목 키별 잰 높이와 그 합·수(추정 높이), 항목 위치 누적이다.
    HashMap<uint64, float> measured_;
    // measured_를 마지막으로 잰 행 폭이다.
    float measuredWidth_ = 0;
    float revealTop_ = 0;
    float revealBottom_ = 0;
    double measuredSum_ = 0;
    // Measured: 항목 번호 위 누적(Fenwick) 트리 둘이다(1부터 — 칸 i는 항목 i−lowbit(i)..i−1을
    // 덮는다). 잰 높이 합 M과 잰 항목 수 C로 항목 i의 위 y = M(i) + 추정 × (i − C(i))다(추정이
    // 바뀌어도 트리는 그대로 — 50.6절 UB3b).
    Array<double> heightTree_;
    Array<uint32> countTree_;
    uint32 treeCount_ = 0;
    // 트리를 다시 만들어야 한다(Refresh·RefreshItems·높이 모드·잰 높이 지움·행 높이).
    bool treeDirty_ = true;
    // Measured: 지난 배치에서 맨 위에 보이던 항목과 그 행 위에서 화면 위까지의 거리다. 높이가 바뀐
    // 다음 배치에서 이 항목이 같은 자리에 오게 한다(SetScrollOffset·스크롤 요청이 지운다).
    Optional<uint64> anchorKey_;
    // anchorKey_ 항목의 지난 번호다(그 번호의 키가 같으면 찾지 않는다).
    uint32 anchorIndex_ = 0;
    double anchorDelta_ = 0;
    Optional<float> estimatedHeight_;
    uint32 first_ = 0;
    // 지난 고정 높이 배치의 한 줄 항목 수다(KeepTopItemInPlace가 옛 줄을 낸다).
    uint32 arrangedColumns_ = 1;
    float rowHeight_ = 24;
    // 목록 스크롤 막대다(38장). 안쪽 막대는 늘 행 뒤 마지막 자식이다(행 번호와 섞이지 않는다).
    SharedPtr<ScrollBar> bar_;
    SharedPtr<ScrollBar> externalBar_;
    ScrollBarVisibility barVisibility_ = ScrollBarVisibility::Auto;
    ScrollBarPlacement barPlacement_ = ScrollBarPlacement::Reserve;
    // 막대 칸으로 비운 오른쪽 폭이다(행 배치 폭 = 목록 폭 − 이것).
    float reservedWidth_ = 0;
    // 정한 막대 두께다(없으면 막대 스타일 두께).
    Optional<float> barThickness_;
    Vec4 barPadding_ = UniformMetricPadding(DefaultMetricValue(ScrollBarPaddingMetric));
    bool barPaddingExplicit_ = false;
    WeakPtr<HeaderRow> header_;
    // 머리에 알린 마지막 칸이다.
    float headerReserve_ = 0;
    bool showBar_ = true;
    bool barVisible_ = false;
    double offset_ = 0;
    double maxOffset_ = 0;
    bool followsEnd_ = false;
    bool following_ = false;
    // 마지막으로 알린 following_이다.
    bool toldFollowing_ = false;
    // 다음 배치는 따라가지 않는다(HoldPlace).
    bool holdsPlace_ = false;
    // 지난 배치 뒤에 위로 올렸다.
    bool scrolledUp_ = false;
    Delegate<void(bool)> followingChanged_;
    bool refresh_ = true;
    // RefreshItems가 걸렸다(다음 SyncRows가 KeepRows로 맞춘다 — refresh_가 참이면 무시).
    bool refreshItems_ = false;
    ListViewStats stats_;
    bool arranging_ = false;
    bool clearsSelectionOnEmptyPress_ = true;
    // ReleaseAllRows 중이다(행 해제 처리기가 다시 부르면 막는다).
    bool releasingAll_ = false;
    bool refreshDeferred_ = false;
    bool refreshItemsDeferred_ = false;
    // KeepRows가 남긴 행의 새 항목 번호다(붙은 행 순서 — 칸은 다시 쓴다).
    Array<uint32> keptIndices_;
    // KeepRows가 보일 범위의 항목 키 → 번호를 담는다(칸은 다시 쓴다).
    HashMap<uint64, uint32> keepIndexOfKey_;
    bool pointerScrolling_ = true;
    bool rightDragScrolling_ = true;
    // 오른쪽 단추로 잡은 포인터다(grab_이 눌린 동안만 뜻이 있다).
    bool grabbing_ = false;
    uint32 grabUser_ = 0;
    uint32 grabPointer_ = 0;
    // 지난 프레임 뒤에 끌어 옮긴 거리다.
    float dragMoved_ = 0;
    GrabScroll grab_;
    InertialScroll glide_;
    SharedPtr<UiTimer> glideTimer_;
    bool selectOnNavigation_ = true;
    bool wrapHorizontalNavigation_ = false;
    bool selectOnSpace_ = false;
    ListRowPainting rowPainting_ = ListRowPainting::Styled;
    TableRowStyle rowStyle_ = DefaultTableRowStyle();
    bool rowStyleExplicit_ = false;
    float wheelMultiplier_ = 1;
    Optional<float> wheelStep_;
    Array<uint64> selected_;
    // 선택이 바뀔 때마다 는다(접근성 — AccessibleState::selectionVersion).
    uint32 selectionVersion_ = 0;
    ListSelectionMode selectionMode_ = ListSelectionMode::Single;
    ScrollIntoViewAlignment scrollAlignment_ = ScrollIntoViewAlignment::Nearest;
    Optional<uint32> rangeAnchor_;
    Optional<uint64> rangeAnchorKey_;
    struct PressedRow {
        uint32 user;
        uint32 pointer;
        PointerSource source;
        uint64 key;
    };
    Array<PressedRow> presses_;
    // 끌기 감지 중인 행 누름이다(deferred면 놓을 때 고른다).
    struct DragPress {
        uint32 user;
        uint32 pointer;
        uint64 key;
        bool deferred;
    };
    Optional<DragPress> dragPress_;
    RowDragHandler rowDrag_;
    uint32 panUser_ = 0;
    uint32 panPointer_ = 0;
    float panStart_ = 0;
    double panOffset_ = 0;
    bool panning_ = false;
    Delegate<void(uint64)> itemClicked_;
    Delegate<void(uint64)> itemDoubleClicked_;
    Delegate<void(SelectionCause)> selectionChanged_;
    Delegate<void(uint64)> itemScrolled_;
    Optional<uint32> requestedIndex_;
    Optional<uint64> requestedKey_;
    // requestedIndex_만의 맞춤이다(비면 scrollAlignment_).
    Optional<ScrollIntoViewAlignment> requestedAlignment_;
    Optional<uint32> focusUser_;
    Optional<uint32> navigationIndex_;
    Optional<uint64> navigationKey_;
    // RefreshItems 뒤 위 키들의 번호를 아직 다시 찾지 않았다.
    bool reanchor_ = false;
};

} // namespace rocks::ui
