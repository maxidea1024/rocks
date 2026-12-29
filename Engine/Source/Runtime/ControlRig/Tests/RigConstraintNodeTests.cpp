#include "RigNodeCase.h"
#include "RigSpatialRandom.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigAngles.h>
#include <ControlRig/RigConstraintProperties.generated.h>
#include <ControlRig/RigParentConstraintProperties.generated.h>
#include <ControlRig/RigRotationConstraintProperties.generated.h>
#include <ControlRig/RigRotationMixProperties.generated.h>
#include <ControlRig/RigTransformMath.h>
#include <Core/Math/MathUtility.h>

// 가중을 준 부모들을 따르는 노드를 시험한다(Docs/Design/ControlRig 13.4절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_constraint_node_tests_file {

namespace {

using Type = RigValueType;

constexpr StringView Constraints[] = {
    "Rig.ParentConstraint", "Rig.PositionConstraint",   "Rig.RotationConstraint",
    "Rig.ScaleConstraint",  "Rig.ConstrainedTransform",
};

enum Pin : uint32 {
    Child,
    Parents,
    Weights,
    Weight,
    MoveChildren
};

struct ConstraintScene : RigNodeProbe {
    explicit ConstraintScene(StringView key, const RigNodeSettings& settings = {}) noexcept
        : RigNodeProbe(key, Type::Float, settings) {
    }

    template <typename... Values>
    void Weigh(Values... values) noexcept {
        const double list[] = {static_cast<double>(values)..., 0.0};
        const RigValueSlot slot = Input(Weights);
        CHECK(slot.Resize(sizeof...(values)));
        for (uint32 index = 0; index < sizeof...(values); ++index) {
            slot.Values<double>()[index] = list[index];
        }
    }

    void Place(uint32 element, const Transform3d& global) noexcept {
        CHECK(hierarchy.SetTransform(element, global, RigSpace::Global));
    }

    void MustRun() noexcept {
        const RigExecuteResult result = Run();
        CHECK(result.isComplete && result.failureCount == 0);
    }
};

template <typename Properties>
RigNodeSettings WithoutOffset() noexcept {
    return RigNodeSettings::With<Properties>([](nodegraph::NodePropertyWriter& writer) noexcept {
        CHECK(writer.WriteBool("keepsOffset", false));
    });
}

// UE의 시험이 적는 각도다. roll과 pitch의 부호가 Rotator와 반대다.
Quatd FromUeEuler(double x, double y, double z) noexcept {
    return RigRotationFromAngles(Rotator<double>(-y, z, -x), RigRotationOrder::XZY);
}

Transform3d UePlace(double x, double y, double z, double place) noexcept {
    return Transform3d(FromUeEuler(x, y, z), Vec3d::Splat(place), Vec3d::One());
}

// UE FRigUnit_ParentConstraint의 자동화 시험과 같은 자리다.
struct UeParents {
    explicit UeParents(RigScene& scene) noexcept
        : child(scene.Bone("Child", NoElement, UePlace(-10, -10, -10, 0))),
          first(scene.Bone("Parent1", NoElement, UePlace(30, -30, -30, 20))),
          second(scene.Bone("Parent2", NoElement, UePlace(-40, -40, 40, 40))),
          third(scene.Bone("Parent3", NoElement, UePlace(-50, 50, -50, 60))),
          fourth(scene.Bone("Parent4", NoElement, UePlace(60, 60, 60, 80))) {
    }

    uint32 child;
    uint32 first;
    uint32 second;
    uint32 third;
    uint32 fourth;
};

Transform3d Scaled(double x, double y, double z) noexcept {
    return Transform3d(Quatd::Identity(), Vec3d(), Vec3d(x, y, z));
}

} // namespace

} // namespace rig_constraint_node_tests_file

namespace rocks::rig_test {

Span<const StringView> ConstraintNodeTests() noexcept {
    return rig_constraint_node_tests_file::Constraints;
}

} // namespace rocks::rig_test

namespace rig_constraint_node_tests_file {

// 기대값은 UE의 시험에 적힌 것이다.
TEST(RigConstraintNodes_MatchTheUeParentConstraint) {
    ConstraintScene together("Rig.ParentConstraint",
                             WithoutOffset<RigParentConstraintProperties>());
    const UeParents one(together);
    together.Aim(Child, one.child);
    together.AimAll(Parents, one.first, one.second, one.third, one.fourth);
    together.Weigh(1, 1, 1, 1);
    together.MustRun();
    const Transform3d placed = together.Global(one.child);
    CHECK(GapOf(placed.translation, Vec3d::Splat(50.0)) < 1.0e-9);
    CHECK(GapOf(placed.rotation, FromUeEuler(-0.852, 15.189, -0.572)) < 1.0e-3);

    ConstraintScene kept("Rig.ParentConstraint");
    const UeParents two(kept);
    kept.Aim(Child, two.child);
    kept.AimAll(Parents, two.first, two.second, two.third, two.fourth);
    kept.Place(two.second, UePlace(100, 100, -100, -40));
    kept.MustRun();
    const Transform3d moved = kept.Global(two.child);
    CHECK(GapOf(moved.translation, Vec3d(-8.66, 7.01, -13.0)) < 0.02);
    CHECK(GapOf(moved.rotation, FromUeEuler(5.408, -5.679, -34.44)) < 1.0e-3);

    // 값 노드도 같은 답이고 계층은 그대로다.
    ConstraintScene math("Rig.ConstrainedTransform");
    const UeParents three(math);
    math.Input(0).Get<Transform3d>() = math.Global(three.child);
    math.AimAll(1, three.first, three.second, three.third, three.fourth);
    math.Place(three.second, UePlace(100, 100, -100, -40));
    math.MustRun();
    CHECK(GapOf(math.Output(0).Get<Transform3d>(), moved) < 1.0e-12);
    CHECK(math.Global(three.child).translation == Vec3d());
}

TEST(RigConstraintNodes_PositionFollowsWeightedParents) {
    for (const bool keepsOffset : {true, false}) {
        ConstraintScene scene("Rig.PositionConstraint",
                              keepsOffset ? RigNodeSettings()
                                          : WithoutOffset<RigConstraintProperties>());
        const uint32 left = scene.Bone("left", NoElement, At(0.0, 0.0, 0.0));
        const uint32 right = scene.Bone("right", NoElement, At(10.0, 0.0, 0.0));
        const uint32 child = scene.Bone("child", NoElement, Turned(20.0, 30.0, 40.0, 4.0));
        const uint32 tip = scene.Bone("tip", child, At(1.0, 0.0, 0.0));
        scene.Aim(Child, child);
        scene.AimAll(Parents, left, right);
        scene.Place(left, At(0.0, 8.0, 0.0));
        const Quatd before = scene.Global(child).rotation;
        const double start = keepsOffset ? 4.0 : 5.0;
        const Vec3d tipOffset = scene.Global(tip).translation - scene.Global(child).translation;
        // 비우면 고르게 따른다. 가중은 몫으로만 뜻이 있다.
        scene.MustRun();
        CHECK(GapOf(scene.Global(child).translation, Vec3d(start, 4.0, 0.0)) < 1.0e-12);
        CHECK(GapOf(scene.Global(tip).translation, Vec3d(start, 4.0, 0.0) + tipOffset) < 1.0e-12);
        scene.Weigh(30.0, 10.0);
        scene.MustRun();
        CHECK(GapOf(scene.Global(child).translation, Vec3d(keepsOffset ? 4.0 : 2.5, 6.0, 0.0)) <
              1.0e-12);
        CHECK(scene.Global(child).rotation == before);
        // 음수와 아주 작은 몫은 없는 것이다.
        scene.Weigh(-5.0, 2.0);
        scene.MustRun();
        CHECK(GapOf(scene.Global(child).translation, Vec3d(keepsOffset ? 4.0 : 10.0, 0.0, 0.0)) <
              1.0e-12);
        scene.Weigh(1.0, 1.0e6);
        scene.MustRun();
        CHECK(GapOf(scene.Global(child).translation, Vec3d(keepsOffset ? 4.0 : 10.0, 0.0, 0.0)) <
              1.0e-12);
        // 합이 넘치는 가중이다.
        scene.Weigh(Huge, Huge);
        scene.MustRun();
        CHECK(GapOf(scene.Global(child).translation, Vec3d(start, 4.0, 0.0)) < 1.0e-12);
        // 반만 간다.
        scene.Place(child, At(0.0, 0.0, 0.0));
        scene.Input(Weight).Get<double>() = 0.5;
        scene.MustRun();
        CHECK(GapOf(scene.Global(child).translation, Vec3d(start * 0.5, 2.0, 0.0)) < 1.0e-12);
    }
}

// 간격은 자식의 부모를 기준으로 잰다. 몸이 돌면 간격도 함께 돈다.
TEST(RigConstraintNodes_OffsetsTurnWithTheRealParent) {
    ConstraintScene scene("Rig.PositionConstraint");
    const uint32 body = scene.Bone("body", NoElement, At(0.0, 0.0, 0.0));
    const uint32 target = scene.Bone("target", body, At(10.0, 0.0, 0.0));
    const uint32 child = scene.Bone("child", body, At(10.0, 2.0, 0.0));
    scene.Aim(Child, child);
    scene.AimAll(Parents, target);
    scene.Place(body, Turned(0.0, 90.0, 0.0));
    const Vec3d expected = scene.Global(child).translation;
    scene.MustRun();
    CHECK(GapOf(expected, Vec3d(-2.0, 10.0, 0.0)) < 1.0e-9);
    CHECK(GapOf(scene.Global(child).translation, expected) < 1.0e-9);
}

// 좌우가 뒤집힌 두 본을 반씩 따른다. 섞은 뒤에 간격을 더하면 한쪽이 1도 돌 때 자식이 반 바퀴 돈다.
TEST(RigConstraintNodes_OppositeParentsDoNotFlipTheChild) {
    for (const RigRotationMix mix : {RigRotationMix::Average, RigRotationMix::Shortest}) {
        ConstraintScene scene("Rig.RotationConstraint",
                              RigNodeSettings::With<RigRotationConstraintProperties>(
                                  [mix](nodegraph::NodePropertyWriter& writer) noexcept {
                                      CHECK(writer.WriteEnum("rotationMix", mix));
                                  }));
        const uint32 left = scene.Bone("left", NoElement, Turned(0.0, 0.0, 0.0));
        const uint32 right = scene.Bone("right", NoElement, Turned(0.0, 180.0, 0.0));
        const uint32 child = scene.Bone("child", NoElement, Turned(0.0, 10.0, 0.0));
        scene.Aim(Child, child);
        scene.AimAll(Parents, left, right);
        for (const double turn : {-1.0, 0.0, 1.0, 30.0}) {
            scene.Place(left, Turned(0.0, turn, 0.0));
            scene.MustRun();
            CHECK(GapOf(scene.Global(child).rotation,
                        Turned(0.0, 10.0 + turn * 0.5, 0.0).rotation) < 1.0e-9);
        }
    }
}

// 가중이 같은 부모 셋은 고르게 섞인다.
TEST(RigConstraintNodes_ThreeEqualRotationsMeetInTheMiddle) {
    for (const RigRotationMix mix : {RigRotationMix::Average, RigRotationMix::Shortest}) {
        ConstraintScene scene("Rig.RotationConstraint",
                              RigNodeSettings::With<RigRotationConstraintProperties>(
                                  [mix](nodegraph::NodePropertyWriter& writer) noexcept {
                                      CHECK(writer.WriteBool("keepsOffset", false));
                                      CHECK(writer.WriteEnum("rotationMix", mix));
                                  }));
        const uint32 first = scene.Bone("a", NoElement, Turned(0.0, 0.0, 0.0));
        const uint32 second = scene.Bone("b", NoElement, Turned(0.0, 30.0, 0.0));
        const uint32 third = scene.Bone("c", NoElement, Turned(0.0, 60.0, 0.0));
        const uint32 child = scene.Bone("child", NoElement, At(5.0, 0.0, 0.0));
        scene.Aim(Child, child);
        scene.AimAll(Parents, first, second, third);
        scene.MustRun();
        CHECK(NearTransform(scene.Global(child), Turned(0.0, 30.0, 0.0, 5.0)));
    }
}

TEST(RigConstraintNodes_ScaleFollowsByRatio) {
    ConstraintScene scene("Rig.ScaleConstraint");
    const uint32 body = scene.Bone("body", NoElement, Scaled(2.0, 2.0, 2.0));
    const uint32 left = scene.Bone("left", NoElement, Scaled(2.0, 1.0, -1.0));
    const uint32 right = scene.Bone("right", NoElement, Scaled(1.0, 0.0, 1.0));
    const uint32 child = scene.Bone("child", body, Scaled(3.0, 1.0, 1.0));
    scene.Aim(Child, child);
    scene.AimAll(Parents, left, right);
    // 처음 자리에서는 그대로다. 0인 크기도 그렇다.
    scene.MustRun();
    CHECK(GapOf(scene.Local(child), Scaled(3.0, 1.0, 1.0)) < 1.0e-12);
    // 한쪽이 네 배가 되면 두 배다.
    scene.Place(left, Scaled(8.0, 1.0, -4.0));
    scene.MustRun();
    CHECK(GapOf(scene.Local(child), Scaled(6.0, 1.0, 2.0)) < 1.0e-12);

    ConstraintScene bare("Rig.ScaleConstraint", WithoutOffset<RigConstraintProperties>());
    const uint32 root = bare.Bone("body", NoElement, Scaled(2.0, 2.0, 2.0));
    const uint32 one = bare.Bone("left", NoElement, Scaled(8.0, 9.0, -4.0));
    const uint32 two = bare.Bone("right", NoElement, Scaled(2.0, 4.0, 9.0));
    const uint32 follower = bare.Bone("child", root, At(1.0, 0.0, 0.0));
    bare.Aim(Child, follower);
    bare.AimAll(Parents, one, two);
    bare.MustRun();
    // 부호는 첫 부모의 것이다.
    CHECK(GapOf(bare.Global(follower).scale, Vec3d(4.0, 6.0, -6.0)) < 1.0e-12);
    CHECK(GapOf(bare.Global(follower).translation, Vec3d(2.0, 0.0, 0.0)) < 1.0e-12);
}

TEST(RigConstraintNodes_SkippedAxesKeepTheirValue) {
    {
        ConstraintScene scene("Rig.PositionConstraint",
                              RigNodeSettings::With<RigConstraintProperties>(
                                  [](nodegraph::NodePropertyWriter& writer) noexcept {
                                      CHECK(writer.WriteBool("keepsOffset", false));
                                      CHECK(writer.WriteBool("followsY", false));
                                  }));
        const uint32 target = scene.Bone("target", NoElement, At(5.0, 6.0, 7.0));
        const uint32 child = scene.Bone("child", NoElement, At(1.0, 2.0, 3.0));
        scene.Aim(Child, child);
        scene.AimAll(Parents, target);
        scene.MustRun();
        CHECK(scene.Global(child).translation == Vec3d(5.0, 2.0, 7.0));
    }

    // 목표가 굽은 채 90도를 넘어도 끈 축은 지금 각도에 가까운 쪽에서 고른다. 반 바퀴 돌지 않는다.
    ConstraintScene scene("Rig.RotationConstraint",
                          RigNodeSettings::With<RigRotationConstraintProperties>(
                              [](nodegraph::NodePropertyWriter& writer) noexcept {
                                  CHECK(writer.WriteBool("keepsOffset", false));
                                  CHECK(writer.WriteBool("followsX", false));
                                  CHECK(writer.WriteEnum("rotationOrder", RigRotationOrder::XYZ));
                              }));
    const uint32 target = scene.Bone("target", NoElement, Turned(0.0, 0.0, 0.0));
    const uint32 child = scene.Bone("child", NoElement, Turned(0.0, 0.0, 5.0));
    scene.Aim(Child, child);
    scene.AimAll(Parents, target);
    Quatd last = scene.Global(child).rotation;
    // 꼭 90도에서는 두 축이 겹쳐 끈 축의 각도를 회전에서 읽을 수 없으므로 비켜 간다.
    for (double pitch = 0.5; pitch < 120.0; pitch += 1.0) {
        scene.Place(target, Transform3d(RigRotationFromAngles(Rotator<double>(pitch, 0.0, 0.0),
                                                              RigRotationOrder::XYZ),
                                        Vec3d(), Vec3d::One()));
        scene.MustRun();
        const Quatd now = scene.Global(child).rotation;
        CHECK(GapOf(now, last) < 0.05);
        last = now;
    }

    CHECK(GapOf(last, RigRotationFromAngles(Rotator<double>(119.5, 0.0, 5.0),
                                            RigRotationOrder::XYZ)) < 1.0e-9);
}

// 움직이지 않으면 자식도 제자리이고, 매 프레임 불러도 밀리지 않는다. 거울과 0인 크기도 그렇다.
TEST(RigConstraintNodes_KeepingTheOffsetRests) {
    for (const StringView key : {Constraints[0], Constraints[1], Constraints[2], Constraints[3]}) {
        for (uint32 seed = 1; seed <= 60; ++seed) {
            SpatialRandom random(seed);
            ConstraintScene scene(key);
            const uint32 body = scene.Bone("body", NoElement, random.Any());
            Transform3d flat = random.Any();
            flat.scale.y = seed % 3 == 0 ? 0.0 : flat.scale.y;
            const uint32 first = scene.Bone("first", body, random.Any());
            const uint32 second = scene.Bone("second", NoElement, flat);
            const Transform3d local = random.Any();
            const uint32 child =
                seed % 2 == 0
                    ? scene.Bone("child", body, local)
                    : scene.Control("child", body, RigControlType::Transform, random.Any());
            const Transform3d start = scene.Global(child);
            scene.Aim(Child, child);
            scene.AimAll(Parents, first, second);
            scene.Weigh(random.Between(0.1, 1.0), random.Between(0.1, 1.0));
            scene.Input(Weight).Get<double>() = random.Between(0.2, 1.0);
            for (uint32 frame = 0; frame < 30; ++frame) {
                scene.MustRun();
            }

            CHECK(GapOf(scene.Global(child), start) < 1.0e-9);
        }
    }
}

// 부모 하나를 모두 따르면 거기에 붙은 것과 같다. 실제 부모가 무엇이든 그렇다.
TEST(RigConstraintNodes_OneParentIsAnAttachment) {
    for (uint32 seed = 1; seed <= 100; ++seed) {
        SpatialRandom random(seed);
        ConstraintScene scene("Rig.ParentConstraint");
        const uint32 body = scene.Bone("body", NoElement, random.Uniform());
        const uint32 target = scene.Bone("target", NoElement, random.Uniform());
        const uint32 child = scene.Bone("child", body, random.Uniform());
        const Transform3d inside =
            RemoveRigTransform(scene.Global(child), scene.Global(target), Transform3d());
        scene.Aim(Child, child);
        scene.AimAll(Parents, target);
        scene.Place(body, random.Uniform());
        scene.Place(target, random.Uniform());
        scene.MustRun();
        CHECK(GapOf(scene.Global(child), PlaceRigTransform(inside, scene.Global(target))) < 1.0e-9);
    }
}

TEST(RigConstraintNodes_MoveChildrenCanLeaveThemInPlace) {
    ConstraintScene scene("Rig.ParentConstraint");
    const uint32 target = scene.Bone("target", NoElement, At(0.0, 0.0, 0.0));
    const uint32 child = scene.Bone("child", NoElement, At(1.0, 0.0, 0.0));
    const uint32 tip = scene.Bone("tip", child, At(1.0, 0.0, 0.0));
    scene.Aim(Child, child);
    scene.AimAll(Parents, target);
    scene.Input(MoveChildren).Get<bool>() = false;
    scene.Place(target, Turned(0.0, 90.0, 0.0));
    scene.MustRun();
    CHECK(NearTransform(scene.Global(child), Transform3d(Turned(0.0, 90.0, 0.0).rotation,
                                                         Vec3d(0.0, 1.0, 0.0), Vec3d::One())));
    CHECK(NearTransform(scene.Global(tip), At(2.0, 0.0, 0.0)));
}

TEST(RigConstraintNodes_ReportWhatTheyLeaveOut) {
    for (const StringView key : {Constraints[0], Constraints[1], Constraints[2], Constraints[3]}) {
        ConstraintScene scene(key);
        const uint32 target = scene.Bone("target", NoElement, At(0.0, 0.0, 0.0));
        const uint32 child = scene.Bone("child", NoElement, At(1.0, 0.0, 0.0));
        const uint32 tip = scene.Bone("tip", child, At(1.0, 0.0, 0.0));
        CHECK(scene.builder.AddCurve(scene.Text("smile")));
        const uint32 smile = scene.hierarchy.Find({RigElementKind::Curve, scene.Text("smile")});
        const Transform3d moved(Turned(0.0, 90.0, 0.0).rotation, Vec3d(0.0, 3.0, 0.0),
                                Vec3d::Splat(2.0));
        const auto keyOf = [&](uint32 element) noexcept { return scene.hierarchy.Key(element); };
        const auto rests = [&]() noexcept {
            return NearTransform(scene.Global(child), At(1.0, 0.0, 0.0));
        };
        scene.Place(target, moved);
        // 할 일이 없는 것은 오류가 아니다.
        scene.Aim(Child, child);
        scene.MustRun();
        scene.AimAll(Parents, target);
        scene.Weigh(0.0);
        scene.MustRun();
        scene.Weigh();
        scene.Input(Weight).Get<double>() = 0.0;
        scene.MustRun();
        CHECK(rests());

        scene.Input(Weight).Get<double>() = NotNumber;
        CHECK(IsFailure(scene.Run(), RigNodeError::NotFinite, RigElementKey()));
        scene.Input(Weight).Get<double>() = 1.0;
        scene.Weigh(1.0, 1.0);
        CHECK(IsFailure(scene.Run(), RigNodeError::InvalidValue, RigElementKey()));
        scene.Weigh(NotNumber);
        CHECK(IsFailure(scene.Run(), RigNodeError::NotFinite, keyOf(target)));
        scene.Weigh();
        // 자기 자신과 자손은 결과를 다시 읽는다.
        scene.AimAll(Parents, child);
        CHECK(IsFailure(scene.Run(), RigNodeError::ParentCycle, keyOf(child)));
        scene.AimAll(Parents, tip);
        CHECK(IsFailure(scene.Run(), RigNodeError::ParentCycle, keyOf(tip)));
        scene.AimAll(Parents, smile);
        CHECK(IsFailure(scene.Run(), RigNodeError::WrongElementKind, keyOf(smile)));
        CHECK(rests());
        scene.Aim(Child, NoElement);
        scene.AimAll(Parents, target);
        CHECK(IsFailure(scene.Run(), RigNodeError::MissingElement, RigElementKey()));

        // 틀린 부모만 빼고 나머지를 따른다.
        scene.Aim(Child, child);
        scene.AimAll(Parents, NoElement, target);
        scene.Weigh(5.0, 1.0);
        CHECK(IsFailure(scene.Run(), RigNodeError::MissingElement, RigElementKey()));
        const Transform3d together = scene.Global(child);
        CHECK(!rests());
        scene.AimAll(Parents, target);
        scene.Weigh();
        scene.MustRun();
        CHECK(GapOf(scene.Global(child), together) < 1.0e-12);
    }

    // 따를 것이 없는 값 노드는 받은 것을 준다.
    ConstraintScene math("Rig.ConstrainedTransform");
    math.Input(0).Get<Transform3d>() = Turned(10.0, 20.0, 30.0, 5.0);
    math.MustRun();
    CHECK(GapOf(math.Output(0).Get<Transform3d>(), Turned(10.0, 20.0, 30.0, 5.0)) < 1.0e-12);
    math.AimAll(1, NoElement);
    CHECK(IsFailure(math.Run(), RigNodeError::MissingElement, RigElementKey()));
    CHECK(GapOf(math.Output(0).Get<Transform3d>(), Turned(10.0, 20.0, 30.0, 5.0)) < 1.0e-12);
}

} // namespace rig_constraint_node_tests_file
