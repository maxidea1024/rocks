#include "CurveViewTestBench.h"

#include <ToolElements/Time/PlayheadOverlay.h>
#include <ToolElements/Time/TimeRuler.h>
#include <ToolElements/Time/TimeScale.h>

#include <Base/InitializerList.h>

// 시간 눈금 줄과 재생 위치 선이다(Docs/Design/UiToolkit 53.12.8절).

namespace rocks::ui {

namespace time_ruler_tests {

using curve_test_support::EditLog;
using curve_test_support::Near;

// 400 px 너비에 0–10초, 10 fps다: 1초 = 40 px, 한 프레임 = 4 px.
struct RulerBench {
    SystemAllocator allocator;
    Application app{allocator};
    EditLog log;
    SharedPtr<TimeScale> scale;
    SharedPtr<TimeRuler> ruler;
    double scrubbed = -1;
    int32 interactive = 0;
    int32 final = 0;
    int32 evaluated = 0;
    int32 rangeInteractive = 0;
    int32 rangeFinal = 0;
    double clicked = -1;

    bool Make() noexcept {
        auto shaper = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
        auto host = SharedPtr<Overlay>::TryMake(allocator, allocator);
        auto axis = SharedPtr<TimeScale>::TryMake(allocator, allocator);
        if (!shaper || !host || !axis) {
            return false;
        }

        scale = axis.Value();
        auto made = SharedPtr<TimeRuler>::TryMake(allocator, allocator, shaper.Value());
        if (!made ||
            !scale->SetFormat({TimeDisplay::Frames, FrameRate::TryCreate(10, 1).Value()}) ||
            !scale->SetRange({0, 10}) || !scale->SetPlayRange(Interval<double>(1, 9)) ||
            !made.Value()->Initialize({.scale = scale, .fontSize = 8, .listener = &log}) ||
            !host.Value()->TryAddChild(made.Value())) {
            return false;
        }

        ruler = made.Value();
        ruler->SetOnScrub(TimeRuler::ScrubHandler::CreateLambda(
            [this](double time, EditChange change, bool evaluate) noexcept {
                scrubbed = time;
                ++(change == EditChange::Interactive ? interactive : final);
                evaluated += evaluate ? 1 : 0;
            }));
        ruler->SetOnPlayRangeChanged(TimeRuler::RangeHandler::CreateLambda(
            [this](const Interval<double>&, EditChange change) noexcept {
                CHECK(log.open);
                ++(change == EditChange::Interactive ? rangeInteractive : rangeFinal);
            }));
        ruler->SetOnRightClick(TimeRuler::ClickHandler::CreateLambda(
            [this](const PointerEvent&, double time) noexcept { clicked = time; }));
        app.SetRoot(host.Value());
        return Paint();
    }

    bool Paint() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root({400, 30}, {}), 1));
    }

    bool Send(PointerEventType type, float x, input::MouseButton button = input::MouseButton::Left,
              float wheel = 0) noexcept {
        PointerEvent event{type, {x, 15}};
        event.button = button;
        event.wheel = wheel;
        return static_cast<bool>(app.RoutePointer(event)) && Paint();
    }

    bool Drag(float from, float to, input::MouseButton button = input::MouseButton::Left) noexcept {
        return Send(PointerEventType::Down, from, button) &&
               Send(PointerEventType::Move, to, button) && Send(PointerEventType::Up, to, button);
    }

    bool Key(input::Key key, bool down = true) noexcept {
        return static_cast<bool>(app.RouteKey(0, down ? input::InputEvent::KeyDown(key)
                                                      : input::InputEvent::KeyUp(key)));
    }

    bool Tap(input::Key key) noexcept {
        return Key(key) && Key(key, false) && Paint();
    }
};

TEST(ToolElements_TimeRulerScrubs) {
    RulerBench bench;
    REQUIRE(bench.Make());
    // 누르기만 하면 옮기지 않고, 놓으면 그 자리의 프레임이다.
    REQUIRE(bench.Send(PointerEventType::Down, 201));
    CHECK(bench.scale->CurrentTime() == 0);
    REQUIRE(bench.Send(PointerEventType::Up, 201));
    CHECK(Near(bench.scale->CurrentTime(), 5) && bench.final == 1 && bench.interactive == 0);

    // 끄는 동안과 놓은 때를 따로 알린다. 화면 밖으로 끌면 끝에서 멈춘다.
    REQUIRE(bench.Send(PointerEventType::Down, 100));
    REQUIRE(bench.Send(PointerEventType::Move, 121));
    CHECK(bench.ruler->IsScrubbing() && Near(bench.scrubbed, 3) && bench.interactive == 1);
    REQUIRE(bench.Send(PointerEventType::Move, 900));
    CHECK(Near(bench.scrubbed, 10));
    REQUIRE(bench.Send(PointerEventType::Up, 160));
    CHECK(Near(bench.scrubbed, 4) && bench.final == 2 && bench.evaluated == 4);

    // Esc는 처음 시간으로 돌린다.
    REQUIRE(bench.Send(PointerEventType::Down, 200));
    REQUIRE(bench.Send(PointerEventType::Move, 240));
    REQUIRE(bench.Tap(input::Key::Escape));
    CHECK(Near(bench.scale->CurrentTime(), 4) && Near(bench.scrubbed, 4) && bench.final == 3);
    REQUIRE(bench.Send(PointerEventType::Up, 240));
    CHECK(bench.final == 3);

    // 가운데 단추는 평가하지 않는다.
    bench.evaluated = 0;
    REQUIRE(bench.Drag(200, 280, input::MouseButton::Middle));
    CHECK(Near(bench.scale->CurrentTime(), 7) && !bench.scale->IsEvaluated());
    CHECK(bench.evaluated == 0 && bench.log.begun == 0);

    // 가운데 긁기를 취소해도 화면은 그대로 두고, 왼쪽 긁기를 취소하면 처음 시간으로 되돌린다.
    REQUIRE(bench.Send(PointerEventType::Down, 200, input::MouseButton::Middle));
    REQUIRE(bench.Send(PointerEventType::Move, 240, input::MouseButton::Middle));
    REQUIRE(bench.Tap(input::Key::Escape));
    CHECK(Near(bench.scale->CurrentTime(), 7) && bench.evaluated == 0);
    CHECK(!bench.scale->IsEvaluated());
    REQUIRE(bench.Send(PointerEventType::Up, 240, input::MouseButton::Middle));
    REQUIRE(bench.Send(PointerEventType::Down, 200));
    REQUIRE(bench.Send(PointerEventType::Move, 240));
    REQUIRE(bench.Tap(input::Key::Escape));
    CHECK(Near(bench.scale->CurrentTime(), 7) && bench.evaluated == 2);
    CHECK(bench.scale->IsEvaluated());
    REQUIRE(bench.Send(PointerEventType::Up, 240));
}

TEST(ToolElements_TimeRulerMovesRangeEnds) {
    RulerBench bench;
    REQUIRE(bench.Make());
    CHECK(bench.ruler->HitTest({42, 5}) == TimeRulerPart::PlayStart);
    CHECK(bench.ruler->HitTest({358, 5}) == TimeRulerPart::PlayEnd);
    CHECK(bench.ruler->HitTest({3, 5}) == TimeRulerPart::Playhead);
    CHECK(bench.ruler->HitTest({200, 5}) == TimeRulerPart::Ruler);
    CHECK(bench.ruler->HitTest({200, 40}) == TimeRulerPart::None);

    // 잡은 자리와 끝의 차이는 그대로다.
    REQUIRE(bench.Drag(43, 83));
    CHECK(Near(bench.scale->PlayRange()->min, 2) && Near(bench.scale->PlayRange()->max, 9));
    CHECK(bench.log.kept == 1 && bench.rangeFinal == 1 && bench.final == 0);
    // Shift면 길이를 지키고 옮긴다.
    REQUIRE(bench.Key(input::Key::LeftShift));
    REQUIRE(bench.Drag(357, 317));
    REQUIRE(bench.Key(input::Key::LeftShift, false));
    CHECK(Near(bench.scale->PlayRange()->min, 1) && Near(bench.scale->PlayRange()->max, 8));
    // 반대쪽 끝을 넘지 못한다.
    REQUIRE(bench.Drag(43, 390));
    CHECK(Near(bench.scale->PlayRange()->min, 7.9) && Near(bench.scale->PlayRange()->max, 8));

    // 취소하면 처음 범위다.
    REQUIRE(bench.scale->SetPlayRange(Interval<double>(1, 9)));
    REQUIRE(bench.Send(PointerEventType::Down, 43));
    REQUIRE(bench.Send(PointerEventType::Move, 120));
    CHECK(!Near(bench.scale->PlayRange()->min, 1));
    REQUIRE(bench.Tap(input::Key::Escape));
    CHECK(Near(bench.scale->PlayRange()->min, 1) && bench.log.dropped == 1);
    REQUIRE(bench.Send(PointerEventType::Up, 120));

    // 문턱보다 적게 움직이면 클릭이다.
    REQUIRE(bench.Drag(43, 46));
    CHECK(Near(bench.scale->PlayRange()->min, 1) && bench.log.begun == 4 && bench.final == 1);

    // 선택 범위가 먼저 잡히고, 잠근 재생 범위는 잡히지 않는다.
    REQUIRE(bench.scale->SetSelectionRange(Interval<double>(6, 9)));
    CHECK(bench.ruler->HitTest({358, 5}) == TimeRulerPart::SelectionEnd);
    REQUIRE(bench.scale->SetSelectionRange({}));
    bench.scale->SetCurrentTime(5);
    bench.ruler->SetPlayRangeLocked(true);
    CHECK(bench.ruler->HitTest({43, 5}) == TimeRulerPart::Ruler);
}

TEST(ToolElements_TimeRulerFollowsOnePointer) {
    RulerBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Send(PointerEventType::Down, 100));
    REQUIRE(bench.Send(PointerEventType::Move, 120));
    PointerEvent other{PointerEventType::Up, {300, 15}};
    other.pointerId = 2;
    other.source = PointerSource::Touch;
    CHECK(bench.ruler->OnPointerEvent(other).handled);
    bench.ruler->OnPointerCaptureLost(PointerSource::Touch, 0, 2);
    CHECK(bench.ruler->IsScrubbing() && Near(bench.scrubbed, 3) && bench.final == 0);
    REQUIRE(bench.Send(PointerEventType::Up, 120));
    CHECK(bench.final == 1);

    // 범위를 제자리로 돌려놓으면 기록하지 않는다.
    REQUIRE(bench.Send(PointerEventType::Down, 43));
    REQUIRE(bench.Send(PointerEventType::Move, 83));
    REQUIRE(bench.Send(PointerEventType::Up, 43));
    CHECK(Near(bench.scale->PlayRange()->min, 1));
    CHECK(bench.log.begun == 1 && bench.log.dropped == 1 && bench.log.kept == 0);
}

TEST(ToolElements_TimeRulerNavigates) {
    RulerBench bench;
    REQUIRE(bench.Make());
    // 수정 키 없는 휠은 부모 몫이다.
    REQUIRE(bench.Send(PointerEventType::Wheel, 200, input::MouseButton::Left, 1));
    CHECK(Near(bench.scale->Range().Size(), 10));
    REQUIRE(bench.Key(input::Key::LeftControl));
    REQUIRE(bench.Send(PointerEventType::Wheel, 100, input::MouseButton::Left, 1));
    CHECK(Near(bench.scale->Range().min, 0.5) && Near(bench.scale->Range().max, 8.5));

    // Ctrl+왼쪽으로 끈 범위로 확대하고, 왼쪽으로 끌면 돌아온다.
    REQUIRE(bench.scale->SetRange({0, 10}));
    REQUIRE(bench.Drag(100, 200));
    CHECK(Near(bench.scale->Range().min, 2.5) && Near(bench.scale->Range().max, 5));
    REQUIRE(bench.Drag(200, 100));
    CHECK(Near(bench.scale->Range().min, 0) && Near(bench.scale->Range().max, 10));
    REQUIRE(bench.Key(input::Key::LeftControl, false));
    CHECK(bench.scale->CurrentTime() == 0);

    REQUIRE(bench.Key(input::Key::LeftShift));
    REQUIRE(bench.Send(PointerEventType::Wheel, 100, input::MouseButton::Left, -1));
    REQUIRE(bench.Key(input::Key::LeftShift, false));
    CHECK(Near(bench.scale->Range().min, 1));

    // 오른쪽 끌기는 내용이 커서를 따라간다. 끌지 않으면 클릭이다.
    REQUIRE(bench.Drag(200, 240, input::MouseButton::Right));
    CHECK(Near(bench.scale->Range().min, 0) && bench.clicked == -1);
    REQUIRE(bench.Drag(100, 100, input::MouseButton::Right));
    CHECK(Near(bench.clicked, 2.5) && bench.final == 0);
}

TEST(ToolElements_TimeRulerKeysAndTicks) {
    RulerBench bench;
    REQUIRE(bench.Make());
    CHECK(!bench.ruler->Ticks().IsEmpty() && bench.ruler->Ticks()[0].major);
    REQUIRE(bench.Drag(200, 200));
    REQUIRE(bench.Tap(input::Key::Right));
    CHECK(Near(bench.scale->CurrentTime(), 5.1));
    REQUIRE(bench.Tap(input::Key::Left));
    REQUIRE(bench.Tap(input::Key::Left));
    CHECK(Near(bench.scale->CurrentTime(), 4.9));
    REQUIRE(bench.Tap(input::Key::Home));
    CHECK(Near(bench.scale->CurrentTime(), 1));
    REQUIRE(bench.Tap(input::Key::End));
    CHECK(Near(bench.scale->CurrentTime(), 8.9) && bench.interactive == 0);

    // 쓰지 않는 화살표는 초점을 옮기지 않고 밖의 단축키로 보낸다.
    const input::InputEvent up = input::InputEvent::KeyDown(input::Key::Up);
    CHECK(!bench.ruler->OnKeyEvent(KeyEvent{.input = up, .navigation = FocusDirection::Up})
               .IsHandled());

    // 끄면 키를 위로 넘긴다. 긁기는 그대로다.
    bench.ruler->SetHandlesPlayheadKeys(false);
    const double time = bench.scale->CurrentTime();
    for (const input::Key key :
         {input::Key::Right, input::Key::Left, input::Key::Home, input::Key::End}) {
        const input::InputEvent down = input::InputEvent::KeyDown(key);
        CHECK(!bench.ruler->OnKeyEvent(KeyEvent{.input = down}).IsHandled());
        CHECK(bench.scale->CurrentTime() == time);
    }

    REQUIRE(bench.Drag(200, 200));
    CHECK(Near(bench.scale->CurrentTime(), 5));
}

TEST(ToolElements_PlayheadOverlayFollowsTheTime) {
    SystemAllocator allocator;
    Application app(allocator);
    auto shaper = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
    auto host = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto scale = SharedPtr<TimeScale>::TryMake(allocator, allocator);
    auto line = SharedPtr<PlayheadOverlay>::TryMake(allocator, allocator);
    REQUIRE(shaper && host && scale && line);
    REQUIRE(scale.Value()->SetFormat({TimeDisplay::Frames, FrameRate::TryCreate(10, 1).Value()}));
    REQUIRE(scale.Value()->SetRange({0, 10}));
    CHECK(line.Value()->Initialize({}).Error() == ErrorCode::InvalidArgument);
    REQUIRE(line.Value()->Initialize(
        {.scale = scale.Value(), .handleShaper = shaper.Value(), .fontSize = 8}));
    REQUIRE(host.Value()->TryAddChild(line.Value()));
    app.SetRoot(host.Value());
    const auto paint = [&]() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root({400, 30}, {}), 1));
    };
    REQUIRE(paint());
    scale.Value()->SetCurrentTime(2.5);
    REQUIRE(paint());
    CHECK(line.Value()->LineX() == 100 && line.Value()->TimeText() == "25");
    REQUIRE(scale.Value()->SetRange({2, 3}));
    REQUIRE(paint());
    CHECK(line.Value()->LineX() == 200);

    // 선이 사라진 뒤에도 축은 쓸 수 있다.
    app.SetRoot({});
    REQUIRE(host.Value()->RemoveChild(*line.Value()));
    line.Value().Reset();
    scale.Value()->SetCurrentTime(1);
}

} // namespace time_ruler_tests

} // namespace rocks::ui
