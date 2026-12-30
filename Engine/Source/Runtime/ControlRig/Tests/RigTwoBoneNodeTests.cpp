#include "RigNodeCase.h"
#include "RigSpatialRandom.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigTwoBoneIkProperties.generated.h>
#include <ControlRig/RigTwoBoneMathProperties.generated.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>

// 두 마디 팔다리의 노드를 시험한다(Docs/Design/ControlRig 13.6절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_two_bone_node_tests_file {

namespace {

using Type = RigValueType;

constexpr StringView TwoBoneNodes[] = {"Rig.TwoBoneIK", "Rig.TwoBoneIKPositions",
                                       "Rig.TwoBoneIKTransforms", "Rig.PolePosition"};

constexpr Vec3d UnitX(1.0, 0.0, 0.0);
constexpr Vec3d UnitY(0.0, 1.0, 0.0);

// 극이 없을 때 Two Bone IK의 핀이다.
enum LimbPin : uint32 {
    Upper,
    Lower,
    End,
    Target,
    PrimaryAxis,
    SecondaryAxis,
    SecondaryAxisWeight,
    UpperLength,
    LowerLength,
    Weight,
    MoveChildren
};

// Pole이 있으면 그 뒤의 핀이 하나씩 밀린다.
constexpr uint32 Pole = UpperLength;

struct LimbScene : RigNodeProbe {
    // 어깨 아래에 팔이 있고 팔꿈치는 +Y로 조금 굽어 있다. 위 30, 아래 20이다.
    explicit LimbScene(const RigNodeSettings& settings = {},
                       StringView key = "Rig.TwoBoneIK") noexcept
        : RigNodeProbe(key, Type::Float, settings) {
        body = Bone("body", NoElement, Turned(10.0, 20.0, 30.0, 5.0));
        upper = Bone("upper", body, At(100.0, 0.0, 0.0));
        lower = Bone("lower", upper, At(Sine * 30.0, Cosine * 30.0, 0.0));
        end = Bone("end", lower, At(20.0, 0.0, 0.0));
    }

    void AimLimb() noexcept {
        Aim(Upper, upper);
        Aim(Lower, lower);
        Aim(End, end);
    }

    Transform3d& Goal() noexcept {
        return Input(Target).Get<Transform3d>();
    }

    double& Number(uint32 pin) noexcept {
        return Input(pin).Get<double>();
    }

    Vec3d Place(uint32 element) noexcept {
        return Global(element).translation;
    }

    void MustRun() noexcept {
        const RigExecuteResult result = Run();
        CHECK(result.isComplete && result.failureCount == 0);
    }

    // 위와 아래의 첫째 축이 다음 관절을 보고, 둘째 축은 팔이 굽는 면 안에 있다.
    bool PointsAlong() noexcept {
        const Vec3d joints[] = {Place(upper), Place(lower), Place(end)};
        const Vec3d normal =
            Cross(joints[1] - joints[0], joints[2] - joints[1]).NormalizedOr(Vec3d());
        bool isRight = true;
        for (uint32 bone = 0; bone < 2; ++bone) {
            const Quatd rotation = Global(bone == 0 ? upper : lower).rotation;
            const Vec3d along = (joints[bone + 1] - joints[bone]).NormalizedOr(Vec3d());
            isRight = isRight && GapOf(rotation.RotateVector(UnitX), along) < 1.0e-8 &&
                      math::Abs(Dot(rotation.RotateVector(UnitY), normal)) < 1.0e-8;
        }

        return isRight;
    }

    static constexpr double Sine = 0.96;
    static constexpr double Cosine = 0.28;
    uint32 body = 0;
    uint32 upper = 0;
    uint32 lower = 0;
    uint32 end = 0;
};

RigNodeSettings WithPole(RigPoleKind kind, bool isInSpace = false) noexcept {
    return RigNodeSettings::With<RigTwoBoneIkProperties>(
        [&](nodegraph::NodePropertyWriter& writer) noexcept {
            CHECK(writer.WriteEnum("poleKind", kind));
            CHECK(writer.WriteBool("isPoleInSpace", isInSpace));
        });
}

} // namespace

} // namespace rig_two_bone_node_tests_file

namespace rocks::rig_test {

Span<const StringView> TwoBoneNodeTests() noexcept {
    return rig_two_bone_node_tests_file::TwoBoneNodes;
}

} // namespace rocks::rig_test

namespace rig_two_bone_node_tests_file {

// 닿는 목표에는 끝이 그대로 놓이고, 길이는 처음 자세의 것이며, 지금 굽은 쪽을 지킨다.
TEST(RigTwoBoneNodes_ReachTheTarget) {
    for (uint32 seed = 1; seed <= 300; ++seed) {
        SpatialRandom random(seed);
        LimbScene scene;
        scene.AimLimb();
        const Vec3d root = scene.Place(scene.upper);
        const Vec3d elbow = scene.Place(scene.lower) - root;
        const Vec3d way = random.Vector().NormalizedOr(UnitX);
        scene.Goal() = Transform3d(random.Rotation(), root + way * random.Between(12.0, 48.0),
                                   Vec3d(2.0, 1.0, 0.5));
        const Transform3d goal = scene.Goal();
        scene.MustRun();
        CHECK(GapOf(scene.Global(scene.end), goal) < 1.0e-8);
        CHECK(math::Abs(Distance(scene.Place(scene.upper), scene.Place(scene.lower)) - 30.0) <
              1.0e-8);
        CHECK(math::Abs(Distance(scene.Place(scene.lower), scene.Place(scene.end)) - 20.0) <
              1.0e-8);
        CHECK(GapOf(scene.Place(scene.upper), root) < 1.0e-9);
        CHECK(scene.PointsAlong());
        const Vec3d side = elbow - ProjectOntoUnit(elbow, way);
        CHECK(Dot(scene.Place(scene.lower) - root, side) > 0.0);
    }
}

// 둘째 축이 없어도 닿는다. 굴리지 않을 뿐이다.
TEST(RigTwoBoneNodes_ReachWithoutASecondaryAxis) {
    LimbScene scene;
    scene.AimLimb();
    const Vec3d root = scene.Place(scene.upper);
    scene.Goal() = At(0.0, 0.0, 0.0);
    scene.Goal().translation = root + Vec3d(20.0, 15.0, 10.0);
    const Transform3d goal = scene.Goal();
    scene.Input(SecondaryAxis).Get<Vec3d>() = Vec3d();
    scene.MustRun();
    CHECK(GapOf(scene.Global(scene.end), goal) < 1.0e-8);
    CHECK(GapOf(scene.Place(scene.upper), root) < 1.0e-9);
}

// 팔이 접히는 동안 굴림이 뒤집히지 않는다. 위 마디가 목표의 선에서 90도를 넘게 돌아도 그렇다.
TEST(RigTwoBoneNodes_FoldWithoutFlipping) {
    LimbScene scene;
    // 아래 마디가 더 길어 위 마디가 뒤로 넘어간다.
    scene.AimLimb();
    scene.Number(UpperLength) = 20.0;
    scene.Number(LowerLength) = 30.0;
    const Vec3d root = scene.Place(scene.upper);
    const Vec3d way = (scene.Place(scene.end) - root).NormalizedOr(UnitX);
    Quatd last[2];
    double widest = 0.0;
    for (double distance = 49.0; distance >= 11.0; distance -= 0.1) {
        scene.Goal().translation = root + way * distance;
        scene.MustRun();
        const Quatd now[2] = {scene.Global(scene.upper).rotation,
                              scene.Global(scene.lower).rotation};
        CHECK(distance == 49.0 ||
              (AngularDistance(now[0], last[0]) < 0.1 && AngularDistance(now[1], last[1]) < 0.1));
        CHECK(scene.PointsAlong());
        last[0] = now[0];
        last[1] = now[1];
        const Vec3d upper = scene.Place(scene.lower) - root;
        widest = math::Max(widest, math::Acos(Dot(upper, way) / upper.Length()));
    }

    CHECK(widest > 2.0);
}

// 극은 자리로도 방향으로도, 다른 요소를 기준으로도 준다. 관절은 그쪽에 있다.
TEST(RigTwoBoneNodes_BendTowardThePole) {
    for (uint32 seed = 1; seed <= 200; ++seed) {
        SpatialRandom random(seed);
        for (const RigPoleKind kind : {RigPoleKind::Position, RigPoleKind::Direction}) {
            for (const bool isInSpace : {false, true}) {
                LimbScene scene(WithPole(kind, isInSpace));
                const uint32 space = scene.Bone("space", NoElement, random.Any());
                scene.AimLimb();
                const Vec3d root = scene.Place(scene.upper);
                const Vec3d pole = random.Vector(80.0);
                scene.Input(Pole).Get<Vec3d>() = pole;
                if (isInSpace) {
                    scene.Aim(Pole + 1, space);
                }

                const Vec3d way = random.Vector().NormalizedOr(UnitX);
                scene.Goal().translation = root + way * 30.0;
                scene.MustRun();
                const Transform3d parent = scene.Global(space);
                const Vec3d turned = isInSpace ? parent.rotation.RotateVector(pole) : pole;
                const Vec3d placed = turned + (isInSpace ? parent.translation : Vec3d());
                const Vec3d wanted = kind == RigPoleKind::Direction ? turned : placed - root;
                const Vec3d joint = scene.Place(scene.lower) - root;
                const Vec3d bend = joint - ProjectOntoUnit(joint, way);
                const Vec3d side = wanted - ProjectOntoUnit(wanted, way);
                CHECK(GapOf(bend / bend.Length(), side / side.Length()) < 1.0e-7);
                CHECK(scene.PointsAlong());
                CHECK(GapOf(scene.Place(scene.end), scene.Goal().translation) < 1.0e-8);
            }
        }
    }
}

// 가중이 1보다 작아도 두 마디의 길이는 그대로이고, 0에 가까우면 거의 그대로다.
TEST(RigTwoBoneNodes_BlendKeepsTheLengths) {
    for (const double weight : {1.0e-6, 0.25, 0.5, 0.9}) {
        LimbScene scene;
        scene.AimLimb();
        // 관절이 첫째 축 위에 있지 않아 회전만 섞어서는 자리가 맞지 않는다.
        const Transform3d before[] = {scene.Global(scene.upper), scene.Global(scene.lower),
                                      scene.Global(scene.end)};
        scene.Goal().translation = scene.Place(scene.upper) + Vec3d(5.0, -10.0, 25.0);
        scene.Number(Weight) = weight;
        scene.MustRun();
        CHECK(math::Abs(Distance(scene.Place(scene.upper), scene.Place(scene.lower)) - 30.0) <
              1.0e-8);
        CHECK(math::Abs(Distance(scene.Place(scene.lower), scene.Place(scene.end)) - 20.0) <
              1.0e-8);
        const double moved = Distance(scene.Place(scene.end), before[2].translation);
        CHECK(moved > 0.0 && (weight > 1.0e-3 || moved < 1.0e-3));
        CHECK(weight > 1.0e-3 || GapOf(scene.Global(scene.lower), before[1]) < 1.0e-3);
    }
}

// 크기가 바뀐 팔은 길이도 그만큼 바뀐다. 적은 길이가 있으면 그것을 쓴다.
TEST(RigTwoBoneNodes_MeasureTheInitialPose) {
    LimbScene scene;
    scene.AimLimb();
    Transform3d big = scene.Global(scene.body);
    big.scale = Vec3d(2.0, 2.0, 2.0);
    CHECK(scene.hierarchy.SetTransform(scene.body, big, RigSpace::Global));
    const Vec3d root = scene.Place(scene.upper);
    scene.Goal().translation = root + Vec3d(1000.0, 0.0, 0.0);
    scene.MustRun();
    CHECK(GapOf(scene.Place(scene.lower), root + Vec3d(60.0, 0.0, 0.0)) < 1.0e-8);
    CHECK(GapOf(scene.Place(scene.end), root + Vec3d(100.0, 0.0, 0.0)) < 1.0e-8);
    scene.Number(UpperLength) = 7.0;
    scene.Number(LowerLength) = 3.0;
    scene.MustRun();
    CHECK(GapOf(scene.Place(scene.lower), root + Vec3d(7.0, 0.0, 0.0)) < 1.0e-8);
    CHECK(GapOf(scene.Place(scene.end), root + Vec3d(10.0, 0.0, 0.0)) < 1.0e-8);
}

TEST(RigTwoBoneNodes_StretchWhenAllowed) {
    LimbScene scene(RigNodeSettings::With<RigTwoBoneIkProperties>(
        [](nodegraph::NodePropertyWriter& writer) noexcept {
            CHECK(writer.WriteBool("allowsStretch", true));
        }));
    scene.AimLimb();
    const Vec3d root = scene.Place(scene.upper);
    scene.Goal().translation = root + Vec3d(60.0, 0.0, 0.0);
    // 길이 둘 다음이 Stretch Start와 Maximum Stretch다.
    scene.Number(Weight) = 0.75;
    scene.Number(Weight + 1) = 1.25;
    scene.MustRun();
    CHECK(GapOf(scene.Place(scene.end), root + Vec3d(60.0, 0.0, 0.0)) < 1.0e-8);
    scene.Goal().translation = root + Vec3d(600.0, 0.0, 0.0);
    scene.MustRun();
    CHECK(GapOf(scene.Place(scene.end), root + Vec3d(62.5, 0.0, 0.0)) < 1.0e-8);
}

// 끝 요소가 없으면 Lower Length가 끝의 자리를 정한다.
TEST(RigTwoBoneNodes_WorkWithoutAnEnd) {
    LimbScene scene(RigNodeSettings::With<RigTwoBoneIkProperties>(
        [](nodegraph::NodePropertyWriter& writer) noexcept {
            CHECK(writer.WriteBool("hasEnd", false));
        }));
    scene.Aim(Upper, scene.upper);
    scene.Aim(Lower, scene.lower);
    const Vec3d root = scene.Place(scene.upper);
    const Transform3d before = scene.Global(scene.lower);
    scene.Input(Target - 1).Get<Transform3d>().translation = root + Vec3d(0.0, 0.0, 35.0);
    CHECK(IsFailure(scene.Run(), RigNodeError::InvalidValue, scene.hierarchy.Key(scene.lower)));
    CHECK(GapOf(scene.Global(scene.lower), before) == 0.0);
    scene.Number(LowerLength - 1) = 20.0;
    scene.MustRun();
    const Transform3d lower = scene.Global(scene.lower);
    CHECK(GapOf(lower.translation + lower.rotation.RotateVector(UnitX) * 20.0,
                root + Vec3d(0.0, 0.0, 35.0)) < 1.0e-8);
    // 끝 본은 부모를 따라간다.
    CHECK(GapOf(scene.Place(scene.end), root + Vec3d(0.0, 0.0, 35.0)) < 1.0e-8);
}

TEST(RigTwoBoneNodes_RejectBadInput) {
    struct BadLimb {
        void (*spoil)(LimbScene&) noexcept;
        RigNodeError error;
    };
    const BadLimb cases[] = {
        {[](LimbScene& scene) noexcept { scene.Aim(Lower, NoElement); },
         RigNodeError::MissingElement},
        {[](LimbScene& scene) noexcept { scene.Aim(Lower, scene.upper); }, Invalid},
        // 차례가 뒤집혔다.
        {[](LimbScene& scene) noexcept {
             scene.Aim(Upper, scene.end);
             scene.Aim(End, scene.upper);
         },
         Invalid},
        {[](LimbScene& scene) noexcept { scene.Goal().translation.x = NotNumber; }, NotFinite},
        {[](LimbScene& scene) noexcept { scene.Goal().rotation = Quatd(0.0, 0.0, 0.0, 0.0); },
         NotFinite},
        {[](LimbScene& scene) noexcept { scene.Input(PrimaryAxis).Get<Vec3d>() = Vec3d(); },
         Invalid},
        {[](LimbScene& scene) noexcept { scene.Number(UpperLength) = NotNumber; }, NotFinite},
        {[](LimbScene& scene) noexcept { scene.Number(Weight) = NotNumber; }, NotFinite},
        {[](LimbScene& scene) noexcept { scene.Number(SecondaryAxisWeight) = NotNumber; },
         NotFinite},
    };
    for (const BadLimb& bad : cases) {
        LimbScene scene;
        scene.AimLimb();
        bad.spoil(scene);
        const Transform3d before[] = {scene.Global(scene.upper), scene.Global(scene.lower),
                                      scene.Global(scene.end)};
        const RigExecuteResult result = scene.Run();
        CHECK(result.failureCount == 1 && result.firstFailure.error == bad.error);
        CHECK(GapOf(scene.Global(scene.upper), before[0]) == 0.0);
        CHECK(GapOf(scene.Global(scene.lower), before[1]) == 0.0);
        CHECK(GapOf(scene.Global(scene.end), before[2]) == 0.0);
    }

    // 가중이 0이면 틀린 것도 알리지 않는다.
    LimbScene scene;
    scene.Number(Weight) = 0.0;
    scene.MustRun();
}

// 자식을 두고 가면 손가락은 제자리다. 어느 요소도 스스로를 두 번 옮기지 않는다.
TEST(RigTwoBoneNodes_CanLeaveTheChildrenBehind) {
    for (const bool moves : {true, false}) {
        LimbScene scene;
        const uint32 finger = scene.Bone("finger", scene.end, At(3.0, 0.0, 0.0));
        const uint32 twist = scene.Bone("twist", scene.upper, At(10.0, 0.0, 0.0));
        const Transform3d before[] = {scene.Global(finger), scene.Global(twist)};
        const Transform3d local = scene.Local(finger);
        scene.AimLimb();
        scene.Input(MoveChildren).Get<bool>() = moves;
        scene.Goal() = Transform3d(Quatd::Identity(),
                                   scene.Place(scene.upper) + Vec3d(0.0, 30.0, 0.0), Vec3d::One());
        const Transform3d goal = scene.Goal();
        scene.MustRun();
        CHECK(GapOf(scene.Global(scene.end), goal) < 1.0e-8);
        CHECK(moves ? GapOf(scene.Local(finger), local) < 1.0e-9
                    : GapOf(scene.Global(finger), before[0]) < 1.0e-9);
        CHECK(moves == (GapOf(scene.Global(twist), before[1]) > 1.0));
    }
}

// 값 노드는 요소 노드와 같은 답을 준다. 틀리면 받은 것을 그대로 낸다.
TEST(RigTwoBoneNodes_MathMatchesTheLimb) {
    for (uint32 seed = 1; seed <= 100; ++seed) {
        SpatialRandom random(seed);
        LimbScene limb;
        limb.AimLimb();
        LimbScene transforms({}, "Rig.TwoBoneIKTransforms");
        LimbScene positions({}, "Rig.TwoBoneIKPositions");
        const uint32 bones[] = {limb.upper, limb.lower, limb.end};
        for (uint32 bone = 0; bone < 3; ++bone) {
            transforms.Input(bone).Get<Transform3d>() = limb.Global(bones[bone]);
            positions.Input(bone).Get<Vec3d>() = limb.Place(bones[bone]);
        }

        limb.Goal() = Transform3d(random.Rotation(), limb.Place(limb.upper) + random.Vector(35.0),
                                  Vec3d::One());
        transforms.Goal() = limb.Goal();
        positions.Input(Target).Get<Vec3d>() = limb.Goal().translation;
        limb.MustRun();
        transforms.MustRun();
        positions.MustRun();
        for (uint32 bone = 0; bone < 3; ++bone) {
            CHECK(GapOf(transforms.Output(bone).Get<Transform3d>(), limb.Global(bones[bone])) <
                  1.0e-8);
        }

        CHECK(GapOf(positions.Output(0).Get<Vec3d>(), limb.Place(limb.lower)) < 1.0e-8);
        CHECK(GapOf(positions.Output(1).Get<Vec3d>(), limb.Place(limb.end)) < 1.0e-8);

        transforms.Goal().translation.x = NotNumber;
        positions.Input(Target).Get<Vec3d>().x = NotNumber;
        CHECK(transforms.Run().firstFailure.error == NotFinite);
        CHECK(positions.Run().firstFailure.error == NotFinite);
        CHECK(GapOf(transforms.Output(1).Get<Transform3d>(),
                    transforms.Input(1).Get<Transform3d>()) < 1.0e-12);
        CHECK(positions.Output(0).Get<Vec3d>() == positions.Input(1).Get<Vec3d>());
    }
}

// 극의 자리를 되먹이면 관절이 움직이지 않는다. 다 편 팔은 처음 자세의 굽은 쪽을 위 본과 함께
// 돌린다.
TEST(RigTwoBoneNodes_PolePositionRoundTrips) {
    for (uint32 seed = 1; seed <= 100; ++seed) {
        SpatialRandom random(seed);
        LimbScene pole({}, "Rig.PolePosition");
        LimbScene limb(WithPole(RigPoleKind::Position));
        for (LimbScene* const scene : {&pole, &limb}) {
            scene->AimLimb();
        }

        const Transform3d bent(random.Rotation(), Vec3d(random.Between(5.0, 25.0), 5.0, 0.0),
                               Vec3d::One());
        for (LimbScene* const scene : {&pole, &limb}) {
            CHECK(scene->hierarchy.SetTransform(scene->lower, bent, RigSpace::Local));
        }

        pole.MustRun();
        CHECK(!pole.Output(1).Get<bool>());
        const Vec3d place = pole.Output(0).Get<Vec3d>();
        const double upper = Distance(pole.Place(pole.upper), pole.Place(pole.lower));
        CHECK(math::Abs(Distance(place, pole.Place(pole.lower)) - upper - 20.0) < 1.0e-8);
        limb.Input(Pole).Get<Vec3d>() = place;
        limb.Goal() = limb.Global(limb.end);
        limb.Number(UpperLength + 1) = upper;
        limb.Number(LowerLength + 1) = 20.0;
        const Vec3d elbow = limb.Place(limb.lower);
        limb.MustRun();
        CHECK(GapOf(limb.Place(limb.lower), elbow) < 1.0e-6);
    }

    LimbScene straight({}, "Rig.PolePosition");
    straight.AimLimb();
    const Transform3d upper = straight.Global(straight.upper);
    const Vec3d first = upper.rotation.RotateVector(UnitY);
    straight.MustRun();
    CHECK(Dot(straight.Output(0).Get<Vec3d>() - straight.Place(straight.lower), first) > 40.0);
    // 팔을 펴고 위 본을 굴린다.
    const Quatd roll = Quatd::FromUnitAxisAngle(UnitX, 1.0);
    CHECK(straight.hierarchy.SetTransform(
        straight.upper, Transform3d(roll, Vec3d(100.0, 0.0, 0.0), Vec3d::One()), RigSpace::Local));
    CHECK(straight.hierarchy.SetTransform(straight.lower, At(30.0, 0.0, 0.0), RigSpace::Local));
    straight.MustRun();
    CHECK(straight.Output(1).Get<bool>());
    const Vec3d side = straight.Output(0).Get<Vec3d>() - straight.Place(straight.lower);
    CHECK(GapOf(side, straight.Global(straight.upper).rotation.RotateVector(UnitY) * 50.0) <
          1.0e-6);
    // 처음 자세를 물으면 굽어 있다.
    straight.Input(4).Get<bool>() = true;
    straight.MustRun();
    CHECK(!straight.Output(1).Get<bool>());
    // 음수인 거리는 관절의 자리다.
    straight.Input(4).Get<bool>() = false;
    straight.Number(3) = -2.0;
    straight.MustRun();
    CHECK(GapOf(straight.Output(0).Get<Vec3d>(), straight.Place(straight.lower)) < 1.0e-9);
}

} // namespace rig_two_bone_node_tests_file
