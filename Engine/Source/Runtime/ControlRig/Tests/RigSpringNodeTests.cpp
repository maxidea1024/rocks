#include "RigSwayScene.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigSpringIkOverTimeProperties.generated.h>
#include <ControlRig/RigSpringIkProperties.generated.h>
#include <ControlRig/RigTransformMath.h>
#include <Core/Math/MathUtility.h>

// 사슬의 양끝을 붙들고 사이를 스프링으로 푸는 노드를 시험한다(Docs/Design/ControlRig 14.2절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_spring_node_tests_file {

namespace {

constexpr StringView SpringNodes[] = {"Rig.SpringIK", "Rig.SpringIKOverTime"};
constexpr StringView SpringKey = "Rig.SpringIK";
constexpr StringView OverTimeKey = "Rig.SpringIKOverTime";

enum SpringPin : uint32 {
    Items,
    ChainStrength,
    EndStrength,
    EndRatio,
    RootStrength,
    RootRatio,
    Damping,
    Pole,
    FlipPole,
    PrimaryAxis,
    SecondaryAxis,
    Weight,
    MoveChildren
};

const Vec3d UnitX(1.0, 0.0, 0.0);
const Vec3d UnitY(0.0, 1.0, 0.0);
const Vec3d UnitZ(0.0, 0.0, 1.0);

struct SpringChoice {
    int32 iterations = 10;
    bool keepsLengths = false;
    RigTargetKind poleKind = RigTargetKind::Direction;
    bool isPoleInSpace = false;
};

template <typename Properties>
RigNodeSettings SpringSettings(const SpringChoice& choice) noexcept {
    return RigNodeSettings::With<Properties>(
        [&choice](nodegraph::NodePropertyWriter& writer) noexcept {
            if constexpr (IsSameV<Properties, RigSpringIkProperties>) {
                CHECK(writer.WriteInteger("iterations", choice.iterations));
            }

            CHECK(writer.WriteBool("keepsLengths", choice.keepsLengths));
            CHECK(writer.WriteEnum("poleKind", choice.poleKind));
            CHECK(writer.WriteBool("isPoleInSpace", choice.isPoleInSpace));
        });
}

RigNodeSettings SettingsOf(StringView key, const SpringChoice& choice) noexcept {
    return key == SpringKey ? SpringSettings<RigSpringIkProperties>(choice)
                            : SpringSettings<RigSpringIkOverTimeProperties>(choice);
}

struct SpringScene : SwayScene {
    SpringScene(StringView key, Span<const Transform3d> locals,
                const SpringChoice& choice = {}) noexcept
        : SwayScene(key, locals, SettingsOf(key, choice)) {
    }

    void Give(uint32 pin, double value) noexcept {
        Input(pin).Get<double>() = value;
    }

    // 마지막 본의 쉬는 자리를 바꾼다. Initial의 길이는 그대로다.
    void Reach(const Vec3d& place) noexcept {
        Transform3d parent = home;
        for (uint32 link = 0; link + 1 < count; ++link) {
            parent = PlaceRigTransform(locals[link], parent);
        }

        Transform3d wanted = PlaceRigTransform(locals[count - 1], parent);
        wanted.translation = place;
        locals[count - 1] = RemoveRigTransform(wanted, parent, Transform3d());
    }

    // 사이의 점들이 pole 쪽으로 떨어진 거리의 합이다.
    double TotalBend(const Vec3d& pole) noexcept {
        double total = 0.0;
        for (uint32 link = 1; link + 1 < count; ++link) {
            total += Bend(link, pole);
        }

        return total;
    }

    // 점이 두 끝을 이은 선에서 pole 쪽으로 떨어진 거리다.
    double Bend(uint32 link, const Vec3d& pole) noexcept {
        const Vec3d first = Place(0);
        const Vec3d along = Place(count - 1) - first;
        const Vec3d axis = along / along.Length();
        const Vec3d way = Place(link) - first;
        const Vec3d side = pole - axis * Dot(pole, axis);
        return Dot(way - axis * Dot(way, axis), side / side.Length());
    }
};

// XZ 면에서 +Z로 굽은 꼬리다. 몸을 항등에 놓으면 기본의 극이 이 면에 있다.
struct ArchedTail {
    static constexpr uint32 Count = 5;
    ArchedTail() noexcept {
        const Vec3d places[Count] = {{0.0, 0.0, 0.0},
                                     {6.0, 0.0, 8.0},
                                     {15.0, 0.0, 12.0},
                                     {26.0, 0.0, 9.0},
                                     {33.0, 0.0, 1.0}};
        for (uint32 link = 0; link < Count; ++link) {
            locals[link] = At(0.0, 0.0, 0.0);
            locals[link].translation = link == 0 ? places[0] : places[link] - places[link - 1];
        }
    }

    Transform3d locals[Count];
};

constexpr double BoneLength = 10.0;

struct StraightTail {
    static constexpr uint32 Count = 5;
    Transform3d locals[Count] = {At(0.0, 0.0, 0.0), At(BoneLength, 0.0, 0.0),
                                 At(BoneLength, 0.0, 0.0), At(BoneLength, 0.0, 0.0),
                                 At(BoneLength, 0.0, 0.0)};
};

const Transform3d Origin = Transform3d::Identity();

} // namespace

} // namespace rig_spring_node_tests_file

namespace rocks::rig_test {

Span<const StringView> SpringNodeTests() noexcept {
    return rig_spring_node_tests_file::SpringNodes;
}

} // namespace rocks::rig_test

namespace rig_spring_node_tests_file {

// 극의 면 안에서 굽은 사슬이면 스프링의 식만 남는다. 식을 따로 적어 견준다.
TEST(RigSpringIk_FollowsTheSprings) {
    constexpr uint32 Count = ArchedTail::Count;
    const ArchedTail tail;
    for (const int32 iterations : {1, 2, 10, 32}) {
        SpringScene scene(SpringKey, tail.locals, SpringChoice{iterations});
        Vec3d first[Count];
        for (uint32 link = 0; link < Count; ++link) {
            first[link] = (link == 0 ? Vec3d() : first[link - 1]) + tail.locals[link].translation;
        }

        scene.home = Origin;
        scene.Reach(Vec3d(25.0, 0.0, 4.0));
        scene.Rest(0.0);
        Vec3d places[Count];
        Vec3d velocities[Count];
        for (uint32 link = 0; link < Count; ++link) {
            places[link] = scene.before[link].translation;
        }

        const auto pull = [&](uint32 from, uint32 to, double ratio, double strength) noexcept {
            const Vec3d way = places[from] - places[to];
            const double rest = Distance(first[from], first[to]) * ratio;
            return way / way.Length() * ((rest - way.Length()) * strength);
        };
        for (int32 step = 0; step < iterations; ++step) {
            Vec3d forces[Count];
            for (uint32 link = 1; link < Count - 1; ++link) {
                forces[link] = pull(link, link - 1, 1.0, link == 1 ? 256.0 : 128.0) +
                               pull(link, link + 1, 1.0, link == Count - 2 ? 256.0 : 128.0);
                forces[link] += link > 1 ? pull(link, 0, 0.5, 64.0) : Vec3d();
                forces[link] += link < Count - 2 ? pull(link, Count - 1, 0.5, 64.0) : Vec3d();
            }

            for (uint32 link = 1; link < Count - 1; ++link) {
                velocities[link] = velocities[link] * 0.6 + forces[link] * StepSeconds;
                places[link] += velocities[link] * StepSeconds;
            }
        }

        for (uint32 link = 0; link < Count; ++link) {
            CHECK(GapOf(scene.Place(link), places[link]) < 1.0e-6);
        }
    }
}

// 이웃 스프링만 있는 세 점은 두 마디의 길이가 맞는 자리에서 멈춘다.
TEST(RigSpringIkOverTime_SettlesAtTheLengths) {
    const Transform3d locals[] = {At(0.0, 0.0, 0.0), At(12.0, 0.0, 0.0), At(9.0, 0.0, 0.0)};
    SpringScene scene(OverTimeKey, locals);
    scene.home = Origin;
    scene.Give(EndStrength, 0.0);
    scene.Give(RootStrength, 0.0);
    scene.Reach(Vec3d(14.0, 3.0, 1.0));
    for (uint32 frame = 0; frame < 900; ++frame) {
        scene.Rest(StepSeconds);
    }

    CHECK(math::Abs(Distance(scene.Place(0), scene.Place(1)) - 12.0) < 1.0e-6);
    CHECK(math::Abs(Distance(scene.Place(1), scene.Place(2)) - 9.0) < 1.0e-6);
    CHECK(GapOf(scene.Place(2), Vec3d(14.0, 3.0, 1.0)) < 1.0e-9);
    CHECK(scene.Bend(1, UnitZ) > 1.0);
}

// 두 끝은 붙들려 있고, 사이의 점은 극의 면에서 극 쪽으로 굽으며, 축은 다음 요소와 극을 본다.
TEST(RigSpringNodes_BendTowardThePole) {
    for (uint32 seed = 0; seed < 40; ++seed) {
        SpatialRandom random(seed);
        const RandomTail tail(random);
        const StringView key = seed % 2 == 0 ? SpringKey : OverTimeKey;
        const bool isPoint = seed % 3 == 0;
        const SpringChoice choice{
            10, false, isPoint ? RigTargetKind::Position : RigTargetKind::Direction, false};
        SpringScene scene(key, tail.locals, choice);
        const Vec3d last = scene.before[scene.count - 1].translation;
        const Vec3d center = (scene.before[0].translation + last) * 0.5;
        Vec3d side = random.Vector();
        side = side / side.Length();
        scene.Input(Pole).Get<Vec3d>() = isPoint ? center + side * 80.0 : side * 0.2;
        scene.Rest(0.0);
        for (uint32 frame = 0; frame < 5; ++frame) {
            scene.Rest(StepSeconds);
        }

        CHECK(GapOf(scene.Place(0), scene.before[0].translation) < 1.0e-9);
        CHECK(GapOf(scene.Place(scene.count - 1), last) < 1.0e-9);
        CHECK(GapOf(scene.Link(scene.count - 1).rotation, scene.before[scene.count - 1].rotation) <
              1.0e-9);
        const Vec3d along = last - scene.Place(0);
        const Vec3d normal = Cross(along, side) / Cross(along, side).Length();
        CHECK(scene.TotalBend(side) > 0.0);
        for (uint32 link = 0; link + 1 < scene.count; ++link) {
            CHECK(math::Abs(Dot(scene.Place(link) - scene.Place(0), normal)) < 1.0e-6);
            const Vec3d way = scene.Place(link + 1) - scene.Place(link);
            const Quatd turn = scene.Link(link).rotation;
            CHECK(GapOf(turn.RotateVector(UnitX), way / way.Length()) < 1.0e-6);
            CHECK(math::Abs(Dot(turn.RotateVector(UnitY), normal)) < 1.0e-6);
        }

        const Vec3d firstWay = scene.Place(1) - scene.Place(0);
        const Vec3d toPole = side * 80.0 + center - scene.Place(0);
        const Vec3d up = toPole - firstWay * (Dot(toPole, firstWay) / firstWay.LengthSquared());
        CHECK(!isPoint || Dot(scene.Link(0).rotation.RotateVector(UnitY), up) > 0.0);
    }
}

// 다 펴진 사슬을 누르면 극 쪽으로, Flip Pole이면 반대쪽으로 굽는다.
TEST(RigSpringNodes_BendAStraightChain) {
    const StraightTail tail;
    for (const StringView key : {SpringKey, OverTimeKey}) {
        for (const bool isFlipped : {false, true}) {
            SpringScene scene(key, tail.locals, SpringChoice{32});
            scene.home = Origin;
            scene.Reach(Vec3d(28.0, 0.0, 0.0));
            // 마지막 본만 당겨져 있으므로 가운데 본들도 선 위에 고르게 놓는다.
            for (uint32 link = 1; link < scene.count; ++link) {
                scene.locals[link].translation = Vec3d(7.0, 0.0, 0.0);
            }

            scene.Input(FlipPole).Get<bool>() = isFlipped;
            // 기본의 비율은 사이의 점을 두 끝으로 당겨, 이만큼 눌러서는 굽지 않는다.
            scene.Give(EndRatio, 1.0);
            scene.Give(RootRatio, 1.0);
            for (uint32 frame = 0; frame < 240; ++frame) {
                scene.Rest(StepSeconds);
            }

            const double bend = scene.TotalBend(UnitZ) * (isFlipped ? -1.0 : 1.0);
            CHECK(bend > (key == SpringKey ? 0.05 : 15.0));
        }
    }
}

// 크게 흔들려도 극의 반대쪽으로 굽은 채 멈추지 않는다. 스프링만으로는 두 쪽이 모두 쉬는 자리다.
TEST(RigSpringIkOverTime_NeverSettlesOnTheWrongSide) {
    const Transform3d locals[] = {At(0.0, 0.0, 0.0), At(12.0, 0.0, 5.0), At(12.0, 0.0, -5.0)};
    for (uint32 seed = 0; seed < 20; ++seed) {
        SpatialRandom random(seed);
        SpringScene scene(OverTimeKey, locals);
        scene.Give(Damping, 0.02);
        Transform3d place = Origin;
        scene.MustFrame(0.0, place);
        for (uint32 frame = 0; frame < 60; ++frame) {
            // 무릎이 뒤늦게 따라오도록 위로 세게 당겼다 놓는다.
            place.translation.z += random.Between(-2.0, 12.0);
            scene.MustFrame(StepSeconds, place);
            CHECK(scene.Bend(1, UnitZ) > -1.0e-9);
        }

        scene.Give(Damping, 0.4);
        for (uint32 frame = 0; frame < 300; ++frame) {
            scene.MustFrame(StepSeconds, place);
        }

        CHECK(scene.Bend(1, UnitZ) > 3.0);
    }
}

// 극이 두 끝을 이은 선의 위로 지나가면 굽은 쪽이 따라 돈다. 점이 튀지 않는다.
TEST(RigSpringIkOverTime_FollowsAMovingPole) {
    const ArchedTail tail;
    SpringScene scene(OverTimeKey, tail.locals);
    scene.home = Origin;
    scene.Rest(0.0);
    for (uint32 frame = 0; frame < 120; ++frame) {
        scene.Rest(StepSeconds);
    }

    Vec3d last = scene.Place(2);
    const double height = scene.Bend(2, UnitZ);
    for (uint32 frame = 1; frame <= 180; ++frame) {
        const double turn = frame * 2.0 * Pi / 180.0;
        const Vec3d pole(0.0, math::Sin(turn), math::Cos(turn));
        scene.Input(Pole).Get<Vec3d>() = pole;
        scene.Rest(StepSeconds);
        const Vec3d now = scene.Place(2);
        CHECK(Distance(now, last) < height * 0.06);
        CHECK(scene.TotalBend(pole) > 0.0);
        last = now;
    }
}

// 극이 두 끝을 이은 선 위에 있으면 굽을 쪽을 정하지 않는다. 오류는 아니다.
TEST(RigSpringNodes_AcceptAPoleOnTheLine) {
    const ArchedTail arched;
    const StraightTail straight;
    for (const StringView key : {SpringKey, OverTimeKey}) {
        for (const Span<const Transform3d> locals :
             {Span<const Transform3d>(arched.locals), Span<const Transform3d>(straight.locals)}) {
            SpringScene scene(key, locals);
            scene.home = Origin;
            Vec3d along;
            for (uint32 link = 1; link < scene.count; ++link) {
                along += locals[link].translation;
            }

            scene.Input(Pole).Get<Vec3d>() = along;
            scene.Rest(0.0);
            scene.Rest(0.1);
            for (uint32 link = 0; link < scene.count; ++link) {
                CHECK(scene.Place(link).IsFinite());
                CHECK(Distance(scene.Place(link), scene.before[link].translation) < 20.0);
            }
        }
    }
}

// 켜면 마디의 길이가 쉬는 길이다. 가중이 반이어도 뼈가 짧아지지 않는다.
TEST(RigSpringNodes_KeepTheLengths) {
    for (uint32 seed = 0; seed < 20; ++seed) {
        SpatialRandom random(seed);
        const RandomTail tail(random);
        const StringView key = seed % 2 == 0 ? SpringKey : OverTimeKey;
        SpringScene scene(key, tail.locals, SpringChoice{10, true});
        scene.Give(Weight, seed % 4 < 2 ? 1.0 : 0.5);
        scene.Rest(0.0);
        for (uint32 frame = 0; frame < 20; ++frame) {
            scene.MustFrame(StepSeconds, SwayingBody(frame * StepSeconds));
        }

        for (uint32 link = 1; link < scene.count; ++link) {
            CHECK(math::Abs(Distance(scene.Place(link), scene.Place(link - 1)) -
                            tail.locals[link].translation.Length()) < 1.0e-6);
        }
    }
}

// 극을 요소를 기준으로 줄 수 있다.
TEST(RigSpringNodes_TakeAPoleInASpace) {
    SpatialRandom random(6);
    const RandomTail tail(random);
    for (const StringView key : {SpringKey, OverTimeKey}) {
        for (const RigTargetKind kind : {RigTargetKind::Position, RigTargetKind::Direction}) {
            SpringScene spaced(key, tail.locals, SpringChoice{10, false, kind, true});
            SpringScene plain(key, tail.locals, SpringChoice{10, false, kind, false});
            const Vec3d pole(20.0, 50.0, -30.0);
            spaced.Input(Pole).Get<Vec3d>() = pole;
            spaced.Aim(Pole + 1, spaced.body);
            plain.Input(Pole).Get<Vec3d>() =
                plain.home.rotation.RotateVector(pole) +
                (kind == RigTargetKind::Position ? plain.home.translation : Vec3d());
            for (uint32 frame = 0; frame < 5; ++frame) {
                spaced.Rest(StepSeconds);
                plain.Rest(StepSeconds);
            }

            CHECK(spaced.GapTo(plain) < 1.0e-7 && plain.GapToRest() > 0.1);
        }
    }
}

// Spring IK는 지금 자세에만 달렸다. 시간도 앞 프레임도 보지 않는다.
TEST(RigSpringIk_ForgetsThePreviousFrame) {
    SpatialRandom random(6);
    const RandomTail tail(random);
    SpringScene scene(SpringKey, tail.locals);
    SpringScene fresh(SpringKey, tail.locals);
    PlayOneSecond(scene, 30, SwayingBody);
    fresh.MustFrame(0.7, SwayingBody(1.0));
    CHECK(scene.GapTo(fresh) == 0.0 && fresh.GapToRest() > 0.1);
}

// 아무리 센 스프링도 점을 멀리 튀게 하지 않는다. 음수는 0이다.
TEST(RigSpringNodes_StayBoundedWithStrongSprings) {
    SpatialRandom random(6);
    const RandomTail tail(random);
    double longest = 0.0;
    for (const Transform3d& local : tail.locals) {
        longest += local.translation.Length();
    }

    for (const double strength : {1.0e4, 1.0e9, 1.0e300, -1.0e300}) {
        for (const StringView key : {SpringKey, OverTimeKey}) {
            SpringScene scene(key, tail.locals, SpringChoice{32});
            scene.Give(ChainStrength, strength);
            scene.Give(EndStrength, strength);
            scene.Give(RootStrength, strength);
            scene.Give(Damping, 0.05);
            for (uint32 frame = 0; frame < 120; ++frame) {
                scene.MustFrame(StepSeconds, SwayingBody(frame * StepSeconds));
                for (uint32 link = 0; link < scene.count; ++link) {
                    CHECK(Distance(scene.Place(link), scene.Place(0)) < longest * 2.0);
                }
            }
        }
    }
}

// 프레임의 수가 달라도 같은 자리다. 움직이는 몸에서는 프레임 사이를 직선으로 보는 만큼만 다르다.
TEST(RigSpringIkOverTime_DoesNotDependOnTheFrameRate) {
    SpatialRandom random(6);
    const RandomTail tail(random);
    const auto stillBody = [](double) noexcept { return At(0.0, 0.0, 90.0); };
    const auto prepare = [](SpringScene& scene) noexcept {
        // 오래 떨게 한다.
        scene.Give(Damping, 0.03);
    };
    SpringScene still(OverTimeKey, tail.locals);
    prepare(still);
    PlayOneSecond(still, 60, stillBody);
    SpringScene moving(OverTimeKey, tail.locals);
    prepare(moving);
    PlayOneSecond(moving, 60, SwayingBody);
    for (const uint32 frames : {30u, 120u, 240u, 0u}) {
        SpringScene other(OverTimeKey, tail.locals);
        prepare(other);
        PlayOneSecond(other, frames, stillBody);
        CHECK(other.GapTo(still) < 1.0e-6);
        SpringScene swaying(OverTimeKey, tail.locals);
        prepare(swaying);
        PlayOneSecond(swaying, frames, SwayingBody);
        const double gap = swaying.GapTo(moving);
        CHECK(gap < 0.5);
        if (gap >= 0.5) {
            fprintf(stderr, "  %u frames: %g\n", frames, gap);
        }
    }
}

// 멈춘 시간, 버린 시간, 가중 0, 바뀐 요소는 진자와 같은 규칙이다.
TEST(RigSpringIkOverTime_KeepsItsPoints) {
    SpatialRandom random(6);
    const RandomTail tail(random);
    SpringScene scene(OverTimeKey, tail.locals);
    SpringScene plain(OverTimeKey, tail.locals);
    scene.Rest(3.0);
    plain.Rest(0.0);
    scene.Give(Weight, 0.0);
    for (uint32 frame = 0; frame < 10; ++frame) {
        const Transform3d place = SwayingBody(frame * StepSeconds);
        scene.MustFrame(StepSeconds, place);
        CHECK(scene.IsUnchanged());
        scene.MustFrame(0.0, place);
        plain.MustFrame(StepSeconds, place);
    }

    scene.Give(Weight, 1.0);
    scene.Rest(600.25 * StepSeconds);
    plain.Rest(600.25 * StepSeconds);
    CHECK(scene.GapTo(plain) == 0.0 && plain.GapToRest() > 0.1);

    SpringScene stalled(OverTimeKey, tail.locals);
    SpringScene steady(OverTimeKey, tail.locals);
    stalled.Rest(0.0);
    steady.Rest(0.0);
    stalled.Rest(600.25 * StepSeconds);
    steady.Rest(30.25 * StepSeconds);
    CHECK(stalled.GapTo(steady) < 1.0e-6);
    stalled.Rest(StepSeconds);
    steady.Rest(StepSeconds);
    CHECK(stalled.GapTo(steady) < 1.0e-6);

    SpringScene other(OverTimeKey, tail.locals);
    other.AimLinks(other.count - 1);
    scene.AimLinks(scene.count - 1);
    other.Rest(0.0);
    scene.Rest(StepSeconds);
    CHECK(scene.GapTo(other) == 0.0);
}

TEST(RigSpringNodes_RefuseWrongInput) {
    SpatialRandom random(6);
    const RandomTail tail(random);
    for (const StringView key : {SpringKey, OverTimeKey}) {
        SpringScene scene(key, tail.locals);
        for (const uint32 pin :
             {ChainStrength, EndStrength, EndRatio, RootStrength, RootRatio, Damping, Weight}) {
            const double value = scene.Input(pin).Get<double>();
            scene.Give(pin, NotNumber);
            CHECK(scene.Refuses(NotFinite));
            scene.Give(pin, value);
        }

        scene.Input(Pole).Get<Vec3d>() = Vec3d(0.0, 0.0, NotNumber);
        CHECK(scene.Refuses(NotFinite));
        scene.Input(Pole).Get<Vec3d>() = UnitZ;
        scene.Input(PrimaryAxis).Get<Vec3d>() = Vec3d();
        CHECK(scene.Refuses(Invalid));
        scene.Input(PrimaryAxis).Get<Vec3d>() = UnitX;
        for (const uint32 used : {0u, 1u, 2u}) {
            scene.AimLinks(used);
            CHECK(scene.Refuses(Invalid));
        }

        // 둘째 축은 없어도 된다.
        scene.AimLinks(scene.count);
        scene.Input(SecondaryAxis).Get<Vec3d>() = Vec3d();
        scene.MustRun();
    }
}

// 모르는 종류는 연결할 때 거절한다. 되풀이하는 수는 1에서 32로 자른다.
TEST(RigSpringNodes_CheckTheSettings) {
    const auto link = [](StringView key, uint32 kind) noexcept {
        RigScene scene;
        RigTestTables tables(scene.allocator);
        const RigNodeSettings settings =
            SettingsOf(key, SpringChoice{10, true, static_cast<RigTargetKind>(kind), false});
        (void)tables.Node(key, RigValueType::Float, settings.View());
        tables.Event(RigEvent::Forward);
        (void)tables.Emit(RigOpcode::End);
        RigProgram program(scene.allocator);
        return program.Link(tables.View(), EngineRigNodes(), scene.names).IsOk();
    };
    for (const StringView key : {SpringKey, OverTimeKey}) {
        CHECK(link(key, 1));
        CHECK(!link(key, 2));
    }

    SpatialRandom random(6);
    const RandomTail tail(random);
    struct Clamped {
        int32 given;
        int32 used;
    };
    for (const Clamped& each : {Clamped{Highest, 32}, Clamped{0, 1}, Clamped{-7, 1}}) {
        SpringScene given(SpringKey, tail.locals, SpringChoice{each.given});
        SpringScene used(SpringKey, tail.locals, SpringChoice{each.used});
        given.Rest(0.0);
        used.Rest(0.0);
        CHECK(given.GapTo(used) == 0.0);
    }
}

} // namespace rig_spring_node_tests_file
