#include "RigTimedProbe.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigAlphaInterpolateProperties.generated.h>
#include <ControlRig/RigSpringInterpolateProperties.generated.h>

// 목표를 뒤늦게 따라가는 노드를 시험한다(Docs/Design/ControlRig 14.3절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_follow_node_tests_file {

namespace {

using Type = RigValueType;

constexpr StringView FollowNodes[] = {"Rig.Damp", "Rig.SpringInterpolate", "Rig.SpringRotation",
                                      "Rig.Verlet", "Rig.AlphaInterpolate"};
constexpr StringView SpringKey = "Rig.SpringInterpolate";
constexpr StringView RotationKey = "Rig.SpringRotation";
constexpr StringView VerletKey = "Rig.Verlet";
constexpr StringView AlphaKey = "Rig.AlphaInterpolate";
constexpr double StepSeconds = 1.0 / 60.0;

const Vec3d UnitZ(0.0, 0.0, 1.0);

double Exp(double value) noexcept {
    return platform::PlatformMath::Exp(value);
}

RigNodeSettings SpringSettings(bool usesCurrent) noexcept {
    return RigNodeSettings::With<RigSpringInterpolateProperties>(
        [usesCurrent](nodegraph::NodePropertyWriter& writer) noexcept {
            CHECK(writer.WriteBool("usesCurrent", usesCurrent));
        });
}

struct SpringProbe : TimedProbe {
    SpringProbe(StringView key, Type type, bool usesCurrent = false) noexcept
        : TimedProbe(key, type, SpringSettings(usesCurrent)), strength(usesCurrent ? 2 : 1),
          damping(strength + 1), force(strength + 2), targetVelocity(strength + 3) {
    }

    void Tune(double strengthValue, double dampingValue) noexcept {
        Give(strength, strengthValue);
        Give(damping, dampingValue);
    }

    double Place() noexcept {
        return Take(0).translation.x;
    }

    double Velocity() noexcept {
        return Take(1).translation.x;
    }

    uint32 strength;
    uint32 damping;
    uint32 force;
    uint32 targetVelocity;
};

struct SpringMotion {
    double place;
    double velocity;
};

// 스프링의 식을 아주 짧은 걸음의 4차 룽게-쿠타로 푼 것이다. 노드의 식과 따로다.
SpringMotion Simulate(SpringMotion motion, double strength, double damping, double target,
                      double force, double seconds) noexcept {
    const double frequency = strength * 2.0 * Pi;
    const auto rate = [&](const SpringMotion& at) noexcept {
        return SpringMotion{at.velocity, frequency * frequency * (target - at.place) -
                                             2.0 * damping * frequency * at.velocity + force};
    };
    const auto moved = [](const SpringMotion& from, const SpringMotion& by, double time) noexcept {
        return SpringMotion{from.place + by.place * time, from.velocity + by.velocity * time};
    };
    constexpr uint32 Count = 20000;
    const double step = seconds / Count;
    for (uint32 index = 0; index < Count; ++index) {
        const SpringMotion a = rate(motion);
        const SpringMotion b = rate(moved(motion, a, step * 0.5));
        const SpringMotion c = rate(moved(motion, b, step * 0.5));
        const SpringMotion d = rate(moved(motion, c, step));
        motion = moved(motion,
                       SpringMotion{a.place + 2.0 * b.place + 2.0 * c.place + d.place,
                                    a.velocity + 2.0 * b.velocity + 2.0 * c.velocity + d.velocity},
                       step / 6.0);
    }

    return motion;
}

RigNodeSettings AlphaSettings(bool mapsRange, bool clamps, bool interpolates) noexcept {
    return RigNodeSettings::With<RigAlphaInterpolateProperties>(
        [=](nodegraph::NodePropertyWriter& writer) noexcept {
            CHECK(writer.WriteBool("mapsRange", mapsRange));
            CHECK(writer.WriteBool("clampsResult", clamps));
            CHECK(writer.WriteBool("interpolatesResult", interpolates));
        });
}

} // namespace

} // namespace rig_follow_node_tests_file

namespace rocks::rig_test {

Span<const StringView> FollowNodeTests() noexcept {
    return rig_follow_node_tests_file::FollowNodes;
}

} // namespace rocks::rig_test

namespace rig_follow_node_tests_file {

TEST(RigDamp_LeavesAShareOfTheDistance) {
    for (const uint32 frames : {1u, 3u, 100u}) {
        TimedProbe number("Rig.Damp", Type::Vec3);
        TimedProbe rotation("Rig.Damp", Type::Quaternion);
        number.Give(0, Amount(1.0, 2.0, 3.0));
        rotation.Give(0, Transform3d(About(UnitZ, 170.0), Vec3d(), Vec3d::One()));
        number.Step(5.0);
        rotation.Step(5.0);
        CHECK(number.Take(0).translation == Vec3d(1.0, 2.0, 3.0));
        number.Give(0, Amount(11.0, 2.0, -7.0));
        rotation.Give(0, Transform3d(About(UnitZ, 270.0), Vec3d(), Vec3d::One()));
        number.Play(0.3, frames);
        rotation.Play(0.3, frames);
        const double left = Exp(-0.3 / 0.2);
        CHECK(GapOf(number.Take(0).translation,
                    Vec3d(11.0 - 10.0 * left, 2.0, -7.0 + 10.0 * left)) < 1.0e-9);
        CHECK(GapOf(rotation.Take(0).rotation, About(UnitZ, 270.0 - 100.0 * left)) < 1.0e-9);
        number.Step(0.0);
        CHECK(math::Abs(number.Take(0).translation.x - 11.0 + 10.0 * left) < 1.0e-9);
        number.Give(1, 0.0);
        number.Step(0.001);
        CHECK(number.Take(0).translation == Vec3d(11.0, 2.0, -7.0));
    }

    TimedProbe probe("Rig.Damp", Type::Float);
    probe.Give(1, NotNumber);
    CHECK(probe.Fails(0.1, NotFinite));
}

// 식의 결과가 아주 잘게 나눠 푼 것과 같다. 약한 감쇠, 임계 감쇠, 센 감쇠를 모두 본다.
TEST(RigSpringInterpolate_SolvesTheSpring) {
    for (const double damping : {0.0, 0.2, 0.999999, 1.0, 1.000001, 3.0}) {
        for (const double strength : {0.3, 2.0, 6.0}) {
            SpringProbe probe(SpringKey, Type::Float);
            probe.Tune(strength, damping);
            probe.Give(0, Amount(4.0));
            probe.Step(3.0);
            CHECK(probe.Place() == 4.0 && probe.Velocity() == 0.0);
            probe.Give(0, Amount(-6.0));
            probe.Give(probe.force, Amount(50.0));
            probe.Play(0.37, 1);
            const SpringMotion motion =
                Simulate(SpringMotion{4.0, 0.0}, strength, damping, -6.0, 50.0, 0.37);
            CHECK(math::Abs(probe.Place() - motion.place) < 1.0e-6);
            CHECK(math::Abs(probe.Velocity() - motion.velocity) < 1.0e-5);
        }
    }
}

TEST(RigSpringInterpolate_DoesNotDependOnTheFrameRate) {
    for (const double damping : {0.0, 0.3, 1.0, 4.0}) {
        for (const double strength : {0.0, 1.0, 5.0}) {
            double places[3] = {};
            double velocities[3] = {};
            constexpr uint32 Frames[] = {1, 30, 211};
            for (uint32 index = 0; index < 3; ++index) {
                SpringProbe probe(SpringKey, Type::Vec3);
                probe.Tune(strength, damping);
                probe.Step(0.0);
                probe.Give(0, Amount(20.0, -7.0, 1.0));
                probe.Give(probe.force, Amount(-3.0, 0.0, 5.0));
                probe.Play(1.0, Frames[index]);
                places[index] = probe.Place();
                velocities[index] = probe.Velocity();
                CHECK(math::Abs(places[index] - places[0]) < 1.0e-8);
                CHECK(math::Abs(velocities[index] - velocities[0]) < 1.0e-7);
            }
        }
    }
}

// 임계 감쇠는 넘지 않는다. 아무리 세거나 긴 프레임이어도 목표에 닿을 뿐 튀지 않는다.
TEST(RigSpringInterpolate_StaysStable) {
    SpringProbe critical(SpringKey, Type::Float);
    critical.Step(0.0);
    critical.Give(0, Amount(1.0));
    double last = 0.0;
    for (uint32 frame = 0; frame < 120; ++frame) {
        critical.Step(StepSeconds);
        CHECK(critical.Place() >= last && critical.Place() <= 1.0 + 1.0e-12);
        last = critical.Place();
    }

    CHECK(last > 0.999);
    for (const double damping : {1.0, 1.0e6}) {
        SpringProbe strong(SpringKey, Type::Float);
        strong.Tune(1.0e9, damping);
        strong.Step(0.0);
        strong.Give(0, Amount(100.0));
        strong.Step(10.0);
        CHECK(math::Abs(strong.Place() - 100.0) < 1.0e-6);
    }

    // 음수는 0이다. 당기는 힘이 없으면 힘이 준 속도로 흐른다.
    SpringProbe loose(SpringKey, Type::Float);
    loose.Tune(-3.0, -1.0);
    loose.Step(0.0);
    loose.Give(0, Amount(100.0));
    loose.Give(loose.force, Amount(4.0));
    loose.Step(2.0);
    CHECK(math::Abs(loose.Place() - 8.0) < 1.0e-12 && math::Abs(loose.Velocity() - 8.0) < 1.0e-12);
}

// 목표의 속도를 모두 넘기면 고르게 움직이는 목표에 뒤처지지 않는다. 목표는 프레임 동안 멈춰 있는
// 것으로 보므로(UE와 같다) 반 프레임의 움직임만큼 앞선다.
TEST(RigSpringInterpolate_PassesTheTargetVelocity) {
    double lags[2] = {};
    for (const uint32 amount : {0u, 1u}) {
        SpringProbe probe(SpringKey, Type::Float);
        probe.Give(probe.targetVelocity, amount);
        probe.Step(0.0);
        for (uint32 frame = 1; frame <= 300; ++frame) {
            probe.Give(0, Amount(frame * 2.0));
            probe.Step(StepSeconds);
        }

        lags[amount] = 600.0 - probe.Place();
    }

    CHECK(lags[0] > 5.0);
    CHECK(math::Abs(lags[1] + 1.0) < 0.1);
}

// Current를 받으면 노드는 속도만 기억한다. 결과를 되먹이면 스스로 기억하는 것과 같다.
TEST(RigSpringNodes_StartFromCurrent) {
    SpringProbe own(SpringKey, Type::Float);
    SpringProbe given(SpringKey, Type::Float, true);
    own.Tune(2.0, 0.3);
    given.Tune(2.0, 0.3);
    own.Step(0.0);
    given.Give(1, Amount(0.0));
    given.Step(0.0);
    own.Give(0, Amount(10.0));
    given.Give(0, Amount(10.0));
    for (uint32 frame = 0; frame < 50; ++frame) {
        own.Step(0.013);
        given.Give(1, given.Take(0));
        given.Step(0.013);
        CHECK(math::Abs(own.Place() - given.Place()) < 1.0e-9);
    }

    given.Give(1, Amount(77.0));
    given.Step(0.0);
    CHECK(given.Place() == 77.0);
}

// 한 축으로만 도는 회전은 각을 수로 푼 것과 같다. 보이는 것은 1/60초 늦다.
TEST(RigSpringRotation_MatchesTheNumberSpring) {
    SpringProbe rotation(RotationKey, Type::Float);
    SpringProbe number(SpringKey, Type::Float);
    SpringProbe current(RotationKey, Type::Float, true);
    for (SpringProbe* const probe : {&rotation, &number, &current}) {
        probe->Tune(1.5, 0.25);
        probe->Step(0.0);
    }

    rotation.Give(0, Transform3d(About(UnitZ, 80.0), Vec3d(), Vec3d::One()));
    current.Give(0, Transform3d(About(UnitZ, 80.0), Vec3d(), Vec3d::One()));
    number.Give(0, Amount(80.0));
    rotation.Give(rotation.force, Amount(0.0, 0.0, 300.0));
    current.Give(current.force, Amount(0.0, 0.0, 300.0));
    number.Give(number.force, Amount(300.0));
    for (uint32 frame = 0; frame < 90; ++frame) {
        // 첫 프레임은 한 걸음이라 목표가 바로 바뀐다. 다음 프레임부터는 걸음의 끝이 프레임의 끝과
        // 반 걸음 어긋난다.
        const double seconds = frame == 1 ? StepSeconds * 1.5 : StepSeconds;
        rotation.Step(seconds);
        number.Step(frame == 0 ? 0.0 : seconds);
        const double angle = number.Place();
        // 걸음 사이는 직선으로 섞으므로 반 걸음의 자리에서 조금 다르다.
        CHECK(AngularDistance(rotation.Take(0).rotation, About(UnitZ, angle)) < 0.02);
        CHECK(math::Abs(rotation.Output(1).Get<Vec3d>().z - number.Velocity()) < 25.0);
    }

    SpringProbe exact(SpringKey, Type::Float);
    exact.Tune(1.5, 0.25);
    exact.Step(0.0);
    exact.Give(0, Amount(80.0));
    exact.Give(exact.force, Amount(300.0));
    for (uint32 frame = 0; frame < 90; ++frame) {
        current.Give(1, current.Take(0));
        current.Step(0.021);
        exact.Step(0.021);
        CHECK(GapOf(current.Take(0).rotation, About(UnitZ, exact.Place())) < 1.0e-8);
        CHECK(math::Abs(current.Output(1).Get<Vec3d>().z - exact.Velocity()) < 1.0e-6);
    }
}

// 짧은 쪽으로 돌아 목표에 멈춘다. 아무리 세도 튀지 않고, 프레임의 수와 상관없다.
TEST(RigSpringRotation_SettlesTheShortWay) {
    for (uint32 seed = 0; seed < 12; ++seed) {
        SpatialRandom random(seed);
        const Quatd first = random.Rotation();
        const Quatd target = random.Rotation();
        const double strength = seed % 3 == 0 ? 1.0e8 : 3.0;
        Quatd results[3];
        constexpr uint32 Frames[] = {30, 60, 173};
        for (uint32 index = 0; index < 3; ++index) {
            SpringProbe probe(RotationKey, Type::Float);
            probe.Tune(strength, 0.6);
            probe.Give(0, Transform3d(first, Vec3d(), Vec3d::One()));
            probe.Step(0.0);
            // 부호만 다른 목표도 같은 회전이다.
            const Quatd negated(-target.x, -target.y, -target.z, -target.w);
            probe.Give(0, Transform3d(seed % 2 == 0 ? target : negated, Vec3d(), Vec3d::One()));
            probe.Play(0.31, Frames[index]);
            results[index] = probe.Take(0).rotation;
            CHECK(GapOf(results[index], results[0]) < 1.0e-6);
            CHECK(AngularDistance(results[index], first) < Pi * 1.4);
            probe.Play(6.0, 360);
            CHECK(GapOf(probe.Take(0).rotation, target) < 1.0e-6);
            CHECK(probe.Output(1).Get<Vec3d>().Length() < 1.0e-3);
        }
    }

    // 힘은 도는 값의 축으로 준다. 당기는 힘이 없으면 그 축으로 계속 돈다.
    SpringProbe spin(RotationKey, Type::Float);
    const Quatd first = Turned(20.0, 30.0, 40.0).rotation;
    spin.Tune(0.0, 0.0);
    spin.Give(0, Transform3d(first, Vec3d(), Vec3d::One()));
    spin.Step(0.0);
    spin.Give(spin.force, Amount(0.0, 0.0, 90.0));
    spin.Play(1.0 + StepSeconds, 40);
    CHECK(AngularDistance(spin.Take(0).rotation, first * About(UnitZ, 45.0)) < 0.02);
}

TEST(RigSpringNodes_KeepBadValuesOut) {
    for (const StringView key : {SpringKey, RotationKey}) {
        SpringProbe probe(key, Type::Vec3);
        probe.Step(0.0);
        for (const uint32 pin : {probe.strength, probe.damping, probe.targetVelocity}) {
            probe.Give(pin, NotNumber);
            CHECK(probe.Fails(0.1, NotFinite));
            probe.Give(pin, 0.5);
        }

        probe.Give(probe.force, Amount(0.0, NotNumber, 0.0));
        CHECK(probe.Fails(0.1, NotFinite));
        probe.Give(probe.force, Amount(0.0, Huge, 0.0));
        probe.Give(probe.strength, 0.0);
        (void)probe.Fails(1.0, NotFinite);
        (void)probe.Fails(1.0e3, NotFinite);
        probe.Give(probe.force, Amount(0.0));
        probe.Give(probe.strength, 4.0);
        probe.input.deltaSeconds = 0.1;
        CHECK(probe.Run().isComplete);
        CHECK(probe.Take(0).translation.IsFinite() && probe.Take(0).rotation.IsFinite());
    }

    SpringProbe rotation(RotationKey, Type::Float);
    rotation.Input(0).Get<Quatd>() = Quatd(0.0, 0.0, 0.0, 0.0);
    CHECK(rotation.Fails(0.1, Invalid));
}

// 60프레임에서 UE의 식과 같다. 보이는 것은 한 걸음 늦다.
TEST(RigVerlet_FollowsTheFormula) {
    TimedProbe probe(VerletKey, Type::Float);
    const Vec3d first(1.0, 2.0, 3.0);
    const Vec3d target(30.0, -10.0, 5.0);
    const Vec3d force(0.0, 0.0, -40.0);
    probe.Input(0).Get<Vec3d>() = first;
    probe.Step(4.0);
    CHECK(probe.Output(0).Get<Vec3d>() == first);
    probe.Input(0).Get<Vec3d>() = target;
    probe.Input(4).Get<Vec3d>() = force;
    Vec3d place = first;
    Vec3d velocity;
    Vec3d shown = place;
    // 걸음의 앞뒤가 나머지에 흔들리지 않게 반 걸음을 먼저 간다.
    probe.Step(StepSeconds * 0.5);
    for (uint32 frame = 0; frame < 60; ++frame) {
        probe.Step(StepSeconds);
        shown = place;
        const Vec3d pushed = (target - place) * 64.0 + force;
        velocity = Lerp(velocity, pushed, 5.0 * StepSeconds) * 0.99;
        place += velocity * StepSeconds;
        CHECK(frame == 0 || GapOf(probe.Output(0).Get<Vec3d>(), (shown + place) * 0.5) < 0.5);
    }

    CHECK(Distance(place, first) > 5.0);
}

TEST(RigVerlet_IsTheSameAtAnyFrameRate) {
    for (const double strength : {64.0, 1.0e12, -5.0}) {
        Vec3d places[3];
        constexpr uint32 Frames[] = {30, 60, 199};
        for (uint32 index = 0; index < 3; ++index) {
            TimedProbe probe(VerletKey, Type::Float);
            probe.Give(1, strength);
            probe.Step(0.0);
            probe.Input(0).Get<Vec3d>() = Vec3d(20.0, 0.0, 0.0);
            // 첫 걸음의 목표가 프레임마다 다르게 섞이지 않게 한 번 옮겨 둔다.
            probe.Step(StepSeconds * 0.01);
            probe.Play(1.003, Frames[index]);
            places[index] = probe.Output(0).Get<Vec3d>();
            CHECK(GapOf(places[index], places[0]) < 1.0e-6);
            CHECK(places[index].Length() < 100.0);
            probe.Play(30.0, 100);
            CHECK(probe.Output(0).Get<Vec3d>().Length() < 100.0);
        }
    }

    TimedProbe probe(VerletKey, Type::Float);
    for (const uint32 pin : {1u, 2u, 3u}) {
        const double value = probe.Input(pin).Get<double>();
        probe.Give(pin, NotNumber);
        CHECK(probe.Fails(0.1, NotFinite));
        probe.Give(pin, value);
    }

    for (const uint32 pin : {0u, 4u}) {
        probe.Input(pin).Get<Vec3d>().z = NotNumber;
        CHECK(probe.Fails(0.1, NotFinite));
        probe.Input(pin).Get<Vec3d>().z = 0.0;
    }
}

// 범위 → 크기와 더하기 → 자르기 → 따라가기의 차례다.
TEST(RigAlphaInterpolate_AppliesTheStepsInOrder) {
    TimedProbe plain(AlphaKey, Type::Float);
    plain.Give(0, Amount(3.0));
    plain.Give(1, 2.0);
    plain.Give(2, -1.0);
    plain.Step(0.1);
    CHECK(plain.Take(0).translation.x == 5.0);

    TimedProbe probe(AlphaKey, Type::Vec3, AlphaSettings(true, true, true));
    constexpr double Pins[] = {10.0, 20.0, 0.0, 4.0, 2.0, 1.0, 0.0, 6.0, 3.0, 1.0};
    for (uint32 pin = 0; pin < 10; ++pin) {
        probe.Give(pin + 1, Pins[pin]);
    }

    probe.Give(0, Amount(12.5, 40.0, -5.0));
    probe.Step(0.5);
    CHECK(probe.Take(0).translation == Vec3d(3.0, 6.0, 0.0));
    // 커지는 축은 Speed Up, 작아지는 축은 Speed Down으로 간다.
    probe.Give(0, Amount(16.25, 15.0, 10.0));
    probe.Play(0.5, 6);
    const double up = 1.0 - Exp(-1.5);
    const double down = 1.0 - Exp(-0.5);
    CHECK(GapOf(probe.Take(0).translation,
                Vec3d(3.0 + 3.0 * up, 6.0 - 1.0 * down, 0.0 + 1.0 * up)) < 1.0e-9);
    const Vec3d before = probe.Take(0).translation;
    probe.Give(0, Amount(0.0, 0.0, 0.0));
    probe.Step(0.0);
    CHECK(probe.Take(0).translation == before);
    // 0 이하면 바로 간다.
    probe.Give(10, 0.0);
    probe.Step(0.001);
    CHECK(probe.Take(0).translation == Vec3d(0.0, 0.0, 0.0));
}

TEST(RigAlphaInterpolate_AcceptsEmptyRanges) {
    TimedProbe step(AlphaKey, Type::Float, AlphaSettings(true, false, false));
    step.Give(1, 5.0);
    step.Give(2, 5.0);
    step.Give(3, 10.0);
    step.Give(4, 20.0);
    step.Give(0, Amount(4.9));
    step.Step(0.1);
    CHECK(step.Take(0).translation.x == 10.0);
    step.Give(0, Amount(5.0));
    step.Step(0.1);
    CHECK(step.Take(0).translation.x == 20.0);

    // 최소가 최대보다 크면 최소다.
    TimedProbe clamped(AlphaKey, Type::Float, AlphaSettings(false, true, false));
    clamped.Give(3, 4.0);
    clamped.Give(4, 2.0);
    for (const double value : {0.0, 3.0, 9.0}) {
        clamped.Give(0, Amount(value));
        clamped.Step(0.1);
        CHECK(clamped.Take(0).translation.x == 4.0);
    }

    TimedProbe probe(AlphaKey, Type::Float, AlphaSettings(true, true, true));
    for (uint32 pin = 1; pin <= 10; ++pin) {
        const double value = probe.Input(pin).Get<double>();
        probe.Give(pin, NotNumber);
        CHECK(probe.Fails(0.1, NotFinite));
        probe.Give(pin, value);
    }

    probe.Give(0, Amount(NotNumber));
    CHECK(probe.Fails(0.1, NotFinite));
}

} // namespace rig_follow_node_tests_file
