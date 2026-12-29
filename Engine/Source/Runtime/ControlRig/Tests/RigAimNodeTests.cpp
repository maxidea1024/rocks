#include "RigNodeCase.h"
#include "RigSpatialRandom.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigAimConstraintProperties.generated.h>
#include <ControlRig/RigAimProperties.generated.h>
#include <Core/Math/MathUtility.h>

// 축을 목표로 돌리는 노드를 시험한다(Docs/Design/ControlRig 13.5절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_aim_node_tests_file {

namespace {

using Type = RigValueType;

constexpr StringView AimNodes[] = {"Rig.Aim", "Rig.AimTransform", "Rig.AimConstraint"};

constexpr Vec3d UnitX(1.0, 0.0, 0.0);
constexpr Vec3d UnitY(0.0, 1.0, 0.0);
constexpr Vec3d UnitZ(0.0, 0.0, 1.0);

// 공간 핀이 없을 때 Aim의 핀이다. Aim Transform은 Item이 Value다.
enum AimPin : uint32 {
    AimItem,
    PrimaryAxis,
    Target,
    PrimaryWeight,
    SecondaryAxis,
    Up,
    SecondaryWeight,
    AimWeight,
    AimMoveChildren
};

// Up In Space가 거짓일 때 Aim Constraint의 핀이다.
enum ConstraintPin : uint32 {
    Child,
    Parents,
    Weights,
    AimAxis,
    UpAxis,
    ConstraintUp,
    ConstraintWeight
};

struct AimScene : RigNodeProbe {
    explicit AimScene(StringView key, const RigNodeSettings& settings = {}) noexcept
        : RigNodeProbe(key, Type::Float, settings) {
    }

    Vec3d& Vector(uint32 pin) noexcept {
        return Input(pin).Get<Vec3d>();
    }

    double& Number(uint32 pin) noexcept {
        return Input(pin).Get<double>();
    }

    void Place(uint32 element, const Transform3d& global) noexcept {
        CHECK(hierarchy.SetTransform(element, global, RigSpace::Global));
    }

    void MustRun() noexcept {
        const RigExecuteResult result = Run();
        CHECK(result.isComplete && result.failureCount == 0);
    }
};

Vec3d Normal(const Vec3d& value) noexcept {
    return value / value.Length();
}

// axis에 수직인 성분의 방향이다.
Vec3d Flattened(const Vec3d& value, const Vec3d& axis) noexcept {
    return Normal(value - axis * Dot(value, axis));
}

double DegreesBetween(const Vec3d& a, const Vec3d& b) noexcept {
    return math::Atan2(Cross(a, b).Length(), Dot(a, b)) * 180.0 / Pi;
}

RigNodeSettings InSpaces() noexcept {
    return RigNodeSettings::With<RigAimProperties>(
        [](nodegraph::NodePropertyWriter& writer) noexcept {
            CHECK(writer.WriteBool("isTargetInSpace", true));
            CHECK(writer.WriteBool("isUpInSpace", true));
        });
}

} // namespace

} // namespace rig_aim_node_tests_file

namespace rocks::rig_test {

Span<const StringView> AimNodeTests() noexcept {
    return rig_aim_node_tests_file::AimNodes;
}

} // namespace rocks::rig_test

namespace rig_aim_node_tests_file {

// 첫째 축은 목표를, 둘째 축은 위쪽에 가장 가까운 쪽을 본다. 자리와 크기는 그대로다.
TEST(RigAimNodes_PointBothAxes) {
    for (uint32 seed = 1; seed <= 200; ++seed) {
        SpatialRandom random(seed);
        AimScene scene("Rig.Aim");
        const uint32 body = scene.Bone("body", NoElement, random.Uniform());
        const uint32 head = scene.Bone("head", body, random.Uniform());
        const Transform3d start = scene.Global(head);
        const Vec3d primary = Normal(random.Vector());
        const Vec3d secondary = Flattened(random.Vector(), primary);
        const Vec3d target = random.Vector(100.0);
        const Vec3d up = random.Vector();
        scene.Aim(AimItem, head);
        // 축과 위쪽의 길이는 상관없다.
        scene.Vector(PrimaryAxis) = primary * random.Between(0.01, 50.0);
        scene.Vector(SecondaryAxis) = secondary * random.Between(0.01, 50.0);
        scene.Vector(Target) = target;
        scene.Vector(Up) = up;
        scene.MustRun();
        const Transform3d placed = scene.Global(head);
        const Vec3d forward = Normal(target - start.translation);
        CHECK(GapOf(placed.rotation.RotateVector(primary), forward) < 1.0e-9);
        CHECK(GapOf(placed.rotation.RotateVector(secondary), Flattened(up, forward)) < 1.0e-8);
        CHECK(GapOf(placed.translation, start.translation) < 1.0e-9 &&
              GapOf(placed.scale, start.scale) < 1.0e-9);

        AimScene math("Rig.AimTransform");
        math.Input(AimItem).Get<Transform3d>() = start;
        for (const uint32 pin : {PrimaryAxis, Target, SecondaryAxis, Up}) {
            math.Vector(pin) = scene.Vector(pin);
        }

        math.MustRun();
        CHECK(GapOf(math.Output(0).Get<Transform3d>(), placed) < 1.0e-9);
    }
}

TEST(RigAimNodes_TurnByTheWeight) {
    AimScene scene("Rig.Aim");
    const uint32 head = scene.Bone("head", NoElement, At(0.0, 0.0, 0.0));
    const auto reset = [&]() noexcept { scene.Place(head, At(0.0, 0.0, 0.0)); };
    const auto forward = [&]() noexcept { return scene.Global(head).rotation.RotateVector(UnitX); };
    scene.Aim(AimItem, head);
    scene.Vector(Target) = Vec3d(0.0, 10.0, 0.0);
    // 직선으로 섞으면 0.25는 18.4도다.
    scene.Number(PrimaryWeight) = 0.25;
    scene.MustRun();
    CHECK(math::Abs(DegreesBetween(UnitX, forward()) - 22.5) < 1.0e-9);
    reset();
    scene.Number(PrimaryWeight) = 1.0;
    scene.Number(AimWeight) = 0.5;
    scene.MustRun();
    CHECK(math::Abs(DegreesBetween(UnitX, forward()) - 45.0) < 1.0e-9);
    // 정반대도 반만 갈 수 있다. 둘째 축을 축으로 돈다.
    reset();
    scene.Number(AimWeight) = 1.0;
    scene.Number(PrimaryWeight) = 0.5;
    scene.Vector(Target) = Vec3d(-10.0, 0.0, 0.0);
    scene.MustRun();
    CHECK(math::Abs(forward().x) < 1.0e-9 && math::Abs(math::Abs(forward().y) - 1.0) < 1.0e-9);
    // 굴림만 한다.
    reset();
    scene.Number(PrimaryWeight) = 0.0;
    scene.Number(SecondaryWeight) = 0.5;
    scene.Vector(Up) = -UnitZ;
    scene.MustRun();
    CHECK(GapOf(forward(), UnitX) < 1.0e-12);
    CHECK(math::Abs(DegreesBetween(UnitZ, scene.Global(head).rotation.RotateVector(UnitZ)) - 90.0) <
          1.0e-9);
}

// 알 수 없는 방향은 그 단계만 건너뛴다. 오류가 아니다.
TEST(RigAimNodes_SkipDirectionsThatDoNotExist) {
    AimScene scene("Rig.Aim");
    const uint32 head = scene.Bone("head", NoElement, Turned(10.0, 20.0, 30.0, 5.0));
    const Transform3d start = scene.Global(head);
    scene.Aim(AimItem, head);
    scene.Vector(Target) = start.translation;
    scene.Number(SecondaryWeight) = 0.0;
    scene.MustRun();
    CHECK(GapOf(scene.Global(head), start) < 1.0e-12);
    scene.Number(SecondaryWeight) = 1.0;
    scene.Vector(Target) = start.translation + Vec3d(0.0, 0.0, 50.0);
    scene.MustRun();
    // 위쪽이 겨눈 방향과 같다. 겨누기만 한다.
    CHECK(GapOf(scene.Global(head).rotation.RotateVector(UnitX), UnitZ) < 1.0e-12);
    const Quatd aimed = scene.Global(head).rotation;
    scene.MustRun();
    CHECK(GapOf(scene.Global(head).rotation, aimed) < 1.0e-12);
}

TEST(RigAimNodes_ReadTargetsInTheirSpace) {
    AimScene scene("Rig.Aim", InSpaces());
    constexpr uint32 TargetSpace = 3;
    constexpr uint32 UpValue = 6;
    constexpr uint32 UpSpace = 7;
    const uint32 eye = scene.Bone("eye", NoElement, At(0.0, 0.0, 10.0));
    // 크기는 쓰지 않는다.
    Transform3d place = Turned(0.0, 90.0, 0.0, 30.0);
    place.scale = Vec3d::Splat(5.0);
    const uint32 look = scene.Control("look", NoElement, RigControlType::Transform, place);
    scene.Aim(AimItem, eye);
    scene.Aim(TargetSpace, look);
    scene.Aim(UpSpace, look);
    CHECK(scene.Vector(UpValue) == UnitZ);
    scene.MustRun();
    CHECK(GapOf(scene.Global(eye).rotation.RotateVector(UnitX), Normal(Vec3d(30.0, 0.0, -10.0))) <
          1.0e-12);
    scene.Vector(Target) = Vec3d(2.0, 0.0, 10.0);
    scene.Vector(UpValue) = UnitX;
    scene.MustRun();
    const Vec3d forward = Normal(Vec3d(30.0, 2.0, 0.0));
    CHECK(GapOf(scene.Global(eye).rotation.RotateVector(UnitX), forward) < 1.0e-12);
    CHECK(GapOf(scene.Global(eye).rotation.RotateVector(UnitZ), Flattened(UnitY, forward)) <
          1.0e-12);
    scene.Aim(TargetSpace, NoElement);
    const Transform3d before = scene.Global(eye);
    CHECK(IsFailure(scene.Run(), RigNodeError::MissingElement, RigElementKey()));
    CHECK(GapOf(scene.Global(eye), before) == 0.0);

    // 방향이면 자리를 더하지 않는다.
    AimScene along(
        "Rig.Aim",
        RigNodeSettings::With<RigAimProperties>([](nodegraph::NodePropertyWriter& writer) noexcept {
            CHECK(writer.WriteEnum("targetKind", RigTargetKind::Direction));
            CHECK(writer.WriteBool("isTargetInSpace", true));
        }));
    const uint32 head = along.Bone("head", NoElement, At(3.0, 4.0, 5.0));
    const uint32 space = along.Bone("space", NoElement, place);
    along.Aim(AimItem, head);
    along.Aim(TargetSpace, space);
    along.Vector(Target) = UnitX * 0.5;
    along.MustRun();
    CHECK(GapOf(along.Global(head).rotation.RotateVector(UnitX), UnitY) < 1.0e-12);
}

TEST(RigAimNodes_RejectBadAxes) {
    for (const StringView key : {AimNodes[0], AimNodes[1]}) {
        AimScene scene(key);
        const uint32 head = scene.Bone("head", NoElement, At(1.0, 0.0, 0.0));
        const bool isPure = key == "Rig.AimTransform";
        if (isPure) {
            scene.Input(AimItem).Get<Transform3d>() = At(1.0, 0.0, 0.0);
        } else {
            scene.Aim(AimItem, head);
        }

        const auto rests = [&]() noexcept {
            return NearTransform(isPure ? scene.Output(0).Get<Transform3d>() : scene.Global(head),
                                 At(1.0, 0.0, 0.0));
        };
        scene.Vector(Target) = Vec3d(0.0, 9.0, 0.0);
        for (const uint32 pin : {PrimaryAxis, SecondaryAxis}) {
            const Vec3d axis = scene.Vector(pin);
            if (pin == PrimaryAxis) {
                scene.Vector(pin) = Vec3d();
                CHECK(IsFailure(scene.Run(), RigNodeError::InvalidValue, RigElementKey()) &&
                      rests());
            }

            scene.Vector(pin) = Vec3d(NotNumber, 0.0, 0.0);
            CHECK(IsFailure(scene.Run(), RigNodeError::NotFinite, RigElementKey()) && rests());
            scene.Vector(pin) = axis;
        }

        for (const uint32 pin : {Target, Up}) {
            const Vec3d value = scene.Vector(pin);
            scene.Vector(pin) = Vec3d(0.0, NotNumber, 0.0);
            CHECK(IsFailure(scene.Run(), RigNodeError::NotFinite, RigElementKey()) && rests());
            scene.Vector(pin) = value;
        }

        // 축의 가중이 틀리면 다른 축도 돌리지 않는다.
        for (const uint32 pin : {PrimaryWeight, SecondaryWeight}) {
            const double value = scene.Number(pin);
            scene.Number(pin) = NotNumber;
            CHECK(IsFailure(scene.Run(), RigNodeError::NotFinite, RigElementKey()) && rests());
            scene.Number(pin) = value;
        }

        scene.Number(AimWeight) = 0.0;
        scene.MustRun();
        CHECK(rests());
    }
}

// 처음 자리에서는 그대로이고, 목표가 움직이면 간격을 지키며 따라간다.
TEST(RigAimNodes_ConstraintKeepsTheAngle) {
    for (uint32 seed = 1; seed <= 100; ++seed) {
        SpatialRandom random(seed);
        AimScene scene("Rig.AimConstraint");
        const uint32 body = scene.Bone("body", NoElement, random.Uniform());
        const uint32 child = seed % 2 == 0 ? scene.Bone("child", body, random.Uniform())
                                           : scene.Control("child", body, RigControlType::Transform,
                                                           random.Uniform());
        const uint32 left = scene.Bone("left", NoElement, random.Uniform());
        const uint32 right = scene.Bone("right", NoElement, random.Uniform());
        const Transform3d start = scene.Global(child);
        scene.Aim(Child, child);
        scene.AimAll(Parents, left, right);
        for (uint32 frame = 0; frame < 20; ++frame) {
            scene.MustRun();
        }

        CHECK(GapOf(scene.Global(child), start) < 1.0e-9);
        const auto forwardOf = [&](RigPoseKind pose) noexcept {
            const auto placeOf = [&](uint32 element) noexcept {
                return scene.hierarchy.Transform(element, RigSpace::Global, pose).translation;
            };
            return Normal((placeOf(left) + placeOf(right)) * 0.5 - placeOf(child));
        };
        // 자식이 처음에 목표를 보던 쪽이 지금 목표를 본다.
        const Vec3d seen = start.rotation.UnrotateVector(forwardOf(RigPoseKind::Initial));
        scene.Place(left, random.Uniform());
        scene.MustRun();
        CHECK(GapOf(scene.Global(child).rotation.RotateVector(seen),
                    forwardOf(RigPoseKind::Current)) < 1.0e-8);
        CHECK(GapOf(scene.Global(child).translation, start.translation) < 1.0e-9);
        const Transform3d settled = scene.Global(child);
        scene.MustRun();
        CHECK(GapOf(scene.Global(child), settled) < 1.0e-9);
    }
}

TEST(RigAimNodes_ConstraintPointsWithoutTheOffset) {
    AimScene scene("Rig.AimConstraint", RigNodeSettings::With<RigAimConstraintProperties>(
                                            [](nodegraph::NodePropertyWriter& writer) noexcept {
                                                CHECK(writer.WriteBool("keepsOffset", false));
                                            }));
    const uint32 child = scene.Bone("child", NoElement, At(0.0, 0.0, 0.0));
    const uint32 left = scene.Bone("left", NoElement, At(0.0, 10.0, 0.0));
    const uint32 right = scene.Bone("right", NoElement, At(0.0, 0.0, 10.0));
    scene.Aim(Child, child);
    scene.AimAll(Parents, left, right);
    CHECK(scene.Input(Weights).Resize(2));
    scene.Input(Weights).Values<double>()[0] = 1.0;
    scene.MustRun();
    CHECK(GapOf(scene.Global(child).rotation, Turned(0.0, 90.0, 0.0).rotation) < 1.0e-12);
    // 반만 가도 가중을 두 번 곱하지 않는다.
    scene.Place(child, At(0.0, 0.0, 0.0));
    scene.Number(ConstraintWeight) = 0.5;
    scene.MustRun();
    CHECK(GapOf(scene.Global(child).rotation, Turned(0.0, 45.0, 0.0).rotation) < 1.0e-12);
    scene.AimAll(Parents, child, right);
    CHECK(IsFailure(scene.Run(), RigNodeError::ParentCycle, scene.hierarchy.Key(child)));
    scene.Vector(AimAxis) = Vec3d();
    CHECK(IsFailure(scene.Run(), RigNodeError::InvalidValue, RigElementKey()));
}

// 둘째 축이 없으면 굴리지 않고 겨누기만 한다.
TEST(RigAimNodes_AimWithoutASecondaryAxis) {
    AimScene scene("Rig.Aim");
    const uint32 head = scene.Bone("head", NoElement, At(0.0, 0.0, 0.0));
    scene.Aim(AimItem, head);
    scene.Vector(Target) = Vec3d(0.0, 9.0, 0.0);
    scene.Vector(Up) = Vec3d(1.0, 0.0, 0.0);
    scene.Vector(SecondaryAxis) = Vec3d();
    scene.MustRun();
    CHECK(GapOf(scene.Global(head).rotation, Turned(0.0, 90.0, 0.0).rotation) < 1.0e-12);
}

// 간격을 지키면 고정한 위쪽은 상쇄되고, 위쪽의 공간이 돌면 함께 구른다.
TEST(RigAimNodes_ConstraintRollsWithTheUpSpace) {
    AimScene scene("Rig.AimConstraint", RigNodeSettings::With<RigAimConstraintProperties>(
                                            [](nodegraph::NodePropertyWriter& writer) noexcept {
                                                CHECK(writer.WriteBool("isUpInSpace", true));
                                            }));
    constexpr uint32 UpSpace = 6;
    const uint32 child = scene.Bone("child", NoElement, Turned(5.0, 10.0, 15.0));
    const uint32 target = scene.Bone("target", NoElement, At(10.0, 0.0, 0.0));
    const uint32 chest = scene.Bone("chest", NoElement, Turned(0.0, 0.0, 20.0));
    const Quatd start = scene.Global(child).rotation;
    scene.Aim(Child, child);
    scene.AimAll(Parents, target);
    scene.Aim(UpSpace, chest);
    scene.MustRun();
    CHECK(GapOf(scene.Global(child).rotation, start) < 1.0e-12);
    scene.Vector(ConstraintUp) = Vec3d(0.0, 1.0, 1.0);
    scene.MustRun();
    CHECK(GapOf(scene.Global(child).rotation, start) < 1.0e-12);
    scene.Place(chest, Turned(0.0, 0.0, 50.0));
    scene.MustRun();
    CHECK(GapOf(scene.Global(child).rotation, Turned(0.0, 0.0, 30.0).rotation * start) < 1.0e-12);
}

} // namespace rig_aim_node_tests_file
