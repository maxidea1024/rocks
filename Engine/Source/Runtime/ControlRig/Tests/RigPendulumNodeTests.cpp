#include "RigSwayScene.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>

// 사슬의 마디마다 매단 진자를 시험한다(Docs/Design/ControlRig 14.2절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_pendulum_node_tests_file {

namespace {

constexpr StringView PendulumNodes[] = {"Rig.ChainPendulum"};
constexpr StringView PendulumKey = "Rig.ChainPendulum";

enum PendulumPin : uint32 {
    Items,
    Stiffness,
    Gravity,
    Blend,
    Drag,
    Minimum,
    Maximum,
    Ease,
    UnwindAxis,
    UnwindMinimum,
    UnwindMaximum,
    Weight,
    MoveChildren
};

const Vec3d UnitX(1.0, 0.0, 0.0);
const Vec3d UnitY(0.0, 1.0, 0.0);

// 끝까지 따라가는 진자다.
struct PendulumScene : SwayScene {
    explicit PendulumScene(Span<const Transform3d> locals) noexcept
        : SwayScene(PendulumKey, locals) {
        Give(Minimum, 1.0);
        Give(Maximum, 1.0);
    }

    void Give(uint32 pin, double value) noexcept {
        Input(pin).Get<double>() = value;
    }

    void Pull(const Vec3d& gravity) noexcept {
        Input(Gravity).Get<Vec3d>() = gravity;
    }
};

struct StraightTail {
    static constexpr uint32 Count = 5;
    Transform3d locals[Count] = {At(3.0, 0.0, 0.0), At(10.0, 0.0, 0.0), At(10.0, 0.0, 0.0),
                                 At(10.0, 0.0, 0.0), At(10.0, 0.0, 0.0)};
};

// 두 벡터를 단위 벡터 along에 수직인 면에 놓고 잰 각이다.
double TwistBetween(const Vec3d& along, const Vec3d& left, const Vec3d& right) noexcept {
    const Vec3d a = left - along * Dot(left, along);
    const Vec3d b = right - along * Dot(right, along);
    return math::Atan2(Cross(a, b).Length(), Dot(a, b));
}

} // namespace

} // namespace rig_pendulum_node_tests_file

namespace rocks::rig_test {

Span<const StringView> PendulumNodeTests() noexcept {
    return rig_pendulum_node_tests_file::PendulumNodes;
}

} // namespace rocks::rig_test

namespace rig_pendulum_node_tests_file {

// 몸이 가만히 있고 중력이 없으면 굽고 비틀린 꼬리도 그대로다.
TEST(RigPendulum_RestsInThePose) {
    for (uint32 seed = 0; seed < 20; ++seed) {
        SpatialRandom random(seed);
        const RandomTail tail(random);
        PendulumScene scene(tail.locals);
        scene.Give(UnwindMinimum, 1.0);
        scene.Give(Stiffness, seed % 2 == 0 ? 2.0 : 0.0);
        for (uint32 frame = 0; frame < 30; ++frame) {
            scene.Rest(0.021);
        }

        CHECK(scene.GapToRest() < 1.0e-6);
    }
}

// 되돌리는 힘이 없으면 모든 마디가 중력의 쪽으로 늘어진다. 마디의 길이는 그대로다.
TEST(RigPendulum_HangsAlongGravity) {
    const Vec3d down(0.0, 0.0, -1.0);
    for (uint32 seed = 0; seed < 10; ++seed) {
        SpatialRandom random(seed);
        const RandomTail tail(random);
        PendulumScene scene(tail.locals);
        scene.Give(Stiffness, 0.0);
        scene.Pull(down * 300.0);
        for (uint32 frame = 0; frame < 600; ++frame) {
            scene.Rest(StepSeconds);
        }

        for (uint32 link = 1; link < scene.count; ++link) {
            const Vec3d way = scene.Place(link) - scene.Place(link - 1);
            CHECK(math::Abs(way.Length() - tail.locals[link].translation.Length()) < 1.0e-9);
            CHECK(GapOf(way / way.Length(), down) < 1.0e-4);
        }
    }
}

// 마지막 요소의 끝은 앞 마디를 늘인 자리다. 그 방향이 쉬는 회전과 함께 돈다.
TEST(RigPendulum_ExtendsTheLastItem) {
    Transform3d locals[] = {At(3.0, 0.0, 0.0), At(10.0, 0.0, 0.0), Turned(0.0, 70.0, 0.0, 10.0)};
    PendulumScene scene(locals);
    scene.Give(Stiffness, 0.0);
    scene.Pull(Vec3d(0.0, 0.0, -300.0));
    for (uint32 frame = 0; frame < 600; ++frame) {
        scene.Rest(StepSeconds);
    }

    const Vec3d end = locals[2].rotation.Conjugate().RotateVector(UnitX);
    CHECK(GapOf(scene.Link(2).rotation.RotateVector(end), Vec3d(0.0, 0.0, -1.0)) < 1.0e-4);
}

// 몸이 움직이기 시작하면 끝은 뒤에 남고, 멈추면 돌아온다.
TEST(RigPendulum_LagsAndReturns) {
    StraightTail tail;
    PendulumScene scene(tail.locals);
    scene.Rest(0.0);
    Transform3d place = scene.home;
    const Vec3d side = place.rotation.RotateVector(UnitY);
    for (uint32 frame = 0; frame < 20; ++frame) {
        place.translation += side * 5.0;
        scene.MustFrame(StepSeconds, place);
    }

    double behind = 0.0;
    for (uint32 link = 1; link < scene.count; ++link) {
        const double now = Dot(scene.before[link].translation - scene.Place(link), side);
        CHECK(now > behind);
        behind = now;
    }

    CHECK(behind > 5.0);
    for (uint32 frame = 0; frame < 600; ++frame) {
        scene.MustFrame(StepSeconds, place);
    }

    CHECK(scene.GapToRest() < 1.0e-3);
}

// 세기는 첫 요소에서 끝으로 간다. 기본의 첫 요소는 돌지 않는다.
TEST(RigPendulum_GrowsTowardTheEnd) {
    StraightTail tail;
    PendulumScene scene(tail.locals);
    scene.Give(Minimum, 0.0);
    scene.Give(Maximum, 0.5);
    scene.Pull(Vec3d(0.0, 0.0, -500.0));
    for (uint32 frame = 0; frame < 30; ++frame) {
        scene.Rest(StepSeconds);
    }

    CHECK(GapOf(scene.Link(0), scene.before[0]) < 1.0e-9);
    double turned = 0.0;
    for (uint32 link = 1; link < scene.count; ++link) {
        const double now =
            AngularDistance(scene.Local(scene.links[link]).rotation, tail.locals[link].rotation);
        CHECK(now > 0.01);
        turned += now;
    }

    CHECK(turned > 0.1);
}

// 되감기 1이면 끝을 향한 축 둘레로 비틀리지 않는다. 0이면 가장 짧은 회전의 비틀림이 남는다.
TEST(RigPendulum_UnwindsTheTwist) {
    double worst[2] = {};
    for (const uint32 unwinds : {0u, 1u}) {
        SpatialRandom random(12);
        const RandomTail tail(random);
        PendulumScene scene(tail.locals);
        scene.Give(UnwindMinimum, unwinds);
        scene.Give(UnwindMaximum, unwinds);
        scene.Pull(Vec3d(0.0, 0.0, -300.0));
        for (uint32 frame = 0; frame < 60; ++frame) {
            scene.MustFrame(StepSeconds, SwayingBody(frame * StepSeconds));
            for (uint32 link = 1; link + 1 < scene.count; ++link) {
                const Quatd rest = scene.Link(link - 1).rotation * tail.locals[link].rotation;
                const Quatd now = scene.Link(link).rotation;
                worst[unwinds] = math::Max(worst[unwinds], TwistBetween(now.RotateVector(UnitX),
                                                                        rest.RotateVector(UnitY),
                                                                        now.RotateVector(UnitY)));
            }
        }
    }

    CHECK(worst[1] < 1.0e-6);
    CHECK(worst[0] > 0.05);
}

// 프레임의 수가 달라도 같은 자리다. 움직이는 몸에서는 프레임 사이를 직선으로 보는 만큼만 다르다.
TEST(RigPendulum_DoesNotDependOnTheFrameRate) {
    SpatialRandom random(8);
    const RandomTail tail(random);
    const auto stillBody = [](double) noexcept { return At(0.0, 0.0, 90.0); };
    PendulumScene still(tail.locals);
    still.Pull(Vec3d(0.0, 40.0, -200.0));
    PlayOneSecond(still, 60, stillBody);
    PendulumScene moving(tail.locals);
    PlayOneSecond(moving, 60, SwayingBody);
    CHECK(still.GapToRest() > 5.0 && moving.GapToRest() > 5.0);
    for (const uint32 frames : {30u, 120u, 240u, 0u}) {
        PendulumScene other(tail.locals);
        other.Pull(Vec3d(0.0, 40.0, -200.0));
        PlayOneSecond(other, frames, stillBody);
        CHECK(other.GapTo(still) < 1.0e-6);
        PendulumScene swaying(tail.locals);
        PlayOneSecond(swaying, frames, SwayingBody);
        const double gap = swaying.GapTo(moving);
        CHECK(gap < 0.5);
        if (gap >= 0.5) {
            fprintf(stderr, "  %u frames: %g\n", frames, gap);
        }
    }
}

// 0.5초를 넘는 시간은 버린다. 밀린 걸음이 다음 프레임에 이어지지 않는다.
TEST(RigPendulum_DropsTimeBeyondTheLimit) {
    SpatialRandom random(8);
    const RandomTail tail(random);
    PendulumScene stalled(tail.locals);
    PendulumScene steady(tail.locals);
    for (PendulumScene* const scene : {&stalled, &steady}) {
        scene->Pull(Vec3d(0.0, 0.0, -100.0));
        scene->Rest(0.0);
        scene->Rest((scene == &stalled ? 600.25 : 30.25) * StepSeconds);
    }

    CHECK(stalled.GapTo(steady) < 1.0e-6);
    stalled.Rest(StepSeconds);
    steady.Rest(StepSeconds);
    CHECK(stalled.GapTo(steady) < 1.0e-6);
}

// 멈춘 동안에는 그대로다. 첫 실행의 시간은 쓰지 않는다.
TEST(RigPendulum_WaitsWhilePaused) {
    SpatialRandom random(8);
    const RandomTail tail(random);
    PendulumScene scene(tail.locals);
    PendulumScene plain(tail.locals);
    for (PendulumScene* const each : {&scene, &plain}) {
        each->Pull(Vec3d(0.0, 0.0, -100.0));
        each->Rest(each == &scene ? 3.0 : 0.0);
        each->Rest(0.12);
    }

    for (uint32 frame = 0; frame < 5; ++frame) {
        scene.Rest(0.0);
    }

    CHECK(scene.GapTo(plain) == 0.0);
    scene.Rest(0.1);
    plain.Rest(0.1);
    CHECK(scene.GapTo(plain) == 0.0);
}

// 가중이 0이어도 계속 푼다. 되돌리면 늘 켜 둔 것과 같다.
TEST(RigPendulum_KeepsSwingingWithoutWeight) {
    SpatialRandom random(8);
    const RandomTail tail(random);
    PendulumScene scene(tail.locals);
    PendulumScene plain(tail.locals);
    scene.Give(Weight, 0.0);
    for (uint32 frame = 0; frame < 30; ++frame) {
        const Transform3d place = SwayingBody(frame * StepSeconds);
        scene.MustFrame(StepSeconds, place);
        plain.MustFrame(StepSeconds, place);
        CHECK(scene.IsUnchanged());
    }

    scene.Give(Weight, 1.0);
    const Transform3d place = SwayingBody(0.5);
    scene.MustFrame(StepSeconds, place);
    plain.MustFrame(StepSeconds, place);
    CHECK(scene.GapTo(plain) == 0.0 && plain.GapToRest() > 1.0);
}

// 요소가 바뀌면 처음부터다.
TEST(RigPendulum_StartsAgainWithOtherItems) {
    SpatialRandom random(8);
    const RandomTail tail(random);
    PendulumScene scene(tail.locals);
    PlayOneSecond(scene, 60, SwayingBody);
    CHECK(scene.GapToRest() > 5.0);
    scene.AimLinks(scene.count - 1);
    scene.MustFrame(StepSeconds, SwayingBody(1.0));
    CHECK(scene.GapToRest() < 1.0e-6);
}

TEST(RigPendulum_RefusesWrongInput) {
    SpatialRandom random(8);
    const RandomTail tail(random);
    PendulumScene scene(tail.locals);
    for (const uint32 pin :
         {Stiffness, Blend, Drag, Minimum, Maximum, UnwindMinimum, UnwindMaximum, Weight}) {
        const double value = scene.Input(pin).Get<double>();
        scene.Give(pin, NotNumber);
        CHECK(scene.Refuses(NotFinite));
        scene.Give(pin, value);
    }

    scene.Pull(Vec3d(0.0, NotNumber, 0.0));
    CHECK(scene.Refuses(NotFinite));
    scene.Pull(Vec3d(0.0, 0.0, 0.0));
    scene.Input(UnwindAxis).Get<Vec3d>() = Vec3d(0.0, 0.0, 0.0);
    CHECK(scene.Refuses(Invalid));
    scene.Input(UnwindAxis).Get<Vec3d>() = UnitY;
    for (const uint32 used : {0u, 1u}) {
        scene.AimLinks(used);
        CHECK(scene.Refuses(Invalid));
    }
}

// 풀다가 넘치면 알리고 쓰지 않는다. 다음 실행은 처음부터라 망가진 값이 남지 않는다.
TEST(RigPendulum_RecoversFromOverflow) {
    SpatialRandom random(8);
    const RandomTail tail(random);
    PendulumScene scene(tail.locals);
    scene.Rest(0.0);
    scene.Give(Stiffness, Huge);
    const RigExecuteResult result = scene.Frame(StepSeconds, scene.home);
    CHECK(result.failureCount == 1 && result.firstFailure.error == NotFinite);
    CHECK(scene.IsUnchanged());
    scene.Give(Stiffness, 2.0);
    scene.Rest(StepSeconds);
    CHECK(scene.GapToRest() < 1.0e-6);
    scene.Rest(StepSeconds);
    CHECK(scene.GapToRest() < 1.0e-6);
}

} // namespace rig_pendulum_node_tests_file
