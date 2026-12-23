#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Core/Delegate.h>
#include <Core/Math/Rect.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <ToolElements/Editing/EditListener.h>
#include <ToolElements/Editing/PointerGrip.h>
#include <ToolElements/Editing/SelectMode.h>
#include <ToolElements/Time/TimeScaleChange.h>
#include <ToolElements/Time/TimeTick.h>
#include <ToolElements/Time/TrackHit.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class LabelPool;
class TextLabel;
class TextShaper;
class TimeNavigation;
class TimeScale;
class TrackItemDrag;
class TrackLaneSource;
class UiTimer;

inline constexpr Vec2 TrackLaneViewDefaultSize{480, 160};
// 막대 양 끝에서 자르기로 보는 폭이다(UE SectionGripSize). 좁은 막대는 폭의 1/4까지다.
inline constexpr float TrackBarGripWidth = 4;

// 행마다 구간(막대)과 키를 그리고 고치는 화면이다(Docs/Design/UiToolkit 53.12.8절 — UE
// STrackAreaView). 왼쪽으로 고르고 끌며, 막대의 끝을 끌면 자른다. 이동과 확대는 TimeRuler와 같고
// 그냥 휠은 세로로 넘긴다. Delete는 삭제, Ctrl+←/→는 한 프레임 옮기기다.
//
// 자료는 TrackLaneSource로 빌린다. 화면이 소스보다 먼저 사라지거나 SetSource(nullptr)를 불러야
// 한다. 보이는 행만 읽는다. 밖에서 소스를 바꾸면(되돌리기 등) 다음 프레임에 스스로 다시 읽는다.
//
// 스레드: UI 스레드 전용이다.
//
// 사용 예:
//   auto lanes = SharedPtr<TrackLaneView>::TryMake(allocator, allocator, shaper);
//   (void)lanes.Value()->Initialize({.scale = scale, .source = &tracks, .listener = &history});
//   lanes.Value()->SetOnScrolled(...);   // 옆 목록의 SetScrollOffset을 부른다
class ROCKS_TOOLELEMENTS_API TrackLaneView final : public Element {
    ROCKS_UI_ELEMENT(TrackLaneView, Element)

public:
    struct Args {
        SharedPtr<TimeScale> scale;
        TrackLaneSource* source = nullptr;
        // 막대 이름과 눈금 간격을 재는 글자의 크기다. 0이면 작은 글자 크기다. TimeRuler와 같아야
        // 세로선이 눈금과 맞는다.
        float fontSize = 0;
        // 편집 묶음을 듣는 곳이다. 화면보다 오래 살아야 한다. null이면 알리지 않는다.
        EditListener* listener = nullptr;
    };

    using ChangedHandler = Delegate<void()>;
    // time은 누른 자리의 시간, hit은 누른 항목이다(빈 곳이면 None).
    using ClickHandler = Delegate<void(const PointerEvent&, double time, const TrackHit& hit)>;

    TrackLaneView(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;
    ~TrackLaneView() noexcept override;

    // 한 번만 부른다(AlreadyExists). scale이나 셰이퍼가 없거나 글꼴 크기가 음수·비유한이면
    // InvalidArgument다.
    Result<void> Initialize(const Args& args) noexcept;
    // 소스를 바꾼다. 진행하던 끌기를 취소하고 선택을 지운다. null이면 빈 화면이다.
    void SetSource(TrackLaneSource* source) noexcept;

    // 세로로 넘긴 거리(픽셀)다. 끝을 넘지 않게 자르고, 비유한 값은 무시한다. 처리기는 부르지
    // 않는다.
    void SetScrollOffset(double offset) noexcept;
    double ScrollOffset() const noexcept;
    double MaxScrollOffset() const noexcept;
    // 사용자가 휠로 넘겼을 때 부른다.
    void SetOnScrolled(ChangedHandler&& handler) noexcept;

    usize SelectedCount() const noexcept;
    bool IsSelected(TrackItemId id) const noexcept;
    // 고른 항목마다 부른다(순서는 정해져 있지 않다). 부르는 동안 선택을 바꾸지 않는다.
    template <typename Callback>
    void ForEachSelected(Callback&& callback) const noexcept {
        selection_.ForEach(callback);
    }

    // 오류: 없는 항목 NotFound, 할당 실패.
    Result<void> Select(TrackItemId id, SelectMode mode) noexcept;
    // 접히지 않은 모든 행의 항목을 고른다.
    Result<void> SelectAll() noexcept;
    void ClearSelection() noexcept;
    void SetOnSelectionChanged(ChangedHandler&& handler) noexcept;
    // 끌지 않은 오른쪽 클릭이다. 메뉴를 여는 자리다. 고르지 않은 항목 위였으면 먼저 그것을 고른다.
    void SetOnRightClick(ClickHandler&& handler) noexcept;

    // 아래는 편집 묶음 하나다. 바꿀 것이 없으면(읽기 전용뿐이거나 선택이 비었으면) 묶음을 열지 않고
    // 성공한다. 끌고 있으면 Busy다. 옮기다 실패하면 되돌린 뒤 그 오류를 돌려준다. 겹친
    // 키를 지우지 못한 오류면 옮긴 자리는 남는다.
    Result<void> DeleteSelected() noexcept;
    // 고른 항목을 steps프레임(프레임이 없으면 보이는 폭의 1%씩) 옮긴다.
    Result<void> NudgeSelected(int32 steps) noexcept;

    // 소스가 바뀌었는지 지금 확인한다(보통은 프레임마다 스스로 한다).
    void Refresh() noexcept;
    // 창 좌표 지점의 항목이다. 키가 막대보다 먼저다.
    TrackHit HitTest(Vec2 position) const noexcept;
    bool IsDragging() const noexcept;
    // 진단: 지금 읽어 둔 행 수다.
    usize VisibleLaneCount() const noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    input::MouseCursor QueryMouseCursor(Vec2 position) const noexcept override;
    bool SupportsKeyboardFocus() const noexcept override;
    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;
    AccessibleRole GetAccessibleRole() const noexcept override;
    Text DefaultAccessibleText() const noexcept override;

private:
    enum class Gesture : uint8 {
        None,
        // 왼쪽을 누르고 아직 끌지 않았다.
        PressItem,
        PressEmpty,
        Move,
        Marquee,
        // 오른쪽 단추(navigation_)다.
        Navigate,
    };

    // 그릴 항목 하나다. label은 labels_의 번호이고 없으면 -1이다.
    struct ShownItem {
        TrackItem item;
        int32 label = -1;
    };

    // 화면에 걸친 행 하나다.
    struct ShownLane {
        explicit ShownLane(Allocator& allocator) noexcept : items(allocator) {
        }

        bool readOnly = false;
        // 요소 로컬의 위와 높이다.
        float top = 0;
        float height = 0;
        Array<ShownItem> items;
    };

    void ApplyTextContext(const UiHostServices& host) noexcept override;
    void OnScaleChanged(TimeScaleChange change) noexcept;
    void StartPolling() noexcept;
    // 소스가 바뀌었으면 행 높이를 다시 재고 사라진 항목을 선택에서 뺀다.
    void Sync() noexcept;
    void ViewChanged() noexcept;
    void SelectionChanged() noexcept;
    void SelectOrWarn(TrackItemId id, SelectMode mode) noexcept;
    Result<void> ReadLaneTops() noexcept;
    // 보이는 행의 항목, 세로선, 막대 이름을 다시 만든다.
    Result<void> Rebuild() noexcept;
    Result<void> ReadShownLanes() noexcept;
    Result<void> BuildLabels() noexcept;

    // 막대나 키의 상자(요소 로컬)다.
    Box2<float> BoxOf(const ShownLane& lane, const TrackItem& item) const noexcept;
    const ShownItem* FindShown(TrackItemId id) const noexcept;
    TrackHit HitTestLocal(Vec2 local) const noexcept;
    void SetHovered(const TrackHit& hit) noexcept;
    Result<SharedPtr<Element>> MakeHoverToolTip() noexcept;

    Result<void> PaintBar(PaintList& list, const ShownLane& lane, const ShownItem& shown,
                          int32 layer) const noexcept;
    Result<void> PaintKeys(PaintList& list, const ShownLane& lane, int32 layer) const noexcept;

    PointerReply OnPress(const PointerEvent& event, Vec2 local) noexcept;
    PointerReply OnMove(const PointerEvent& event, Vec2 local) noexcept;
    PointerReply OnRelease(const PointerEvent& event, Vec2 local) noexcept;
    bool OnWheel(const PointerEvent& event, Vec2 local) noexcept;
    // 고른 항목의 끌기를 연다. 바꿀 항목이 없으면 거짓이다.
    bool BeginDrag(TrackItemPart part) noexcept;
    void UpdateDrag() noexcept;
    void EndDrag(bool apply) noexcept;
    Result<void> FinishDrag(bool apply) noexcept;
    void FinishMarquee(SelectMode mode) noexcept;
    void CancelGesture() noexcept;

    void BeginEdit(const Text& label) noexcept;
    void EndEdit(bool applied) noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    SharedPtr<TimeScale> scale_;
    DelegateHandle handle_;
    TrackLaneSource* source_ = nullptr;
    EditListener* listener_ = nullptr;
    float fontSize_ = 0;
    ChangedHandler onScrolled_;
    ChangedHandler onSelectionChanged_;
    ClickHandler onRightClick_;
    SharedPtr<UiTimer> poll_;

    // 행마다 위쪽 자리이고 마지막은 전체 높이다.
    Array<double> laneTops_;
    uint64 revision_ = 0;
    bool read_ = false;
    double scroll_ = 0;

    // 화면에 그릴 것이다. dirty_면 다음 배치에서 다시 만든다.
    bool dirty_ = true;
    Array<ShownLane> lanes_;
    Array<TimeTick> ticks_;
    UniquePtr<LabelPool> labels_;
    SharedPtr<TextLabel> probe_;
    String scratch_;
    HashSet<TrackItemId> selection_;
    TrackHit hovered_;

    Gesture gesture_ = Gesture::None;
    input::MouseButton button_ = input::MouseButton::Left;
    // 지금 끌기를 시작한 포인터다.
    PointerGrip grip_;
    TrackItemPart pressPart_ = TrackItemPart::Body;
    Vec2 pressAt_{};
    Vec2 dragAt_{};
    double pressTime_ = 0;
    UniquePtr<TimeNavigation> navigation_;
    UniquePtr<TrackItemDrag> drag_;
    bool editing_ = false;
};

} // namespace rocks::ui
