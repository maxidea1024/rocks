#include "CurveViewTestBench.h"

#include <ToolElements/Time/TimeScale.h>
#include <ToolElements/Time/TimeTicks.h>

// 시간 축과 눈금 계산이다(Docs/Design/UiToolkit 53.12.8절).

namespace rocks::ui {

namespace time_scale_tests {

using curve_test_support::Bench;
using curve_test_support::Near;

TimeFormat Framed(int32 numerator, int32 denominator = 1,
                  TimeDisplay display = TimeDisplay::Frames) noexcept {
    return {display, FrameRate::TryCreate(numerator, denominator).Value()};
}

bool FormatsAs(const TimeFormat& format, double seconds, double resolution,
               StringView expected) noexcept {
    SystemAllocator allocator;
    String out(allocator);
    return FormatTime(format, seconds, resolution, out) && out.View() == expected;
}

TEST(ToolElements_FormatTimeWritesEachDisplay) {
    // 소수 자리는 간격이 정한다.
    CHECK(FormatsAs({}, 1.5, 0.5, "1.5s") && FormatsAs({}, 2, 1, "2s"));
    CHECK(FormatsAs({}, -0.02, 0.02, "-0.02s") && FormatsAs({}, 1.0 / 6, 1.0 / 6, "0.167s"));
    CHECK(FormatsAs({}, 1.001, 1.001, "1s"));

    const TimeFormat frames = Framed(30);
    CHECK(FormatsAs(frames, 1, 1, "30") && FormatsAs(frames, 1.02, 1, "30"));
    CHECK(FormatsAs(frames, -0.01, 1, "-1"));
    // 초로 바꾼 프레임이 오차로 앞 프레임이 되지 않는다.
    for (int32 frame = -200; frame < 200; ++frame) {
        CHECK(frames.FrameAt(frame / 30.0) == frame);
    }

    const TimeFormat timecode = Framed(30, 1, TimeDisplay::Timecode);
    CHECK(FormatsAs(timecode, 61.5, 1, "00:01:01:15"));
    CHECK(FormatsAs(timecode, -3600, 1, "-01:00:00:00"));
    CHECK(FormatsAs(Framed(240, 1, TimeDisplay::Timecode), 0.5, 1, "00:00:00:120"));
    // 29.97 fps의 30프레임은 시각으로 1초다.
    CHECK(FormatsAs(Framed(30000, 1001, TimeDisplay::Timecode), 1.001, 1, "00:00:01:00"));

    SystemAllocator allocator;
    String out(allocator);
    CHECK(FormatTime({TimeDisplay::Frames}, 1, 1, out).Error() == ErrorCode::InvalidArgument);
    CHECK(FormatTime({}, platform::PlatformMath::QuietNaN<double>(), 1, out).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(FormatTime({}, 1, 0, out).Error() == ErrorCode::InvalidArgument && out.IsEmpty());
}

TEST(ToolElements_TimeTickStepPicksTheSmallestThatFits) {
    // 글자 19 px이면 큰 눈금은 38 px, 작은 눈금은 24 px 이상이다.
    const TimeFormat frames = Framed(30);
    const auto step = [](const TimeFormat& format, double pixelsPerSecond) noexcept {
        return FindTimeTickStep(format, pixelsPerSecond, 19);
    };
    // 한 프레임 60 px: 한 프레임마다, 더 나누지 않는다.
    CHECK(Near(step(frames, 1800).major, 1.0 / 30) && step(frames, 1800).divisions == 1);
    // 한 프레임 10 px: 5프레임(50 px)이고 1프레임은 좁다.
    CHECK(Near(step(frames, 300).major, 5.0 / 30) && step(frames, 300).divisions == 1);
    // 한 프레임 5 px: 15프레임(75 px)을 5프레임(25 px)으로 나눈다.
    CHECK(Near(step(frames, 150).major, 0.5) && step(frames, 150).divisions == 3);
    // 1초 20 px: 2초(40 px).
    CHECK(Near(step(frames, 20).major, 2));
    // 1초 1 px: 1분(60 px)을 30초(30 px)로 나눈다.
    CHECK(Near(step(frames, 1).major, 60) && step(frames, 1).divisions == 2);
    // 1시간이 37 px이면 2시간이다.
    CHECK(Near(step(frames, 37.0 / 3600).major, 7200));

    // 프레임 속도가 없으면 1·2·5로 줄어든다.
    CHECK(Near(step({}, 1000).major, 0.05) && Near(step({}, 2000).major, 0.02));
    CHECK(Near(step({}, 4.0e7).major, 1.0e-6, 1e-12));
    // 29.97 fps를 프레임으로 보이면 1초는 30프레임이다. 초로 보이면 1초다.
    CHECK(Near(step(Framed(30000, 1001), 40).major, 1.001));
    CHECK(Near(step(Framed(30000, 1001, TimeDisplay::Seconds), 40).major, 1));
    // 1 fps보다 조금 느린 속도도 프레임 단위로 센다(반올림하면 1초로 잘못 센다).
    CHECK(Near(step(Framed(7, 10), 40).major, 10.0 / 7));
    // 한 프레임이 2초인 느린 속도다.
    CHECK(Near(step(Framed(1, 2), 1).major, 40));

    CHECK(FindTimeTickStep({TimeDisplay::Frames}, 100, 20).major == 0);
    CHECK(FindTimeTickStep({}, 0, 20).major == 0 && FindTimeTickStep({}, -1, 20).major == 0);
}

TEST(ToolElements_TimeTicksCoverTheRange) {
    SystemAllocator allocator;
    Array<TimeTick> ticks(allocator);
    REQUIRE(BuildTimeTicks({1.2, 3.1}, {1, 4}, ticks));
    // 보이는 범위 앞의 큰 눈금(1초)부터 3초까지 0.25초마다다.
    REQUIRE(ticks.Size() == 9);
    CHECK(ticks[0].time == 1 && ticks[0].major && ticks[8].time == 3 && ticks[8].major);
    CHECK(ticks[2].half && !ticks[1].half && !ticks[2].major);
    // 음수에서도 0이 정확한 큰 눈금이다.
    REQUIRE(BuildTimeTicks({-1, 1}, {0.5, 5}, ticks));
    usize majors = 0;
    bool zero = false;
    for (const TimeTick& tick : ticks) {
        majors += tick.major ? 1 : 0;
        zero = zero || (tick.time == 0 && tick.major);
        CHECK(!tick.half);
    }

    CHECK(majors == 5 && zero);
    // 눈금이 없거나 너무 많으면 비운다.
    REQUIRE(BuildTimeTicks({0, 1}, {}, ticks));
    CHECK(ticks.IsEmpty());
    REQUIRE(BuildTimeTicks({0, 1.0e9}, {1, 1}, ticks));
    CHECK(ticks.IsEmpty());
    // 1을 더해도 번호가 바뀌지 않는 자리면 비운다.
    REQUIRE(BuildTimeTicks({1.0e17, 1.0e17 + 64}, {1, 1}, ticks));
    CHECK(ticks.IsEmpty());
}

TEST(ToolElements_TimeScaleReportsOnlyRealChanges) {
    SystemAllocator allocator;
    TimeScale scale(allocator);
    int32 ranges = 0, times = 0, plays = 0;
    auto handle = scale.AddOnChanged(
        TimeScale::ChangedHandler::CreateLambda([&](TimeScaleChange change) noexcept {
            ranges += change == TimeScaleChange::Range ? 1 : 0;
            times += change == TimeScaleChange::CurrentTime ? 1 : 0;
            plays += change == TimeScaleChange::PlayRange ? 1 : 0;
        }));
    REQUIRE(handle);
    REQUIRE(scale.SetRange({0, 10}));
    REQUIRE(scale.SetRange({0, 10}));
    CHECK(ranges == 1);
    scale.Zoom(5, 0.5);
    CHECK(Near(scale.Range().min, 2.5) && Near(scale.Range().max, 7.5) && ranges == 2);
    scale.Pan(1);
    CHECK(Near(scale.Range().min, 3.5) && ranges == 3);
    scale.Zoom(5, -1);
    CHECK(ranges == 3);
    CHECK(scale.SetRange({2, 1}).Error() == ErrorCode::InvalidArgument && ranges == 3);

    CHECK(scale.SetFormat({TimeDisplay::Timecode}).Error() == ErrorCode::InvalidArgument);
    REQUIRE(scale.SetFormat(Framed(10)));
    CHECK(Near(scale.Snap(1.26), 1.3));
    scale.SetWholeFrames(false);
    CHECK(scale.Snap(1.26) == 1.26);
    // 한 프레임보다 짧게 확대하지 않는다.
    scale.Zoom(5, 1.0e-9);
    CHECK(Near(scale.Range().Size(), 0.1));

    scale.SetCurrentTime(2);
    scale.SetCurrentTime(2);
    scale.SetCurrentTime(platform::PlatformMath::QuietNaN<double>());
    CHECK(times == 1 && scale.CurrentTime() == 2 && scale.IsEvaluated());
    scale.SetCurrentTime(2, false);
    CHECK(times == 2 && !scale.IsEvaluated());

    REQUIRE(scale.SetPlayRange(Interval<double>(0, 4)));
    REQUIRE(scale.SetPlayRange(Interval<double>(0, 4)));
    CHECK(plays == 1 && scale.PlayRange()->max == 4);
    REQUIRE(scale.SetPlayRange({}));
    CHECK(plays == 2 && !scale.PlayRange());

    scale.RemoveOnChanged(handle.Value());
    REQUIRE(scale.SetRange({0, 1}));
    CHECK(ranges == 4);
}

TEST(ToolElements_CurveViewSharesTheTimeScale) {
    Bench bench;
    REQUIRE(bench.Make());
    auto scale = SharedPtr<TimeScale>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(scale);
    REQUIRE(scale.Value()->SetFormat(Framed(4)));
    REQUIRE(scale.Value()->SetRange({0, 20}));
    scale.Value()->SetCurrentTime(3);
    REQUIRE(bench.view->SetTimeScale(scale.Value()));
    REQUIRE(bench.Paint());
    // 시간만 따르고 값 범위는 그대로다.
    CHECK(Near(bench.view->Space().Time().max, 20) && Near(bench.view->Space().Value().max, 1));
    CHECK(Near(bench.view->Snap().time, 0.25));

    // 휠로 확대하면 축도 바뀐다.
    REQUIRE(bench.Send(PointerEventType::Wheel, {200, 100}, input::MouseButton::Left, 1));
    CHECK(Near(scale.Value()->Range().Size(), 18) &&
          scale.Value()->Range() == bench.view->Space().Time());
    // 축을 옮기면 화면이 따라온다.
    scale.Value()->Pan(2);
    CHECK(scale.Value()->Range() == bench.view->Space().Time());

    // Enter는 축의 현재 시간에 키를 넣는다.
    REQUIRE(bench.view->AddKeysAtCurrentTime());
    CHECK(Near(bench.curves[0].Keys()[1].time, 3));

    // 끊으면 서로 따르지 않는다.
    REQUIRE(bench.view->SetTimeScale({}));
    scale.Value()->Pan(5);
    CHECK(!(scale.Value()->Range() == bench.view->Space().Time()));
}

} // namespace time_scale_tests

} // namespace rocks::ui
