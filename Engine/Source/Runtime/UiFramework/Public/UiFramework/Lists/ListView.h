#pragma once
#include <UiFramework/Scrolling/ScrollAlignment.h>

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

// 고정 높이 행을 사용한다. 소스는 뷰보다 오래 살아야 한다. 초점·수식자(Shift·Ctrl)는 쓸 때마다
// 붙은 트리의 Application으로 묻는다(Docs/Design/UiToolkit 26.3절 — 다른 창으로 옮겨도 그 창의
// Application을 본다).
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
    Result<void> SetScrollOffset(double offset) noexcept;
    double ScrollOffset() const noexcept;
    double MaxScrollOffset() const noexcept;
    void SetPointerScrolling(bool enabled) noexcept;
    void SetSelectOnNavigation(bool enabled) noexcept;
    Result<void> SetWheelMultiplier(float multiplier) noexcept;
    Result<void> SelectIndex(uint32 index) noexcept;
    Result<void> SetItemSelection(uint64 key, bool selected) noexcept;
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
    void RecycleRow(usize row) noexcept;
    SharedPtr<TableRowSource> retainedSource_;
    Array<TableItem> items_;
    Array<SharedPtr<Element>> spare_;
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
