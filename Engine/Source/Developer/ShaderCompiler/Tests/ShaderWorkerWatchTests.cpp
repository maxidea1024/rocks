#include <ShaderCompiler/ShaderWorkerWatch.h>
#include <TestSupport/Test.h>

// 멈춘 셰이더 워커의 판정 시험이다(Docs/Design/ShaderSystem 16.8절 SSD115). 표본을 직접 만들어
// 주므로 실제 시간에 기대지 않는다.
namespace rocks::shader_worker_watch_test {

using namespace rocks::shader;

namespace {

constexpr uint64 Millisecond = 1'000'000;
constexpr uint64 Second = 1'000 * Millisecond;
constexpr uint32 LimitMilliseconds = 7'200'000;
constexpr uint64 Limit = LimitMilliseconds * Millisecond;
constexpr uint64 Step = ShaderWorkerWatch::MaxStepMilliseconds * Millisecond;

// 시각과 CPU 시간을 함께 옮기는 표본이다. 0이 아닌 값에서 시작한다(앞 job이 쓴 몫).
struct Clock {
    ShaderWorkerWatchSample Move(uint64 now, uint64 cpu) noexcept {
        sample.now += now;
        sample.cpu += cpu;
        return sample;
    }

    ShaderWorkerWatchSample sample{5 * Second, 3 * Second};
};

} // namespace

// CPU 시간이 조금이라도 꾸준히 늘면 벽시계가 아무리 길어도 멈춤이 아니다(바쁜 기계의 낮은
// 우선순위).
TEST(ShaderWorkerWatch_StarvedWorkerIsNotHung) {
    ShaderWorkerWatch watch(LimitMilliseconds);
    Clock clock;
    watch.Begin(clock.sample);
    // 관측마다 10초가 지나고 CPU는 10 ms만 는다. 한도의 열 배를 기다린다.
    constexpr uint64 Observations = Limit / Step * 10;
    uint64 reports = 0;
    for (uint64 index = 0; index < Observations; ++index) {
        const ShaderWorkerWatchVerdict verdict = watch.Observe(clock.Move(Step, 10 * Millisecond));
        REQUIRE(verdict == ShaderWorkerWatchVerdict::Running ||
                verdict == ShaderWorkerWatchVerdict::Slow);
        reports += verdict == ShaderWorkerWatchVerdict::Slow ? 1 : 0;
    }

    CHECK(watch.WaitedNanoseconds() == Observations * Step);
    CHECK(watch.CpuNanoseconds() == Observations * 10 * Millisecond);
    // 10분마다 한 번이다.
    CHECK(reports == Observations * Step / (ShaderWorkerWatch::ReportMilliseconds * Millisecond));
}

// CPU 시간을 한도만큼 쓴 바로 그 관측에서 도는 멈춤이다.
TEST(ShaderWorkerWatch_FindsTheSpinningJob) {
    ShaderWorkerWatch watch(LimitMilliseconds);
    Clock clock;
    watch.Begin(clock.sample);
    for (uint64 index = 0; index + 1 < Limit / Step; ++index) {
        const ShaderWorkerWatchVerdict verdict = watch.Observe(clock.Move(Step, Step));
        REQUIRE(verdict == ShaderWorkerWatchVerdict::Running ||
                verdict == ShaderWorkerWatchVerdict::Slow);
    }

    CHECK(watch.Observe(clock.Move(Step, Step - Millisecond)) !=
          ShaderWorkerWatchVerdict::Spinning);
    CHECK(watch.Observe(clock.Move(0, Millisecond)) == ShaderWorkerWatchVerdict::Spinning);

    // 다음 job은 처음부터 다시 센다.
    watch.Begin(clock.sample);
    CHECK(watch.Observe(clock.Move(Step, Step)) == ShaderWorkerWatchVerdict::Running);
    CHECK(watch.CpuNanoseconds() == Step);
}

// 한도 동안 CPU 시간이 1초도 늘지 않으면 자는 멈춤이다. 1초가 모이면 처음부터 다시 센다.
TEST(ShaderWorkerWatch_FindsTheSleepingJob) {
    ShaderWorkerWatch watch(LimitMilliseconds);
    Clock clock;
    watch.Begin(clock.sample);
    constexpr uint64 Observations = Limit / Step;
    for (uint64 index = 0; index + 1 < Observations; ++index) {
        REQUIRE(watch.Observe(clock.Move(Step, 0)) != ShaderWorkerWatchVerdict::Sleeping);
    }

    // 한도에 닿기 직전에 1초를 썼다.
    CHECK(watch.Observe(clock.Move(Step, Second)) != ShaderWorkerWatchVerdict::Sleeping);
    for (uint64 index = 0; index + 1 < Observations; ++index) {
        // 모두 더해도 1초가 안 된다.
        REQUIRE(watch.Observe(clock.Move(Step, Millisecond)) != ShaderWorkerWatchVerdict::Sleeping);
    }

    CHECK(watch.Observe(clock.Move(Step, Millisecond)) == ShaderWorkerWatchVerdict::Sleeping);
}

// 절전에서 깨어나 한꺼번에 지난 시간은 한 걸음으로만 센다.
TEST(ShaderWorkerWatch_IgnoresTheTimeTheMachineSlept) {
    ShaderWorkerWatch watch(LimitMilliseconds);
    Clock clock;
    watch.Begin(clock.sample);
    CHECK(watch.Observe(clock.Move(3 * Limit, 0)) == ShaderWorkerWatchVerdict::Running);
    CHECK(watch.WaitedNanoseconds() == Step);
}

// 줄어든 CPU 시간과 거꾸로 간 시각은 0으로 센다.
TEST(ShaderWorkerWatch_IgnoresSamplesThatGoBack) {
    ShaderWorkerWatch watch(LimitMilliseconds);
    Clock clock;
    watch.Begin(clock.sample);
    CHECK(watch.Observe(clock.Move(Step, 2 * Second)) == ShaderWorkerWatchVerdict::Running);
    clock.sample.cpu -= Second;
    CHECK(watch.Observe(clock.sample) == ShaderWorkerWatchVerdict::Running);
    CHECK(watch.CpuNanoseconds() == 2 * Second);
    CHECK(watch.Observe(clock.Move(Step, Second)) == ShaderWorkerWatchVerdict::Running);
    CHECK(watch.CpuNanoseconds() == 3 * Second && watch.WaitedNanoseconds() == 2 * Step);
    clock.sample.now = 0;
    CHECK(watch.Observe(clock.sample) == ShaderWorkerWatchVerdict::Running);
    CHECK(watch.WaitedNanoseconds() == 2 * Step);
}

// 한도 0은 판정을 끈다. 오래 걸린다는 알림은 남는다.
TEST(ShaderWorkerWatch_ZeroLimitNeverStopsAJob) {
    ShaderWorkerWatch watch(0);
    Clock clock;
    watch.Begin(clock.sample);
    bool isSlow = false;
    for (uint64 index = 0; index < 2 * Limit / Step; ++index) {
        const ShaderWorkerWatchVerdict verdict = watch.Observe(clock.Move(Step, 0));
        REQUIRE(verdict == ShaderWorkerWatchVerdict::Running ||
                verdict == ShaderWorkerWatchVerdict::Slow);
        isSlow = isSlow || verdict == ShaderWorkerWatchVerdict::Slow;
    }

    CHECK(isSlow);
}

} // namespace rocks::shader_worker_watch_test
