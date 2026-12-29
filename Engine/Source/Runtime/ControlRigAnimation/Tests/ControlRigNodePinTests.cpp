#include "../Private/ControlRigNodeSettings.h"
#include "ControlRigModularRig.h"
#include "ControlRigNodeTestScene.h"

#include <AnimationGraph/AnimationNodePinList.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <Base/InitializerList.h>
#include <ControlRig/Tests/RigInstanceTestScene.h>
#include <Platform/PlatformMath.h>

// Control Rig 노드의 속성이 내는 핀과 그 값이 가는 곳이다(Docs/Design/ControlRig 11.7절).
namespace control_rig_node_pin_tests {

using namespace control_rig_node_test;

struct ExpectedPin {
    StringView key;
    AnimationPinType type;
};

struct PinScene : RigNodeScene {
    PinScene() noexcept : described(Memory()) {
    }

    Result<void> Describe(const RigNodeOptions& options = {}) noexcept {
        record = PropertyRecord(options);
        return CollectAnimationNodePins(ControlRigAnimationNodeType(), record.View(), Memory(),
                                        described);
    }

    void Variable(StringView name, AnimationRigVariableType type) noexcept {
        VariablePin(name, type, {});
    }

    void Control(StringView name, RigControlType type) noexcept {
        ControlPin(name, type, {});
    }

    // 출력 핀 뒤가 모두 입력이고 expected와 같은지다.
    bool Has(std::initializer_list<ExpectedPin> expected) const noexcept {
        const Span<const AnimationNodePin> made = described.View();
        if (made.Size() != expected.size() + 1 || made[0].input || made[0].key != "Pose") {
            return false;
        }

        usize index = 1;
        for (const ExpectedPin& pin : expected) {
            const AnimationNodePin& given = made[index++];
            if (!given.input || given.key != pin.key || given.type != pin.type) {
                return false;
            }
        }

        return true;
    }

    // 핀의 글은 record의 바이트를 가리킨다.
    Array<uint8> record{Memory()};
    AnimationNodePinList described;
};

constexpr ExpectedPin SourcePin{"Source", AnimationPinType::Pose};
constexpr ExpectedPin WeightPin{"Weight", AnimationPinType::Float};

TEST(ControlRigNodePins_FollowTheRows) {
    PinScene scene;
    REQUIRE((scene.ready && scene.Describe()));
    CHECK(scene.Has({SourcePin, WeightPin}));

    scene.Control("grip", RigControlType::Transform);
    scene.Control("size", RigControlType::ScaleFloat);
    scene.Control("wide", RigControlType::Scale);
    scene.Control("open", RigControlType::Bool);
    scene.Control("turn", RigControlType::Rotator);
    scene.Variable("speed", AnimationRigVariableType::Float);
    scene.Variable("place", AnimationRigVariableType::Transform);
    scene.Variable("gait", AnimationRigVariableType::Name);
    scene.Variable("aim", AnimationRigVariableType::Quaternion);
    REQUIRE(scene.Describe());
    CHECK(scene.Has({SourcePin,
                     WeightPin,
                     {"Variable.speed", AnimationPinType::Float},
                     {"Variable.place.Translation", AnimationPinType::Vec3},
                     {"Variable.place.Rotation", AnimationPinType::Vec3},
                     {"Variable.place.Scale", AnimationPinType::Vec3},
                     {"Variable.gait", AnimationPinType::Name},
                     {"Variable.aim", AnimationPinType::Vec3},
                     {"Control.grip.Translation", AnimationPinType::Vec3},
                     {"Control.grip.Rotation", AnimationPinType::Vec3},
                     {"Control.grip.Scale", AnimationPinType::Vec3},
                     {"Control.size", AnimationPinType::Float},
                     {"Control.wide", AnimationPinType::Vec3},
                     {"Control.open", AnimationPinType::Bool},
                     {"Control.turn", AnimationPinType::Vec3}}));
    // 크기만 처음에 1이다.
    const auto value = [&](usize pin, uint32 component) noexcept {
        return scene.described.View()[pin].defaultValue.Component(component);
    };
    CHECK(value(3, 0) == 0.0f && value(4, 2) == 0.0f && value(5, 1) == 0.0f);
    CHECK(value(6, 0) == 1.0f && value(6, 1) == 1.0f && value(6, 2) == 1.0f);
    CHECK(value(11, 2) == 1.0f && value(12, 0) == 1.0f && value(13, 1) == 1.0f);
    CHECK(value(15, 0) == 0.0f);

    RigNodeOptions byCurve;
    byCurve.weight = AnimationWeightSource::Curve;
    REQUIRE(scene.Describe(byCurve));
    CHECK(scene.described.View()[2].key == "Variable.speed");
}

// 이름을 적는 동안에도 다른 핀이 남는다. 재생할 자료로는 읽지 않는다.
TEST(ControlRigNodePins_UnfinishedRowsShowNoPins) {
    for (const StringView second : {StringView(), StringView("HAND")}) {
        for (const bool isControl : {false, true}) {
            PinScene scene;
            REQUIRE(scene.ready);
            for (const StringView name : {StringView("hand"), second, StringView("elbow")}) {
                if (isControl) {
                    scene.Control(name, RigControlType::Float);
                } else {
                    scene.Variable(name, AnimationRigVariableType::Float);
                }
            }

            REQUIRE(scene.Describe());
            CHECK(scene.described.View().Size() == 5);
            scene.On(RigEvent::Forward);
            scene.AddRig();
            for (uint32 pin = 0; pin < 3; ++pin) {
                CHECK(scene.controlPins.TryPushBack(scene.t.Constant(0.0f)));
            }

            scene.Place({}, scene.t.Constant(1.0f));
            CHECK(scene.Bind(scene.Memory()).Error() == ErrorCode::CorruptData);
        }
    }
}

// 변수와 컨트롤은 이름이 같아도 된다.
TEST(ControlRigNodePins_VariablesAndControlsShareNames) {
    PinScene scene;
    REQUIRE(scene.ready);
    scene.Variable("hand", AnimationRigVariableType::Float);
    scene.Control("hand", RigControlType::Float);
    REQUIRE(scene.Describe());
    CHECK(scene.Has({SourcePin,
                     WeightPin,
                     {"Variable.hand", AnimationPinType::Float},
                     {"Control.hand", AnimationPinType::Float}}));
}

// 변환의 핀과 키가 겹치는 이름은 함께 쓸 수 없다(11.7절).
TEST(ControlRigNodePins_KeysOfTransformsMustNotRepeat) {
    PinScene scene;
    REQUIRE(scene.ready);
    scene.Variable("Aim", AnimationRigVariableType::Transform);
    scene.Variable("Aim.Speed", AnimationRigVariableType::Vec3);
    CHECK(scene.Describe());
    scene.Variable("Aim.Translation", AnimationRigVariableType::Vec3);
    CHECK(scene.Describe().Error() == ErrorCode::InvalidArgument);
}

// 읽지 못한 설정은 그래프 자료가 깨진 것이다.
TEST(ControlRigNodePins_BadRowsAreRejected) {
    const auto binds = [](auto&& edit) noexcept {
        PinScene scene;
        CHECK(scene.ready);
        edit(scene);
        scene.On(RigEvent::Forward);
        scene.AddRig();
        scene.Place({}, scene.t.Constant(1.0f));
        const auto bound = scene.Bind(scene.Memory());
        return bound ? ErrorCode::None : bound.Error();
    };
    CHECK(binds([](PinScene&) noexcept {}) == ErrorCode::None);
    // 이름이 없는 Named다.
    CHECK(binds([](PinScene& scene) noexcept { scene.EventRow(AnimationRigEventType::Named); }) ==
          ErrorCode::CorruptData);
    CHECK(binds([](PinScene& scene) noexcept {
              scene.EventRow(AnimationRigEventType::Named, "extra");
          }) == ErrorCode::None);
    CHECK(binds([](PinScene& scene) noexcept {
              for (uint32 row = 0; row < MaxControlRigEvents; ++row) {
                  scene.EventRow(AnimationRigEventType::Forward);
              }
          }) == ErrorCode::None);
    CHECK(binds([](PinScene& scene) noexcept {
              for (uint32 row = 0; row <= MaxControlRigEvents; ++row) {
                  scene.EventRow(AnimationRigEventType::Forward);
              }
          }) == ErrorCode::CorruptData);
    CHECK(binds([](PinScene& scene) noexcept {
              for (uint32 row = 0; row <= MaxControlRigPins; ++row) {
                  StringBuilder<16> name(scene.Memory());
                  CHECK(name.TryAppendFormat("v{}", row));
                  scene.VariablePin(name.View(), AnimationRigVariableType::Float,
                                    {scene.t.Constant(0.0f)});
              }
          }) == ErrorCode::CorruptData);
}

// --- 값이 가는 곳 ---

Slot Angles(float roll, float pitch, float yaw) noexcept {
    return Slot::FromFloat(roll, pitch, yaw);
}

// 핀의 값이 타입마다 rig의 변수로 간다.
TEST(ControlRigNodePins_VariablesTakeEveryType) {
    struct Case {
        AnimationRigVariableType pin;
        RigValueType type;
        StringView node;
        AnimationValueType value;
    };
    constexpr Case cases[] = {
        {AnimationRigVariableType::Bool, RigValueType::Bool, "Test.SeeBool",
         AnimationValueType::Bool},
        {AnimationRigVariableType::Int, RigValueType::Int, "Test.SeeInt", AnimationValueType::Int},
        {AnimationRigVariableType::Float, RigValueType::Float, "Test.SeeFloat",
         AnimationValueType::Float},
        {AnimationRigVariableType::Vec2, RigValueType::Vec2, "Test.SeeVec2",
         AnimationValueType::Vec2},
        {AnimationRigVariableType::Vec3, RigValueType::Vec3, "Test.SeeVec3",
         AnimationValueType::Vec3},
        {AnimationRigVariableType::Rotator, RigValueType::Rotator, "Test.SeeRotator",
         AnimationValueType::Vec3},
        {AnimationRigVariableType::Quaternion, RigValueType::Quaternion, "Test.SeeQuaternion",
         AnimationValueType::Vec3},
        {AnimationRigVariableType::Name, RigValueType::Name, "Test.SeeName",
         AnimationValueType::Name},
        {AnimationRigVariableType::Transform, RigValueType::Transform, "Test.SeeTransform",
         AnimationValueType::Vec3},
    };
    static_assert(sizeof(cases) / sizeof(cases[0]) == AnimationRigVariableTypeCount);
    const Quatd turned = Rotator<double>(20.0, 30.0, 10.0).ToQuaternion();
    for (const Case& one : cases) {
        RigNodeScene scene;
        REQUIRE(scene.ready);
        const uint32 numbers = one.type == RigValueType::Transform    ? 10
                               : one.type == RigValueType::Quaternion ? 4
                               : one.type == RigValueType::Vec2       ? 2
                               : one.type == RigValueType::Vec3 || one.type == RigValueType::Rotator
                                   ? 3
                                   : 1;
        // 회전은 돌리지 않은 것, 크기는 1, 이름은 표의 첫 이름이다.
        double initial[10] = {};
        if (one.type == RigValueType::Transform || one.type == RigValueType::Quaternion) {
            initial[3] = 1.0;
        }

        if (one.type == RigValueType::Transform) {
            initial[7] = initial[8] = initial[9] = 1.0;
        }

        const RigOperand start =
            one.type == RigValueType::Name
                ? scene.tables.NameConstant(scene.N("First"))
                : scene.tables.AddConstant(one.type, false, 1,
                                           Span<const double>(initial, numbers));
        const RigOperand variable = scene.tables.Variable(scene.N("given"), start, true);
        scene.tables.Event(RigEvent::Forward);
        (void)scene.tables.Call(one.node, variable);
        scene.End();
        const bool isAngles =
            one.type == RigValueType::Rotator || one.type == RigValueType::Quaternion;
        const Slot value = one.type == RigValueType::Bool   ? Slot::FromBool(true)
                           : one.type == RigValueType::Int  ? Slot::FromInt(-7)
                           : one.type == RigValueType::Name ? Slot::FromName(scene.N("Second_3"))
                           : isAngles                       ? Angles(10.0f, 20.0f, 30.0f)
                                                            : Slot::FromFloat(1.5f, 2.5f, 3.5f);
        const AnimationValueRef first = scene.Param("Value", one.value, value);
        if (one.type == RigValueType::Transform) {
            const AnimationValueRef rotation =
                scene.Param("Turn", AnimationValueType::Vec3, Angles(10.0f, 20.0f, 30.0f));
            const AnimationValueRef scale =
                scene.Param("Scale", AnimationValueType::Vec3, Slot::FromFloat(2.0f, 3.0f, 4.0f));
            scene.VariablePin("Given", one.pin, {first, rotation, scale});
        } else {
            scene.VariablePin("Given", one.pin, {first});
        }

        REQUIRE((scene.StartRig() && scene.Frame()));
        CHECK(scene.binding->Warnings().IsEmpty() && scene.Rest().IsEmpty());
        switch (one.type) {
        case RigValueType::Bool:
            CHECK(scene.seen.x == 1.0);
            break;
        case RigValueType::Int:
            CHECK(scene.seen.x == -7.0);
            break;
        case RigValueType::Float:
            CHECK(scene.seen.x == 1.5);
            break;
        case RigValueType::Vec2:
            CHECK(scene.seen == Vec3d(1.5, 2.5, 0.0));
            break;
        case RigValueType::Vec3:
            CHECK(scene.seen == Vec3d(1.5, 2.5, 3.5));
            break;
        case RigValueType::Name: {
            // 원문도 읽을 수 있는 이름이다.
            CHECK(scene.seenName == scene.N("Second_3"));
            const auto text = scene.clips.names.Acquire(scene.seenName);
            CHECK(text && text.Value().View() == "Second_3");
            scene.Set(first, Slot::FromName(Name()));
            REQUIRE(scene.Frame());
            CHECK(scene.seenName == Name());
            break;
        }
        case RigValueType::Transform:
            CHECK(NearTransform(scene.seenTransform,
                                Transform3d(turned, Vec3d(1.5, 2.5, 3.5), Vec3d(2.0, 3.0, 4.0))));
            break;
        default:
            CHECK(rig_test::NearRotation(scene.seenRotation, turned));
            break;
        }
    }
}

// 핀의 값이 종류마다 rig의 컨트롤로 간다.
TEST(ControlRigNodePins_ControlsTakeEveryType) {
    struct Case {
        RigControlType type;
        AnimationValueType value;
    };
    constexpr Case cases[] = {
        {RigControlType::Bool, AnimationValueType::Bool},
        {RigControlType::Int, AnimationValueType::Int},
        {RigControlType::Float, AnimationValueType::Float},
        {RigControlType::ScaleFloat, AnimationValueType::Float},
        {RigControlType::Vec2, AnimationValueType::Vec2},
        {RigControlType::Position, AnimationValueType::Vec3},
        {RigControlType::Scale, AnimationValueType::Vec3},
        {RigControlType::Rotator, AnimationValueType::Vec3},
        {RigControlType::Transform, AnimationValueType::Vec3},
    };
    for (const Case& one : cases) {
        RigNodeScene scene;
        REQUIRE(scene.ready);
        (void)scene.AddControl("knob", one.type);
        scene.On(RigEvent::Forward);
        static RigControlValue found;
        scene.action = [](RigNodeScene& owner, RigExecutionContext& context, int32,
                          double&) noexcept {
            const RigHierarchy& rig = context.Hierarchy();
            found = rig.ControlValue(owner.Find(rig, RigElementKind::Control, "knob"));
        };
        const Slot value = one.type == RigControlType::Bool  ? Slot::FromBool(true)
                           : one.type == RigControlType::Int ? Slot::FromInt(5)
                                                             : Slot::FromFloat(1.5f, 2.5f, 3.5f);
        const AnimationValueRef first = scene.Param("Value", one.value, value);
        if (one.type == RigControlType::Transform) {
            const AnimationValueRef rotation =
                scene.Param("Turn", AnimationValueType::Vec3, Angles(10.0f, 20.0f, 30.0f));
            const AnimationValueRef scale =
                scene.Param("Scale", AnimationValueType::Vec3, Slot::FromFloat(2.0f, 3.0f, 4.0f));
            scene.ControlPin("Knob", one.type, {first, rotation, scale});
        } else {
            scene.ControlPin("Knob", one.type, {first});
        }

        REQUIRE((scene.StartRig() && scene.Frame()));
        CHECK(scene.Rest().IsEmpty());
        const Rotator<double> angles(2.5, 3.5, 1.5);
        switch (one.type) {
        case RigControlType::Bool:
            CHECK(found.AsBool());
            break;
        case RigControlType::Int:
            CHECK(found.AsInt() == 5);
            break;
        case RigControlType::Float:
        case RigControlType::ScaleFloat:
            CHECK(found.AsFloat() == 1.5);
            break;
        case RigControlType::Vec2:
            CHECK(found.AsVec2() == Vec2d(1.5, 2.5));
            break;
        case RigControlType::Position:
        case RigControlType::Scale:
            CHECK(found.AsVec3() == Vec3d(1.5, 2.5, 3.5));
            break;
        case RigControlType::Rotator:
            CHECK(rig_test::NearRotation(found.AsRotator().ToQuaternion(), angles.ToQuaternion()));
            break;
        case RigControlType::Transform:
            CHECK(found.AsVec3() == Vec3d(1.5, 2.5, 3.5) &&
                  found.AsVec3(6) == Vec3d(2.0, 3.0, 4.0));
            CHECK(rig_test::NearRotation(found.AsRotator(3).ToQuaternion(),
                                         Rotator<double>(20.0, 30.0, 10.0).ToQuaternion()));
            break;
        }
    }
}

// 쓸 수 없는 변수의 핀은 까닭을 알리고 쓰지 않는다. 다른 핀은 그대로 간다.
TEST(ControlRigNodePins_UnusableVariablesAreReported) {
    RigNodeScene scene;
    REQUIRE(scene.ready);
    RigTestTables& t = scene.tables;
    (void)t.Variable(scene.N("hidden"), t.Number(3.0), false);
    (void)t.Variable(scene.N("whole"), t.Constant(RigValueType::Int, 3), true);
    (void)t.Variable(scene.N("list"), t.NumberArray(1.0), true);
    const RigOperand good = t.Variable(scene.N("good"), t.Number(3.0), true);
    t.Event(RigEvent::Forward);
    (void)t.Call("Test.SeeFloat", good);
    scene.End();
    for (const StringView name : {"hidden", "whole", "missing", "list", "good"}) {
        scene.VariablePin(name, AnimationRigVariableType::Float, {scene.t.Constant(6.0f)});
    }

    REQUIRE((scene.StartRig() && scene.Frame()));
    CHECK(scene.seen.x == 6.0 && scene.Rest().IsEmpty());
    const struct {
        StringView name;
        StringView problem;
    } expected[] = {
        {"hidden", "the variable of the control rig is not public"},
        {"whole", "the variable of the control rig has another type"},
        {"missing", "the control rig has no such variable"},
        {"list", "the variable of the control rig has another type"},
    };
    const Span<const AnimationGraphWarning> warnings = scene.binding->Warnings();
    REQUIRE(warnings.Size() == 4);
    for (usize index = 0; index < 4; ++index) {
        CHECK(warnings[index].name == scene.N(expected[index].name) &&
              StringView(warnings[index].problem) == expected[index].problem);
    }
}

// 조립 rig의 모듈의 것은 전체 이름으로 고른다. 이벤트는 모든 모듈이 돈다.
TEST(ControlRigNodePins_ReachIntoModules) {
    RigNodeScene scene;
    REQUIRE(scene.ready);
    rig_test::ModularRig modular(scene.Memory(), scene.clips.names, scene.rigNodes);
    (void)modular.own.Variable(scene.N("pace"), modular.own.Number(5.0), true);
    const RigOperand speed =
        modular.limb.Variable(scene.N("speed"), modular.limb.Number(1.0), true);
    (void)modular.limb.Variable(scene.N("given"), modular.limb.Number(1.0), true);
    modular.limb.Event(RigEvent::Forward);
    (void)modular.limb.Call("Test.SeeFloat", speed);
    (void)modular.limb.Emit(RigOpcode::End);
    CHECK(
        modular.bindings.TryPushBack(ControlRigModuleData::Binding{1, RigHierarchy::NoModule, 0}));
    // 마지막에 도는 것은 arm_r이다.
    scene.AddRig(modular.Make(scene.hierarchy, {"arm_l", "arm_r"}));
    for (const StringView name : {"arm_r/speed", "arm_l/given", "speed"}) {
        scene.VariablePin(name, AnimationRigVariableType::Float, {scene.t.Constant(6.0f)});
    }

    scene.ControlPin("arm_l/dial", RigControlType::Float, {scene.t.Constant(2.0f)});
    REQUIRE((scene.StartRig() && scene.Frame()));
    CHECK(scene.seen.x == 6.0 && scene.Rest().IsEmpty());
    const Span<const AnimationGraphWarning> warnings = scene.binding->Warnings();
    REQUIRE(warnings.Size() == 2);
    CHECK(warnings[0].name == scene.N("arm_l/given") &&
          StringView(warnings[0].problem) ==
              "the variable of the control rig gets its value from another variable");
    CHECK(warnings[1].name == scene.N("speed") &&
          StringView(warnings[1].problem) == "the control rig has no such variable");
}

// 컨트롤은 만들기가 더할 수 있으므로 만든 뒤에 본다. 다시 만들어도 한 번만 알린다.
TEST(ControlRigNodePins_UnusableControlsAreReportedOnce) {
    rig_test::RigLogCapture log;
    log.Find(0, "the rig has no such control");
    log.Find(1, "the control has another type");
    RigNodeScene scene;
    REQUIRE(scene.ready);
    (void)scene.AddControl("knob", RigControlType::Float);
    scene.On(RigEvent::Construction, 1);
    scene.On(RigEvent::Forward, 2);
    scene.action = [](RigNodeScene& owner, RigExecutionContext& context, int32 step,
                      double&) noexcept {
        if (step == 1) {
            RigControlSettings settings;
            settings.type = RigControlType::Float;
            CHECK(context.Builder()->AddControl(owner.N("made"), NoElement, settings));
            return;
        }

        const RigHierarchy& rig = context.Hierarchy();
        const uint32 made = owner.Find(rig, RigElementKind::Control, "made");
        owner.seen.x = rig.ControlValue(made).AsFloat();
    };
    (void)scene.tables.Variable(scene.N("count"), scene.tables.Constant(RigValueType::Int, 1),
                                true);
    const AnimationValueRef count = scene.Param("Count", AnimationValueType::Int, Slot::FromInt(5));
    scene.VariablePin("count", AnimationRigVariableType::Int, {count}, true);
    const AnimationValueRef place = scene.t.Constant(4.0f);
    scene.ControlPin("made", RigControlType::Float, {place});
    scene.ControlPin("missing", RigControlType::Float, {place});
    scene.ControlPin("knob", RigControlType::ScaleFloat, {place});
    REQUIRE((scene.StartRig() && scene.Frame() && scene.Frame()));
    CHECK(scene.seen.x == 4.0 && scene.binding->Warnings().IsEmpty());
    CHECK(log.Count(0) == 1 && log.Count(1) == 1);
    scene.Set(count, Slot::FromInt(6));
    scene.seen.x = 0.0;
    REQUIRE((scene.Frame() && scene.Frame()));
    CHECK(scene.seen.x == 4.0 && log.Count(0) == 1 && log.Count(1) == 1);
}

// rebuildsRig인 핀이 바뀌면 만들기를 다시 한다. 만들기는 새 값을 읽는다.
TEST(ControlRigNodePins_ChangedPinsRebuildTheRig) {
    RigNodeScene scene;
    REQUIRE(scene.ready);
    RigTestTables& t = scene.tables;
    const RigOperand count = t.Variable(scene.N("count"), t.Constant(RigValueType::Int, 1), true);
    (void)t.Variable(scene.N("speed"), t.Number(0.0), true);
    t.Event(RigEvent::Construction);
    (void)t.Call("Test.SeeInt", count);
    (void)t.Call("Test.Action", t.Constant(RigValueType::Int, 0));
    scene.End();
    scene.On(RigEvent::Forward, 1);
    scene.action = [](RigNodeScene& owner, RigExecutionContext&, int32 step, double&) noexcept {
        owner.calls += step == 0 ? 1 : 0;
    };
    const AnimationValueRef fingers =
        scene.Param("Count", AnimationValueType::Int, Slot::FromInt(5));
    const AnimationValueRef speed = scene.Float("Speed", 1.0f);
    scene.VariablePin("count", AnimationRigVariableType::Int, {fingers}, true);
    scene.VariablePin("speed", AnimationRigVariableType::Float, {speed});
    REQUIRE((scene.StartRig() && scene.Frame()));
    CHECK(scene.calls == 1 && scene.seen.x == 5.0);
    scene.Set(speed, 2.0f);
    REQUIRE((scene.Frame() && scene.Frame()));
    CHECK(scene.calls == 1);
    scene.Set(fingers, Slot::FromInt(4));
    REQUIRE((scene.Frame() && scene.Frame()));
    CHECK(scene.calls == 2 && scene.seen.x == 4.0);
}

// 넣지 않은 값은 만들기를 요청하지 않는다: rig에 없는 변수의 핀과 유한하지 않은 핀이다.
TEST(ControlRigNodePins_UnusedPinsDoNotRebuildTheRig) {
    RigNodeScene scene;
    REQUIRE(scene.ready);
    (void)scene.tables.Variable(scene.N("size"), scene.tables.Number(1.0), true);
    scene.On(RigEvent::Construction);
    scene.On(RigEvent::Forward, 1);
    scene.action = [](RigNodeScene& owner, RigExecutionContext&, int32 step, double&) noexcept {
        owner.calls += step == 0 ? 1 : 0;
    };
    const AnimationValueRef missing = scene.Float("Missing", 1.0f);
    const AnimationValueRef size = scene.Float("Size", 2.0f);
    scene.VariablePin("missing", AnimationRigVariableType::Float, {missing}, true);
    scene.VariablePin("size", AnimationRigVariableType::Float, {size}, true);
    REQUIRE((scene.StartRig() && scene.Frame() && scene.Frame()));
    CHECK(scene.calls == 1);
    scene.Set(missing, 3.0f);
    REQUIRE((scene.Frame() && scene.Frame()));
    CHECK(scene.calls == 1);
    scene.Set(size, platform::PlatformMath::Infinity<float>());
    REQUIRE((scene.Frame() && scene.Frame()));
    CHECK(scene.calls == 1);
    // 마지막으로 넣은 값으로 돌아오면 바뀐 것이 없다.
    scene.Set(size, 2.0f);
    REQUIRE((scene.Frame() && scene.Frame()));
    CHECK(scene.calls == 1);
    scene.Set(size, 4.0f);
    REQUIRE((scene.Frame() && scene.Frame()));
    CHECK(scene.calls == 2);
}

} // namespace control_rig_node_pin_tests
