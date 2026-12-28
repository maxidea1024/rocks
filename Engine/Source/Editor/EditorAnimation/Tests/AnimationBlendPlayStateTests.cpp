#include "../Private/Blend/Preview/AnimationBlendPlayState.h"
#include "../Private/Preview/AnimationPreviewClock.h"

#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// 블렌드 미리 보기의 재생 상태다(Docs/Design/AnimationBlend 10.11.4절). World 없이 규칙만 본다.
namespace animation_blend_play_state_tests_file {

using namespace rocks;
using namespace rocks::editor;

namespace {

constexpr double StepSeconds = AnimationPreviewClock::StepSeconds;
constexpr double FrameSeconds = 1.0 / 64.0;

bool IsClose(double value, double expected) noexcept {
    constexpr double Tolerance = 1.0e-9;
    return math::Abs(value - expected) <= Tolerance;
}

// last에 있고 한 바퀴가 1초인 블렌드의 프레임 하나다.
AnimationBlendPlayStep TakeAt(AnimationBlendPlayState& state, double last) noexcept {
    return state.Take(FrameSeconds, true, last, 1.0);
}

} // namespace

TEST(EditorAnimation_BlendPlayStateStartsPlayingInALoop) {
    AnimationBlendPlayState state;
    CHECK(state.IsPlaying() && state.IsLooping());
    CHECK(state.Direction() == AnimationPreviewDirection::Forward);
    const AnimationBlendPlayStep step = TakeAt(state, 0.25);
    CHECK(!step.position && step.isPlaying && step.isLooping && step.rate == 1.0f);
    CHECK(IsClose(step.seconds, FrameSeconds) && IsClose(state.Position(0.25, 1.0), 0.25));
}

// 방향은 배율만 바꾼다. 재생 중에 바꾸면 있던 자리에서 돌아선다.
TEST(EditorAnimation_BlendPlayStateDirection) {
    AnimationBlendPlayState state;
    state.Play(AnimationPreviewDirection::Reverse, 0.0);
    AnimationBlendPlayStep step = TakeAt(state, 0.0);
    CHECK(!step.position && step.isPlaying && step.rate == -1.0f);
    state.Play(AnimationPreviewDirection::Forward, 1.0);
    step = TakeAt(state, 1.0);
    CHECK(!step.position && step.isPlaying && step.rate == 1.0f);

    // 멈춰도 마지막 방향은 남는다.
    state.Play(AnimationPreviewDirection::Reverse, 0.5);
    state.Pause();
    step = TakeAt(state, 0.5);
    CHECK(!step.isPlaying && state.Direction() == AnimationPreviewDirection::Reverse);
    // 완화가 계속 가게 시간은 준다.
    CHECK(IsClose(step.seconds, FrameSeconds));
}

// 그 방향의 끝에 멈춰 있을 때만 반대쪽 끝에서 시작한다.
TEST(EditorAnimation_BlendPlayStatePlaysAgainFromTheEnd) {
    AnimationBlendPlayState state;
    state.Pause();
    state.Play(AnimationPreviewDirection::Forward, 1.0);
    AnimationBlendPlayStep step = TakeAt(state, 1.0);
    CHECK(step.position == Optional<double>(0.0) && step.isPlaying);

    state.Pause();
    state.Play(AnimationPreviewDirection::Reverse, 0.0);
    step = TakeAt(state, 0.0);
    CHECK(step.position == Optional<double>(1.0) && step.isPlaying);

    state.Pause();
    state.Play(AnimationPreviewDirection::Reverse, 1.0);
    CHECK(!TakeAt(state, 1.0).position);
    state.Pause();
    state.Play(AnimationPreviewDirection::Forward, 0.0);
    CHECK(!TakeAt(state, 0.0).position);
}

TEST(EditorAnimation_BlendPlayStateSeeksOnce) {
    AnimationBlendPlayState state;
    state.Seek(0.4);
    CHECK(!state.IsPlaying() && IsClose(state.Position(0.0, 1.0), 0.4));
    // 옮길 자리는 한 번만 준다. 그 뒤는 캐릭터의 자리다.
    CHECK(TakeAt(state, 0.0).position == Optional<double>(0.4));
    CHECK(!TakeAt(state, 0.4).position && IsClose(state.Position(0.7, 1.0), 0.7));

    // 가져가기 전에 재생해도 그 자리에서 시작한다.
    state.Seek(0.6);
    state.Play(AnimationPreviewDirection::Forward, state.Position(0.4, 1.0));
    const AnimationBlendPlayStep step = TakeAt(state, 0.4);
    CHECK(step.position == Optional<double>(0.6) && step.isPlaying);

    state.Seek(-2.0);
    CHECK(TakeAt(state, 0.5).position == Optional<double>(0.0));
    state.Seek(7.0);
    CHECK(TakeAt(state, 0.5).position == Optional<double>(1.0));

    // 유한하지 않은 자리는 재생도 멈추지 않는다.
    state.Play(AnimationPreviewDirection::Forward, 0.5);
    state.Seek(platform::PlatformMath::QuietNaN<double>());
    state.Seek(platform::PlatformMath::Infinity<double>());
    CHECK(state.IsPlaying() && !TakeAt(state, 0.5).position);
}

// 한 프레임은 1/30초다. 여러 번 누르면 쌓이고, 끝을 넘으면 반복일 때만 이어 간다.
TEST(EditorAnimation_BlendPlayStateSteps) {
    constexpr double Length = 2.0;
    constexpr double Moved = StepSeconds / Length;
    AnimationBlendPlayState state;
    state.Step(1);
    CHECK(!state.IsPlaying() && IsClose(state.Position(0.5, Length), 0.5 + Moved));
    state.Step(1);
    state.Step(-3);
    AnimationBlendPlayStep step = state.Take(FrameSeconds, true, 0.5, Length);
    REQUIRE(step.position);
    CHECK(IsClose(*step.position, 0.5 - Moved) && !step.isPlaying);
    CHECK(!state.Take(FrameSeconds, true, 0.5, Length).position);

    // 긁은 자리에서 간다. 긁으면 앞에 쌓인 것은 버린다.
    state.Step(5);
    state.Seek(0.2);
    state.Step(2);
    step = state.Take(FrameSeconds, true, 0.9, Length);
    REQUIRE(step.position);
    CHECK(IsClose(*step.position, 0.2 + 2.0 * Moved));

    state.Step(-1);
    CHECK(IsClose(state.Position(0.0, Length), 1.0 - Moved));
    state.SetLooping(false);
    CHECK(IsClose(state.Position(0.0, Length), 0.0));
    state.Step(2);
    CHECK(IsClose(state.Position(1.0, Length), 1.0));

    // 길이가 없으면 갈 곳이 없고, 쌓인 것도 남지 않는다.
    CHECK(IsClose(state.Position(0.3, 0.0), 0.3));
    CHECK(!state.Take(FrameSeconds, true, 0.3, 0.0).position);
    CHECK(!state.Take(FrameSeconds, true, 0.3, Length).position);
    // 긁은 자리는 길이가 없어도 준다.
    state.Seek(0.8);
    CHECK(state.Take(FrameSeconds, true, 0.3, 0.0).position == Optional<double>(0.8));
}

// 정확히 한 바퀴의 끝에 서면 처음으로 접지 않는다.
TEST(EditorAnimation_BlendPlayStateStepsOntoTheEnd) {
    AnimationBlendPlayState state;
    state.Seek(1.0);
    CHECK(IsClose(state.Position(0.0, 1.0), 1.0));
    state.Step(1);
    CHECK(IsClose(state.Position(0.0, 1.0), StepSeconds));
}

TEST(EditorAnimation_BlendPlayStateWithoutRealtime) {
    AnimationBlendPlayState state;
    const AnimationBlendPlayStep still = state.Take(FrameSeconds, false, 0.5, 1.0);
    CHECK(!still.isPlaying && state.IsPlaying() && IsClose(still.seconds, FrameSeconds));
    state.Seek(0.25);
    CHECK(state.Take(FrameSeconds, false, 0.5, 1.0).position == Optional<double>(0.25));
}

// 빠르기는 진행할 시간에만 곱한다.
TEST(EditorAnimation_BlendPlayStateSpeed) {
    AnimationBlendPlayState state;
    REQUIRE(state.SetSpeed(2.0));
    const AnimationBlendPlayStep step = TakeAt(state, 0.0);
    CHECK(IsClose(step.seconds, FrameSeconds * 2.0) && step.rate == 1.0f);
    CHECK(IsClose(state.AdvanceSeconds(FrameSeconds), FrameSeconds * 2.0));
    state.Step(1);
    CHECK(IsClose(state.Position(0.0, 1.0), StepSeconds));

    for (const double speed : {0.0, -1.0, platform::PlatformMath::QuietNaN<double>(),
                               platform::PlatformMath::Infinity<double>()}) {
        CHECK(state.SetSpeed(speed).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(IsClose(state.AdvanceSeconds(FrameSeconds), FrameSeconds * 2.0));
}

// 멎었던 프레임이 재생을 건너뛰지 않는다. 쓸 수 없는 시간은 0이다.
TEST(EditorAnimation_BlendPlayStateLimitsAFrame) {
    const AnimationBlendPlayState state{};
    CHECK(IsClose(state.AdvanceSeconds(5.0), AnimationPreviewClock::MaxFrameSeconds));
    CHECK(state.AdvanceSeconds(0.0) == 0.0 && state.AdvanceSeconds(-1.0) == 0.0);
    CHECK(state.AdvanceSeconds(platform::PlatformMath::QuietNaN<double>()) == 0.0);
    CHECK(state.AdvanceSeconds(platform::PlatformMath::Infinity<double>()) == 0.0);
}

} // namespace animation_blend_play_state_tests_file
