#include "../Private/Preview/AnimationPreviewClock.h"
#include "../Private/Preview/AnimationPreviewFloor.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// 미리 보기의 시계와 바닥 계산이다(Docs/Design/AnimationGraph 23.5절).
namespace animation_preview_clock_tests_file {

using namespace rocks;
using rocks::editor::AnimationPreviewClock;
using rocks::editor::PlaceOnPreviewFloor;
using rocks::editor::PreviewFloorPath;
using rocks::editor::WrapOntoPreviewFloor;

namespace {

constexpr double Frame = 1.0 / 64.0;
constexpr double Step = AnimationPreviewClock::StepSeconds;
constexpr double Radius = 1000.0;

bool Near(double value, double expected) noexcept {
    constexpr double Tolerance = 1.0e-9;
    return math::Abs(value - expected) <= Tolerance;
}

bool WrapsTo(Vec2d at, Vec2d expected) noexcept {
    constexpr double Tolerance = 1.0e-6;
    const Vec2d wrapped = WrapOntoPreviewFloor(at, Radius);
    return math::Abs(wrapped.x - expected.x) <= Tolerance &&
           math::Abs(wrapped.y - expected.y) <= Tolerance;
}

} // namespace

TEST(EditorAnimation_PreviewClockPlaysAndPauses) {
    AnimationPreviewClock clock;
    CHECK(!clock.IsPlaying() && clock.Speed() == 1.0);
    CHECK(clock.Take(Frame, true) == 0.0);

    clock.SetPlaying(true);
    CHECK(clock.Take(Frame, true) == Frame);
    // 창이 오래 멈췄다 돌아왔다.
    CHECK(clock.Take(5.0, true) == AnimationPreviewClock::MaxFrameSeconds);
    CHECK(clock.Take(0.0, true) == 0.0 && clock.Take(-Frame, true) == 0.0);
    CHECK(clock.Take(platform::PlatformMath::QuietNaN<double>(), true) == 0.0);
    // Realtime을 끄면 멈춘 것과 같지만 재생 상태는 그대로다.
    CHECK(clock.Take(Frame, false) == 0.0 && clock.IsPlaying());

    clock.SetPlaying(false);
    CHECK(clock.Take(Frame, true) == 0.0);
}

TEST(EditorAnimation_PreviewClockSteps) {
    AnimationPreviewClock clock;
    clock.SetPlaying(true);
    clock.Step();
    CHECK(!clock.IsPlaying());
    CHECK(Near(clock.Take(Frame, true), Step) && clock.Take(Frame, true) == 0.0);

    // 갱신 사이에 여러 번 누르면 모두 간다. 재생의 상한으로 자르지 않는다.
    constexpr int32 Presses = 5;
    for (int32 press = 0; press < Presses; ++press) {
        clock.Step();
    }

    static_assert(Presses * Step > AnimationPreviewClock::MaxFrameSeconds);
    CHECK(Near(clock.Take(Frame, true), Presses * Step));

    clock.Step();
    CHECK(Near(clock.Take(Frame, false), Step));

    // 재생을 누르면 쓰지 않은 것은 버린다.
    clock.Step();
    clock.SetPlaying(true);
    CHECK(clock.Take(Frame, true) == Frame);
}

TEST(EditorAnimation_PreviewClockSpeed) {
    AnimationPreviewClock clock;
    REQUIRE(clock.SetSpeed(2.0));
    clock.SetPlaying(true);
    CHECK(clock.Take(Frame, true) == Frame * 2.0);
    // 실제 시간을 자른 뒤에 곱한다.
    CHECK(Near(clock.Take(5.0, true), AnimationPreviewClock::MaxFrameSeconds * 2.0));
    clock.Step();
    CHECK(Near(clock.Take(Frame, true), Step * 2.0));

    for (const double speed : {0.0, -1.0, platform::PlatformMath::Infinity<double>(),
                               platform::PlatformMath::QuietNaN<double>()}) {
        CHECK(clock.SetSpeed(speed).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(clock.Speed() == 2.0);
}

TEST(EditorAnimation_PreviewFloorWraps) {
    // 안과 가장자리는 그대로다.
    CHECK(WrapsTo(Vec2d(0.0, 0.0), Vec2d(0.0, 0.0)));
    CHECK(WrapsTo(Vec2d(300.0, -400.0), Vec2d(300.0, -400.0)));
    CHECK(WrapsTo(Vec2d(Radius, 0.0), Vec2d(Radius, 0.0)));

    CHECK(WrapsTo(Vec2d(1010.0, 0.0), Vec2d(-990.0, 0.0)));
    CHECK(WrapsTo(Vec2d(-1010.0, 0.0), Vec2d(990.0, 0.0)));
    CHECK(WrapsTo(Vec2d(0.0, 1010.0), Vec2d(0.0, -990.0)));
    CHECK(WrapsTo(Vec2d(0.0, -1010.0), Vec2d(0.0, 990.0)));
    // 중심에서 1100이다. 축을 따로 감으면 허공으로 간다.
    CHECK(WrapsTo(Vec2d(660.0, 880.0), Vec2d(-540.0, -720.0)));

    // 지름보다 큰 걸음은 나머지만 간다.
    CHECK(WrapsTo(Vec2d(Radius * 7.0 + 10.0, 0.0), Vec2d(-990.0, 0.0)));

    // 바닥이 없다.
    const Vec2d away = WrapOntoPreviewFloor(Vec2d(5.0, 0.0), 0.0);
    CHECK(away.x == 5.0 && away.y == 0.0);
}

TEST(EditorAnimation_PreviewFloorCountsLaps) {
    CHECK(PlaceOnPreviewFloor(Vec2d(Radius, 0.0), Radius).laps == 0.0);
    CHECK(PlaceOnPreviewFloor(Vec2d(Radius + 10.0, 0.0), Radius).laps == 1.0);
    CHECK(PlaceOnPreviewFloor(Vec2d(0.0, -Radius * 3.0 + 10.0), Radius).laps == 1.0);
    CHECK(PlaceOnPreviewFloor(Vec2d(0.0, -Radius * 3.0 - 10.0), Radius).laps == 2.0);
    CHECK(PlaceOnPreviewFloor(Vec2d(Radius * 7.0 + 10.0, 0.0), Radius).laps == 4.0);
    CHECK(PlaceOnPreviewFloor(Vec2d(5.0, 0.0), 0.0).laps == 0.0);
}

// 바닥 밖에 있는 동안에도 가장자리를 넘을 때만 건너뛴 것이다.
TEST(EditorAnimation_PreviewFloorPathJumps) {
    PreviewFloorPath path;
    CHECK(!path.HasJumped());
    // 처음 놓는 자리는 이어진 것이 아니다.
    (void)path.Follow(Vec2d(0.0, 0.0), Radius, true);
    CHECK(path.HasJumped());
    (void)path.Follow(Vec2d(990.0, 0.0), Radius, true);
    CHECK(!path.HasJumped());
    const Vec2d over = path.Follow(Vec2d(1010.0, 0.0), Radius, true);
    CHECK(path.HasJumped() && Near(over.x, -990.0));
    const Vec2d after = path.Follow(Vec2d(1020.0, 0.0), Radius, true);
    CHECK(!path.HasJumped() && Near(after.x, -980.0));
    // 거꾸로 넘어도 같다.
    const Vec2d back = path.Follow(Vec2d(990.0, 0.0), Radius, true);
    CHECK(path.HasJumped() && Near(back.x, 990.0));

    (void)path.Follow(Vec2d(980.0, 0.0), Radius, false);
    CHECK(path.HasJumped());
    (void)path.Follow(Vec2d(970.0, 0.0), Radius, true);
    CHECK(!path.HasJumped());
    path.Forget();
    (void)path.Follow(Vec2d(960.0, 0.0), Radius, true);
    CHECK(path.HasJumped());

    // 접히지 않았으면 바닥의 크기가 바뀌어도 자리가 그대로다. 접힌 채로는 같은 바퀴여도 건너뛴다.
    constexpr double Wider = 1100.0;
    (void)path.Follow(Vec2d(960.0, 0.0), Wider, true);
    CHECK(!path.HasJumped());
    const Vec2d narrow = path.Follow(Vec2d(2500.0, 0.0), Radius, true);
    CHECK(path.HasJumped() && Near(narrow.x, 500.0));
    const Vec2d wide = path.Follow(Vec2d(2500.0, 0.0), Wider, true);
    CHECK(path.HasJumped() && Near(wide.x, 300.0));
    (void)path.Follow(Vec2d(2501.0, 0.0), Wider, true);
    CHECK(!path.HasJumped());
}

} // namespace animation_preview_clock_tests_file
