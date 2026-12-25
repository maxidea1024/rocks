#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>

// 다음 타이머 마감 시험이다(Docs/Design/UiToolkit 19.2절 펌프 수준 대기 — 호스트가 이것으로 대기
// 시간을 정한다). 시계는 주입해 결정적으로 진행한다.

namespace rocks::ui {

namespace {

double deadlineClock = 0;

double DeadlineClock() noexcept {
    return deadlineClock;
}

} // namespace

TEST(UiFramework_SecondsUntilNextTimerFollowsTimersAndFrames) {
    SystemAllocator allocator;
    deadlineClock = 10.0;
    Application app(allocator);
    app.SetClock(ClockFunction::CreateStatic(&DeadlineClock));
    // 타이머는 프레임 시각으로 등록된다(20.3절) — 프레임을 시작해 10초에 둔다.
    app.BeginFrame();
    auto root = SharedPtr<Element>::TryMake(allocator, allocator);
    REQUIRE(root);
    app.SetRoot(root.Value());
    // 타이머가 없으면 기다릴 마감이 없다.
    CHECK(app.SecondsUntilNextTimer() == NoTimerDeadline);
    auto timer =
        app.StartTimer(root.Value(), 0.5, Delegate<void()>::CreateLambda([]() noexcept {}));
    REQUIRE(timer);
    CHECK(app.SecondsUntilNextTimer() == 0.5);
    deadlineClock = 10.2;
    CHECK(math::Abs(app.SecondsUntilNextTimer() - 0.3) < 1.0e-9);
    // 지난 마감은 0이다.
    deadlineClock = 11.0;
    CHECK(app.SecondsUntilNextTimer() == 0);
    // 프레임 타이머(애니메이션)가 있으면 매 프레임 돈다.
    auto frame = app.StartFrameTimer(root.Value(),
                                     Delegate<void(double)>::CreateLambda([](double) noexcept {}));
    REQUIRE(frame);
    deadlineClock = 10.0;
    CHECK(app.SecondsUntilNextTimer() == 0);
    // 수명 토큰을 놓으면 그 타이머는 마감에서 빠진다.
    frame.Value() = {};
    timer.Value() = {};
    CHECK(app.SecondsUntilNextTimer() == NoTimerDeadline);
}

// owner가 루트 트리 밖이거나 사라진 타이머는 진행해도 실행되지 않으므로 대기 계산에서 빠진다
// (20.3절 — 닫힌 탭 내용을 페이지가 쥐고 있어 frame timer가 앱을 계속 깨우던 문제, 41.15절 4항).
TEST(UiFramework_SecondsUntilNextTimerSkipsOwnersOutsideTheTree) {
    SystemAllocator allocator;
    deadlineClock = 10.0;
    Application app(allocator);
    app.SetClock(ClockFunction::CreateStatic(&DeadlineClock));
    app.BeginFrame();
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto content = SharedPtr<Element>::TryMake(allocator, allocator);
    REQUIRE(root && content);
    REQUIRE(root.Value()->TryAddChild(content.Value()));
    app.SetRoot(root.Value());
    auto frame = app.StartFrameTimer(content.Value(),
                                     Delegate<void(double)>::CreateLambda([](double) noexcept {}));
    auto interval =
        app.StartTimer(content.Value(), 0.5, Delegate<void()>::CreateLambda([]() noexcept {}));
    REQUIRE(frame && interval);
    CHECK(app.SecondsUntilNextTimer() == 0);
    // 트리에서 떼면 두 타이머 모두 앱을 깨우지 않는다(수명 토큰은 아직 살아 있다).
    REQUIRE(root.Value()->RemoveChild(*content.Value()));
    CHECK(app.SecondsUntilNextTimer() == NoTimerDeadline);
    // 다시 붙이면 다시 본다.
    REQUIRE(root.Value()->TryAddChild(content.Value()));
    CHECK(app.SecondsUntilNextTimer() == 0);
    // owner가 사라져도 빠진다.
    REQUIRE(root.Value()->RemoveChild(*content.Value()));
    content.Value() = {};
    CHECK(app.SecondsUntilNextTimer() == NoTimerDeadline);
    // 루트가 없으면 진행하지 않으므로 기다릴 타이머도 없다.
    auto other = SharedPtr<Element>::TryMake(allocator, allocator);
    REQUIRE(other);
    REQUIRE(root.Value()->TryAddChild(other.Value()));
    auto kept =
        app.StartTimer(other.Value(), 0.5, Delegate<void()>::CreateLambda([]() noexcept {}));
    REQUIRE(kept);
    CHECK(app.SecondsUntilNextTimer() == 0.5);
    app.SetRoot({});
    CHECK(app.SecondsUntilNextTimer() == NoTimerDeadline);
}

// owner가 다른 창으로 옮겨 가면 타이머도 따라간다(20.3절 — 뗀 탭의 편집기가 갱신을 멈추던 문제).
TEST(UiFramework_TimersFollowOwnerToAnotherApplication) {
    SystemAllocator allocator;
    ManualClock firstClock;
    ManualClock secondClock;
    secondClock.Advance(100.0);
    auto content = SharedPtr<Element>::TryMake(allocator, allocator);
    auto firstRoot = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto secondRoot = SharedPtr<Overlay>::TryMake(allocator, allocator);
    REQUIRE(content && firstRoot && secondRoot);
    REQUIRE(firstRoot.Value()->TryAddChild(content.Value()));
    Application second(allocator);
    second.SetClock(secondClock.Function());
    second.SetRoot(secondRoot.Value());
    second.BeginFrame();
    int frames = 0;
    double total = 0;
    int fired = 0;
    SharedPtr<UiTimer> frame;
    SharedPtr<UiTimer> interval;
    const auto step = [](Application& app, ManualClock& clock, double seconds) noexcept {
        clock.Advance(seconds);
        app.BeginFrame();
        return static_cast<bool>(app.PrepareLayout(Geometry::Root({10, 10}, {}), 1));
    };
    {
        Application first(allocator);
        first.SetClock(firstClock.Function());
        first.SetRoot(firstRoot.Value());
        first.BeginFrame();
        auto madeFrame = first.StartFrameTimer(
            content.Value(), Delegate<void(double)>::CreateLambda([&](double elapsed) noexcept {
                ++frames;
                total += elapsed;
            }));
        auto madeInterval = first.StartTimer(
            content.Value(), 0.5, Delegate<void()>::CreateLambda([&]() noexcept { ++fired; }));
        REQUIRE(madeFrame && madeInterval);
        frame = madeFrame.Value();
        interval = madeInterval.Value();
        REQUIRE(step(first, firstClock, 0.1));
        CHECK(frames == 1 && fired == 0);

        // 두 창이 다 있을 때 옮긴다. 옛 창은 더 돌리지도 깨지도 않는다.
        REQUIRE(firstRoot.Value()->RemoveChild(*content.Value()));
        REQUIRE(secondRoot.Value()->TryAddChild(content.Value()));
        REQUIRE(step(first, firstClock, 0.1));
        CHECK(frames == 1 && first.SecondsUntilNextTimer() == NoTimerDeadline);
        CHECK(!first.RescheduleTimer(*interval, 0.5));
        CHECK(second.SecondsUntilNextTimer() == 0);
        // 옮긴 뒤 첫 진행은 0이고 그 프레임부터 이어진다.
        total = 0;
        REQUIRE(step(second, secondClock, 0.1));
        CHECK(frames == 2 && total == 0);
        REQUIRE(step(second, secondClock, 0.1));
        CHECK(frames == 3 && math::Abs(total - 0.1) < 1.0e-9);

        // 되돌려 붙인다. 이번에는 붙기 전에 돌리던 창이 사라진다.
        REQUIRE(secondRoot.Value()->RemoveChild(*content.Value()));
        REQUIRE(firstRoot.Value()->TryAddChild(content.Value()));
        CHECK(second.SecondsUntilNextTimer() == NoTimerDeadline);
        REQUIRE(firstRoot.Value()->RemoveChild(*content.Value()));
    }

    REQUIRE(secondRoot.Value()->TryAddChild(content.Value()));
    // 0.5초 가운데 첫 창에서 0.1초, 둘째 창에서 0.1초가 지났다.
    CHECK(fired == 0);
    frame = {};
    CHECK(second.SecondsUntilNextTimer() == 0);
    REQUIRE(step(second, secondClock, 0.1));
    CHECK(fired == 0 && math::Abs(second.SecondsUntilNextTimer() - 0.3) < 1.0e-9);
    REQUIRE(second.RescheduleTimer(*interval, 0.05));
    REQUIRE(step(second, secondClock, 0.1));
    CHECK(fired == 1);
}

// 떼어 만든 창은 첫 프레임을 열기 전에 내용을 받는다. 그 창의 시계가 얼마든 남은 시간을 지킨다.
TEST(UiFramework_TimersKeepRemainingTimeInWindowWithoutFrame) {
    SystemAllocator allocator;
    ManualClock firstClock;
    ManualClock secondClock;
    secondClock.Advance(1000.0);
    auto content = SharedPtr<Element>::TryMake(allocator, allocator);
    auto firstRoot = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto secondRoot = SharedPtr<Overlay>::TryMake(allocator, allocator);
    REQUIRE(content && firstRoot && secondRoot);
    REQUIRE(firstRoot.Value()->TryAddChild(content.Value()));
    Application first(allocator);
    Application second(allocator);
    first.SetClock(firstClock.Function());
    second.SetClock(secondClock.Function());
    first.SetRoot(firstRoot.Value());
    second.SetRoot(secondRoot.Value());
    first.BeginFrame();
    int kept = 0;
    int moved = 0;
    auto keptTimer = first.StartTimer(
        content.Value(), 0.5, Delegate<void()>::CreateLambda([&kept]() noexcept { ++kept; }));
    auto movedTimer = first.StartTimer(
        content.Value(), 0.5, Delegate<void()>::CreateLambda([&moved]() noexcept { ++moved; }));
    REQUIRE(keptTimer && movedTimer);
    REQUIRE(firstRoot.Value()->RemoveChild(*content.Value()));
    REQUIRE(secondRoot.Value()->TryAddChild(content.Value()));
    // 첫 프레임 전에 다시 맞춘 간격도 첫 프레임부터 센다.
    REQUIRE(second.RescheduleTimer(*movedTimer.Value(), 0.25));
    const auto step = [&second, &secondClock](double seconds) noexcept {
        secondClock.Advance(seconds);
        second.BeginFrame();
        return static_cast<bool>(second.PrepareLayout(Geometry::Root({10, 10}, {}), 1));
    };
    REQUIRE(step(0));
    CHECK(kept == 0 && moved == 0);
    REQUIRE(step(0.3));
    CHECK(kept == 0 && moved == 1);
    REQUIRE(step(0.15));
    CHECK(kept == 0);
    REQUIRE(step(0.1));
    CHECK(kept == 1);
}

// 콜백이 owner를 다른 창으로 옮기고 그 창의 프레임을 안에서 돌려도 같은 콜백에 겹쳐 들어가지
// 않는다.
TEST(UiFramework_TimerCallbackDoesNotReenterAfterMove) {
    SystemAllocator allocator;
    ManualClock clock;
    auto content = SharedPtr<Element>::TryMake(allocator, allocator);
    auto firstRoot = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto secondRoot = SharedPtr<Overlay>::TryMake(allocator, allocator);
    REQUIRE(content && firstRoot && secondRoot);
    REQUIRE(firstRoot.Value()->TryAddChild(content.Value()));
    Application first(allocator);
    Application second(allocator);
    first.SetClock(clock.Function());
    second.SetClock(clock.Function());
    first.SetRoot(firstRoot.Value());
    second.SetRoot(secondRoot.Value());
    first.BeginFrame();
    struct Bench {
        Application& second;
        Element& content;
        SharedPtr<Element> shared;
        Overlay& from;
        Overlay& to;
        int calls = 0;
        int depth = 0;
        int deepest = 0;
        bool moved = false;
    } bench{second, *content.Value(), content.Value(), *firstRoot.Value(), *secondRoot.Value()};
    auto timer = first.StartFrameTimer(
        content.Value(), Delegate<void(double)>::CreateLambda([&bench](double) noexcept {
            ++bench.calls;
            ++bench.depth;
            bench.deepest = math::Max(bench.deepest, bench.depth);
            if (!bench.moved) {
                bench.moved = bench.from.RemoveChild(bench.content) &&
                              static_cast<bool>(bench.to.TryAddChild(bench.shared));
                bench.second.BeginFrame();
                CHECK(bench.second.PrepareLayout(Geometry::Root({10, 10}, {}), 1));
            }

            --bench.depth;
        }));
    REQUIRE(timer);
    clock.Advance(0.1);
    first.BeginFrame();
    REQUIRE(first.PrepareLayout(Geometry::Root({10, 10}, {}), 1));
    CHECK(bench.moved && bench.calls == 1 && bench.deepest == 1);
    clock.Advance(0.1);
    second.BeginFrame();
    REQUIRE(second.PrepareLayout(Geometry::Root({10, 10}, {}), 1));
    CHECK(bench.calls == 2);
}

// 콜백에서 타이머를 걸거나 놓아도 도는 목록이 깨지지 않는다.
TEST(UiFramework_TimersMayChangeWhileRunning) {
    SystemAllocator allocator;
    ManualClock clock;
    Application app(allocator);
    app.SetClock(clock.Function());
    auto root = SharedPtr<Element>::TryMake(allocator, allocator);
    REQUIRE(root);
    app.SetRoot(root.Value());
    app.BeginFrame();
    struct Timers {
        SharedPtr<UiTimer> first;
        SharedPtr<UiTimer> second;
        SharedPtr<UiTimer> added;
        int firstCalls = 0;
        int secondCalls = 0;
        int addedCalls = 0;
    } state;
    auto madeFirst = app.StartFrameTimer(
        root.Value(), Delegate<void(double)>::CreateLambda([&app, &root, &state](double) noexcept {
            ++state.firstCalls;
            auto made = app.StartFrameTimer(root.Value(),
                                            Delegate<void(double)>::CreateLambda(
                                                [&state](double) noexcept { ++state.addedCalls; }));
            CHECK(made);
            state.added = made ? made.Value() : SharedPtr<UiTimer>{};
            // 자기와 바로 다음 타이머를 놓는다.
            state.first = {};
            state.second = {};
        }));
    auto madeSecond = app.StartFrameTimer(
        root.Value(),
        Delegate<void(double)>::CreateLambda([&state](double) noexcept { ++state.secondCalls; }));
    REQUIRE(madeFirst && madeSecond);
    state.first = Move(madeFirst.Value());
    state.second = Move(madeSecond.Value());
    const auto viewport = Geometry::Root({10, 10}, {});
    REQUIRE(app.PrepareLayout(viewport, 1));
    CHECK(state.firstCalls == 1 && state.secondCalls == 0 && state.addedCalls == 0);
    clock.Advance(0.1);
    app.BeginFrame();
    REQUIRE(app.PrepareLayout(viewport, 1));
    CHECK(state.firstCalls == 1 && state.secondCalls == 0 && state.addedCalls == 1);
}

} // namespace rocks::ui
