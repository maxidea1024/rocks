#include "RigTimedProbe.h"

#include <Base/InitializerList.h>

// 시간을 세고 때가 되면 바뀌는 노드를 시험한다(Docs/Design/ControlRig 14.3절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_clock_node_tests_file {

namespace {

using Type = RigValueType;

constexpr StringView ClockNodes[] = {"Rig.AccumulatedTime", "Rig.TimeLoop", "Rig.Timer",
                                     "Rig.Toggled",         "Rig.FlipFlop", "Rig.Once"};

struct TimerProbe : TimedProbe {
    enum Pin : uint32 {
        Duration,
        Speed,
        Repeats,
        Reset
    };

    TimerProbe() noexcept : TimedProbe("Rig.Timer", Type::Float) {
    }

    bool Shows(double time, double ratio, bool isStarting, bool isFinishing,
               bool isRunning) noexcept {
        return math::Abs(Number(0) - time) < 1.0e-9 && math::Abs(Number(1) - ratio) < 1.0e-9 &&
               Flag(2) == isStarting && Flag(3) == isFinishing && Flag(4) == isRunning;
    }
};

struct LoopProbe : TimedProbe {
    enum Pin : uint32 {
        Speed,
        Duration,
        Normalize
    };

    LoopProbe() noexcept : TimedProbe("Rig.TimeLoop", Type::Float) {
    }

    bool Shows(double absolute, double relative, double flipFlop, bool isEven) noexcept {
        return math::Abs(Number(0) - absolute) < 1.0e-9 &&
               math::Abs(Number(1) - relative) < 1.0e-9 &&
               math::Abs(Number(2) - flipFlop) < 1.0e-9 && Flag(3) == isEven;
    }
};

} // namespace

} // namespace rig_clock_node_tests_file

namespace rocks::rig_test {

Span<const StringView> ClockNodeTests() noexcept {
    return rig_clock_node_tests_file::ClockNodes;
}

} // namespace rocks::rig_test

namespace rig_clock_node_tests_file {

TEST(RigAccumulatedTime_CountsFromZero) {
    TimedProbe probe("Rig.AccumulatedTime", Type::Float);
    probe.Step(5.0);
    CHECK(probe.Number(0) == 0.0);
    probe.Play(2.0, 7);
    CHECK(math::Abs(probe.Number(0) - 2.0) < 1.0e-12);
    // 속도를 바꿔도 뛰지 않는다. 거꾸로도 간다.
    probe.Give(0, -3.0);
    probe.Step(0.0);
    CHECK(math::Abs(probe.Number(0) - 2.0) < 1.0e-12);
    probe.Step(1.0);
    CHECK(math::Abs(probe.Number(0) + 1.0) < 1.0e-12);
    probe.Give(0, NotNumber);
    CHECK(probe.Fails(1.0, NotFinite));
    probe.Give(0, Huge);
    CHECK(probe.Fails(1.0e10, NotFinite));
    probe.Give(0, 1.0);
    probe.Step(1.0);
    CHECK(math::Abs(probe.Number(0)) < 1.0e-12);
}

TEST(RigTimeLoop_RepeatsTheDuration) {
    LoopProbe probe;
    probe.Give(LoopProbe::Duration, 2.0);
    probe.Step(9.0);
    CHECK(probe.Shows(0.0, 0.0, 0.0, true));
    probe.Step(1.5);
    CHECK(probe.Shows(1.5, 1.5, 1.5, true));
    probe.Step(1.0);
    CHECK(probe.Shows(2.5, 0.5, 1.5, false));
    probe.Give(LoopProbe::Normalize, 1.0);
    probe.Step(0.0);
    CHECK(probe.Shows(2.5, 0.25, 0.75, false));
    // 여러 바퀴를 한 번에 돌아도 된다.
    probe.Give(LoopProbe::Normalize, 0.0);
    probe.Step(7.0);
    CHECK(probe.Shows(9.5, 1.5, 1.5, true));
    // 음수 속도에서도 범위 안이다.
    probe.Give(LoopProbe::Speed, -1.0);
    probe.Step(2.0);
    CHECK(probe.Shows(7.5, 1.5, 0.5, false));
    probe.Step(10.0);
    CHECK(probe.Shows(-2.5, 1.5, 1.5, true));
}

// 멈춘 동안 Duration을 줄였다 되돌리면 제자리다. 도는 동안에는 이어진다.
TEST(RigTimeLoop_KeepsItsPlace) {
    LoopProbe probe;
    probe.Give(LoopProbe::Duration, 4.0);
    probe.Step(0.0);
    probe.Step(3.0);
    probe.Give(LoopProbe::Duration, 2.0);
    probe.Step(0.0);
    CHECK(probe.Shows(3.0, 1.0, 1.0, false));
    probe.Give(LoopProbe::Duration, 4.0);
    probe.Step(0.0);
    CHECK(probe.Shows(3.0, 3.0, 3.0, true));
    probe.Give(LoopProbe::Duration, 5.0);
    probe.Step(1.0);
    CHECK(probe.Shows(4.0, 4.0, 4.0, true));

    for (const double duration : {0.0, -1.0}) {
        probe.Give(LoopProbe::Duration, duration);
        probe.Step(1.0);
        CHECK(probe.Shows(0.0, 0.0, 0.0, true));
    }

    probe.Give(LoopProbe::Duration, NotNumber);
    CHECK(probe.Fails(0.1, NotFinite));
    probe.Give(LoopProbe::Duration, 5.0);
    probe.Give(LoopProbe::Speed, NotNumber);
    CHECK(probe.Fails(0.1, NotFinite));
}

TEST(RigTimer_RunsOnce) {
    TimerProbe probe;
    probe.Give(TimerProbe::Duration, 2.0);
    probe.Step(9.0);
    CHECK(probe.Shows(0.0, 0.0, true, false, true));
    probe.Step(0.0);
    CHECK(probe.Shows(0.0, 0.0, false, false, true));
    probe.Step(0.5);
    CHECK(probe.Shows(0.5, 0.25, false, false, true));
    probe.Give(TimerProbe::Speed, 2.0);
    probe.Step(0.5);
    CHECK(probe.Shows(1.5, 0.75, false, false, true));
    // 음수 속도는 멈춘 것이다.
    probe.Give(TimerProbe::Speed, -5.0);
    probe.Step(0.5);
    CHECK(probe.Shows(1.5, 0.75, false, false, true));
    probe.Give(TimerProbe::Speed, 1.0);
    // Duration을 바꾸면 비율이 바로 바뀐다. 멈춘 동안에도 그렇다.
    probe.Give(TimerProbe::Duration, 3.0);
    probe.Step(0.0);
    CHECK(probe.Shows(1.5, 0.5, false, false, true));
    probe.Step(4.0);
    CHECK(probe.Shows(3.0, 1.0, false, true, false));
    probe.Step(4.0);
    CHECK(probe.Shows(3.0, 1.0, false, false, false));
    probe.Step(0.0);
    CHECK(probe.Shows(3.0, 1.0, false, false, false));
}

TEST(RigTimer_RepeatsAndResets) {
    TimerProbe probe;
    probe.Give(TimerProbe::Repeats, 1.0);
    probe.Step(0.0);
    probe.Step(0.75);
    CHECK(probe.Shows(0.75, 0.75, false, false, true));
    probe.Step(0.75);
    CHECK(probe.Shows(0.5, 0.5, false, true, true));
    // 다시 시작한 것은 시간이 흐른 다음 실행이 알린다.
    probe.Step(0.0);
    CHECK(probe.Shows(0.5, 0.5, false, false, true));
    probe.Step(3.25);
    CHECK(probe.Shows(0.75, 0.75, true, true, true));
    probe.Step(0.125);
    CHECK(probe.Shows(0.875, 0.875, true, false, true));
    probe.Step(0.0625);
    CHECK(probe.Shows(0.9375, 0.9375, false, false, true));
    probe.Give(TimerProbe::Reset, 1.0);
    probe.Step(0.5);
    CHECK(probe.Shows(0.0, 0.0, false, false, false));
    probe.Step(0.5);
    CHECK(probe.Shows(0.0, 0.0, false, false, false));
    probe.Give(TimerProbe::Reset, 0.0);
    probe.Step(0.25);
    CHECK(probe.Shows(0.25, 0.25, true, false, true));
}

TEST(RigTimer_FinishesAtOnceWithoutADuration) {
    for (const double duration : {0.0, -3.0}) {
        for (const double repeats : {0.0, 1.0}) {
            TimerProbe probe;
            probe.Give(TimerProbe::Duration, duration);
            probe.Give(TimerProbe::Repeats, repeats);
            probe.Step(0.0);
            CHECK(probe.Shows(0.0, 1.0, true, true, false));
            probe.Step(0.5);
            CHECK(probe.Shows(0.0, 1.0, false, false, false));
        }
    }

    TimerProbe probe;
    probe.Give(TimerProbe::Speed, NotNumber);
    CHECK(probe.Fails(0.1, NotFinite));
    probe.Give(TimerProbe::Speed, 1.0);
    probe.Give(TimerProbe::Duration, NotNumber);
    CHECK(probe.Fails(0.1, NotFinite));
    probe.Give(TimerProbe::Duration, 1.0);
    probe.Step(0.1);
    CHECK(probe.Flag(2));
}

// 첫 실행이 틀린 입력으로 끝나면 다음 실행이 시작한다. 그 실행의 지난 시간도 세지 않는다.
TEST(RigClockNodes_StartAfterABadRun) {
    const auto begin = [](TimedProbe& probe, uint32 pin, double value) noexcept {
        probe.Give(pin, NotNumber);
        CHECK(probe.Fails(0.1, NotFinite));
        probe.Give(pin, value);
        probe.Step(0.1);
    };
    TimedProbe time("Rig.AccumulatedTime", Type::Float);
    begin(time, 0, 1.0);
    CHECK(time.Number(0) == 0.0);
    time.Step(0.25);
    CHECK(time.Number(0) == 0.25);

    LoopProbe loop;
    begin(loop, LoopProbe::Speed, 1.0);
    CHECK(loop.Shows(0.0, 0.0, 0.0, true));
    loop.Step(0.25);
    CHECK(loop.Shows(0.25, 0.25, 0.25, true));

    TimerProbe timer;
    begin(timer, TimerProbe::Duration, 1.0);
    CHECK(timer.Shows(0.0, 0.0, true, false, true));
    timer.Step(0.25);
    CHECK(timer.Shows(0.25, 0.25, false, false, true));

    TimedProbe flip("Rig.FlipFlop", Type::Float);
    begin(flip, 1, 0.0);
    CHECK(!flip.Flag(0));
    flip.Step(0.1);
    CHECK(flip.Flag(0));

    TimedProbe once("Rig.Once", Type::Float);
    begin(once, 0, 0.0);
    CHECK(once.Flag(0));
    once.Step(0.1);
    CHECK(!once.Flag(0));
}

// 멈춘 동안 바뀐 것은 다시 흐르는 첫 실행에 알린다.
TEST(RigToggled_NoticesTheChange) {
    TimedProbe probe("Rig.Toggled", Type::Float);
    probe.Give(0, 1.0);
    probe.Step(0.1);
    CHECK(!probe.Flag(0));
    probe.Give(0, 0.0);
    probe.Step(0.0);
    CHECK(!probe.Flag(0));
    probe.Step(0.1);
    CHECK(probe.Flag(0));
    probe.Step(0.1);
    CHECK(!probe.Flag(0));
    probe.Give(0, 1.0);
    probe.Step(0.1);
    CHECK(probe.Flag(0));
}

TEST(RigFlipFlop_FlipsEachDuration) {
    TimedProbe probe("Rig.FlipFlop", Type::Float);
    probe.Give(1, 1.0);
    probe.Step(5.0);
    CHECK(!probe.Flag(0));
    probe.Step(0.75);
    CHECK(!probe.Flag(0));
    probe.Step(0.5);
    CHECK(probe.Flag(0));
    probe.Step(0.0);
    CHECK(probe.Flag(0));
    // 1.25초에서 3초가 지나면 세 번 뒤집힌다.
    probe.Step(3.0);
    CHECK(!probe.Flag(0));
    probe.Give(0, 1.0);
    probe.Step(0.0);
    CHECK(probe.Flag(0));
    probe.Give(0, 0.0);
    // 0이면 실행마다다. 멈춘 동안에는 뒤집지 않는다.
    probe.Give(1, 0.0);
    probe.Step(0.1);
    CHECK(probe.Flag(0));
    probe.Step(0.0);
    CHECK(probe.Flag(0));
    probe.Step(0.1);
    CHECK(!probe.Flag(0));
    probe.Give(1, NotNumber);
    CHECK(probe.Fails(0.1, NotFinite));
}

TEST(RigOnce_IsTrueAtFirst) {
    TimedProbe probe("Rig.Once", Type::Float);
    probe.Step(0.0);
    CHECK(probe.Flag(0));
    probe.Step(0.0);
    CHECK(!probe.Flag(0));
    probe.Step(0.1);
    CHECK(!probe.Flag(0));

    TimedProbe longer("Rig.Once", Type::Float);
    longer.Give(0, 1.0);
    longer.Step(9.0);
    CHECK(longer.Flag(0));
    longer.Step(0.75);
    CHECK(longer.Flag(0));
    longer.Step(0.0);
    CHECK(longer.Flag(0));
    longer.Step(0.5);
    CHECK(!longer.Flag(0));
    longer.Give(0, NotNumber);
    CHECK(longer.Fails(0.1, NotFinite));
}

// 켜고 끄는 노드는 갈래에서 빠져도 기억하고, 시간을 세는 노드는 처음부터다.
TEST(RigTimedNodes_ChooseHowTheStateLasts) {
    for (const StringView key : {"Rig.Toggled", "Rig.FlipFlop", "Rig.Once"}) {
        CHECK(EngineRigNodes().Find(key)->type.stateUse == RigStateUse::Kept);
    }

    for (const StringView key :
         {"Rig.Accumulate", "Rig.AccumulateMultiply", "Rig.AccumulateBlend", "Rig.AccumulateRange",
          "Rig.DeltaFromPrevious", "Rig.AverageOverTime", "Rig.ValueOverTime", "Rig.Damp",
          "Rig.SpringInterpolate", "Rig.SpringRotation", "Rig.Verlet", "Rig.AlphaInterpolate",
          "Rig.AccumulatedTime", "Rig.TimeLoop", "Rig.Timer"}) {
        const RegisteredRigNode* const node = EngineRigNodes().Find(key);
        REQUIRE(node != nullptr);
        CHECK(node->type.stateUse == RigStateUse::Continuous && node->type.stateSize != 0 &&
              node->type.changesOverTime);
    }
}

} // namespace rig_clock_node_tests_file
