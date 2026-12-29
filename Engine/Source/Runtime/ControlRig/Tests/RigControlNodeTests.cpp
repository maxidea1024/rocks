#include "RigNodeCase.h"

#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>

// 컨트롤의 값, 제한, 오프셋, 모양을 다루는 노드를 시험한다(Docs/Design/ControlRig 9.4절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_control_node_tests_file {

namespace {

using Type = RigValueType;

constexpr StringView ControlNodes[] = {
    "Rig.GetControlValue",  "Rig.SetControlValue",  "Rig.GetControlLimits",
    "Rig.GetControlOffset", "Rig.SetControlOffset", "Rig.GetControlShape",
    "Rig.SetControlShape",  "Rig.SetControlColor",  "Rig.SetControlVisibility",
    "Rig.FindChannel",
};

enum ControlNodePin : uint32 {
    ControlPin,
    ValuePin,
    WeightPin,
    InitialPin,
    ChildrenPin
};

constexpr RigControlType ControlTypes[] = {
    RigControlType::Bool,    RigControlType::Int,       RigControlType::Float,
    RigControlType::Vec2,    RigControlType::Position,  RigControlType::Scale,
    RigControlType::Rotator, RigControlType::Transform, RigControlType::ScaleFloat,
};

constexpr RigControlValueType ValueTypes[] = {
    RigControlValueType::Bool,      RigControlValueType::Int,  RigControlValueType::Float,
    RigControlValueType::Vec2,      RigControlValueType::Vec3, RigControlValueType::Rotator,
    RigControlValueType::Transform,
};

// 9.4절의 짝이다.
bool Fits(RigControlType control, RigControlValueType type) noexcept {
    switch (control) {
    case RigControlType::Bool:
        return type == RigControlValueType::Bool || type == RigControlValueType::Transform;
    case RigControlType::Int:
        return type == RigControlValueType::Int || type == RigControlValueType::Transform;
    case RigControlType::Float:
    case RigControlType::ScaleFloat:
        return type == RigControlValueType::Float || type == RigControlValueType::Transform;
    case RigControlType::Vec2:
        return type == RigControlValueType::Vec2 || type == RigControlValueType::Transform;
    case RigControlType::Position:
    case RigControlType::Scale:
        return type == RigControlValueType::Vec3 || type == RigControlValueType::Transform;
    case RigControlType::Rotator:
    case RigControlType::Transform:
        return type == RigControlValueType::Rotator || type == RigControlValueType::Transform;
    }

    return false;
}

struct ControlNodeScene : RigNodeProbe {
    explicit ControlNodeScene(StringView key, RigControlType type,
                              const RigNodeSettings& settings = {},
                              RigEvent runEvent = RigEvent::Forward) noexcept
        : RigNodeProbe(key, Type::Float, settings, runEvent),
          bone(Bone("bone", NoElement, At(0.0, 0.0, 10.0))),
          control(Control("control", bone, type, At(5.0, 0.0, 0.0))) {
        Aim(ControlPin, control);
    }

    void Limit(uint32 number, double minimum, double maximum) noexcept {
        RigControlSettings settings = hierarchy.ControlSettings(control);
        settings.limits[number] = {
            .minimum = minimum, .maximum = maximum, .hasMinimum = true, .hasMaximum = true};
        CHECK(hierarchy.SetControlSettings(control, settings));
    }

    uint32 bone;
    uint32 control;
};

} // namespace

} // namespace rig_control_node_tests_file

namespace rocks::rig_test {

Span<const StringView> ControlNodeTests() noexcept {
    return rig_control_node_tests_file::ControlNodes;
}

} // namespace rocks::rig_test

namespace rig_control_node_tests_file {

// 종류마다 맞는 타입으로 쓰고 읽으면 같은 값이고, 맞지 않으면 알리고 바꾸지 않는다.
TEST(RigControlNodes_TypesMustMatch) {
    for (const RigControlType control : ControlTypes) {
        for (const RigControlValueType type : ValueTypes) {
            ControlNodeScene set("Rig.SetControlValue", control, type);
            ControlNodeScene get("Rig.GetControlValue", control, type);
            const RigValueSlot value = set.Input(ValuePin);
            // 크기의 기본값인 1과 달라야 쓰지 않은 것과 구별된다.
            const double given = control == RigControlType::Bool ? 1.0 : 2.0;
            double numbers[10];
            for (double& number : numbers) {
                number = given;
            }

            (void)set.WriteValue(value.Type(), numbers, value.Data());
            const RigControlValue before = set.hierarchy.ControlValue(set.control);
            const RigExecuteResult written = set.Run();
            if (!Fits(control, type)) {
                CHECK(IsFailure(written, RigNodeError::WrongElementKind,
                                set.hierarchy.Key(set.control)));
                CHECK(set.hierarchy.ControlValue(set.control) == before);
                CHECK(IsFailure(get.Run(), RigNodeError::WrongElementKind,
                                get.hierarchy.Key(get.control)));
                continue;
            }

            CHECK(written.failureCount == 0);
            const RigControlValue after = set.hierarchy.ControlValue(set.control);
            CHECK(!(after == before));
            CHECK(get.hierarchy.SetControlValue(get.control, after));
            CHECK(get.Run().failureCount == 0);
            if (type != RigControlValueType::Transform) {
                double found[10] = {};
                const uint32 count = RigNodeProbe::ReadValue(get.Output(0), found);
                for (uint32 number = 0; number < count; ++number) {
                    CHECK(found[number] == given);
                }
            } else {
                CHECK(NearTransform(get.Output(0).Get<Transform3d>(), set.Local(set.control)));
            }
        }
    }
}

// 한 바퀴를 넘은 각도도 그대로이고, 섞을 때도 회전이 아니라 수로 섞는다.
TEST(RigControlNodes_AnglesKeepTheirTurns) {
    for (const RigControlType control : {RigControlType::Rotator, RigControlType::Transform}) {
        ControlNodeScene set("Rig.SetControlValue", control, RigControlValueType::Rotator);
        const RigControlValue before = set.hierarchy.ControlValue(set.control);
        set.Input(ValuePin).Get<Rotator<double>>() = Rotator<double>(0.0, 370.0, -720.0);
        set.Input(WeightPin).Get<double>() = 0.5;
        CHECK(set.Run().failureCount == 0);
        const uint32 first = control == RigControlType::Transform ? 3 : 0;
        const RigControlValue after = set.hierarchy.ControlValue(set.control);
        CHECK(after.AsRotator(first) == Rotator<double>(0.0, 185.0, -360.0));
        for (uint32 number = 0; number < RigControlValue::MaxNumbers; ++number) {
            const bool isAngle = number >= first && number < first + 3;
            CHECK(isAngle || after.numbers[number] == before.numbers[number]);
        }

        ControlNodeScene get("Rig.GetControlValue", control, RigControlValueType::Rotator);
        CHECK(get.hierarchy.SetControlValue(get.control, after));
        CHECK(get.Run().failureCount == 0);
        CHECK(get.Output(0).Get<Rotator<double>>() == Rotator<double>(0.0, 185.0, -360.0));
        CHECK(get.Output(1).Get<int32>() == static_cast<int32>(RigRotationOrder::XYZ));
    }
}

TEST(RigControlNodes_WeightsAndLimits) {
    ControlNodeScene slider("Rig.SetControlValue", RigControlType::Float,
                            RigControlValueType::Float);
    slider.Limit(0, 0.0, 30.0);
    slider.Input(ValuePin).Get<double>() = 100.0;
    CHECK(slider.Run().failureCount == 0);
    CHECK(slider.hierarchy.ControlValue(slider.control).AsFloat() == 30.0);
    slider.Input(ValuePin).Get<double>() = 10.0;
    slider.Input(WeightPin).Get<double>() = 0.25;
    CHECK(slider.Run().failureCount == 0);
    CHECK(slider.hierarchy.ControlValue(slider.control).AsFloat() == 25.0);
    const RigElementKey key = slider.hierarchy.Key(slider.control);
    slider.Input(ValuePin).Get<double>() = NotNumber;
    CHECK(IsFailure(slider.Run(), RigNodeError::NotFinite, key));
    CHECK(slider.hierarchy.ControlValue(slider.control).AsFloat() == 25.0);

    // 섞을 수 없는 값은 반부터 바뀐다.
    for (const double weight : {0.49, 0.5}) {
        ControlNodeScene toggle("Rig.SetControlValue", RigControlType::Bool,
                                RigControlValueType::Bool);
        ControlNodeScene whole("Rig.SetControlValue", RigControlType::Int,
                               RigControlValueType::Int);
        toggle.Input(ValuePin).Get<bool>() = true;
        whole.Input(ValuePin).Get<int32>() = 8;
        toggle.Input(WeightPin).Get<double>() = weight;
        whole.Input(WeightPin).Get<double>() = weight;
        CHECK(toggle.Run().failureCount == 0 && whole.Run().failureCount == 0);
        CHECK(toggle.hierarchy.ControlValue(toggle.control).AsBool() == (weight == 0.5));
        CHECK(whole.hierarchy.ControlValue(whole.control).AsInt() == (weight == 0.5 ? 8 : 0));
    }
}

// 만들기에서는 Initial 핀과 관계없이 둘 다 쓴다. 다른 이벤트에서는 고른 것만 쓴다.
TEST(RigControlNodes_ConstructionWritesBothPoses) {
    for (const bool isConstruction : {true, false}) {
        for (const bool isInitial : {true, false}) {
            ControlNodeScene scene("Rig.SetControlValue", RigControlType::Float,
                                   RigControlValueType::Float,
                                   isConstruction ? RigEvent::Construction : RigEvent::Forward);
            scene.Input(ValuePin).Get<double>() = 6.0;
            scene.Input(InitialPin).Get<bool>() = isInitial;
            CHECK(scene.Run().failureCount == 0);
            const auto value = [&scene](RigPoseKind pose) noexcept {
                return scene.hierarchy.ControlValue(scene.control, pose).AsFloat();
            };
            CHECK(value(RigPoseKind::Initial) == (isConstruction || isInitial ? 6.0 : 0.0));
            CHECK(value(RigPoseKind::Current) == (isConstruction || !isInitial ? 6.0 : 0.0));
        }
    }
}

// Transform은 어느 종류에나 되고, 종류에 없는 성분은 버린다.
TEST(RigControlNodes_TransformDropsWhatTheTypeLacks) {
    ControlNodeScene scene("Rig.SetControlValue", RigControlType::Position,
                           RigControlValueType::Transform);
    scene.Input(ValuePin).Get<Transform3d>() = Turned(0.0, 50.0, 0.0, 9.0);
    CHECK(scene.Run().failureCount == 0);
    CHECK(NearTransform(scene.Local(scene.control), At(9.0, 0.0, 0.0)));
    CHECK(NearTransform(scene.Global(scene.control), At(14.0, 0.0, 10.0)));

    // 각도는 앞 각도에 가까운 것이다.
    ControlNodeScene turned("Rig.SetControlValue", RigControlType::Rotator,
                            RigControlValueType::Transform);
    CHECK(turned.hierarchy.SetControlValue(
        turned.control, RigControlValue::FromRotator(Rotator<double>(0.0, 365.0, 0.0))));
    turned.Input(ValuePin).Get<Transform3d>() = Turned(0.0, 20.0, 0.0);
    CHECK(turned.Run().failureCount == 0);
    CHECK(math::Abs(turned.hierarchy.ControlValue(turned.control).AsRotator().yaw - 380.0) <
          1.0e-6);
}

TEST(RigControlNodes_ReadLimits) {
    constexpr double Largest = 1.7976931348623157e308;
    ControlNodeScene slider("Rig.GetControlLimits", RigControlType::Float,
                            RigControlValueType::Float);
    CHECK(slider.Run().failureCount == 0);
    CHECK(slider.Output(0).Get<double>() == -Largest && slider.Output(1).Get<double>() == Largest);
    slider.Limit(0, -2.0, 30.0);
    CHECK(slider.Run().failureCount == 0);
    CHECK(slider.Output(0).Get<double>() == -2.0 && slider.Output(1).Get<double>() == 30.0);

    // 정수는 값이 실제로 닿는 끝이다.
    ControlNodeScene whole("Rig.GetControlLimits", RigControlType::Int, RigControlValueType::Int);
    CHECK(whole.Run().failureCount == 0);
    CHECK(whole.Output(0).Get<int32>() == Lowest && whole.Output(1).Get<int32>() == Highest);
    whole.Limit(0, -1.5, 2.5);
    CHECK(whole.Run().failureCount == 0);
    CHECK(whole.Output(0).Get<int32>() == -1 && whole.Output(1).Get<int32>() == 2);

    ControlNodeScene toggle("Rig.GetControlLimits", RigControlType::Bool,
                            RigControlValueType::Bool);
    CHECK(toggle.Run().failureCount == 0);
    CHECK(!toggle.Output(0).Get<bool>() && toggle.Output(1).Get<bool>());

    // 이동, 각도, 크기마다 둘씩이다. 180°를 넘는 제한도 담는다.
    ControlNodeScene whole3("Rig.GetControlLimits", RigControlType::Transform,
                            RigControlValueType::Transform);
    for (uint32 number = 0; number < RigControlValue::MaxNumbers; ++number) {
        whole3.Limit(number, -100.0 * number, 100.0 * number);
    }

    REQUIRE(whole3.outputs.Size() == 6);
    CHECK(whole3.Run().failureCount == 0);
    for (uint32 pin = 0; pin < 6; ++pin) {
        double found[10] = {};
        CHECK(RigNodeProbe::ReadValue(whole3.Output(pin), found) == 3);
        for (uint32 axis = 0; axis < 3; ++axis) {
            const double size = 100.0 * (pin / 2 * 3 + axis);
            CHECK(found[axis] == (pin % 2 == 0 ? -size : size));
        }
    }

    // 다른 종류의 Transform으로는 읽지 않는다.
    ControlNodeScene wrong("Rig.GetControlLimits", RigControlType::Float,
                           RigControlValueType::Transform);
    CHECK(
        IsFailure(wrong.Run(), RigNodeError::WrongElementKind, wrong.hierarchy.Key(wrong.control)));
}

TEST(RigControlNodes_OffsetsMoveTheControl) {
    for (const RigSpace space : {RigSpace::Local, RigSpace::Global}) {
        ControlNodeScene set("Rig.SetControlOffset", RigControlType::Position);
        RigHierarchy& rig = set.hierarchy;
        CHECK(rig.SetControlValue(set.control, RigControlValue::FromVec3(Vec3d(1.0, 0.0, 0.0))));
        const Transform3d offset = At(0.0, 7.0, 0.0);
        set.Input(1).Get<Transform3d>() = offset;
        set.Input(2).Get<int32>() = static_cast<int32>(space);
        CHECK(set.Run().failureCount == 0);
        for (const RigPoseKind pose : {RigPoseKind::Initial, RigPoseKind::Current}) {
            CHECK(NearTransform(rig.ControlOffset(set.control, space, pose), offset));
        }

        // 값은 그대로이므로 컨트롤이 움직인다.
        CHECK(rig.ControlValue(set.control).AsVec3() == Vec3d(1.0, 0.0, 0.0));
        CHECK(NearTransform(set.Global(set.control),
                            At(1.0, 7.0, space == RigSpace::Local ? 10.0 : 0.0)));
        set.Input(1).Get<Transform3d>() = At(NotNumber, 0.0, 0.0);
        CHECK(IsFailure(set.Run(), RigNodeError::NotFinite, rig.Key(set.control)));
        CHECK(NearTransform(rig.ControlOffset(set.control, space), offset));
    }

    ControlNodeScene get("Rig.GetControlOffset", RigControlType::Position);
    CHECK(get.hierarchy.SetControlOffset(get.control, At(8.0, 0.0, 0.0)));
    CHECK(get.Run().failureCount == 0);
    // Initial의 기본은 참이고 Space의 기본은 Global이다.
    CHECK(NearTransform(get.Output(0).Get<Transform3d>(), At(5.0, 0.0, 10.0)));
    get.Input(1).Get<int32>() = static_cast<int32>(RigSpace::Local);
    get.Input(2).Get<bool>() = false;
    CHECK(get.Run().failureCount == 0);
    CHECK(NearTransform(get.Output(0).Get<Transform3d>(), At(8.0, 0.0, 0.0)));
    get.Aim(ControlPin, get.bone);
    CHECK(IsFailure(get.Run(), RigNodeError::WrongElementKind, get.hierarchy.Key(get.bone)));
}

TEST(RigControlNodes_ShapesAreForTheEditor) {
    ControlNodeScene set("Rig.SetControlShape", RigControlType::Float);
    const RigHierarchy& rig = set.hierarchy;
    const auto shapeOf = [](const ControlNodeScene& scene) noexcept -> const RigControlShape& {
        return scene.hierarchy.ControlSettings(scene.control).shape;
    };
    const Transform3d place = Turned(0.0, 0.0, 30.0, 2.0);
    set.Input(1).Get<bool>() = false;
    set.Input(2).Get<LinearColor>() = LinearColor(0.0f, 1.0f, 7.0f, 1.0f);
    set.Input(3).Get<Name>() = set.Text("circle");
    set.Input(4).Get<Transform3d>() = place;
    CHECK(set.Run().failureCount == 0);
    CHECK(!shapeOf(set).isVisible && shapeOf(set).color == Color(0, 255, 255, 255) &&
          shapeOf(set).name == set.Text("circle") && NearTransform(shapeOf(set).transform, place));

    // 하나라도 쓸 수 없으면 아무것도 바꾸지 않는다.
    set.Input(1).Get<bool>() = true;
    set.Input(2).Get<LinearColor>() =
        LinearColor(0.0f, platform::PlatformMath::QuietNaN<float>(), 0.0f, 1.0f);
    CHECK(IsFailure(set.Run(), RigNodeError::NotFinite, rig.Key(set.control)));
    CHECK(!shapeOf(set).isVisible);

    ControlNodeScene get("Rig.GetControlShape", RigControlType::Float);
    RigControlShape shape;
    shape.color = Color(255, 0, 0, 128);
    shape.name = get.Text("box");
    shape.transform = place;
    CHECK(get.hierarchy.SetControlShape(get.control, shape));
    CHECK(get.Run().failureCount == 0);
    CHECK(get.Output(0).Get<bool>() && get.Output(2).Get<Name>() == shape.name &&
          NearTransform(get.Output(3).Get<Transform3d>(), place));
    CHECK(get.Output(1).Get<LinearColor>().ToSRGB() == shape.color);

    ControlNodeScene paint("Rig.SetControlColor", RigControlType::Float);
    CHECK(paint.hierarchy.SetControlShape(paint.control, shape));
    paint.Input(1).Get<LinearColor>() = LinearColor(0.0f, 0.0f, 1.0f, 1.0f);
    CHECK(paint.Run().failureCount == 0);
    CHECK(shapeOf(paint).color == Color(0, 0, 255, 255) && shapeOf(paint).name == shape.name &&
          shapeOf(paint).isVisible);

    ControlNodeScene hide("Rig.SetControlVisibility", RigControlType::Float);
    CHECK(hide.hierarchy.SetControlShape(hide.control, shape));
    for (const bool isVisible : {false, true}) {
        hide.Input(1).Get<bool>() = isVisible;
        CHECK(hide.Run().failureCount == 0);
        CHECK(shapeOf(hide).isVisible == isVisible && shapeOf(hide).color == shape.color);
    }
}

// 채널은 보이는 이름으로 찾고, 그것이 없으면 자기 이름으로 찾는다.
TEST(RigControlNodes_FindChannel) {
    ControlNodeScene scene("Rig.FindChannel", RigControlType::Transform);
    RigControlSettings settings;
    settings.type = RigControlType::Float;
    settings.role = RigControlRole::Channel;
    const auto open = scene.builder.AddControl(scene.Text("open_2"), scene.control, settings);
    const auto close = scene.builder.AddControl(scene.Text("close"), scene.control, settings);
    REQUIRE(open && close);
    // 이름이 같아도 채널이 아니면 찾지 않는다.
    (void)scene.Control("plain", scene.control, RigControlType::Float);
    auto shown =
        scene.hierarchy.EnsureMetadata(open.Value(), scene.Text("DisplayName"), Type::Name, false);
    REQUIRE(shown);
    shown.Value().Get<Name>() = scene.Text("Open");

    const auto find = [&](StringView name) noexcept {
        scene.Input(1).Get<Name>() = scene.Text(name);
        CHECK(scene.Run().failureCount == 0);
        const RigElementRef found = scene.Output(0).Get<RigElementRef>();
        CHECK(scene.Output(1).Get<bool>() == !found.key.name.IsNone());
        return found.key.name;
    };
    CHECK(find("open") == scene.Text("open_2") && find("CLOSE") == scene.Text("close"));
    // 보이는 이름이 있으면 자기 이름으로는 찾지 않는다.
    CHECK(find("open_2").IsNone() && find("plain").IsNone() && find("other").IsNone());
    scene.Input(1).Get<Name>() = Name();
    CHECK(scene.Run().failureCount == 0 && !scene.Output(1).Get<bool>());
    // 다른 컨트롤의 채널은 찾지 않는다.
    scene.Aim(0, close.Value());
    CHECK(find("Open").IsNone());
    scene.Aim(0, NoElement);
    CHECK(scene.Run().failureCount == 1);
}

} // namespace rig_control_node_tests_file
