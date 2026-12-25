#include <AnimationRuntime/Blend/AnimationBlendInputSmoother.h>
#include <AnimationRuntime/Blend/AnimationBlendRateScale.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// AB3 시험이다(Docs/Design/AnimationBlend 5.1, 5.3절): 입력 완화와 재생 속도 맞추기. 기준값은 UE의
// 식(AnimInterpFilter.cpp, UnrealMathUtility.h)을 따로 옮겨 구했다.
namespace rocks::test {
namespace blend_input_smoother_tests_file {

namespace {

using Smoothing = AnimationBlendSmoothing;

// 이진수로 정확한 진행 시간이라 완화 시간의 끝에 걸린 기록이 반올림으로 빠지지 않는다.
constexpr double Step = 1.0 / 64.0;
constexpr double WindowSeconds = 0.5;
constexpr double ValueTolerance = 1.0e-5;

AnimationBlendAxis Axis(Smoothing smoothing, float max = 1000.0f) noexcept {
    AnimationBlendAxis axis;
    axis.min = 0.0f;
    axis.max = max;
    axis.smoothing = smoothing;
    axis.smoothingTime = static_cast<float>(WindowSeconds);
    return axis;
}

// 축 하나의 완화다.
struct Smoother {
    Smoother(Allocator& allocator, const AnimationBlendAxis& axisToUse) noexcept
        : axis(axisToUse), smoother(allocator), ready(smoother.Initialize(Axes()).IsOk()) {
    }

    Span<const AnimationBlendAxis> Axes() const noexcept {
        return Span<const AnimationBlendAxis>(&axis, 1);
    }

    double Advance(double input, double deltaSeconds = Step) noexcept {
        return smoother.Advance(Axes(), Vec2d(input, 0.0), deltaSeconds).x;
    }

    AnimationBlendAxis axis;
    AnimationBlendInputSmoother smoother;
    bool ready = false;
};

constexpr uint32 CheckedSteps[] = {1, 8, 20, 40, 64};
constexpr usize CheckCount = sizeof(CheckedSteps) / sizeof(CheckedSteps[0]);

// 20에서 시작해 80으로 가며 CheckedSteps번째 값을 expected와 비교한다.
bool Follows(Allocator& allocator, const AnimationBlendAxis& axis,
             const double (&expected)[CheckCount]) noexcept {
    Smoother smoother(allocator, axis);
    if (!smoother.ready || smoother.Advance(20.0) != 20.0) {
        return false;
    }

    uint32 step = 0;
    for (usize at = 0; at < CheckCount; ++at) {
        double value = 0.0;
        for (; step < CheckedSteps[at]; ++step) {
            value = smoother.Advance(80.0);
        }

        if (!Near(value, expected[at], ValueTolerance)) {
            return false;
        }
    }

    return true;
}

AnimationBlendAxis WithSpeed(AnimationBlendAxis axis, float maxSpeed) noexcept {
    axis.maxSpeed = maxSpeed;
    return axis;
}

AnimationBlendAxis Spring(float dampingRatio, float max = 1000.0f) noexcept {
    AnimationBlendAxis axis = Axis(Smoothing::Spring, max);
    axis.dampingRatio = dampingRatio;
    return axis;
}

} // namespace

// 여섯 방식의 값이 UE의 식과 같다.
TEST(BlendInputSmoother_MatchesUe) {
    SystemAllocator allocator;
    CHECK(Follows(allocator, Axis(Smoothing::Average), {50.0, 73.333333, 77.142857, 80.0, 80.0}));
    CHECK(
        Follows(allocator, Axis(Smoothing::Linear), {50.47619, 74.285714, 78.441558, 80.0, 80.0}));
    CHECK(
        Follows(allocator, Axis(Smoothing::Cubic), {50.000458, 73.408534, 77.692523, 80.0, 80.0}));
    CHECK(Follows(allocator, Axis(Smoothing::EaseInOut), {20.0, 67.848101, 76.25974, 80.0, 80.0}));
    CHECK(Follows(allocator, Axis(Smoothing::Exponential),
                  {24.903013, 49.6636, 69.093554, 78.017491, 79.743756}));
    CHECK(Follows(allocator, WithSpeed(Axis(Smoothing::Exponential), 120.0f),
                  {21.875, 35.0, 57.5, 75.910083, 79.471369}));
    CHECK(Follows(allocator, Spring(1.0f), {20.786203, 43.699681, 71.211694, 79.48116, 79.986672}));
    CHECK(
        Follows(allocator, Spring(0.25f), {20.853177, 58.598496, 106.237938, 68.779637, 82.65901}));
    CHECK(
        Follows(allocator, Spring(0.0f), {20.863824, 67.395281, 138.040688, 27.709286, 87.328473}));
    CHECK(Follows(allocator, Spring(2.0f), {20.71158, 35.202887, 54.113902, 69.633659, 76.543028}));
    CHECK(Follows(allocator, WithSpeed(Spring(1.0f), 150.0f),
                  {20.786203, 36.857003, 63.881906, 78.837544, 79.967731}));
    CHECK(Follows(allocator, Spring(0.25f, 100.0f),
                  {20.853177, 58.598496, 96.002086, 73.6944, 80.556598}));
}

// 완화 시간이 0인 축은 입력 그대로다. 두 축은 서로 영향을 주지 않는다.
TEST(BlendInputSmoother_AxesAreIndependent) {
    SystemAllocator allocator;
    AnimationBlendAxis axes[2] = {Axis(Smoothing::Average), Axis(Smoothing::Exponential)};
    axes[0].smoothingTime = 0.0f;
    const Span<const AnimationBlendAxis> view(axes, 2);
    AnimationBlendInputSmoother smoother(allocator);
    REQUIRE(smoother.Initialize(view));
    CHECK(smoother.Advance(view, Vec2d(1500.0, 20.0), Step) == Vec2d(1500.0, 20.0));
    const Vec2d next = smoother.Advance(view, Vec2d(-3.0, 80.0), Step);
    CHECK(next.x == -3.0 && Near(next.y, 24.903013, ValueTolerance));

    // 완화하지 않는 축은 진행 시간이 0이어도 지금 입력이다.
    const Vec2d still = smoother.Advance(view, Vec2d(7.0, 500.0), 0.0);
    CHECK(still.x == 7.0 && still.y == next.y);

    // 축이 하나면 y는 0이다.
    Smoother single(allocator, Axis(Smoothing::Spring));
    REQUIRE(single.ready);
    CHECK(single.smoother.Advance(single.Axes(), Vec2d(5.0, 9.0), Step) == Vec2d(5.0, 0.0));
}

// 진행하지 않은 평가는 상태를 만들지 않는다. 처음 진행한 입력에서 시작하고, Reset 뒤도 같다.
TEST(BlendInputSmoother_Start) {
    SystemAllocator allocator;
    for (uint32 method = 0; method < AnimationBlendSmoothingCount; ++method) {
        Smoother smoother(allocator, Axis(static_cast<Smoothing>(method)));
        REQUIRE(smoother.ready);
        CHECK(smoother.Advance(0.0, 0.0) == 0.0 && smoother.Advance(30.0, 1.0e-5) == 30.0);
        CHECK(smoother.Advance(40.0) == 40.0);
        CHECK(smoother.Advance(90.0, 0.0) == 40.0);
        const double moved = smoother.Advance(90.0);
        CHECK(moved >= 40.0 && moved < 90.0);
        CHECK(smoother.Advance(10.0, 1.0e-5) == moved);
        smoother.smoother.Reset();
        CHECK(smoother.Advance(10.0) == 10.0 && smoother.Advance(10.0) == 10.0);
    }
}

// 범위 밖의 입력: Spring만 자른다. 자른 뒤에는 그쪽으로 가던 속도가 남지 않는다.
TEST(BlendInputSmoother_OutOfRange) {
    SystemAllocator allocator;
    Smoother average(allocator, Axis(Smoothing::Average, 100.0f));
    Smoother exponential(allocator, Axis(Smoothing::Exponential, 100.0f));
    Smoother spring(allocator, Spring(0.25f, 100.0f));
    REQUIRE(average.ready && exponential.ready && spring.ready);
    CHECK(average.Advance(120.0) == 120.0 && exponential.Advance(-20.0) == -20.0);
    CHECK(spring.Advance(120.0) == 100.0);
    CHECK(spring.Advance(500.0) == 100.0);
    CHECK(spring.Advance(500.0) == 100.0);
    // 속도가 남았으면 다음 진행이 100에 머문다.
    CHECK(spring.Advance(0.0) < 100.0);
    CHECK(spring.Advance(-500.0, 1.0) == 0.0 && spring.Advance(50.0) > 0.0);
}

// 감싸는 축은 가까운 쪽으로 돈다. 결과는 입력에서 범위의 절반 안이다.
TEST(BlendInputSmoother_Wrap) {
    SystemAllocator allocator;
    for (uint32 method = 0; method < AnimationBlendSmoothingCount; ++method) {
        AnimationBlendAxis axis = Axis(static_cast<Smoothing>(method), 360.0f);
        axis.wrapInput = true;
        Smoother smoother(allocator, axis);
        REQUIRE(smoother.ready);
        CHECK(smoother.Advance(350.0) == 350.0);
        double previous = -10.0;
        for (uint32 step = 0; step < 64; ++step) {
            const double value = smoother.Advance(10.0);
            CHECK(value >= previous - 1.0e-9 && value <= 11.0);
            previous = value;
        }

        CHECK(Near(previous, 10.0, 0.5));
        // 여러 바퀴를 넘은 입력도 값이 같은 자리다.
        const double far = smoother.Advance(10.0 + 360.0 * 5.0);
        CHECK(Near(far - 360.0 * 5.0, previous, 0.5));
        // 범위가 반올림에 묻히는 큰 입력에서도 유한하다.
        CHECK(math::IsFinite(smoother.Advance(1.0e30)) &&
              math::IsFinite(smoother.Advance(-1.0e30)));
    }
}

// 정확히 반대쪽이면 돌던 방향을 그대로 둔다(범위의 절반은 옮기지 않는다).
TEST(BlendInputSmoother_WrapHalf) {
    SystemAllocator allocator;
    AnimationBlendAxis axis = Axis(Smoothing::Exponential, 360.0f);
    axis.wrapInput = true;
    Smoother up(allocator, axis);
    Smoother down(allocator, axis);
    REQUIRE(up.ready && down.ready);
    (void)up.Advance(0.0);
    (void)down.Advance(180.0);
    CHECK(up.Advance(180.0) > 0.0 && down.Advance(0.0) < 180.0);
}

// 기록이 상한을 넘는 짧은 프레임에서도 완화 시간을 다 담는다. 입력이 일정하게 커지면 평균은 완화
// 시간의 절반만큼 뒤처진다.
TEST(BlendInputSmoother_ManyShortFrames) {
    constexpr double ShortStep = 1.0 / 4096.0;
    constexpr uint32 Frames = 3 * 4096;
    SystemAllocator allocator;
    Smoother smoother(allocator, Axis(Smoothing::Average));
    REQUIRE(smoother.ready);
    double value = 0.0;
    double input = 0.0;
    for (uint32 frame = 0; frame < Frames; ++frame) {
        input = static_cast<double>(frame) * ShortStep * 100.0;
        value = smoother.Advance(input, ShortStep);
    }

    CHECK(Near(input - value, WindowSeconds * 0.5 * 100.0, 0.3));
}

// 완화 시간보다 긴 프레임에서는 새 입력이다. EaseInOut은 가장 새 입력의 가중이 0이다.
TEST(BlendInputSmoother_LongFrame) {
    SystemAllocator allocator;
    const Smoothing methods[] = {Smoothing::Average, Smoothing::Linear, Smoothing::Cubic,
                                 Smoothing::EaseInOut};
    for (const Smoothing method : methods) {
        Smoother smoother(allocator, Axis(method));
        REQUIRE(smoother.ready);
        (void)smoother.Advance(20.0);
        (void)smoother.Advance(40.0);
        CHECK(smoother.Advance(80.0, 10.0) == 80.0);
    }
}

// 한 프레임을 나눠 진행해도 크게 다르지 않다. 지수는 근사식이라 조금 다르다.
TEST(BlendInputSmoother_SplitFrames) {
    SystemAllocator allocator;
    for (const Smoothing method : {Smoothing::Exponential, Smoothing::Spring}) {
        Smoother whole(allocator, Axis(method));
        Smoother split(allocator, Axis(method));
        REQUIRE(whole.ready && split.ready);
        (void)whole.Advance(0.0);
        (void)split.Advance(0.0);
        for (uint32 step = 0; step < 32; ++step) {
            const double one = whole.Advance(100.0);
            (void)split.Advance(100.0, Step * 0.5);
            CHECK(Near(split.Advance(100.0, Step * 0.5), one, 0.5));
        }
    }
}

// 검증을 통과하는 극단값에서도 결과가 유한하고 시작과 목표 사이에 있다.
TEST(BlendInputSmoother_ExtremeValues) {
    constexpr float Tiny = 1.0e-40f;
    constexpr float Huge = 3.0e38f;
    SystemAllocator allocator;
    for (uint32 method = 0; method < AnimationBlendSmoothingCount; ++method) {
        for (const float smoothingTime : {Tiny, 1.0e-6f, Huge}) {
            for (const float dampingRatio : {0.0f, Tiny, 1.0f, 1.0000001f, 1.0e20f, Huge}) {
                for (const float maxSpeed : {0.0f, Tiny, Huge}) {
                    AnimationBlendAxis axis = Axis(static_cast<Smoothing>(method));
                    axis.smoothingTime = smoothingTime;
                    axis.dampingRatio = dampingRatio;
                    axis.maxSpeed = maxSpeed;
                    Smoother smoother(allocator, axis);
                    REQUIRE(smoother.ready);
                    (void)smoother.Advance(10.0);
                    for (const double delta : {Step, 1.0e-3, 1.0e6}) {
                        const double value = smoother.Advance(500.0, delta);
                        CHECK(value >= 10.0 - ValueTolerance && value <= 1000.0);
                    }
                }
            }
        }
    }

    // 감쇠가 아주 크면 거의 움직이지 않는다. 뺄셈으로 구한 느린 계수는 0이나 NaN이 된다.
    Smoother heavy(allocator, Spring(1.0e6f));
    REQUIRE(heavy.ready);
    (void)heavy.Advance(0.0);
    const double moved = heavy.Advance(100.0, 1.0);
    CHECK(moved > 0.0 && moved < 0.01);
}

// 할당은 Initialize에서만 하고, 실패하면 앞의 상태가 남는다.
TEST(BlendInputSmoother_Allocation) {
    SystemAllocator allocator;
    NFailAllocator failing(allocator);
    const AnimationBlendAxis axes[2] = {Axis(Smoothing::Average), Axis(Smoothing::Linear)};
    const Span<const AnimationBlendAxis> view(axes, 2);
    AnimationBlendInputSmoother smoother(failing);
    REQUIRE(smoother.Initialize(view));
    (void)smoother.Advance(view, Vec2d(20.0, 20.0), Step);
    for (uint64 attempt = 1; attempt <= 2; ++attempt) {
        failing.FailOnAttempt(attempt);
        CHECK(!smoother.Initialize(view));
        failing.DisableFailure();
        CHECK(smoother.Advance(view, Vec2d(0.0, 0.0), 0.0) == Vec2d(20.0, 20.0));
    }

    failing.FailFromAttempt(1);
    for (uint32 step = 0; step < 600; ++step) {
        (void)smoother.Advance(view, Vec2d(80.0, 80.0), Step);
    }

    smoother.Reset();
    CHECK(smoother.Advance(view, Vec2d(5.0, 6.0), Step) == Vec2d(5.0, 6.0));
    CHECK(failing.Attempts() == 0);
    failing.DisableFailure();
}

// 재생 속도 맞추기: 뒤처진 만큼, 범위를 넘은 만큼, 0, 부호, 상한.
TEST(BlendRateScale_Rules) {
    AnimationBlendAxis axes[2] = {Axis(Smoothing::Spring, 600.0f), Axis(Smoothing::Spring, 100.0f)};
    axes[1].min = 50.0f;
    const Span<const AnimationBlendAxis> view(axes, 2);
    const auto first = [&](double input, double smoothed) noexcept {
        return AnimationBlendRateScale(view, AnimationBlendRateAxis::First, Vec2d(input, 0.0),
                                       Vec2d(smoothed, 0.0));
    };
    const auto second = [&](double input, double smoothed) noexcept {
        return AnimationBlendRateScale(view, AnimationBlendRateAxis::Second, Vec2d(0.0, input),
                                       Vec2d(0.0, smoothed));
    };
    CHECK(AnimationBlendRateScale(view, AnimationBlendRateAxis::None, Vec2d(600.0, 80.0),
                                  Vec2d(300.0, 60.0)) == 1.0);
    CHECK(first(300.0, 300.0) == 1.0 && first(300.0, 200.0) == 1.5 && first(100.0, 200.0) == 0.5);
    // 둘째 축은 첫 축의 값을 보지 않는다.
    CHECK(second(90.0, 60.0) == 1.5);
    // 범위 밖: 900이면 600의 클립을 1.5배로 재생한다. 둘째 축은 아래로도 넘는다.
    CHECK(first(900.0, 900.0) == 1.5 && first(900.0, 600.0) == 1.5 && second(25.0, 25.0) == 0.5);
    CHECK(Near(first(1200.0, 900.0), 2.0, 1.0e-12));
    // 나눌 값이 0이면 곱하지 않는다.
    CHECK(first(300.0, 0.0) == 1.0 && first(-50.0, -50.0) == 1.0);
    // 멈추는 입력은 재생도 멈춘다.
    CHECK(first(0.0, 200.0) == 0.0);
    CHECK(first(300.0, -200.0) == -1.5);
    CHECK(first(300.0, 1.0) == AnimationBlendMaxRateScale &&
          first(-300.0, 1.0) == -AnimationBlendMaxRateScale &&
          first(300.0, 1.0e-320) == AnimationBlendMaxRateScale);
    // 0.0001 안의 차이는 같은 값으로 본다.
    CHECK(first(0.00005, 0.00001) == 1.0);
}

} // namespace blend_input_smoother_tests_file
} // namespace rocks::test
