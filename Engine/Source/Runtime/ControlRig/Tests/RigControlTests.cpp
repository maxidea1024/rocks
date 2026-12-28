#include "RigTestHierarchy.h"

using namespace rocks;
using namespace rocks::rig_test;

namespace rig_control_tests_file {

namespace {

RigControlLimit Between(double minimum, double maximum) noexcept {
    return RigControlLimit{minimum, maximum, true, true};
}

} // namespace

// 값이 local의 어디에 놓이는지와, 다시 읽은 값이다.
TEST(RigControl_ValuesBecomeTransforms) {
    struct Case {
        RigControlType type;
        RigControlAxis axis;
        RigControlValue value;
        Transform3d local;
    };
    Transform3d doubled;
    doubled.scale = Vec3d::Splat(2.0);
    Transform3d stretched;
    stretched.scale = Vec3d(1.0, 2.0, 3.0);
    const Case cases[] = {
        {RigControlType::Bool, RigControlAxis::X, RigControlValue::FromBool(true),
         At(1.0, 0.0, 0.0)},
        {RigControlType::Int, RigControlAxis::Y, RigControlValue::FromInt(-3), At(0.0, -3.0, 0.0)},
        {RigControlType::Float, RigControlAxis::Z, RigControlValue::FromFloat(2.5),
         At(0.0, 0.0, 2.5)},
        {RigControlType::ScaleFloat, RigControlAxis::X, RigControlValue::FromFloat(2.0), doubled},
        {RigControlType::Vec2, RigControlAxis::X, RigControlValue::FromVec2(Vec2d(4.0, 5.0)),
         At(0.0, 4.0, 5.0)},
        {RigControlType::Vec2, RigControlAxis::Y, RigControlValue::FromVec2(Vec2d(4.0, 5.0)),
         At(4.0, 0.0, 5.0)},
        {RigControlType::Vec2, RigControlAxis::Z, RigControlValue::FromVec2(Vec2d(4.0, 5.0)),
         At(4.0, 5.0, 0.0)},
        {RigControlType::Position, RigControlAxis::X,
         RigControlValue::FromVec3(Vec3d(1.0, 2.0, 3.0)), At(1.0, 2.0, 3.0)},
        {RigControlType::Scale, RigControlAxis::X, RigControlValue::FromVec3(Vec3d(1.0, 2.0, 3.0)),
         stretched},
        {RigControlType::Rotator, RigControlAxis::X,
         RigControlValue::FromRotator(Rotator<double>(10.0, 20.0, 30.0)), Turned(10.0, 20.0, 30.0)},
        {RigControlType::Transform, RigControlAxis::X,
         RigControlValue::FromTransform(Vec3d(7.0, 0.0, 0.0), Rotator<double>(10.0, 20.0, 30.0),
                                        Vec3d::One()),
         Turned(10.0, 20.0, 30.0, 7.0)},
    };
    for (const Case& item : cases) {
        RigScene scene;
        RigControlSettings settings;
        settings.type = item.type;
        settings.primaryAxis = item.axis;
        auto added = scene.builder.AddControl(scene.Text("control"), NoElement, settings);
        REQUIRE(added);
        CHECK(NearTransform(scene.Local(added.Value()), Transform3d::Identity()));
        REQUIRE(scene.hierarchy.SetControlValue(added.Value(), item.value));
        CHECK(NearTransform(scene.Local(added.Value()), item.local));
        CHECK(scene.hierarchy.ControlValue(added.Value()) == item.value);

        // 변환으로 써도 종류에 있는 성분만 남는다.
        Transform3d noisy = item.local;
        REQUIRE(scene.hierarchy.SetTransform(added.Value(), At(50.0, 60.0, 70.0), RigSpace::Local));
        REQUIRE(scene.hierarchy.SetTransform(added.Value(), noisy, RigSpace::Local));
        CHECK(NearTransform(scene.Local(added.Value()), item.local));
    }
}

TEST(RigControl_DropsWhatTheTypeLacks) {
    RigScene scene;
    const uint32 slider = scene.Control("slider", NoElement, RigControlType::Float);
    REQUIRE(scene.hierarchy.SetTransform(slider, Turned(0.0, 45.0, 0.0, 3.0), RigSpace::Local));
    CHECK(NearTransform(scene.Local(slider), At(3.0, 0.0, 0.0)));
    REQUIRE(scene.hierarchy.SetTransform(slider, At(8.0, 9.0, 10.0), RigSpace::Global));
    CHECK(NearTransform(scene.Global(slider), At(8.0, 0.0, 0.0)));
}

TEST(RigControl_OffsetIsTheRestPlace) {
    RigScene scene;
    const uint32 bone = scene.Bone("bone", NoElement, At(0.0, 0.0, 100.0));
    const uint32 control =
        scene.Control("control", bone, RigControlType::Transform, Turned(0.0, 90.0, 0.0, 10.0));
    const uint32 child = scene.Bone("child", control, At(1.0, 0.0, 0.0));
    CHECK(NearTransform(scene.Local(control), Transform3d::Identity()));
    CHECK((scene.Global(control).translation - Vec3d(10.0, 0.0, 100.0)).Length() < 1.0e-9);
    REQUIRE(scene.hierarchy.SetTransform(control, At(5.0, 0.0, 0.0), RigSpace::Local));
    CHECK((scene.Global(control).translation - Vec3d(10.0, 5.0, 100.0)).Length() < 1.0e-9);
    CHECK((scene.Global(child).translation - Vec3d(10.0, 6.0, 100.0)).Length() < 1.0e-9);

    // 오프셋을 옮기면 값은 그대로다.
    REQUIRE(scene.hierarchy.SetControlOffset(control, At(0.0, 0.0, 1.0)));
    CHECK(NearTransform(scene.Local(control), At(5.0, 0.0, 0.0)));
    CHECK(NearTransform(scene.Global(control), At(5.0, 0.0, 101.0)));
    CHECK(NearTransform(scene.Global(child), At(6.0, 0.0, 101.0)));
    REQUIRE(scene.hierarchy.SetControlOffset(control, At(0.0, 0.0, 50.0), RigSpace::Global,
                                             RigPoseKind::Current, RigChildMotion::Stay));
    CHECK(NearTransform(scene.hierarchy.ControlOffset(control), At(0.0, 0.0, -50.0)));
    CHECK(NearTransform(scene.hierarchy.ControlOffset(control, RigSpace::Global),
                        At(0.0, 0.0, 50.0)));
    CHECK(NearTransform(scene.Global(control), At(5.0, 0.0, 50.0)));
    CHECK(NearTransform(scene.Global(child), At(6.0, 0.0, 101.0)));
    CHECK(
        NearTransform(scene.hierarchy.ControlOffset(control, RigSpace::Local, RigPoseKind::Initial),
                      Turned(0.0, 90.0, 0.0, 10.0)));

    Transform3d bad;
    bad.rotation = Quatd(0.0, 0.0, 0.0, 0.0);
    CHECK(!scene.hierarchy.SetControlOffset(control, bad));
}

TEST(RigControl_LimitsEveryWrite) {
    RigScene scene;
    const uint32 bone = scene.Bone("bone", NoElement, At(100.0, 0.0, 0.0));
    RigControlSettings settings;
    settings.type = RigControlType::Transform;
    settings.limits[0] = Between(-5.0, 5.0);
    settings.limits[4] = Between(-30.0, 30.0);
    settings.limits[8] = RigControlLimit{0.5, 0.0, true, false};
    auto added = scene.builder.AddControl(scene.Text("control"), bone, settings);
    REQUIRE(added);
    const uint32 control = added.Value();
    REQUIRE(scene.hierarchy.SetControlValue(
        control,
        RigControlValue::FromTransform(Vec3d(9.0, 9.0, 0.0), Rotator<double>(0.0, 50.0, 80.0),
                                       Vec3d(0.1, 0.1, 0.1))));
    RigControlValue value = scene.hierarchy.ControlValue(control);
    CHECK((value.AsVec3() - Vec3d(5.0, 9.0, 0.0)).Length() < 1.0e-9);
    CHECK(value.AsRotator(3) == Rotator<double>(0.0, 30.0, 80.0));
    CHECK((value.AsVec3(6) - Vec3d(0.1, 0.1, 0.5)).Length() < 1.0e-9);

    REQUIRE(
        scene.hierarchy.SetTransform(control, Turned(0.0, -80.0, 0.0, 200.0), RigSpace::Global));
    value = scene.hierarchy.ControlValue(control);
    CHECK(math::Abs(value.numbers[0] - 5.0) < 1.0e-9 &&
          math::Abs(value.numbers[4] + 30.0) < 1.0e-9);
    CHECK((scene.Global(control).translation - Vec3d(105.0, 0.0, 0.0)).Length() < 1.0e-9);

    // 만들 때의 값도 자른다.
    RigControlSettings raised;
    raised.type = RigControlType::Float;
    raised.limits[0] = Between(2.0, 4.0);
    auto lifted = scene.builder.AddControl(scene.Text("lifted"), NoElement, raised);
    REQUIRE(lifted);
    CHECK(scene.hierarchy.ControlValue(lifted.Value()).AsFloat() == 2.0);
    CHECK(scene.hierarchy.ControlValue(lifted.Value(), RigPoseKind::Initial).AsFloat() == 2.0);

    // 제한을 바꾸면 두 자세의 값을 다시 자른다.
    raised.limits[0] = Between(6.0, 5.0);
    REQUIRE(scene.hierarchy.SetControlSettings(lifted.Value(), raised));
    CHECK(scene.hierarchy.ControlValue(lifted.Value()).AsFloat() == 6.0);
    CHECK(scene.hierarchy.ControlValue(lifted.Value(), RigPoseKind::Initial).AsFloat() == 6.0);
    raised.type = RigControlType::Int;
    CHECK(!scene.hierarchy.SetControlSettings(lifted.Value(), raised));
}

TEST(RigControl_RemembersTurns) {
    RigScene scene;
    const uint32 wheel = scene.Control("wheel", NoElement, RigControlType::Rotator);
    REQUIRE(scene.hierarchy.SetControlValue(
        wheel, RigControlValue::FromRotator(Rotator<double>(0.0, 370.0, 0.0))));
    CHECK(scene.hierarchy.ControlValue(wheel).AsRotator().yaw == 370.0);
    CHECK(NearTransform(scene.Local(wheel), Turned(0.0, 10.0, 0.0)));
    REQUIRE(scene.hierarchy.SetTransform(wheel, Turned(0.0, 15.0, 0.0), RigSpace::Local));
    CHECK(math::Abs(scene.hierarchy.ControlValue(wheel).AsRotator().yaw - 375.0) < 1.0e-6);

    // 370°는 제한 300°를 넘은 것이다. 10°가 아니다.
    RigControlSettings limited = scene.hierarchy.ControlSettings(wheel);
    limited.limits[1] = Between(0.0, 300.0);
    REQUIRE(scene.hierarchy.SetControlSettings(wheel, limited));
    CHECK(scene.hierarchy.ControlValue(wheel).AsRotator().yaw == 300.0);
    CHECK(NearTransform(scene.Local(wheel), Turned(0.0, 300.0, 0.0)));
}

// 부모가 움직이는 동안 제자리에 둔 컨트롤은 값이 바뀌고 제한으로 자르지 않는다.
TEST(RigControl_StayingControlChangesItsValue) {
    RigScene scene;
    const uint32 bone = scene.Bone("bone", NoElement, At(0.0, 0.0, 0.0));
    RigControlSettings settings;
    settings.type = RigControlType::Transform;
    settings.limits[0] = Between(-5.0, 5.0);
    auto added = scene.builder.AddControl(scene.Text("control"), bone, settings);
    REQUIRE(added);
    REQUIRE(scene.hierarchy.SetTransform(bone, Turned(0.0, 90.0, 0.0, 20.0), RigSpace::Local,
                                         RigPoseKind::Current, RigChildMotion::Stay));
    CHECK(NearTransform(scene.Global(added.Value()), Transform3d::Identity()));
    const RigControlValue value = scene.hierarchy.ControlValue(added.Value());
    CHECK((value.AsVec3() - Vec3d(0.0, 20.0, 0.0)).Length() < 1.0e-9);
    CHECK(math::Abs(value.AsRotator(3).yaw + 90.0) < 1.0e-6);
}

TEST(RigControl_RejectsInvalidValues) {
    RigScene scene;
    const uint32 slider = scene.Control("slider", NoElement, RigControlType::Float);
    RigControlValue value = RigControlValue::FromFloat(platform::PlatformMath::QuietNaN<double>());
    CHECK(!scene.hierarchy.SetControlValue(slider, value));
    // 쓰지 않는 수는 보지 않는다.
    value = RigControlValue::FromFloat(1.0);
    value.numbers[5] = platform::PlatformMath::QuietNaN<double>();
    CHECK(scene.hierarchy.SetControlValue(slider, value));
    CHECK(scene.hierarchy.ControlValue(slider).AsFloat() == 1.0);

    const uint32 count = scene.Control("count", NoElement, RigControlType::Int);
    REQUIRE(scene.hierarchy.SetControlValue(count, RigControlValue::FromFloat(1.0e20)));
    CHECK(scene.hierarchy.ControlValue(count).AsInt() == NumericLimits<int32>::Max());
    REQUIRE(scene.hierarchy.SetTransform(count, At(2.9999999, 0.0, 0.0), RigSpace::Local));
    CHECK(scene.hierarchy.ControlValue(count).AsInt() == 3);
}

TEST(RigControl_UsesItsRotationOrder) {
    RigScene scene;
    RigControlSettings settings;
    settings.type = RigControlType::Rotator;
    settings.rotationOrder = RigRotationOrder::ZYX;
    auto added = scene.builder.AddControl(scene.Text("control"), NoElement, settings);
    REQUIRE(added);
    const Rotator<double> angles(0.0, 90.0, 90.0);
    REQUIRE(scene.hierarchy.SetControlValue(added.Value(), RigControlValue::FromRotator(angles)));
    // yaw가 먼저라 앞 방향은 오른쪽을 거쳐 아래로 간다.
    const Vec3d forward = scene.Local(added.Value()).rotation.RotateVector(Vec3d(1.0, 0.0, 0.0));
    CHECK((forward - Vec3d(0.0, 0.0, -1.0)).Length() < 1.0e-9);
    REQUIRE(
        scene.hierarchy.SetTransform(added.Value(), scene.Local(added.Value()), RigSpace::Global));
    const Rotator<double> found = scene.hierarchy.ControlValue(added.Value()).AsRotator();
    CHECK(math::Abs(found.yaw - 90.0) < 1.0e-6 && math::Abs(found.roll - 90.0) < 1.0e-6);
}

TEST(RigControl_WholeNumberLimits) {
    RigScene scene;
    RigControlSettings settings;
    settings.type = RigControlType::Int;
    settings.limits[0] = Between(-1.5, 2.5);
    auto count = scene.builder.AddControl(scene.Text("count"), NoElement, settings);
    settings.type = RigControlType::Bool;
    auto flag = scene.builder.AddControl(scene.Text("flag"), NoElement, settings);
    REQUIRE(count && flag);
    REQUIRE(scene.hierarchy.SetControlValue(count.Value(), RigControlValue::FromInt(5)));
    CHECK(scene.hierarchy.ControlValue(count.Value()).AsInt() == 2);
    REQUIRE(scene.hierarchy.SetControlValue(count.Value(), RigControlValue::FromInt(-5)));
    CHECK(scene.hierarchy.ControlValue(count.Value()).AsInt() == -1);

    // Bool은 제한을 보지 않는다.
    settings.limits[0] = Between(0.0, 0.0);
    REQUIRE(scene.hierarchy.SetControlSettings(flag.Value(), settings));
    REQUIRE(scene.hierarchy.SetControlValue(flag.Value(), RigControlValue::FromBool(true)));
    CHECK(scene.hierarchy.ControlValue(flag.Value()).AsBool());

    // 쓰지 않는 칸은 유한하지 않아도 된다.
    settings.limits[5].maximum = platform::PlatformMath::Infinity<double>();
    CHECK(scene.hierarchy.SetControlSettings(flag.Value(), settings));
}

// 제자리에 남느라 제한을 넘은 컨트롤은 모양을 바꾸거나 같은 자리를 다시 써도 움직이지 않는다.
TEST(RigControl_HeldControlIsNotClampedByAccident) {
    RigScene scene;
    const uint32 bone = scene.Bone("bone", NoElement, At(0.0, 0.0, 0.0));
    RigControlSettings settings;
    settings.limits[0] = Between(-5.0, 5.0);
    auto added = scene.builder.AddControl(scene.Text("control"), bone, settings);
    REQUIRE(added);
    REQUIRE(scene.hierarchy.SetTransform(bone, At(20.0, 0.0, 0.0), RigSpace::Local,
                                         RigPoseKind::Current, RigChildMotion::Stay));
    RigControlShape shape;
    shape.color = Color::Green();
    shape.isVisible = false;
    CHECK(scene.hierarchy.SetControlShape(added.Value(), shape));
    CHECK(scene.hierarchy.ControlSettings(added.Value()).shape.color == Color::Green());
    CHECK(!scene.hierarchy.ControlSettings(added.Value()).shape.isVisible);
    CHECK(
        scene.hierarchy.SetTransform(added.Value(), scene.Global(added.Value()), RigSpace::Global));
    CHECK(scene.hierarchy.ControlValue(added.Value()).numbers[0] == -20.0);
    shape.transform.translation.x = platform::PlatformMath::QuietNaN<double>();
    CHECK(!scene.hierarchy.SetControlShape(added.Value(), shape));

    // 다른 자리를 쓰면 자른다.
    CHECK(scene.hierarchy.SetTransform(added.Value(), At(1.0, 0.0, 0.0), RigSpace::Global));
    CHECK(scene.hierarchy.ControlValue(added.Value()).numbers[0] == -5.0);
}

// 채널은 자리가 아니라 값이다. 부모를 어떻게 옮기거나 없애도 값이 그대로다.
TEST(RigControl_ChannelsKeepTheirValue) {
    RigScene scene;
    const uint32 left = scene.Control("left", NoElement, RigControlType::Transform);
    const uint32 right =
        scene.Control("right", NoElement, RigControlType::Transform, At(100.0, 0.0, 0.0));
    RigControlSettings settings;
    settings.type = RigControlType::Float;
    settings.role = RigControlRole::Channel;
    auto added = scene.builder.AddControl(scene.Text("open"), left, settings);
    REQUIRE(added);
    const uint32 open = added.Value();
    REQUIRE(scene.hierarchy.SetControlValue(open, RigControlValue::FromFloat(0.5)));
    const auto isKept = [&](uint32 element) noexcept {
        return scene.hierarchy.ControlValue(element).AsFloat() == 0.5;
    };
    REQUIRE(scene.hierarchy.SetTransform(left, At(10.0, 0.0, 0.0), RigSpace::Local,
                                         RigPoseKind::Current, RigChildMotion::Stay));
    CHECK(isKept(open));
    CHECK(NearTransform(scene.Global(open), At(10.5, 0.0, 0.0)));
    REQUIRE(scene.builder.SetParent(open, right));
    CHECK(isKept(open) && NearTransform(scene.Global(open), At(100.5, 0.0, 0.0)));
    REQUIRE(scene.hierarchy.SetControlOffset(right, At(0.0, 9.0, 0.0), RigSpace::Local,
                                             RigPoseKind::Current, RigChildMotion::Stay));
    CHECK(isKept(open) && NearTransform(scene.Global(open), At(0.5, 9.0, 0.0)));
    REQUIRE(scene.builder.RemoveParent(open, right));
    CHECK(isKept(open));
    REQUIRE(scene.builder.SetParent(open, right));
    scene.builder.Remove(right);
    CHECK(isKept(open - 1));

    // 채널을 따르는 요소는 없다.
    const uint32 channel = open - 1;
    CHECK(scene.builder.AddBone(scene.Text("bone"), channel, At(0.0, 0.0, 0.0)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(scene.builder.SetParent(left, channel).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.builder.AddParent(left, channel).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.hierarchy.SwitchParent(left, channel).Error() == ErrorCode::InvalidArgument);
    settings.role = RigControlRole::Animated;
    CHECK(!scene.hierarchy.SetControlSettings(channel, settings));
}

} // namespace rig_control_tests_file
