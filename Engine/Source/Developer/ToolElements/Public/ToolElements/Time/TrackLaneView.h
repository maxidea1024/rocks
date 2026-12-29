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
#include <ToolElements/Time/TrackSnapTime.h>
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
// 끄는 항목이 이만큼보다 가까운 시간에 붙는다(픽셀 — UE SnapMargin).
inline constexpr float TrackSnapDistance = 5;
// 항목 이름 앞의 아이콘 크기다.
inline constexpr Vec2 TrackItemIconSize{12, 12};
// 표시와 키의 이름은 이 폭에서 자른다.
inline constexpr float TrackNameMaximumWidth = 200;

// 행마다 구간(막대)과 키를 그리고 고치는 화면이다(Docs/Design/UiToolkit 53.12.8절 — UE
// STrackAreaView). 왼쪽으로 고르고 끌며, 막대의 끝을 끌면 자른다. 이동과 확대는 TimeRuler와 같고
// 그냥 휠은 세로로 넘긴다. Delete는 삭제, Ctrl+←/→는 한 프레임 옮기기다. 이름 상자가 있는 표시,
// 아이콘, 키의 이름, 스냅, 줄 옮기기는 소스가 정한다(TrackLane, TrackItem, TrackLaneSource).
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
    // time은 끄는 끝의 지금 시간(몸이면 시작)이고, hit은 누른 항목과 잡은 자리다.
    using DragHandler = Delegate<void(const PointerEvent&, double time, const TrackHit& hit)>;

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
    // 사용자가 휠로 넘겼을 때 부른다. 이 클래스의 처리기는 실행되는 동안에도 빈 것으로 뗄 수 있다.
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
    // 수정 키 없이 왼쪽을 두 번 눌렀을 때다. 그 항목만 고른 뒤 부른다. 빈 곳도 알린다. 그 누름은
    // 끌기를 시작하지 않는다. 비어 있으면 두 번째 누름도 보통 누름이다.
    void SetOnDoubleClick(ClickHandler&& handler) noexcept;
    // 수정 키 없이 왼쪽으로 누른 항목을 끌지 않고 뗐을 때다. 고른 뒤 부른다. 빈 곳도 알린다. 끌 수
    // 없는 항목을 끌려 한 것은 누름이 아니다. 고른 것이 바뀐 때가 아니라 누른 때를 알아야 할 때
    // 쓴다(예: 누른 자리로 재생을 옮긴다).
    void SetOnClick(ClickHandler&& handler) noexcept;
    // 항목을 끌어 옮기거나 자를 때마다 부른다. 놓을 때의 마지막 자리도 알리고, 취소하면 알리지
    // 않는다. 끄는 시간을 미리 보기가 따라가게 할 때 쓴다.
    void SetOnDragged(DragHandler&& handler) noexcept;

    // 새 항목이 들어갈 자리에 세로선을 그린다. 끌어 놓기를 받는 쪽이 OnDragOver에서 부르고,
    // 나가거나 놓으면 지운다. 비유한 시간은 무시한다.
    //
    // 사용 예:
    //   const Optional<usize> lane = view.FindLane(event.position);
    //   const Optional<double> time = view.FindTime(event.position);
    //   if (lane && time) { view.SetInsertMark(*lane, *time); } else { view.ClearInsertMark(); }
    void SetInsertMark(usize lane, double time) noexcept;
    void ClearInsertMark() noexcept;

    // 아래는 편집 묶음 하나다. 바꿀 것이 없으면(읽기 전용뿐이거나 선택이 비었으면) 묶음을 열지 않고
    // 성공한다. 끌고 있으면 Busy다. 옮기다 실패하면 되돌린 뒤 그 오류를 돌려준다. 겹친
    // 키를 지우지 못한 오류면 옮긴 자리는 남는다.
    Result<void> DeleteSelected() noexcept;
    // 고른 항목을 steps프레임(프레임이 없으면 보이는 폭의 1%씩) 옮긴다.
    Result<void> NudgeSelected(int32 steps) noexcept;

    // 소스가 바뀌었는지 지금 확인한다(보통은 프레임마다 스스로 한다).
    void Refresh() noexcept;
    // 창 좌표 지점의 항목이다. 표시, 키, 키의 이름, 막대의 차례로 먼저다. 모은 표시(TrackLane::
    // joinsMarkers)면 그 첫 표시다.
    TrackHit HitTest(Vec2 position) const noexcept;
    // 창 좌표 지점의 행과 시간이다. 화면 밖이거나, 그 자리에 행이 없으면 비어 있다.
    Optional<usize> FindLane(Vec2 position) const noexcept;
    Optional<double> FindTime(Vec2 position) const noexcept;
    bool IsDragging() const noexcept;
    // 붙은 시간이다. 끌고 있지 않거나 붙지 않았으면 비어 있다.
    const Optional<double>& SnapLine() const noexcept;
    // 진단: 지금 읽어 둔 행 수다.
    usize VisibleLaneCount() const noexcept;
    // 진단: 항목의 이름을 그리는 상자다(요소 로컬 — 표시는 항목의 상자, 키와 막대는 아이콘과 이름의
    // 상자). 이름이 보이지 않으면 비어 있다.
    Optional<Box2<float>> NameBox(TrackItemId id) const noexcept;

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
        // 끌 수 없는 항목이다. 단추를 놓을 때까지 다시 해 보지 않는다.
        PressRefused,
        PressEmpty,
        Move,
        Marquee,
        // 오른쪽 단추(navigation_)다.
        Navigate,
    };

    // 그릴 항목 하나다.
    struct ShownItem {
        TrackItem item;
        // labels_의 번호이고 이름이 없거나 들어가지 않으면 -1이다.
        int32 label = -1;
        // 보이는 이름의 폭이다(자른 뒤).
        float nameWidth = 0;
        bool showsIcon = false;
    };

    // 화면에 걸친 행 하나다.
    struct ShownLane {
        explicit ShownLane(Allocator& allocator) noexcept : items(allocator) {
        }

        usize index = 0;
        TrackLane style;
        // 요소 로컬의 위와 높이다.
        float top = 0;
        float height = 0;
        // labels_의 자리다. 줄의 글(TrackLaneSource::LaneCaption)이 없으면 -1이다.
        int32 caption = -1;
        Array<ShownItem> items;
    };

    // 표시 하나의 세로선이다.
    struct MarkerLine {
        TrackItemId id = TrackItemId::None;
        double time = 0;
        ColorRef color{};
        // 요소 로컬의 위쪽 끝이다. 줄이 화면 위로 넘어갔으면 0이다.
        float top = 0;
    };

    struct InsertMark {
        usize lane = 0;
        double time = 0;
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
    Result<void> ReadMarkerLines() noexcept;
    // 겹치는 표시를 하나로 모으고 화면에 보이는 것만 시간 순서로 남긴다(TrackLane::joinsMarkers).
    // 모은 것의 번호는 첫 표시의 것이다.
    Result<void> JoinMarkers(Array<TrackItem>& items) noexcept;
    Result<void> BuildLabels() noexcept;
    // 줄의 글(TrackLaneSource::LaneCaption)을 왼쪽 끝에 놓는다.
    Result<void> AddCaption(ShownLane& lane) noexcept;
    // extent 안에 아이콘과 이름을 넣는다. at은 왼쪽 끝의 가운데다.
    Result<void> AddName(ShownItem& shown, Vec2 at, Vec2 extent, ColorRef color) noexcept;
    Result<void> AddKeyNames(ShownLane& lane) noexcept;

    // 막대, 키, 표시의 상자(요소 로컬)다. 표시의 폭은 AddName 뒤에 정해진다.
    Box2<float> BoxOf(const ShownLane& lane, const ShownItem& shown) const noexcept;
    // 키 옆의 이름 상자다(아이콘을 포함한다). 이름이 보이지 않으면 폭이 0이다.
    Box2<float> KeyNameBoxOf(const ShownLane& lane, const ShownItem& shown) const noexcept;
    // 아이콘과 이름을 합친 폭이다.
    static float ContentWidth(const ShownItem& shown) noexcept;
    // 아이콘과 이름이 시작하는 자리다.
    float ContentLeft(const ShownLane& lane, const ShownItem& shown) const noexcept;
    // 아이콘의 상자다. showsIcon일 때만 뜻이 있다.
    Box2<float> IconBoxOf(const ShownLane& lane, const ShownItem& shown) const noexcept;
    const ShownItem* FindShown(TrackItemId id) const noexcept;
    TrackHit HitTestLocal(Vec2 local) const noexcept;
    // 누를 수 있는 항목이다. 표시를 모으는 줄이면 빈 곳이다.
    TrackHit PressableAt(Vec2 local) const noexcept;
    // 막대의 어디를 잡았는지다.
    TrackItemPart BarPartAt(const ShownLane& lane, const ShownItem& shown, float x) const noexcept;
    // 아래 끝이 offset(픽셀 — 맨 위 행의 위가 0)보다 아래인 첫 행이다. 없으면 행의 수다.
    usize FirstLaneBelow(double offset) const noexcept;
    // 로컬 y에 가장 가까운 행이다. 행이 하나도 없으면 0이다.
    usize NearestLane(float y) const noexcept;
    void SetHovered(const TrackHit& hit) noexcept;
    Result<SharedPtr<Element>> MakeHoverToolTip() noexcept;

    // 막대와 표시의 상자다.
    Result<void> PaintBar(PaintList& list, const ShownLane& lane, const ShownItem& shown,
                          int32 layer) const noexcept;
    Result<void> PaintKeys(PaintList& list, const ShownLane& lane, int32 layer) const noexcept;
    Result<void> PaintKeyNames(PaintList& list, const ShownLane& lane, int32 layer) const noexcept;
    Result<void> PaintMarkers(PaintList& list, int32 layer) const noexcept;
    // 아이콘과 이름이다.
    Result<void> PaintName(PaintList& list, const ShownLane& lane, const ShownItem& shown,
                           int32 layer) const noexcept;
    Result<void> PaintSourceLane(PaintList& list, const ShownLane& lane,
                                 int32 layer) const noexcept;
    // 넣을 자리와 붙은 자리의 세로선이다.
    Result<void> PaintGuides(PaintList& list, int32 layer) const noexcept;
    Result<void> PaintMarquee(PaintList& list, int32 layer) const noexcept;

    PointerReply OnPress(const PointerEvent& event, Vec2 local) noexcept;
    PointerReply OnMove(const PointerEvent& event, Vec2 local) noexcept;
    PointerReply OnRelease(const PointerEvent& event, Vec2 local) noexcept;
    bool OnWheel(const PointerEvent& event, Vec2 local) noexcept;
    // 고른 항목의 끌기를 연다. 바꿀 항목이 없으면 거짓이다.
    bool BeginDrag(TrackItemPart part) noexcept;
    void UpdateDrag(const PointerEvent& event) noexcept;
    // 붙을 시간을 읽고 옮기는 항목의 것을 뺀다.
    Result<void> ReadSnapTimes() noexcept;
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
    ClickHandler onDoubleClick_;
    ClickHandler onClick_;
    DragHandler onDragged_;
    SharedPtr<UiTimer> poll_;

    // 행마다 위쪽 자리이고 마지막은 전체 높이다.
    Array<double> laneTops_;
    // TrackLane::hasMarkers인 행의 번호들이다.
    Array<usize> markerLanes_;
    uint64 revision_ = 0;
    bool read_ = false;
    double scroll_ = 0;

    // 화면에 그릴 것이다. dirty_면 다음 배치에서 다시 만든다.
    bool dirty_ = true;
    Array<ShownLane> lanes_;
    Array<MarkerLine> markerLines_;
    Array<TimeTick> ticks_;
    UniquePtr<LabelPool> labels_;
    SharedPtr<TextLabel> probe_;
    String scratch_;
    HashSet<TrackItemId> selection_;
    TrackHit hovered_;
    Optional<InsertMark> insertMark_;

    Gesture gesture_ = Gesture::None;
    input::MouseButton button_ = input::MouseButton::Left;
    // 지금 끌기를 시작한 포인터다.
    PointerGrip grip_;
    TrackItemId pressItem_ = TrackItemId::None;
    TrackItemPart pressPart_ = TrackItemPart::Body;
    usize pressLane_ = 0;
    Vec2 pressAt_{};
    Vec2 dragAt_{};
    double pressTime_ = 0;
    // 수정 키 없이 눌렀는지다.
    bool isPlainPress_ = false;
    UniquePtr<TimeNavigation> navigation_;
    UniquePtr<TrackItemDrag> drag_;
    // 이번 끌기에서 붙을 시간들과 지금 붙은 시간이다.
    Array<TrackSnapTime> snapTimes_;
    Optional<double> snapLine_;
    bool editing_ = false;
};

} // namespace rocks::ui
