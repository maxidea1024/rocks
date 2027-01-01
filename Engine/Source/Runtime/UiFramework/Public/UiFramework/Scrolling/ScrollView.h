#pragma once

#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Scrolling/ScrollAlignment.h>
#include <UiFramework/Scrolling/ScrollBarPlacement.h>
#include <UiFramework/Scrolling/ScrollBarVisibility.h>
#include <UiFramework/Scrolling/ScrollThumbOpacity.h>

namespace rocks::ui {

class UiTimer;

// 아직 상호작용이 없을 때의 마지막 상호작용 시각이다(흐려짐 지연·시간을 한참 지난 아주 오래전 —
// UE LastInteractionTime 0).
inline constexpr double ScrollBarNeverInteracted = -1.0e9;

enum class ConsumeMouseWheel : uint8 {
    WhenScrolling,
    Always,
    Never
};

// 내용 하나를 주어진 방향으로 스크롤한다. 현재 clip은 창 축에 평행해야 한다.
class ROCKS_UIFRAMEWORK_API ScrollView : public Element {
    ROCKS_UI_ELEMENT(ScrollView, Element)

public:
    struct Args {
        ElementChild content{};
        StackDirection direction = StackDirection::Vertical;
        ElementArgs common{.clipToBounds = true};
    };

    // 세로 목록은 content만 지정하면 된다. 가로로 넘길 때는 direction을 바꾼다.
    Result<void> Construct(const Args& args) noexcept;
    explicit ScrollView(Allocator& allocator,
                        StackDirection direction = StackDirection::Vertical) noexcept;

    Result<void> TryAddChild(const SharedPtr<Element>& child) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    // 세로면 내용을 그 폭(막대 칸을 뺀)에서 잰다. 줄바꿈 글이 든 내용의 높이를 배치 전에 안다.
    Vec2 MeasureForWidth(float width) noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    PointerReply OnTouchPan(const PointerEvent& move, Vec2 origin) noexcept override;
    PointerReply OnPreviewPointerDown(const PointerEvent& event) noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(PointerSource source, uint32 userId,
                              uint32 pointerId) noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    Result<void> OnPaintOverlay(PaintList& list, int32 layer) const noexcept override;

    Result<void> SetScrollOffset(float offset) noexcept;
    float GetScrollOffset() const noexcept;
    void SetDirection(StackDirection direction) noexcept;
    void SetWheelPolicy(ConsumeMouseWheel policy) noexcept;
    Result<void> SetWheelMultiplier(float value) noexcept;
    Result<void> SetScrollbarThickness(float logicalPixels) noexcept;
    // 막대를 아예 끈다(UE ScrollBarVisibility Collapsed). 언제 보일지는 SetScrollBarVisibility다.
    void SetShowScrollbar(bool visible) noexcept;
    // 막대 표시 정책이다(Docs/Design/UiToolkit 23.6절 — 기본 Auto). Always는 트랙도 그린다.
    void SetScrollBarVisibility(ScrollBarVisibility visibility) noexcept;
    ScrollBarVisibility GetScrollBarVisibility() const noexcept;
    // 막대 칸을 둘지(Reserve — 내용이 줄어든다) 내용 위에 겹칠지(Overlay)다. 정하지 않으면
    // OnHover는 Overlay, 나머지는 Reserve다.
    void SetScrollBarPlacement(ScrollBarPlacement placement) noexcept;
    // 정한 배치를 지워 정책 기본으로 돌린다.
    void ResetScrollBarPlacement() noexcept;
    ScrollBarPlacement GetScrollBarPlacement() const noexcept;
    // 지금 손잡이 불투명도(0–1)다(프레임 시각 기준 — 시험·진단). 손잡이를 그리지 않으면 0이다.
    float GetThumbOpacity() const noexcept;
    // 막대 둘레 여백(왼·위·오른·아래)이다. 비우면 테마 키 "ScrollBar.Padding"(사방 — UE
    // ScrollBarPadding 기본 2)을 따른다. 음수·유한하지 않은 값은 InvalidArgument다.
    Result<void> SetScrollbarPadding(Optional<Vec4> padding) noexcept;
    void SetAlwaysShowTrack(bool show) noexcept;
    void SetScrollPadding(bool before, bool after) noexcept;
    void SetTouchScrolling(bool enabled) noexcept;
    void SetRightDragScrolling(bool enabled) noexcept;
    void SetOnUserScrolled(Delegate<void(float)>&& callback) noexcept;
    bool IsScrolling() const noexcept;
    float GetViewFraction() const noexcept;
    float GetViewOffsetFraction() const noexcept;
    // 자식 배치 좌표를 스크롤 영역으로 변환한 뒤 요청한 위치가 보이도록 이동한다.
    Result<void> ScrollIntoView(const Element& child, ScrollIntoViewAlignment alignment,
                                float padding = 0) noexcept;
    // 다음 배치에서 child를 보이게 한다(UE STableView::RequestScrollIntoView —
    // Docs/Design/UiToolkit 23.2절). 자식을 배치한 뒤 같은 배치 안에서 맞추므로 아직 배치되지 않은
    // 내용(처음 펼치는 목록)도 한 프레임 늦지 않는다. 마지막 요청만 남고, child가 그 사이
    // 사라지거나 이 영역 밖이면 버린다.
    void RequestScrollIntoView(const SharedPtr<Element>& child, ScrollIntoViewAlignment alignment,
                               float padding = 0) noexcept;
    void ScrollToEnd() noexcept;
    // 다음 배치에서 child가 보이게 한다(키보드·게임패드로 옮긴 초점과 판독기의 ScrollIntoView
    // 부탁 — 가장 적게 옮긴다).
    bool RevealDescendant(const SharedPtr<Element>& child) noexcept override;
    // 내용이 넘치고 direction이 스크롤 축이면 참이다. 지금 위치는 보지 않는다(끝까지 스크롤한 뒤
    // 가려진 초점에서 출발할 수도 있다).
    bool ScrollsAlong(FocusDirection direction) const noexcept override;
    float GetMaxScrollOffset() const noexcept;

private:
    // 활성 앱 스타일의 "Scrollbar"이다(그리기가 측정 때 받은 값을 쓰게 — 20.11절).
    void ApplyStyles(const UiHostServices& host) noexcept override;
    bool GetTrack(Vec2& position, Vec2& size) const noexcept;
    bool GetThumb(Vec2& position, Vec2& size) const noexcept;
    bool ToLocal(Vec2 position, Vec2& local) const noexcept;
    // Reserve이고 막대가 보이는 자리면 내용에서 뺄 칸(교차 축 길이)이다. 아니면 0이다.
    float ReservedBarExtent(bool overflowing) const noexcept;
    // 지금 프레임 시각(트리에 붙기 전에는 0)이다.
    double Now() const noexcept;
    ScrollThumbState ThumbState() const noexcept;
    // 막대 상호작용(위치 변화·막대 들어옴·나감·영역 나감)을 적고, 흐려짐 정책이면 흐려지는 동안
    // 다시 그릴 프레임 타이머를 건다(23.6절).
    void NoteBarInteraction() noexcept;
    void UpdateFadeTimer() noexcept;

    ScrollBarStyle barStyle_ = DefaultScrollBarStyle();
    StackDirection direction_;
    float offset_ = 0;
    float maxOffset_ = 0;
    bool arranged_ = false;
    // 다음 배치에서 보이게 할 자식이다(RequestScrollIntoView).
    WeakPtr<Element> reveal_;
    ScrollIntoViewAlignment revealAlignment_ = ScrollIntoViewAlignment::Nearest;
    float revealPadding_ = 0;
    bool endRequested_ = false;
    ConsumeMouseWheel wheelPolicy_ = ConsumeMouseWheel::WhenScrolling;
    float wheelMultiplier_ = 1;
    // 막대 두께다(UE "Scrollbar" 두께 8 — DefaultScrollBarStyle).
    float thickness_ = DefaultScrollBarStyle().thickness;
    bool showBar_ = true;
    // 막대 둘레 여백이다(UE SScrollBox ScrollBarPadding 기본 2, SScrollBox.h 164행). 명시 값이
    // 없으면 테마 키 값이다.
    Vec4 barPadding_ = UniformMetricPadding(DefaultMetricValue(ScrollBarPaddingMetric));
    bool barPaddingExplicit_ = false;
    bool alwaysShowTrack_ = false;
    bool padBefore_ = false;
    bool padAfter_ = false;
    // 표시 정책·배치(정하지 않았으면 비어 있다 — 정책에서 나온다)다(23.6절).
    ScrollBarVisibility visibility_ = ScrollBarVisibility::Auto;
    Optional<ScrollBarPlacement> placement_{};
    // 마지막 막대 상호작용 시각이다(처음에는 아주 오래전).
    double lastInteraction_ = ScrollBarNeverInteracted;
    // 마지막 배치에서 넘쳤는지(원하는 크기의 Reserve 칸)와 그때의 위치(바뀌면 상호작용)다.
    bool overflowing_ = false;
    float arrangedOffset_ = 0;
    // 포인터가 막대(트랙) 위·영역 안에 있는지다.
    bool barHovered_ = false;
    bool areaHovered_ = false;
    // 흐려지는 동안 매 프레임 다시 그리는 타이머다.
    SharedPtr<UiTimer> fadeTimer_;
    bool touchScrolling_ = true;
    bool rightDragScrolling_ = false;
    bool draggingContent_ = false;
    input::MouseButton dragButton_ = input::MouseButton::Left;
    Delegate<void(float)> userScrolled_;
    void SetUserOffset(float value) noexcept;
    float dragPosition_ = 0;
    float dragOffset_ = 0;
    PointerSource dragSource_ = PointerSource::Mouse;
    uint32 dragUser_ = 0;
    uint32 dragPointer_ = 0;
    bool dragging_ = false;
    // 마우스가 손잡이 위에 있는지다(올림 모양).
    bool thumbHovered_ = false;
    void SetDragging(bool dragging, bool content) noexcept;
    void UpdateThumbHover(Vec2 position) noexcept;
};

} // namespace rocks::ui
