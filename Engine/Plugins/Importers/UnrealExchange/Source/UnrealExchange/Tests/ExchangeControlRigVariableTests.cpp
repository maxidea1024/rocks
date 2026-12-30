#include "ExchangeControlRigTestSupport.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigArray.h>
#include <TestSupport/NFailAllocator.h>
#include <stdio.h>

// 교환 Control Rig의 변수와 값을 옮기는 시험이다(Docs/Design/UnrealExchange 28.4절): 타입마다
// 하나씩, 칸으로 펼친 구조, 열거형, 배열, Rocks에 없는 타입, 옮기지 못한 값.
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_control_rig_variable_tests_file {

namespace {

using Row = ExchangeControlRigRow;

// 구조 Aim{Weight, Mode, Target}, 구조 Chain{Aims[], Goal}, 열거형 Mode다.
constexpr StringView Types = R"([
  {"path": "/Script/T.Aim", "kind": "Struct", "fields": [
    {"name": "Weight", "type": "float", "typeObject": "", "isArray": false},
    {"name": "Mode", "type": "EMode", "typeObject": "/Script/T.EMode", "isArray": false},
    {"name": "Target", "type": "FVector", "typeObject": "/Script/CoreUObject.Vector",
      "isArray": false}]},
  {"path": "/Script/T.Chain", "kind": "Struct", "fields": [
    {"name": "Aims", "type": "FAim", "typeObject": "/Script/T.Aim", "isArray": true},
    {"name": "Goal", "type": "FName", "typeObject": "", "isArray": false}]},
  {"path": "/Script/T.EMode", "kind": "Enum", "values": [
    {"name": "Off", "value": 0}, {"name": "On", "value": 4}]},
  {"path": "/Script/T.Loop", "kind": "Struct", "fields": [
    {"name": "Next", "type": "FLoop", "typeObject": "/Script/T.Loop", "isArray": false}]},
  {"path": "/Script/T.Empty", "kind": "Struct", "fields": []}])";

// 변수 V 하나의 목록이다.
bool WriteVariable(StringView type, StringView object, bool isArray, StringView value,
                   StringBuilderBase& out) noexcept {
    return out
        .TryAppendFormat(R"([{{"name": "V", "type": "{}", "typeObject": "{}", "isArray": {}, )"
                         R"("isPublic": false, "value": {}}}])",
                         type, object, isArray ? "true" : "false", value)
        .IsOk();
}

bool IsReadable(ControlRigImportScene& scene, const ControlRigVariable& variable) noexcept {
    RigArray read(RigValueType::Float, scene.allocator);
    return ReadControlRigValue(variable.defaultValue, variable.type, variable.isArray, read).IsOk();
}

} // namespace

TEST(UnrealExchangeControlRig_ConvertsVariableTypes) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    constexpr StringView Vector = R"({"X": 1, "Y": 2, "Z": 3})";
    const struct {
        StringView type;
        StringView object;
        StringView value;
        RigValueType read;
        usize numbers;
        usize names;
        bool isArray = false;
    } cases[] = {
        {"bool", "", "true", RigValueType::Bool, 1, 0},
        {"int32", "", "-7", RigValueType::Int, 1, 0},
        {"uint8", "", "7", RigValueType::Int, 1, 0},
        {"EMode", "/Script/T.EMode", R"("On")", RigValueType::Int, 1, 0},
        {"float", "", "0.5", RigValueType::Float, 1, 0},
        {"double", "", "0.5", RigValueType::Float, 1, 0},
        {"FName", "", R"("word")", RigValueType::Name, 0, 1},
        {"FString", "", R"("a few words")", RigValueType::Name, 0, 1},
        {"FText", "", R"("")", RigValueType::Name, 0, 1},
        {"FVector2D", "/Script/CoreUObject.Vector2D", R"({"X": 1, "Y": 2})", RigValueType::Vec2, 2,
         0},
        {"FVector", "/Script/CoreUObject.Vector", Vector, RigValueType::Vec3, 3, 0},
        {"FRotator", "/Script/CoreUObject.Rotator", R"({"Pitch": 1, "Yaw": 2, "Roll": 3})",
         RigValueType::Rotator, 3, 0},
        {"FQuat", "/Script/CoreUObject.Quat", R"({"X": 0, "Y": 0, "Z": 0, "W": 1})",
         RigValueType::Quaternion, 4, 0},
        {"FTransform", "/Script/CoreUObject.Transform",
         R"({"Translation": {"X": 1, "Y": 2, "Z": 3}, "Rotation": {"X": 0, "Y": 0, "Z": 0, "W": 1},
             "Scale3D": {"X": 1, "Y": 1, "Z": 1}})",
         RigValueType::Transform, 10, 0},
        {"FEulerTransform", "/Script/AnimationCore.EulerTransform",
         R"({"Location": {"X": 1, "Y": 2, "Z": 3}, "Rotation": {"Pitch": 0, "Yaw": 90, "Roll": 0},
             "Scale": {"X": 1, "Y": 1, "Z": 1}})",
         RigValueType::Transform, 10, 0},
        {"FLinearColor", "/Script/CoreUObject.LinearColor", R"({"R": 1, "G": 0, "B": 0, "A": 1})",
         RigValueType::Color, 4, 0},
        {"FRigElementKey", "/Script/ControlRig.RigElementKey",
         R"({"Type": "Bone", "Name": "root"})", RigValueType::Element, 1, 1},
        {"FRigElementKeyCollection", "/Script/ControlRig.RigElementKeyCollection",
         R"({"Keys": [{"Type": "Bone", "Name": "a"}, {"Type": "Curve", "Name": "b"}]})",
         RigValueType::Element, 2, 2, true},
        {"FRigPose", "/Script/ControlRig.RigPose", "{}", RigValueType::PoseItem, 0, 0, true},
        {"FControlRigSpline", "/Script/ControlRigSpline.ControlRigSpline", "{}",
         RigValueType::Transform, 0, 0, true},
    };
    for (const auto& item : cases) {
        StringBuilder<> variables(scene.allocator);
        REQUIRE(WriteVariable(item.type, item.object, false, item.value, variables));
        ControlRigAttempt attempt(scene, {.variables = variables.View(), .types = Types});
        const bool isRead =
            attempt.Clean() && attempt.rig.Variables().Size() == 1 &&
            attempt.rig.Variables()[0].type == item.read &&
            attempt.rig.Variables()[0].isArray == item.isArray &&
            attempt.rig.Variables()[0].defaultValue.numbers.Size() == item.numbers &&
            attempt.rig.Variables()[0].defaultValue.names.Size() == item.names &&
            IsReadable(scene, attempt.rig.Variables()[0]);
        CHECK(isRead);
        if (!isRead) {
            printf("    %.*s: error %d\n", static_cast<int>(item.type.ByteCount()),
                   item.type.Data(), static_cast<int>(attempt.error));
        }

        // 같은 타입의 배열이다. 하나가 이미 배열인 타입은 배열로 둘 수 없다.
        StringBuilder<> list(scene.allocator);
        StringBuilder<> values(scene.allocator);
        REQUIRE(values.TryAppendFormat("[{}, {}]", item.value, item.value) &&
                WriteVariable(item.type, item.object, true, values.View(), list));
        ControlRigAttempt many(scene, {.variables = list.View(), .types = Types});
        if (item.isArray) {
            CHECK(many.Warned("V", Row::Variables) && many.rig.Variables().IsEmpty());
        } else {
            REQUIRE(many.Clean() && many.rig.Variables().Size() == 1);
            const ControlRigVariable& read = many.rig.Variables()[0];
            CHECK(read.isArray && read.defaultValue.numbers.Size() == 2 * item.numbers &&
                  read.defaultValue.names.Size() == 2 * item.names && IsReadable(scene, read));
        }
    }
}

TEST(UnrealExchangeControlRig_ConvertsVariableValues) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    ControlRigAttempt attempt(scene, {.variables = R"([
      {"name": "Speed", "type": "double", "typeObject": "", "isArray": false, "isPublic": true,
        "tooltip": "How fast", "value": 2.5},
      {"name": "speed", "type": "bool", "typeObject": "", "isArray": false, "isPublic": false,
        "value": true},
      {"name": "Unset", "type": "FVector", "typeObject": "/Script/CoreUObject.Vector",
        "isArray": false, "isPublic": false},
      {"name": "Mode", "type": "EMode", "typeObject": "/Script/T.EMode", "isArray": true,
        "isPublic": false, "value": ["On", 9, "Off"]},
      {"name": "Turn", "type": "FEulerTransform",
        "typeObject": "/Script/AnimationCore.EulerTransform", "isArray": false, "isPublic": false,
        "value": {"Location": {"X": 1, "Y": 2, "Z": 3},
          "Rotation": {"Pitch": 0, "Yaw": 180, "Roll": 0}, "Scale": {"X": 4, "Y": 5, "Z": 6}}}])",
                                      .types = Types});
    REQUIRE(attempt.Clean() && attempt.rig.Variables().Size() == 5);
    const ControlRigVariable& speed = attempt.rig.Variables()[0];
    CHECK(speed.name == scene.Text("Speed") && speed.isPublic &&
          speed.tooltip.SourcePattern() == "How fast" &&
          HasNumbers(speed.defaultValue.numbers.View(), 2.5));
    // UE의 이름은 대소문자를 가리지 않지만, 목록에 둘이 있으면 둘 다 남긴다.
    CHECK(attempt.rig.Variables()[1].name == scene.Text("speed_1") &&
          !attempt.rig.Variables()[1].isPublic);
    // 값을 읽지 못한 변수는 타입의 기본값이다.
    CHECK(attempt.rig.Variables()[2].defaultValue.numbers.IsEmpty());
    // 열거자가 아닌 수도 그대로 온다.
    CHECK(HasNumbers(attempt.rig.Variables()[3].defaultValue.numbers.View(), 4, 9, 0));
    CHECK(HasNumbers(attempt.rig.Variables()[4].defaultValue.numbers.View(), 0, 0, 1, 0, 1, 2, 3, 4,
                     5, 6));
}

// 바꿀 것이 없는 이름이 먼저 자리를 차지한다. 덤프가 이름 앞에 '@'를 붙인 칸도 읽는다.
TEST(UnrealExchangeControlRig_NamesVariables) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    ControlRigAttempt names(scene, {.variables = R"([
      {"name": "a/b", "type": "bool", "typeObject": "", "isArray": false, "value": true},
      {"name": "a_b", "type": "int32", "typeObject": "", "isArray": false, "value": 1},
      {"name": "c/d", "type": "bool", "typeObject": "", "isArray": false, "value": true}])"});
    REQUIRE(names.Clean() && names.rig.Variables().Size() == 3);
    CHECK(names.rig.Variables()[0].name == scene.Text("a_b_1") &&
          names.rig.Variables()[1].name == scene.Text("a_b") &&
          names.rig.Variables()[2].name == scene.Text("c_d"));

    ControlRigAttempt reserved(scene, {.variables = R"([{"name": "V", "type": "FLink",
      "typeObject": "/Script/T.Link", "isArray": false,
      "value": {"@blob": 1, "@objectPath": 2, "@subobject": 3}}])",
                                       .types = R"([{"path": "/Script/T.Link", "kind": "Struct",
      "fields": [{"name": "blob", "type": "int32", "typeObject": "", "isArray": false},
        {"name": "objectPath", "type": "int32", "typeObject": "", "isArray": false},
        {"name": "subobject", "type": "int32", "typeObject": "", "isArray": false}]}])"});
    REQUIRE(reserved.Clean() && reserved.rig.Variables().Size() == 3);
    for (uint32 index = 0; index < 3; ++index) {
        CHECK(HasNumbers(reserved.rig.Variables()[index].defaultValue.numbers.View(), index + 1));
    }
}

// 구조는 칸마다 변수 하나가 된다. 구조의 배열은 칸마다 배열이다.
TEST(UnrealExchangeControlRig_FlattensStructures) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    StringBuilder<> variables(scene.allocator);
    REQUIRE(WriteVariable("FAim", "/Script/T.Aim", false,
                          R"({"Weight": 0.5, "Mode": "On", "Target": {"X": 1, "Y": 2, "Z": 3}})",
                          variables));
    ControlRigAttempt one(scene, {.variables = variables.View(), .types = Types});
    REQUIRE(one.Clean() && one.rig.Variables().Size() == 3);
    const ControlRigVariable* weight = one.Variable(scene.Text("V.Weight"));
    const ControlRigVariable* mode = one.Variable(scene.Text("V.Mode"));
    const ControlRigVariable* target = one.Variable(scene.Text("V.Target"));
    REQUIRE(weight != nullptr && mode != nullptr && target != nullptr);
    CHECK(weight->type == RigValueType::Float &&
          HasNumbers(weight->defaultValue.numbers.View(), 0.5));
    CHECK(mode->type == RigValueType::Int && HasNumbers(mode->defaultValue.numbers.View(), 4));
    CHECK(target->type == RigValueType::Vec3 &&
          HasNumbers(target->defaultValue.numbers.View(), 1, 2, 3));

    variables.Clear();
    REQUIRE(WriteVariable("FAim", "/Script/T.Aim", true,
                          R"([{"Weight": 1, "Mode": "Off", "Target": {"X": 1, "Y": 2, "Z": 3}},
            {"Weight": 2, "Mode": "On", "Target": {"X": 4, "Y": 5, "Z": 6}}])",
                          variables));
    ControlRigAttempt many(scene, {.variables = variables.View(), .types = Types});
    REQUIRE(many.Clean() && many.rig.Variables().Size() == 3);
    target = many.Variable(scene.Text("V.Target"));
    REQUIRE(target != nullptr);
    CHECK(target->isArray && HasNumbers(target->defaultValue.numbers.View(), 1, 2, 3, 4, 5, 6));

    // 배열이 구조 안에 있다.
    variables.Clear();
    REQUIRE(
        WriteVariable("FChain", "/Script/T.Chain", false,
                      R"({"Aims": [{"Weight": 3, "Mode": "On", "Target": {"X": 7, "Y": 8, "Z": 9}},
              {"Weight": 4, "Mode": "Off", "Target": {"X": 0, "Y": 0, "Z": 0}}], "Goal": "hand"})",
                      variables));
    ControlRigAttempt chain(scene, {.variables = variables.View(), .types = Types});
    REQUIRE(chain.Clean() && chain.rig.Variables().Size() == 4);
    weight = chain.Variable(scene.Text("V.Aims.Weight"));
    const ControlRigVariable* goal = chain.Variable(scene.Text("V.Goal"));
    REQUIRE(weight != nullptr && goal != nullptr);
    CHECK(weight->isArray && HasNumbers(weight->defaultValue.numbers.View(), 3, 4));
    CHECK(!goal->isArray && goal->defaultValue.names[0] == scene.Text("hand"));
}

TEST(UnrealExchangeControlRig_DropsUnknownVariableTypes) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    const struct {
        StringView type;
        StringView object;
        bool isArray;
    } cases[] = {
        {"TObjectPtr<UCurveFloat>", "/Script/Engine.CurveFloat", false},
        {"TArray<float>", "", true},
        {"int64", "", false},
        {"FNowhere", "/Script/T.Nowhere", false},
        // 배열이 든 구조의 배열, 자기를 담는 구조, 칸이 없는 구조다.
        {"FChain", "/Script/T.Chain", true},
        {"FLoop", "/Script/T.Loop", false},
        {"FEmpty", "/Script/T.Empty", false},
    };
    for (const auto& item : cases) {
        StringBuilder<> variables(scene.allocator);
        REQUIRE(WriteVariable(item.type, item.object, item.isArray, "null", variables));
        ControlRigAttempt attempt(scene, {.variables = variables.View(), .types = Types});
        CHECK(attempt.Warned("V", Row::Variables) && attempt.rig.Variables().IsEmpty());
    }

    // 칸은 32개까지다.
    for (const usize count : {usize{32}, usize{33}}) {
        StringBuilder<> types(scene.allocator);
        StringBuilder<> variables(scene.allocator);
        REQUIRE(types.TryAppend(R"([{"path": "/Script/T.Wide", "kind": "Struct", "fields": [)"));
        for (usize index = 0; index < count; ++index) {
            REQUIRE(types.TryAppendFormat(
                R"({}{{"name": "F{}", "type": "bool", "typeObject": "", "isArray": false}})",
                index == 0 ? "" : ", ", index));
        }

        REQUIRE(types.TryAppend("]}]") &&
                WriteVariable("FWide", "/Script/T.Wide", false, "{}", variables));
        ControlRigAttempt attempt(scene, {.variables = variables.View(), .types = types.View()});
        REQUIRE(attempt.Built());
        CHECK(attempt.rig.Variables().Size() == (count == 32 ? 32u : 0u));
    }
}

// 그대로 옮길 수 없는 값은 알리고, 읽을 수 있는 가까운 값을 둔다.
TEST(UnrealExchangeControlRig_WarnsAboutVariableValues) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    const struct {
        StringView type;
        StringView object;
        StringView value;
        bool isArray;
    } cases[] = {
        {"bool", "", "1", false},
        {"int32", "", "0.5", false},
        {"int32", "", "3000000000", false},
        {"float", "", R"("Infinity")", false},
        {"FName", "", "1", false},
        {"float", "", "{}", true},
        {"EMode", "/Script/T.EMode", R"("Gone")", false},
        {"FVector", "/Script/CoreUObject.Vector", R"({"X": 1, "Y": 2})", false},
        {"FQuat", "/Script/CoreUObject.Quat", R"({"X": 0, "Y": 0, "Z": 0, "W": 0})", false},
        {"FRigElementKey", "/Script/ControlRig.RigElementKey",
         R"({"Type": "Physics", "Name": "body"})", false},
        // 회전 하나로 줄어드는 각이다.
        {"FEulerTransform", "/Script/AnimationCore.EulerTransform",
         R"({"Location": {"X": 1, "Y": 2, "Z": 3}, "Rotation": {"Pitch": 0, "Yaw": 270, "Roll": 0},
             "Scale": {"X": 1, "Y": 1, "Z": 1}})",
         false},
    };
    for (const auto& item : cases) {
        StringBuilder<> variables(scene.allocator);
        REQUIRE(WriteVariable(item.type, item.object, item.isArray, item.value, variables));
        ControlRigAttempt attempt(scene, {.variables = variables.View(), .types = Types});
        const bool isWarned = attempt.Warned("V", Row::Variables) &&
                              attempt.rig.Variables().Size() == 1 &&
                              IsReadable(scene, attempt.rig.Variables()[0]);
        CHECK(isWarned);
        if (!isWarned) {
            printf("    %.*s %.*s\n", static_cast<int>(item.type.ByteCount()), item.type.Data(),
                   static_cast<int>(item.value.ByteCount()), item.value.Data());
        }
    }
}

TEST(UnrealExchangeControlRig_VariableAllocationFailures) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    StringBuilder<> variables(scene.allocator);
    REQUIRE(
        WriteVariable("FChain", "/Script/T.Chain", false,
                      R"({"Aims": [{"Weight": 3, "Mode": "On", "Target": {"X": 7, "Y": 8, "Z": 9}}],
            "Goal": "hand"})",
                      variables));
    ControlRigAttempt source(scene, {.variables = variables.View(), .types = Types});
    REQUIRE(source.Clean());
    test::NFailAllocator failing(scene.allocator);
    bool isFinished = false;
    for (uint64 attempt = 1; !isFinished && attempt < 1000; ++attempt) {
        ExchangeControlRig rig(failing);
        ExchangeMeshFailure failure;
        failing.FailOnAttempt(attempt);
        const auto built = rig.Build(source.input, failure);
        isFinished = failing.Attempts() < attempt;
        CHECK(isFinished ? built.IsOk() : built.Error() == ErrorCode::OutOfMemory);
    }

    failing.DisableFailure();
    CHECK(isFinished);
}

} // namespace exchange_control_rig_variable_tests_file
