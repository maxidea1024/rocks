#pragma once

#include <UiFramework/Lists/ListView.h>
#include <UiWidget/Core/Widget.h>
#include <UiWidget/Lists/WidgetScrollIntoViewAlignment.h>
#include <UiWidget/Lists/WidgetSelectionMode.h>
#include <UiWidget/Scrolling/WidgetScrollBarPlacement.h>
#include <UiWidget/Scrolling/WidgetScrollBarVisibility.h>

namespace rocks::ui {

// 목록·타일·트리의 공통 모델과 가상화된 행을 제어한다. 인덱스는 현재 펼쳐진 항목의
// 논리 순서이며, 선택은 행이 회수되거나 화면 밖으로 나간 뒤에도 모델의 키로 유지한다.
ROCKS_CLASS(Abstract)
class ROCKS_UIWIDGET_API ListViewBaseWidget : public Widget {
    ROCKS_GENERATED_BODY()
public:
    // 이벤트 필드가 allocator를 받는다(EventReflection ED14).
    explicit ListViewBaseWidget(Allocator& allocator) noexcept;
    // 화면 트리에서 분리하고 ReleaseElements를 호출한 뒤 소스를 교체할 수 있다. 초점·수식자는
    // 목록이 붙은 트리의 Application에 묻는다(Docs/Design/UiToolkit 26.3절).
    Result<void> SetSource(const SharedRef<TableRowSource>& source) noexcept;
    // 항목을 모두 다시 묶는다(UE RebuildList — 붙지 않았으면 아무것도 하지 않는다).
    void Refresh() noexcept;
    // 항목 목록이 바뀌었다(UE RequestRefresh — 남는 항목의 행은 다시 묶지 않고, 순서가 바뀌면
    // 자리만 옮긴다. 붙지 않았으면 아무것도 하지 않는다).
    void RefreshItems() noexcept;
    Result<void> SetScrollOffset(double offset) noexcept;
    double ScrollOffset() const noexcept;
    // 마지막 배치에서 아래로 더 넘길 수 있는 거리다(ListView::ScrollDistanceRemaining). 떼어 낸
    // 목록은 0이다.
    double ScrollDistanceRemaining() const noexcept;
    Result<void> ScrollToStart() noexcept;
    Result<void> ScrollToEnd() noexcept;
    // 해당 행이 아직 만들어지지 않았으면 다음 배치에서 필요한 만큼만 스크롤한다.
    Result<void> ScrollIndexIntoView(uint32 index) noexcept;
    Result<void> NavigateToIndex(uint32 index, uint32 user = 0) noexcept;
    Result<void> SelectIndex(uint32 index) noexcept;
    // Multi는 Ctrl로 항목을 전환하고 Shift로 마지막 선택 지점부터 범위를 선택한다.
    void SetSelectionMode(ListSelectionMode mode) noexcept;
    Result<void> SetItemSelection(uint64 key, bool selected) noexcept;
    Span<const uint64> SelectedKeys() const noexcept;
    bool IsItemVisible(uint64 key) const noexcept;
    bool IsRefreshPending() const noexcept;
    Result<void> ScrollItemIntoView(uint64 key) noexcept;
    Result<void> NavigateToItem(uint64 key, uint32 user = 0) noexcept;
    void CancelScrollIntoView() noexcept;
    void SetScrollIntoViewAlignment(ScrollIntoViewAlignment alignment) noexcept;
    // 사건은 리플렉션 이벤트다(Docs/Design/UiToolkit 21.5a절): C++는 TryAddLambda·TryAdd(native
    // 구독), 에셋·Sparks는 TryBind(리플렉션 함수)로 받는다. 구독은 여럿일 수 있다.
    Event<uint64>& OnItemClicked() noexcept;
    Event<>& OnSelectionChanged() noexcept;
    Event<uint64>& OnItemScrolledIntoView() noexcept;
    void ReleaseElements() noexcept override;
    void ClearSelection() noexcept;
    Optional<uint64> SelectedKey() const noexcept;
    void SetPointerScrolling(bool enabled) noexcept;
    void SetSelectOnNavigation(bool enabled) noexcept;
    Result<void> SetWheelMultiplier(float multiplier) noexcept;
    // 목록 스크롤 막대다(Docs/Design/UiToolkit 38장 — UE UListViewBase::SetScrollbarVisibility·
    // UListView ScrollBarPadding). 기본은 켬·Auto·Reserve·사방 여백 2(ListView와 같다).
    // SetScrollBarVisibility는 Auto·Always만 받는다(흐려짐 정책은 ScrollBox 전용 — 나머지는
    // InvalidArgument). 여백 성분은 왼쪽·위·오른쪽·아래이고 음수·유한하지 않으면 InvalidArgument다.
    void SetShowScrollbar(bool show) noexcept;
    bool IsScrollbarShown() const noexcept;
    Result<void> SetScrollBarVisibility(ScrollBarVisibility visibility) noexcept;
    ScrollBarVisibility GetScrollBarVisibility() const noexcept;
    void SetScrollBarPlacement(ScrollBarPlacement placement) noexcept;
    ScrollBarPlacement GetScrollBarPlacement() const noexcept;
    Result<void> SetScrollbarPadding(Vec4 padding) noexcept;
    Vec4 GetScrollbarPadding() const noexcept;

protected:
    Result<SharedPtr<Element>> BuildElement(ObjectRegistry& objects) noexcept override;
    // 원본을 놓는다(붙기 전에만 — 붙은 뒤에는 Busy). 엔트리 클래스를 바꿀 때 하위 클래스가 부른다.
    Result<void> ResetSource() noexcept;
    // 지금 원본이다(없으면 nullptr).
    const TableRowSource* Source() const noexcept;
    void ApplyProperties(Element& element, PropertyApplyReport& report) noexcept override;
    virtual Result<SharedPtr<Element>>
    CreateView(Allocator& allocator, const SharedRef<TableRowSource>& source) noexcept = 0;

private:
    ROCKS_PROPERTY(ReadOnly, Name = "pointerScrolling", Edit, Category = "Scrolling",
                   DisplayName = "Is Pointer Scrolling Enabled")
    bool pointerScrolling_ = true;
    ROCKS_PROPERTY(ReadOnly, Name = "selectOnNavigation", Edit, Category = "List View",
                   DisplayName = "Select Item On Navigation")
    bool selectOnNavigation_ = true;
    ROCKS_PROPERTY(ReadOnly, Name = "wheelMultiplier", Edit, Category = "Scrolling",
                   DisplayName = "Wheel Scroll Multiplier", Min = 0)
    float wheelMultiplier_ = 1;
    ROCKS_PROPERTY(ReadOnly, Name = "selectionMode", Edit, Category = "List View")
    WidgetSelectionMode selectionMode_ = WidgetSelectionMode::Single;
    ROCKS_PROPERTY(ReadOnly, Name = "scrollAlignment", Edit, Category = "Scrolling",
                   DisplayName = "Scroll Into View Alignment")
    WidgetScrollIntoViewAlignment scrollAlignment_ = WidgetScrollIntoViewAlignment::Nearest;
    ROCKS_PROPERTY(ReadOnly, Name = "showScrollbar", Edit, Category = "Scrolling",
                   DisplayName = "Show Scroll Bar")
    bool showScrollbar_ = true;
    // 목록은 Auto·Always만 받는다(Inspector 콤보도 둘만 — EditorMetadata 2.11절, setter가 나머지를
    // 거부한다).
    ROCKS_PROPERTY(ReadOnly, Name = "scrollbarVisibility", Edit, Category = "Scrolling",
                   DisplayName = "Scroll Bar Visibility", EnableIf = "showScrollbar",
                   AllowedValues = "Auto,Always")
    WidgetScrollBarVisibility scrollbarVisibility_ = WidgetScrollBarVisibility::Auto;
    ROCKS_PROPERTY(ReadOnly, Name = "scrollbarPlacement", Edit, Category = "Scrolling",
                   DisplayName = "Scroll Bar Placement", EnableIf = "showScrollbar")
    WidgetScrollBarPlacement scrollbarPlacement_ = WidgetScrollBarPlacement::Reserve;
    ROCKS_PROPERTY(ReadOnly, Name = "scrollbarPadding", Edit, Category = "Scrolling",
                   DisplayName = "Scroll Bar Padding", Min = 0, EnableIf = "showScrollbar")
    Vec4 scrollbarPadding_ = UniformMetricPadding(DefaultMetricValue(ScrollBarPaddingMetric));
    ROCKS_PROPERTY(Transient, ScriptAssignable, Name = "itemClicked", Params = "key")
    Event<uint64> itemClicked_;
    ROCKS_PROPERTY(Transient, ScriptAssignable, Name = "selectionChanged")
    Event<> selectionChanged_;
    ROCKS_PROPERTY(Transient, ScriptAssignable, Name = "itemScrolledIntoView", Params = "key")
    Event<uint64> itemScrolled_;
    ROCKS_NATIVE() SharedPtr<TableRowSource> source_;
};

} // namespace rocks::ui
