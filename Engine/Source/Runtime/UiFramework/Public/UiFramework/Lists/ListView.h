#pragma once
#include <UiFramework/Scrolling/ScrollAlignment.h>

#include <Core/Containers/HashMap.h>
#include <Core/Optional.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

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
    // Measured의 아직 재지 않은 행에 쓰는 추정 높이다(잰 행 평균, 없으면 SetRowHeight).
    float EstimatedRowHeight() const noexcept;
    // 잰 높이를 잊는다(행 내용이 높이를 바꿀 만큼 바뀌었을 때 — 다음 배치에서 다시 잰다).
    void InvalidateRowHeights() noexcept;
    Result<void> SetScrollOffset(double offset) noexcept;
    double ScrollOffset() const noexcept;
    double MaxScrollOffset() const noexcept;
    void SetPointerScrolling(bool enabled) noexcept;
    void SetSelectOnNavigation(bool enabled) noexcept;
    Result<void> SetWheelMultiplier(float multiplier) noexcept;
    Result<void> SelectIndex(uint32 index) noexcept;
    Result<void> SetItemSelection(uint64 key, bool selected) noexcept;
    // 모든 항목을 고른다(Multi 모드만 — Ctrl+A와 같다, 선택 바뀜 알림은 한 번). 다른 모드면
    // InvalidArgument, 할당 실패는 그 오류다. 항목이 없으면 아무것도 하지 않는다.
    Result<void> SelectAll() noexcept;
    void SetSelectionMode(ListSelectionMode mode) noexcept;
    // 목록이 선택된 행 아래 기본 선택 바탕을 그릴지다(기본 참). 행이 선택 바탕을 직접 그리면
    // 끈다(Content Browser 타일처럼 선택과 드롭 대상 표시를 함께 그리는 행). 다시 그리기만
    // 요청한다.
    //
    // 사용 예:
    //   view.SetSelectionOverlayEnabled(false);   // 행 요소가 선택 바탕을 그린다
    void SetSelectionOverlayEnabled(bool enabled) noexcept;
    Span<const uint64> SelectedKeys() const noexcept;
    // 범위 선택(Shift)의 기준 항목 키다(UE SListView RangeSelectionStart). 같은 항목을 보이는 다른
    // 보기(목록 ↔ 타일 전환)로 기준을 옮길 때 쓴다. 기준이 없으면 빈 값이다.
    Optional<uint64> RangeAnchorKey() const noexcept;
    // 기준을 그 키의 항목으로 둔다. 지금 항목에 그 키가 없으면 NotFound이고 기준은 그대로다.
    Result<void> SetRangeAnchorKey(uint64 key) noexcept;
    bool IsSelected(uint64 key) const noexcept;
    bool IsItemVisible(uint64 key) const noexcept;
    Result<uint32> FindIndex(uint64 key) noexcept;
    void SetOnItemClicked(Delegate<void(uint64)>&& callback) noexcept;
    // 행에서 두 번 누르면(올라온 왼쪽 누름의 clickCount 2 이상) 고른 뒤 부른다(UE STableViewBase
    // OnMouseButtonDoubleClick — Docs/Design/UiToolkit 26.11절, Outliner 폴더 펼치기·접기).
    void SetOnItemDoubleClicked(Delegate<void(uint64)>&& callback) noexcept;
    void SetOnSelectionChanged(Delegate<void()>&& callback) noexcept;
    void SetOnItemScrolledIntoView(Delegate<void(uint64)>&& callback) noexcept;
    void SetScrollIntoViewAlignment(ScrollIntoViewAlignment alignment) noexcept;
    void CancelScrollIntoView() noexcept;
    bool IsRefreshPending() const noexcept;
    void ClearSelection() noexcept;
    Optional<uint64> SelectedKey() const noexcept;
    // 아직 표시되지 않은 행은 다음 배치에서 생성한다. 키보드 이동은 사용자의 포커스를 함께 옮긴다.
    Result<void> ScrollToEnd() noexcept;
    Result<void> ScrollIndexIntoView(uint32 index) noexcept;
    Result<void> NavigateToIndex(uint32 index, uint32 user) noexcept;
    bool SupportsKeyboardFocus() const noexcept override;
    Result<void> OnPaintOverlay(PaintList& list, int32 layer) const noexcept override;
    PointerReply OnTouchPan(const PointerEvent& move, Vec2 origin) noexcept override;
    void OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept override;
    void OnPointerReleaseInPath(const PointerEvent& event) noexcept override;
    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;
    NavigationBoundary OnNavigation(uint32 user, FocusDirection direction) noexcept override;
    // 항목을 다시 읽도록 표시한다. 배치 중(행 묶기·행 배치 콜백 안)에 부르면 그 배치가 끝난 뒤로
    // 미룬다 — 배치 도중 항목 목록이 바뀌지 않는다(Docs/Design/UiToolkit 26.10절).
    virtual void Refresh() noexcept;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    Result<void> TryAddChild(const SharedPtr<Element>& child) noexcept override;
    bool RemoveChild(Element& child) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    // 행을 생성하지 않고 현재 표시 중인 항목만 조회한다.
    TableItem ItemAtRow(usize row) const noexcept;

protected:
    // 키보드 선택 자리다(UE SelectorItem — Docs/Design/UiToolkit 26.10절): 초점이 있는 행, 아니면
    // 마지막 키·누름 자리, 아니면 선택한 항목. 없으면 비어 있다. 다시 채움(Refresh) 뒤에도 선택한
    // 항목으로 이어진다.
    Optional<uint32> KeyboardAnchor(uint32 user) noexcept;
    // index 행으로 user 초점만 옮긴다(선택은 그대로 — 트리 펼치기·접기가 다시 채운 뒤 같은 항목으로
    // 초점을 되돌린다, 26.10절). 범위 밖은 InvalidArgument다.
    Result<void> FocusIndex(uint32 index, uint32 user) noexcept;
    // Arrange 안(행 묶기·배치 콜백 포함)이면 참이다. 파생 뷰는 이때 항목 목록을 바꾸지 않는다.
    bool IsArranging() const noexcept;
    virtual uint32 Columns(float width) const noexcept;
    virtual float ColumnWidth(float availableWidth, uint32 columns) const noexcept;
    virtual Result<void> PrepareItems() noexcept;
    virtual uint32 ItemCount() const noexcept;
    virtual TableItem ItemAt(uint32 index) const noexcept;
    TableRowSource& source_;
    Allocator& allocator_;

private:
    // 키 하나로 선택·초점을 옮긴다(Up·Down·Left·Right·Home·End·Ctrl+A). 이 목록에 해당 없으면 비어
    // 있고(한 열의 Left·Right 등), 해당하면 옮겼는지다.
    Optional<bool> ApplyNavigationKey(uint32 user, input::Key pressed) noexcept;
    // 올라온 왼쪽 누름이 놓인 행을 키보드 자리·누름 기록으로 두고 고른다(터치는 놓을 때). 행에
    // 놓였으면 참이다.
    bool PressRow(const PointerEvent& event) noexcept;
    Result<void> RequestIndex(uint32 index, Optional<uint32> focusUser,
                              bool updateSelection = true) noexcept;
    Result<void> ReplaceSelection(uint64 key) noexcept;
    void SelectionChanged() noexcept;
    void SelectFromPointer(uint32 index, uint64 key, uint32 user) noexcept;
    // 붙은 트리의 Application에 묻는 수식자다(없으면 눌리지 않은 것 — 26.3절).
    bool IsShiftDown(uint32 user) const noexcept;
    bool IsControlDown(uint32 user) const noexcept;
    Result<void> SelectRange(uint32 first, uint32 last) noexcept;
    Result<void> AttachRow(uint32 index, bool prepend) noexcept;
    Result<void> ArrangeRows(const Geometry& geometry) noexcept;
    // [start, end) 항목의 행이 붙어 있게 한다(바깥 행 반납·모자란 행 붙임 — Refresh 뒤면 모두
    // 다시).
    Result<void> SyncRows(uint32 start, uint32 end) noexcept;
    // 배치 뒤 공통 마무리다(선택 다시 그리기, 요청 항목 알림·초점).
    Result<void> FinishArrangement() noexcept;
    // 요청 항목(top·bottom)이 보이게 offset_을 맞춘다(정렬 규칙 — ScrollIntoViewAlignment).
    void AlignRequested(double top, double bottom, float viewHeight) noexcept;
    // Measured 배치다(보이는 행을 재고 앞 행 기준으로 스크롤 위치를 지킨다).
    Result<void> ArrangeMeasured(const Geometry& geometry, uint32 count) noexcept;
    // Measured에서 항목 index의 높이(잰 값 또는 추정)다.
    float MeasuredHeight(uint32 index, float estimate) const noexcept;
    // tops_를 다시 계산한다(tops_[i]는 항목 i의 위 y, 마지막은 전체 높이).
    Result<void> RebuildTops(uint32 count) noexcept;
    // 붙은 행과 같은 종류의 반납 행을 찾는다(없으면 spare_.Size()).
    usize FindSpare(uint32 kind) const noexcept;
    void RecycleRow(usize row) noexcept;
    SharedPtr<TableRowSource> retainedSource_;
    Array<TableItem> items_;
    // 붙은 행마다의 종류(items_와 같은 순서)와 반납 행·그 종류다.
    Array<uint32> rowKinds_;
    Array<SharedPtr<Element>> spare_;
    Array<uint32> spareKinds_;
    ListRowHeightMode heightMode_ = ListRowHeightMode::Fixed;
    // Measured: 항목 키별 잰 높이와 그 합·수(추정 높이), 항목 위치 누적이다.
    HashMap<uint64, float> measured_;
    double measuredSum_ = 0;
    Array<double> tops_;
    // Measured: 지난 배치에서 맨 위에 보이던 항목과 그 행 위에서 화면 위까지의 거리다. 높이가 바뀐
    // 다음 배치에서 이 항목이 같은 자리에 오게 한다(SetScrollOffset·스크롤 요청이 지운다).
    Optional<uint64> anchorKey_;
    double anchorDelta_ = 0;
    uint32 first_ = 0;
    float rowHeight_ = 24;
    double offset_ = 0;
    double maxOffset_ = 0;
    bool refresh_ = true;
    bool arranging_ = false;
    bool refreshDeferred_ = false;
    bool pointerScrolling_ = true;
    bool selectOnNavigation_ = true;
    bool selectionOverlayEnabled_ = true;
    float wheelMultiplier_ = 1;
    Array<uint64> selected_;
    ListSelectionMode selectionMode_ = ListSelectionMode::Single;
    ScrollIntoViewAlignment scrollAlignment_ = ScrollIntoViewAlignment::Nearest;
    Optional<uint32> rangeAnchor_;
    struct PressedRow {
        uint32 user;
        uint32 pointer;
        PointerSource source;
        uint64 key;
    };
    Array<PressedRow> presses_;
    uint32 panUser_ = 0;
    uint32 panPointer_ = 0;
    float panStart_ = 0;
    double panOffset_ = 0;
    bool panning_ = false;
    Delegate<void(uint64)> itemClicked_;
    Delegate<void(uint64)> itemDoubleClicked_;
    Delegate<void()> selectionChanged_;
    Delegate<void(uint64)> itemScrolled_;
    Optional<uint32> requestedIndex_;
    Optional<uint32> focusUser_;
    Optional<uint32> navigationIndex_;
};

} // namespace rocks::ui
