#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Math/Interval.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <ToolElements/Editing/EditChange.h>
#include <ToolElements/Editing/EditListener.h>
#include <ToolElements/Editing/PointerGrip.h>
#include <ToolElements/Time/TimeRulerPart.h>
#include <ToolElements/Time/TimeScaleChange.h>
#include <ToolElements/Time/TimeTick.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class LabelPool;
class PlayheadOverlay;
class TextLabel;
class TextShaper;
class TimeNavigation;
class TimeScale;

inline constexpr Vec2 TimeRulerDefaultSize{240, 30};
// 범위 끝 꺾쇠의 폭과, 그 밖으로 잡을 수 있는 여유다(UE).
inline constexpr float TimeRangeBracketWidth = 6;
inline constexpr float TimeRangeBracketMargin = 4;

// 시간 눈금 줄이다(Docs/Design/UiToolkit 53.12.8절 — UE SSequencerTimeSlider). 왼쪽으로 누르거나
// 끌면 현재 시간이 바뀌고, 꺾쇠를 끌면 재생 범위나 선택 범위가 바뀐다. 오른쪽으로 끌면 이동,
// Ctrl+휠은 확대, Shift+휠은 이동, Ctrl+왼쪽 끌기는 끈 범위로 확대다. 가운데로 끌면 화면을 평가하지
// 않고 현재 시간만 옮긴다.
//
// 바뀐 값은 TimeScale에 먼저 쓰고 처리기를 부른다. 같은 축을 보는 트랙과 곡선 화면이 함께 바뀐다.
//
// 스레드: UI 스레드 전용이다.
//
// 사용 예:
//   auto ruler = SharedPtr<TimeRuler>::TryMake(allocator, allocator, shaper);
//   (void)ruler.Value()->Initialize({.scale = scale, .listener = &history});
//   ruler.Value()->SetOnScrub(TimeRuler::ScrubHandler::CreateRaw(this, &Editor::OnScrub));
class ROCKS_TOOLELEMENTS_API TimeRuler final : public Element {
    ROCKS_UI_ELEMENT(TimeRuler, Element)

public:
    struct Args {
        SharedPtr<TimeScale> scale;
        // 눈금 글자 크기다. 0이면 작은 글자 크기다.
        float fontSize = 0;
        // 범위 끌기의 편집 묶음을 듣는 곳이다. 눈금 줄보다 오래 살아야 한다. null이면 알리지
        // 않는다.
        EditListener* listener = nullptr;
    };

    // 현재 시간을 옮긴다. evaluate가 거짓이면 화면을 그 시간으로 평가하지 않는다. 취소하면 처음
    // 시간을 알리고, evaluate는 그 긁기가 화면을 옮겼는지다.
    using ScrubHandler = Delegate<void(double time, EditChange change, bool evaluate)>;
    using RangeHandler = Delegate<void(const Interval<double>& range, EditChange change)>;
    // 끌지 않은 오른쪽 클릭이다. time은 누른 자리의 시간(맞추지 않은 값)이다.
    using ClickHandler = Delegate<void(const PointerEvent& event, double time)>;

    TimeRuler(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;
    ~TimeRuler() noexcept override;

    // 한 번만 부른다(AlreadyExists). scale이나 셰이퍼가 없거나 글꼴 크기가 음수·비유한이면
    // InvalidArgument다.
    Result<void> Initialize(const Args& args) noexcept;

    void SetOnScrub(ScrubHandler&& handler) noexcept;
    void SetOnPlayRangeChanged(RangeHandler&& handler) noexcept;
    void SetOnSelectionRangeChanged(RangeHandler&& handler) noexcept;
    void SetOnRightClick(ClickHandler&& handler) noexcept;
    // 잠그면 재생 범위의 꺾쇠를 잡지 않는다.
    void SetPlayRangeLocked(bool locked) noexcept;
    // 초점이 있을 때 왼쪽·오른쪽 화살표와 Home·End로 재생 위치를 옮길지다(기본 참). 창의 명령이 이
    // 키로 재생을 옮기면 끈다. 그러면 키가 위로 간다.
    void SetHandlesPlayheadKeys(bool handles) noexcept;

    // 창 좌표 지점에서 잡히는 것이다. 겹치면 재생 위치, 선택 범위, 재생 범위 순서다.
    TimeRulerPart HitTest(Vec2 position) const noexcept;
    bool IsScrubbing() const noexcept;
    Span<const TimeTick> Ticks() const noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept override;
    input::MouseCursor QueryMouseCursor(Vec2 position) const noexcept override;
    bool SupportsKeyboardFocus() const noexcept override;
    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;
    AccessibleRole GetAccessibleRole() const noexcept override;
    Text DefaultAccessibleText() const noexcept override;

private:
    enum class Gesture : uint8 {
        None,
        // 누르고 아직 움직이지 않았다.
        Press,
        Scrub,
        // 범위의 한쪽 끝이나 전체를 옮긴다(part_).
        Range,
        // 확대할 범위를 끈다.
        ZoomRange,
        // 오른쪽 단추(navigation_)다.
        Navigate,
    };

    void ApplyTextContext(const UiHostServices& host) noexcept override;
    void OnScaleChanged(TimeScaleChange change) noexcept;
    Result<void> Rebuild() noexcept;
    TimeRulerPart PartAt(float x) const noexcept;

    Result<void> PaintTicks(PaintList& list, int32 layer) const noexcept;
    // 범위의 양 끝에 꺾쇠를 그린다.
    Result<void> PaintBrackets(PaintList& list, const Interval<double>& range, LinearColor start,
                               LinearColor end, int32 layer) const noexcept;

    PointerReply OnPress(const PointerEvent& event, Vec2 local) noexcept;
    PointerReply OnMove(const PointerEvent& event, Vec2 local) noexcept;
    PointerReply OnRelease(const PointerEvent& event, Vec2 local) noexcept;
    void StartDrag(bool zoomRange) noexcept;
    // 그 자리의 시간을 보이는 범위 안으로 자르고 맞춘다.
    double ScrubTimeAt(float x) const noexcept;
    void Scrub(double time, EditChange change) noexcept;
    bool IsPlayRangePart() const noexcept;
    void WriteRange(const Interval<double>& range, EditChange change) noexcept;
    void MoveRange(float x, bool whole) noexcept;
    void FinishZoomRange(float x) noexcept;
    void CancelGesture() noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    SharedPtr<TimeScale> scale_;
    DelegateHandle handle_;
    EditListener* listener_ = nullptr;
    float fontSize_ = 0;
    bool playRangeLocked_ = false;
    bool handlesPlayheadKeys_ = true;
    ScrubHandler onScrub_;
    RangeHandler onPlayRange_;
    RangeHandler onSelectionRange_;
    ClickHandler onRightClick_;

    bool dirty_ = true;
    Array<TimeTick> ticks_;
    UniquePtr<LabelPool> labels_;
    SharedPtr<TextLabel> probe_;
    SharedPtr<PlayheadOverlay> playhead_;
    String scratch_;

    Gesture gesture_ = Gesture::None;
    input::MouseButton button_ = input::MouseButton::Left;
    // 지금 끌기를 시작한 포인터다.
    PointerGrip grip_;
    TimeRulerPart part_ = TimeRulerPart::None;
    float pressX_ = 0;
    float dragX_ = 0;
    // 누른 때의 값이다. 취소하면 돌아온다.
    double pressTime_ = 0;
    double startTime_ = 0;
    bool startEvaluated_ = true;
    Interval<double> startRange_;
    UniquePtr<TimeNavigation> navigation_;
    // Ctrl 끌기로 확대하기 앞의 범위들이다.
    Array<Interval<double>> zoomedFrom_;
};

} // namespace rocks::ui
