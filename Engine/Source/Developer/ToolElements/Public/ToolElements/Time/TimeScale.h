#pragma once

#include <Core/Delegate.h>
#include <Core/Math/Interval.h>
#include <Core/Optional.h>
#include <ToolElements/Time/TimeFormat.h>
#include <ToolElements/Time/TimeScaleChange.h>

namespace rocks::ui {

// 시간 눈금·재생 위치 선·트랙·곡선 화면이 함께 보는 시간 축이다(Docs/Design/UiToolkit 53.12.8절 —
// UE FTimeSliderArgs). 보이는 범위, 프레임 속도, 현재 시간, 재생 범위, 선택 범위를 갖는다. 한
// 화면에서 확대하면 같은 TimeScale을 보는 화면이 모두 따라온다.
//
// 너비는 화면마다 자기 것을 쓴다. 나란히 놓은 화면은 너비가 같아야 눈금이 맞는다.
//
// 스레드: UI 스레드 전용이다.
//
// 사용 예:
//   auto scale = SharedPtr<TimeScale>::TryMake(allocator, allocator);
//   (void)scale.Value()->SetFormat({TimeDisplay::Frames, FrameRate::TryCreate(30, 1).Value()});
//   (void)scale.Value()->SetRange({0, 10});
//   (void)ruler->Initialize({.scale = scale.Value()});
//   (void)curves->SetTimeScale(scale.Value());
class ROCKS_TOOLELEMENTS_API TimeScale {
public:
    using ChangedHandler = Delegate<void(TimeScaleChange)>;

    explicit TimeScale(Allocator& allocator) noexcept;
    TimeScale(const TimeScale&) = delete;
    TimeScale& operator=(const TimeScale&) = delete;

    // 보이는 범위(초)다. 처음은 0–1이다.
    const Interval<double>& Range() const noexcept;
    // ViewRangeLimit 안으로 자르고, ShortestStep보다 짧으면 가운데를 지켜 늘린다. 비유한이거나
    // 거꾸로면 InvalidArgument이고 바꾸지 않는다.
    Result<void> SetRange(const Interval<double>& range) noexcept;
    // at의 자리를 지키고 보이는 길이에 factor를 곱한다(1보다 작으면 확대). 비유한이거나 0 이하면
    // 무시한다.
    void Zoom(double at, double factor) noexcept;
    // 보이는 범위를 seconds만큼 뒤로 옮긴다.
    void Pan(double seconds) noexcept;

    // 유효하지 않은 형식은 InvalidArgument이고 바꾸지 않는다.
    Result<void> SetFormat(const TimeFormat& format) noexcept;
    const TimeFormat& Format() const noexcept;
    // 편집하는 시간을 프레임에 맞추는지다(기본 참, UE ForceWholeFrames).
    void SetWholeFrames(bool whole) noexcept;
    bool WholeFrames() const noexcept;
    // 편집한 시간을 규칙대로 맞춘다. 맞추지 않으면 그대로다.
    double Snap(double time) const noexcept;

    double CurrentTime() const noexcept;
    // evaluated가 거짓이면 화면을 그 시간으로 평가하지 않고 재생 위치만 옮긴 것이다(가운데 단추
    // 긁기). 비유한 값은 무시한다.
    void SetCurrentTime(double time, bool evaluated = true) noexcept;
    bool IsEvaluated() const noexcept;

    // 재생 범위와 선택 범위다. 비우면 없다. 비유한이거나 거꾸로면 InvalidArgument이고 바꾸지
    // 않는다.
    Result<void> SetPlayRange(Optional<Interval<double>> range) noexcept;
    const Optional<Interval<double>>& PlayRange() const noexcept;
    Result<void> SetSelectionRange(Optional<Interval<double>> range) noexcept;
    const Optional<Interval<double>>& SelectionRange() const noexcept;

    // 바뀔 때마다 부른다(값이 같으면 부르지 않는다). 오류는 MulticastDelegate::TryAdd와 같다.
    // 부르는 쪽이 사라지기 전에 RemoveOnChanged를 부른다.
    Result<DelegateHandle> AddOnChanged(ChangedHandler&& handler) noexcept;
    void RemoveOnChanged(DelegateHandle handle) noexcept;

private:
    void ApplyRange(const Interval<double>& range) noexcept;
    Result<void> SetMark(Optional<Interval<double>>& mark, const Optional<Interval<double>>& range,
                         TimeScaleChange change) noexcept;

    Interval<double> range_{0, 1};
    TimeFormat format_;
    double currentTime_ = 0;
    Optional<Interval<double>> playRange_;
    Optional<Interval<double>> selectionRange_;
    bool wholeFrames_ = true;
    bool evaluated_ = true;
    MulticastDelegate<void(TimeScaleChange)> onChanged_;
};

} // namespace rocks::ui
