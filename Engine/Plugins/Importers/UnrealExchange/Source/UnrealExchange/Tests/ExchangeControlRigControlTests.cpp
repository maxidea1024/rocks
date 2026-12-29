#include "ExchangeControlRigTestSupport.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigAngles.h>
#include <Core/Math/Color.h>
#include <stdio.h>

// 교환 Control Rig의 컨트롤을 옮기는 시험이다(Docs/Design/UnrealExchange 27.4절): 종류마다 값과
// 제한, 회전 차례, 모양, 편집기 설정.
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_control_rig_control_tests_file {

namespace {

using Row = ExchangeControlRigRow;

// 컨트롤 하나의 문서다. 값의 자리에 JSON을 넣는다.
struct ControlText {
    StringView type;
    StringView value;
    StringView minimum;
    StringView maximum;
    // LimitEnabled의 원소들이다.
    StringView limits = "";
    // settings에 더할 칸이다. 앞에 쉼표가 있다.
    StringView more = "";
    StringView transform = "null";
};

bool Write(const ControlText& text, StringBuilderBase& out) noexcept {
    return out
        .TryAppendFormat(
            R"([{{"type": "Control", "name": "ctrl", "parents": [], "offset": {{}}, )"
            R"("shape": {{}}, "transform": {}, "value": {}, "minimum": {}, "maximum": {}, )"
            R"("settings": {{"ControlType": "{}", "LimitEnabled": [{}]{}}}}}])",
            text.transform, text.value, text.minimum, text.maximum, text.type, text.limits,
            text.more)
        .IsOk();
}

constexpr StringView Both = R"({"bMinimum": true, "bMaximum": true})";
constexpr StringView Turned = R"({"Pitch": 10, "Yaw": 20, "Roll": 30})";

} // namespace

TEST(UnrealExchangeControlRig_ConvertsControlTypes) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    constexpr StringView Low = R"({"X": -1, "Y": -2, "Z": -3})";
    constexpr StringView High = R"({"X": 1, "Y": 2, "Z": 3})";
    constexpr StringView Place = R"({"Translation": {"X": 1, "Y": 2, "Z": 3},
      "Rotation": {"X": 0, "Y": 0, "Z": 0, "W": 1}, "Scale3D": {"X": 4, "Y": 5, "Z": 6}})";
    constexpr StringView Euler = R"({"Location": {"X": 1, "Y": 2, "Z": 3},
      "Rotation": {"Pitch": 10, "Yaw": 400, "Roll": 30}, "Scale": {"X": 4, "Y": 5, "Z": 6}})";
    const struct {
        ControlText text;
        RigControlType type;
        usize count;
        double first;
        double last;
        // 제한 없이도 제한이 생기는 종류다.
        bool hasFixedScale;
    } cases[] = {
        {{"Bool", "true", "false", "true"}, RigControlType::Bool, 1, 1.0, 1.0, false},
        {{"Float", "0.5", "-1", "1"}, RigControlType::Float, 1, 0.5, 0.5, false},
        {{"Integer", "3", "0", "5"}, RigControlType::Int, 1, 3.0, 3.0, false},
        {{"ScaleFloat", "2", "0", "5"}, RigControlType::ScaleFloat, 1, 2.0, 2.0, false},
        {{"Vector2D", R"({"X": 7, "Y": 8})", Low, High}, RigControlType::Vec2, 2, 7.0, 8.0, false},
        {{"Position", High, Low, High}, RigControlType::Position, 3, 1.0, 3.0, false},
        {{"Scale", High, Low, High}, RigControlType::Scale, 3, 1.0, 3.0, false},
        {{"Rotator", Turned, Turned, Turned}, RigControlType::Rotator, 3, 10.0, 30.0, false},
        {{"Transform", Place, Place, Place}, RigControlType::Transform, 9, 1.0, 6.0, false},
        {{"TransformNoScale", Place, Place, Place}, RigControlType::Transform, 9, 1.0, 1.0, true},
        {{"EulerTransform", Euler, Euler, Euler}, RigControlType::Transform, 9, 1.0, 6.0, false},
    };
    for (const auto& item : cases) {
        StringBuilder<> elements(scene.allocator);
        REQUIRE(Write(item.text, elements));
        ControlRigAttempt attempt(scene, {.elements = elements.View()});
        REQUIRE(attempt.Clean() && attempt.rig.Controls().Size() == 1);
        const ControlRigControl& control = attempt.rig.Controls()[0];
        CHECK(control.name == scene.Text("ctrl") && control.type == item.type &&
              control.role == RigControlRole::Animated && control.isShapeVisible &&
              control.shapeColor == Color::Red());
        REQUIRE(control.value.Size() == item.count &&
                item.count == RigControlNumberCount(item.type));
        CHECK(control.value[0] == item.first && control.value[item.count - 1] == item.last);
        REQUIRE(control.limits.Size() == (item.hasFixedScale ? 9u : 0u));
        for (usize index = 0; index < control.limits.Size(); ++index) {
            const ControlRigLimit& limit = control.limits[index];
            CHECK(index < 6 ? !limit.hasMinimum && !limit.hasMaximum
                            : limit.hasMinimum && limit.hasMaximum && limit.minimum == 1.0 &&
                                  limit.maximum == 1.0);
        }
    }

    // UE의 오일러 각은 한 바퀴를 넘은 값도 그대로 남는다.
    StringBuilder<> elements(scene.allocator);
    REQUIRE(Write({"EulerTransform", Euler, Euler, Euler}, elements));
    ControlRigAttempt attempt(scene, {.elements = elements.View()});
    REQUIRE(attempt.Clean());
    CHECK(HasNumbers(attempt.rig.Controls()[0].value.View(), 1, 2, 3, 10, 400, 30, 4, 5, 6));
}

TEST(UnrealExchangeControlRig_ConvertsControlSettings) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    ControlRigAttempt attempt(scene, {.elements = R"([
      {"type": "Control", "name": "ctrl", "parents": [], "value": true,
        "minimum": false, "maximum": true,
        "offset": {"Translation": {"X": 0, "Y": 0, "Z": 5}},
        "shape": {"Translation": {"X": 1, "Y": 0, "Z": 0}, "Scale3D": {"X": 2, "Y": 2, "Z": 2}},
        "settings": {"AnimationType": "ProxyControl", "ControlType": "Bool",
          "DisplayName": "Hand IK", "PrimaryAxis": "Z", "bShapeVisible": false,
          "ShapeName": "Circle_Thick", "ShapeColor": {"R": 0, "G": 1, "B": 0, "A": 1},
          "LimitEnabled": [{"bMinimum": true, "bMaximum": true}],
          "bIsTransientControl": false, "ControlEnum": null, "bDrawLimits": false,
          "DrivenControls": [{"Type": "Control", "Name": "other"}]}},
      {"type": "Control", "name": "same", "value": false, "minimum": false, "maximum": true,
        "settings": {"ControlType": "Bool", "DisplayName": "SAME"}},
      {"type": "Control", "name": "kept", "value": false, "minimum": false, "maximum": true,
        "metadata": [{"name": "DisplayName", "type": "Float", "value": 1}],
        "settings": {"ControlType": "Bool", "DisplayName": "Other"}}])"});
    REQUIRE(attempt.Clean() && attempt.rig.Controls().Size() == 3);
    const ControlRigControl& control = attempt.rig.Controls()[0];
    CHECK(control.role == RigControlRole::Proxy && control.primaryAxis == RigControlAxis::Z &&
          !control.isShapeVisible && control.shapeName == scene.Text("Circle_Thick") &&
          control.shapeColor == Color::Green() && control.limits.IsEmpty());
    CHECK(control.shapeTransform.translation == Vec3d(1.0, 0.0, 0.0) &&
          control.shapeTransform.scale == Vec3d(2.0, 2.0, 2.0));
    const ControlRigElement& element = attempt.rig.Elements()[0];
    CHECK(element.transform.translation == Vec3d(0.0, 0.0, 5.0));
    REQUIRE(element.metadata.Size() == 1);
    CHECK(element.metadata[0].name == scene.Text("DisplayName") &&
          element.metadata[0].type == RigValueType::Name &&
          element.metadata[0].value.names[0] == scene.Text("Hand IK"));
    // 이름과 같은 표시 이름은 적지 않고, 사용자의 메타데이터는 덮지 않는다.
    CHECK(attempt.rig.Elements()[1].metadata.IsEmpty() &&
          attempt.rig.Elements()[2].metadata.Size() == 1 &&
          attempt.rig.Elements()[2].metadata[0].type == RigValueType::Float);
}

TEST(UnrealExchangeControlRig_ConvertsLimits) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    // UE는 거꾸로 적은 제한을 바꿔서 쓴다. 뒤에 남는 것은 버린다.
    StringBuilder<> elements(scene.allocator);
    REQUIRE(Write({.type = "Vector2D",
                   .value = R"({"X": 0, "Y": 0})",
                   .minimum = R"({"X": 5, "Y": -2})",
                   .maximum = R"({"X": -5, "Y": 2})",
                   .limits = R"({"bMinimum": true, "bMaximum": true}, {"bMinimum": true}, {})"},
                  elements));
    ControlRigAttempt attempt(scene, {.elements = elements.View()});
    REQUIRE(attempt.Clean());
    const Array<ControlRigLimit>& limits = attempt.rig.Controls()[0].limits;
    REQUIRE(limits.Size() == 2);
    CHECK(limits[0].minimum == -5.0 && limits[0].maximum == 5.0 && limits[0].hasMinimum &&
          limits[0].hasMaximum);
    CHECK(limits[1].minimum == -2.0 && limits[1].hasMinimum && !limits[1].hasMaximum);

    // 쓰지 않는 제한의 수는 보지 않는다.
    elements.Clear();
    REQUIRE(Write({.type = "Float", .value = "0", .minimum = "null", .maximum = "1"}, elements));
    ControlRigAttempt unused(scene, {.elements = elements.View()});
    CHECK(unused.Clean() && unused.rig.Controls()[0].limits.IsEmpty());
    elements.Clear();
    REQUIRE(
        Write({.type = "Float", .value = "0", .minimum = "null", .maximum = "1", .limits = Both},
              elements));
    ControlRigAttempt broken(scene, {.elements = elements.View()});
    REQUIRE(broken.Warned("ctrl", Row::Controls) && broken.rig.Controls()[0].limits.Size() == 1);
    CHECK(!broken.rig.Controls()[0].limits[0].hasMinimum &&
          broken.rig.Controls()[0].limits[0].hasMaximum &&
          broken.rig.Controls()[0].limits[0].maximum == 1.0);
}

// UE는 종류마다 제한을 다른 차례로 센다. 하나씩 켜서 Rocks의 어느 수에 걸리는지 본다.
TEST(UnrealExchangeControlRig_MapsLimitsToNumbers) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    constexpr StringView Vector = R"({"X": 1, "Y": 2, "Z": 3})";
    constexpr StringView Place = R"({"Translation": {"X": 1, "Y": 2, "Z": 3},
      "Rotation": {"X": 0, "Y": 0, "Z": 0, "W": 1}, "Scale3D": {"X": 4, "Y": 5, "Z": 6}})";
    constexpr StringView Euler = R"({"Location": {"X": 1, "Y": 2, "Z": 3},
      "Rotation": {"Pitch": 10, "Yaw": 20, "Roll": 30}, "Scale": {"X": 4, "Y": 5, "Z": 6}})";
    const struct {
        StringView type;
        StringView value;
        // UE가 세는 수다.
        uint32 count;
    } cases[] = {
        {"Float", "1", 1},
        {"Vector2D", Vector, 2},
        {"Position", Vector, 3},
        {"Scale", Vector, 3},
        {"Rotator", Turned, 3},
        {"Transform", Place, 9},
        {"EulerTransform", Euler, 9},
        {"TransformNoScale", Place, 6},
    };
    for (const auto& item : cases) {
        for (uint32 on = 0; on < item.count; ++on) {
            // 마지막 것을 빼면 목록이 짧고, 그러면 UE는 하나도 쓰지 않는다.
            for (const bool isShort : {false, true}) {
                StringBuilder<> limits(scene.allocator);
                StringBuilder<> elements(scene.allocator);
                for (uint32 index = 0; index < item.count - (isShort ? 1 : 0); ++index) {
                    REQUIRE(limits.TryAppendFormat("{}{}", index == 0 ? "" : ", ",
                                                   index == on ? R"({"bMinimum": true})" : "{}"));
                }

                REQUIRE(Write({.type = item.type,
                               .value = item.value,
                               .minimum = item.value,
                               .maximum = item.value,
                               .limits = limits.View()},
                              elements));
                ControlRigAttempt attempt(scene, {.elements = elements.View()});
                REQUIRE(attempt.Clean());
                const ControlRigControl& control = attempt.rig.Controls()[0];
                const bool hasFixedScale = item.type == "TransformNoScale";
                REQUIRE(control.limits.Size() ==
                        (isShort && !hasFixedScale ? 0u : control.value.Size()));
                // UE의 Rotator는 Roll, Pitch, Yaw의 차례고 Rocks는 Pitch, Yaw, Roll이다.
                const uint32 expected = item.type == "Rotator" ? (on + 2) % 3 : on;
                for (uint32 index = 0; index < control.limits.Size(); ++index) {
                    const bool isFixed = hasFixedScale && index >= 6;
                    CHECK(control.limits[index].hasMinimum ==
                          (isFixed || (!isShort && index == expected)));
                    CHECK(control.limits[index].hasMaximum == isFixed);
                }

                if (!isShort) {
                    CHECK(math::Abs(control.limits[expected].minimum - control.value[expected]) <
                          1.0e-9);
                }
            }
        }
    }
}

// UE가 적은 각도는 이미 그 차례의 각도다. 변환으로 오는 회전만 그 차례의 각도로 바꾼다.
TEST(UnrealExchangeControlRig_ConvertsRotationOrders) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    constexpr StringView Names[] = {"XYZ", "XZY", "YXZ", "YZX", "ZXY", "ZYX"};
    const Rotator<double> written(10.0, 20.0, 30.0);
    const Quatd turn = written.ToQuaternion();
    StringBuilder<> place(scene.allocator);
    REQUIRE(place.TryAppendFormat(R"({{"Rotation": {{"X": {}, "Y": {}, "Z": {}, "W": {}}}}})",
                                  turn.x, turn.y, turn.z, turn.w));
    for (uint32 order = 0; order < 6; ++order) {
        for (const bool isUsed : {false, true}) {
            StringBuilder<128> more(scene.allocator);
            StringBuilder<> elements(scene.allocator);
            const RigRotationOrder expected =
                isUsed ? static_cast<RigRotationOrder>(order) : RigRotationOrder::XYZ;
            REQUIRE(more.TryAppendFormat(R"(, "PreferredRotationOrder": "{}", )"
                                         R"("bUsePreferredRotationOrder": {})",
                                         Names[order], isUsed ? "true" : "false") &&
                    Write({.type = "Rotator",
                           .value = Turned,
                           .minimum = Turned,
                           .maximum = Turned,
                           .more = more.View()},
                          elements));
            ControlRigAttempt attempt(scene, {.elements = elements.View()});
            REQUIRE(attempt.Clean());
            const ControlRigControl& control = attempt.rig.Controls()[0];
            CHECK(control.rotationOrder == expected &&
                  HasNumbers(control.value.View(), 10, 20, 30));

            // 각도와 자세가 다르면 자세가 맞다. 변환으로만 오는 종류도 같은 회전이 된다.
            for (const bool isTransform : {false, true}) {
                elements.Clear();
                REQUIRE(Write(
                    {.type = isTransform ? StringView("Transform") : StringView("Rotator"),
                     .value = isTransform ? place.View()
                                          : StringView(R"({"Pitch": 0, "Yaw": 0, "Roll": 0})"),
                     .minimum = isTransform ? place.View() : Turned,
                     .maximum = isTransform ? place.View() : Turned,
                     .more = more.View(),
                     .transform = place.View()},
                    elements));
                ControlRigAttempt posed(scene, {.elements = elements.View()});
                REQUIRE(posed.Clean());
                const Array<double>& value = posed.rig.Controls()[0].value;
                const usize first = isTransform ? 3 : 0;
                CHECK(rig_test::NearRotation(
                    RigRotationFromAngles(
                        Rotator<double>(value[first], value[first + 1], value[first + 2]),
                        expected),
                    turn));
            }
        }
    }

    // 자세와 같은 회전을 내는 각도는 한 바퀴를 넘어도 그대로다.
    StringBuilder<> wound(scene.allocator);
    REQUIRE(Write({.type = "Rotator",
                   .value = R"({"Pitch": 10, "Yaw": 380, "Roll": 30})",
                   .minimum = Turned,
                   .maximum = Turned,
                   .transform = place.View()},
                  wound));
    ControlRigAttempt over(scene, {.elements = wound.View()});
    REQUIRE(over.Clean());
    CHECK(HasNumbers(over.rig.Controls()[0].value.View(), 10, 380, 30));

    // 제한은 UE에서 언제나 FRotator의 성분에 걸린다.
    StringBuilder<> elements(scene.allocator);
    REQUIRE(
        Write({.type = "Rotator",
               .value = Turned,
               .minimum = Turned,
               .maximum = Turned,
               .limits = R"({"bMinimum": true}, {}, {})",
               .more = R"(, "PreferredRotationOrder": "ZYX", "bUsePreferredRotationOrder": true)"},
              elements));
    ControlRigAttempt attempt(scene, {.elements = elements.View()});
    CHECK(attempt.Warned("ctrl", Row::Controls) && attempt.rig.Controls()[0].limits.Size() == 3);
}

TEST(UnrealExchangeControlRig_ChecksControls) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    StringBuilder<> elements(scene.allocator);
    REQUIRE(Write({.type = "Float", .value = "0", .minimum = "0", .maximum = "1", .limits = Both},
                  elements));
    const JsonEdit broken[] = {
        {"data.elements.0.settings", ""},
        {"data.elements.0.settings.ControlType", R"("Matrix")"},
        {"data.elements.0.settings.LimitEnabled", "{}"},
        {"data.elements.0.settings.LimitEnabled.0", "1"},
        {"data.elements.0.settings.LimitEnabled.0.bMinimum", "1"},
        {"data.elements.0.settings.ShapeColor", R"({"R": "red"})"},
        {"data.elements.0.settings.bShapeVisible", "1"},
    };
    for (const JsonEdit& edit : broken) {
        ControlRigAttempt attempt(scene, {.elements = elements.View()},
                                  Span<const JsonEdit>(&edit, 1));
        CHECK(attempt.Rejected(Row::Controls));
        if (!attempt.Rejected(Row::Controls)) {
            printf("    %.*s\n", static_cast<int>(edit.path.ByteCount()), edit.path.Data());
        }
    }

    const JsonEdit unknown{"data.elements.0.settings.NewKey", "1"};
    ControlRigAttempt added(scene, {.elements = elements.View()},
                            Span<const JsonEdit>(&unknown, 1));
    CHECK(added.Built() && added.rig.Warnings().Size() == 1 &&
          added.rig.Warnings()[0].detail == static_cast<uint64>(Row::Controls));
    const JsonEdit value{"data.elements.0.value", R"("much")"};
    ControlRigAttempt lost(scene, {.elements = elements.View()}, Span<const JsonEdit>(&value, 1));
    CHECK(lost.Warned("ctrl", Row::Controls) &&
          HasNumbers(lost.rig.Controls()[0].value.View(), 0.0));
}

} // namespace exchange_control_rig_control_tests_file
