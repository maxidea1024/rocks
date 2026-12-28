#include "ControlRigToolsTestEnv.h"

#include <ControlRigTools/ControlRigPinType.h>

// 핀을 잇는 규칙의 시험이다(Docs/Design/ControlRig 8.4절, 8.6절).
namespace control_rig_schema_tests {

using namespace rocks;
using namespace rocks::rig_tools_test;
using nodegraph::RerouteNodeTypeName;
using nodegraph::ReroutePinIn;
using nodegraph::ReroutePinOut;

constexpr StringView ValuePins[] = {"Bool",    "Int",     "Float",      "Name",      "Vec2",
                                    "Vec3",    "Rotator", "Quaternion", "Transform", "Color",
                                    "Element", "Enum",    "Floats",     "Ints"};

// 타입이 달라도 이어지는 것은 이 다섯뿐이다.
bool Converts(StringView from, StringView to) noexcept {
    return (from == StringView("Bool") && (to == StringView("Int") || to == StringView("Float"))) ||
           (from == StringView("Int") && to == StringView("Float")) ||
           (from == StringView("Rotator") && to == StringView("Quaternion")) ||
           (from == StringView("Quaternion") && to == StringView("Rotator"));
}

TEST(ControlRigSchema_ValueTypesConnect) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid source = scene.Add("Test.Source");
    const Guid target = scene.Add("Test.Target");
    for (const StringView from : ValuePins) {
        for (const StringView to : ValuePins) {
            const bool connects = from == to || Converts(from, to);
            CHECK(connects ? scene.Allows(source, from, target, to)
                           : scene.Denies(source, from, target, to, Code::TypeMismatch));
        }
    }

    scene.Connect(source, "Float", target, "Float");
    CHECK(scene.Allows(source, "Int", target, "Float", ConnectAction::MakeReplacingInput));
    // 값의 출력은 여러 곳에 잇는다.
    CHECK(scene.Allows(source, "Float", target, "Vec3.X"));
}

TEST(ControlRigSchema_EnumsConnectOnlyToThemselves) {
    ToolsEnv env;
    REQUIRE(env.ready);
    constexpr RigNodePin KindPins[] = {
        RigEnumPin("Type", RigValueType::Int),
        RigOutputPin("Result", RigValueType::Float),
    };
    REQUIRE(env.nodes.Register(rig_test::PureNode("Test.Kind", KindPins, &EvaluateNothing),
                               ModuleLease()));
    REQUIRE(env.documentNodes.Update());
    GraphScene scene(env);
    const Guid source = scene.Add("Test.Source");
    const Guid kind = scene.Add("Test.Kind");
    CHECK(scene.Denies(source, "Enum", kind, "Type", Code::TypeMismatch));
    const Guid order = scene.Add(ControlRigSwitchNodeKey, env.SwitchEnum(OrderEnumName));
    CHECK(scene.Allows(source, "Enum", order, "Value"));
    // 모르는 열거형은 아무것에도 이어지지 않는다.
    const Guid unknown = scene.Add(ControlRigSwitchNodeKey, env.SwitchEnum("rocks::Missing"));
    CHECK(scene.Denies(source, "Enum", unknown, "Value", Code::TypeMismatch));
}

TEST(ControlRigSchema_ComponentsConnect) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid source = scene.Add("Test.Source");
    const Guid target = scene.Add("Test.Target");
    CHECK(scene.Allows(source, "Vec3.X", target, "Float"));
    CHECK(scene.Allows(source, "Int", target, "Vec3.Z"));
    CHECK(scene.Allows(source, "Vec3", target, "Transform.Translation"));
    CHECK(scene.Allows(source, "Rotator", target, "Transform.Rotation"));
    CHECK(scene.Allows(source, "Transform.Scale", target, "Vec3"));
    CHECK(scene.Allows(source, "Color.A", target, "Transform.Scale.Y"));
    CHECK(scene.Denies(source, "Vec3.X", target, "Vec3", Code::TypeMismatch));
    CHECK(scene.Denies(source, "Vec3", target, "Transform.Rotation", Code::TypeMismatch));
    // 핀 전체를 이은 채로 성분도 잇는다. 컴파일은 전체를 먼저 넣고 성분을 덮는다.
    scene.Connect(source, "Vec3", target, "Vec3");
    CHECK(scene.Allows(source, "Float", target, "Vec3.Y"));
}

TEST(ControlRigSchema_ExecutionConnects) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid solve = scene.Add(ControlRigForwardNodeKey);
    const Guid other = scene.Add(ControlRigBackwardNodeKey);
    const Guid first = scene.Add("Test.Append");
    const Guid second = scene.Add("Test.Append");
    const Guid source = scene.Add("Test.Source");
    const Guid target = scene.Add("Test.Target");
    CHECK(scene.Allows(solve, "Then", first, "Execute"));
    CHECK(scene.Denies(solve, "Then", target, "Float", Code::ExecutionMismatch));
    CHECK(scene.Denies(source, "Float", first, "Execute", Code::ExecutionMismatch));
    scene.Connect(solve, "Then", first, "Execute");
    CHECK(scene.Allows(solve, "Then", second, "Execute", ConnectAction::MakeReplacingOutput));
    CHECK(scene.Allows(other, "Then", first, "Execute", ConnectAction::MakeReplacingInput));
    scene.Connect(other, "Then", second, "Execute");
    CHECK(scene.Allows(solve, "Then", second, "Execute", ConnectAction::MakeReplacingBoth));
    // InOut의 두 쪽이다.
    CHECK(scene.Allows(source, "Floats", first, "Values"));
    CHECK(scene.Allows(first, "Values.Out", second, "Values"));
}

TEST(ControlRigSchema_CyclesAreDenied) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid first = scene.Add("Test.Add");
    const Guid second = scene.Add("Test.Add");
    scene.Connect(first, "Result", second, "A");
    CHECK(scene.Denies(second, "Result", first, "B", Code::Cycle));
    // 실행으로 앞선 노드의 값을 뒤에서 앞으로 보낼 수 없다.
    const Guid early = scene.Add("Test.Append");
    const Guid late = scene.Add("Test.Append");
    scene.Connect(early, "Then", late, "Execute");
    CHECK(scene.Denies(late, "Values.Out", early, "Values", Code::Cycle));
    CHECK(scene.Denies(late, "Then", early, "Execute", Code::Cycle));
}

TEST(ControlRigSchema_ReroutesCarryValues) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid source = scene.Add("Test.Source");
    const Guid target = scene.Add("Test.Target");
    const Guid solve = scene.Add(ControlRigForwardNodeKey);
    const Guid first = scene.Add(RerouteNodeTypeName);
    const Guid second = scene.Add(RerouteNodeTypeName);
    // 아무것도 이어지지 않은 재경유는 무엇이든 받는다.
    CHECK(scene.Allows(source, "Float", first, ReroutePinIn));
    CHECK(scene.Allows(solve, "Then", first, ReroutePinIn));
    CHECK(scene.Allows(first, ReroutePinOut, second, ReroutePinIn));
    CHECK(scene.Allows(second, ReroutePinOut, target, "Name"));

    // 끝에서부터 이어도 두 쪽의 타입을 본다.
    scene.Connect(first, ReroutePinOut, second, ReroutePinIn);
    scene.Connect(second, ReroutePinOut, target, "Name");
    CHECK(scene.Allows(source, "Name", first, ReroutePinIn));
    CHECK(scene.Denies(source, "Float", first, ReroutePinIn, Code::TypeMismatch));
    CHECK(scene.Denies(solve, "Then", first, ReroutePinIn, Code::ExecutionMismatch));
    scene.Connect(source, "Name", first, ReroutePinIn);
    CHECK(scene.Allows(first, ReroutePinOut, target, "Name", ConnectAction::MakeReplacingInput));
    CHECK(scene.Denies(second, ReroutePinOut, target, "Float", Code::TypeMismatch));
    CHECK(scene.Denies(source, "Int", first, ReroutePinIn, Code::TypeMismatch));
    const Guid other = scene.Add("Test.Source");
    CHECK(scene.Allows(other, "Name", first, ReroutePinIn, ConnectAction::MakeReplacingInput));
}

TEST(ControlRigSchema_ReroutesCarryExecution) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid solve = scene.Add(ControlRigForwardNodeKey);
    const Guid first = scene.Add("Test.Append");
    const Guid second = scene.Add("Test.Append");
    const Guid target = scene.Add("Test.Target");
    const Guid root = scene.Add(RerouteNodeTypeName);
    scene.Connect(solve, "Then", root, ReroutePinIn);
    CHECK(scene.Allows(root, ReroutePinOut, first, "Execute"));
    CHECK(scene.Denies(root, ReroutePinOut, target, "Float", Code::ExecutionMismatch));
    scene.Connect(root, ReroutePinOut, first, "Execute");
    // 실행은 재경유에서도 한 곳으로만 간다.
    CHECK(scene.Allows(root, ReroutePinOut, second, "Execute", ConnectAction::MakeReplacingOutput));

    // 이미 갈라진 재경유에는 실행을 이을 수 없다.
    const Guid other = scene.Add(ControlRigBackwardNodeKey);
    const Guid fork = scene.Add(RerouteNodeTypeName);
    const Guid left = scene.Add(RerouteNodeTypeName);
    const Guid right = scene.Add(RerouteNodeTypeName);
    scene.Connect(fork, ReroutePinOut, left, ReroutePinIn);
    scene.Connect(fork, ReroutePinOut, right, ReroutePinIn);
    scene.Connect(left, ReroutePinOut, second, "Execute");
    const Guid third = scene.Add("Test.Append");
    scene.Connect(right, ReroutePinOut, third, "Execute");
    CHECK(scene.Denies(other, "Then", fork, ReroutePinIn, Code::ExecutionForked));
}

TEST(ControlRigSchema_AnyPinsShareOneType) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid source = scene.Add("Test.Source");
    const Guid target = scene.Add("Test.Target");
    const Guid pass = scene.Add("Test.Pass");
    // 받는 타입은 Bool, Float, Vec3, Transform, Name이다. 정수는 Float로 바뀐다.
    CHECK(scene.Allows(source, "Float", pass, "Value"));
    CHECK(scene.Allows(source, "Int", pass, "Value"));
    CHECK(scene.Denies(source, "Vec2", pass, "Value", Code::TypeMismatch));
    CHECK(scene.Denies(source, "Enum", pass, "Value", Code::TypeMismatch));
    CHECK(scene.Denies(source, "Floats", pass, "Value", Code::TypeMismatch));
    scene.Connect(source, "Float", pass, "Value");
    CHECK(scene.Allows(pass, "Result", target, "Float"));
    CHECK(scene.Denies(pass, "Result", target, "Name", Code::TypeMismatch));
    CHECK(scene.Denies(pass, "Result", target, "Int", Code::TypeMismatch));
    // 바꿔 이으면 앞의 연결은 보지 않는다.
    CHECK(scene.Allows(source, "Name", pass, "Value", ConnectAction::MakeReplacingInput));
    scene.Connect(pass, "Result", target, "Float");
    CHECK(scene.Denies(source, "Name", pass, "Value", Code::TypeMismatch));
    CHECK(scene.Allows(source, "Int", pass, "Value", ConnectAction::MakeReplacingInput));
}

// 이어진 Any 노드는 함께 정한다. 재경유가 사이에 있어도 같다.
TEST(ControlRigSchema_AnyNodesAreSolvedTogether) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid source = scene.Add("Test.Source");
    const Guid target = scene.Add("Test.Target");
    const Guid first = scene.Add(ControlRigIfNodeKey);
    const Guid second = scene.Add("Test.Pass");
    const Guid middle = scene.Add(RerouteNodeTypeName);
    scene.Connect(first, "Result", middle, ReroutePinIn);
    scene.Connect(middle, ReroutePinOut, second, "Value");
    CHECK(scene.Allows(source, "Vec3", first, "True"));
    // 둘째 노드가 받지 않는 타입이다.
    CHECK(scene.Denies(source, "Color", first, "True", Code::TypeMismatch));
    CHECK(scene.Denies(source, "Floats", first, "True", Code::TypeMismatch));
    scene.Connect(source, "Vec3", first, "True");
    CHECK(scene.Allows(second, "Result", target, "Vec3"));
    CHECK(scene.Denies(second, "Result", target, "Float", Code::TypeMismatch));
    CHECK(scene.Denies(source, "Float", first, "False", Code::TypeMismatch));
    CHECK(scene.Allows(source, "Bool", first, "Condition"));
    // 재경유의 끝을 다른 타입으로 바꿀 수 없다.
    CHECK(scene.Denies(middle, ReroutePinOut, target, "Float", Code::TypeMismatch));
    CHECK(scene.Allows(middle, ReroutePinOut, target, "Vec3"));
}

TEST(ControlRigSchema_AnyPinsCarryArraysAndEnums) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid source = scene.Add("Test.Source");
    const Guid target = scene.Add("Test.Target");
    const Guid arrays = scene.Add(ControlRigIfNodeKey);
    CHECK(scene.Allows(source, "Floats", arrays, "True"));
    scene.Connect(source, "Floats", arrays, "True");
    CHECK(scene.Allows(source, "Floats", arrays, "False"));
    CHECK(scene.Denies(source, "Float", arrays, "False", Code::TypeMismatch));
    // 배열은 원소를 바꾸지 않는다.
    CHECK(scene.Denies(source, "Ints", arrays, "False", Code::TypeMismatch));
    CHECK(scene.Allows(arrays, "Result", target, "Floats"));
    CHECK(scene.Denies(arrays, "Result", target, "Float", Code::TypeMismatch));

    const Guid enums = scene.Add(ControlRigSelectNodeKey);
    scene.Connect(source, "Enum", enums, "Value0");
    CHECK(scene.Allows(enums, "Result", target, "Enum"));
    CHECK(scene.Denies(enums, "Result", target, "Int", Code::TypeMismatch));
    CHECK(scene.Denies(source, "Int", enums, "Value1", Code::TypeMismatch));

    const Guid each = scene.Add(ControlRigForEachNodeKey);
    CHECK(scene.Denies(source, "Float", each, "Array", Code::TypeMismatch));
    CHECK(scene.Allows(arrays, "Result", each, "Array"));
    scene.Connect(arrays, "Result", each, "Array");
    CHECK(scene.Allows(each, "Element", target, "Float"));
    CHECK(scene.Denies(each, "Element", target, "Floats", Code::TypeMismatch));
    CHECK(scene.Denies(each, "Element", target, "Name", Code::TypeMismatch));

    // 배열만 받는 노드와 값만 받는 노드다.
    const Guid whole = scene.Add("Test.PassArray");
    const Guid single = scene.Add("Test.Pass");
    CHECK(scene.Denies(whole, "Results", single, "Value", Code::TypeMismatch));
    CHECK(scene.Denies(single, "Result", whole, "Values", Code::TypeMismatch));
    const Guid either = scene.Add(ControlRigIfNodeKey);
    scene.Connect(whole, "Results", either, "True");
    CHECK(scene.Denies(either, "Result", single, "Value", Code::TypeMismatch));
    CHECK(scene.Denies(source, "Float", either, "False", Code::TypeMismatch));
    CHECK(scene.Allows(source, "Floats", either, "False"));
}

TEST(ControlRigSchema_ReasonMessages) {
    ToolsEnv env;
    REQUIRE(env.ready);
    const ControlRigGraphSchema& schema = env.Catalog().Schema();
    for (const Code code :
         {Code::Cycle, Code::ExecutionMismatch, Code::ExecutionForked, Code::TypeMismatch}) {
        CHECK(!schema.ConnectReasonMessage(static_cast<uint32>(code)).IsEmpty());
    }

    CHECK(schema.ConnectReasonMessage(static_cast<uint32>(Code::None)).IsEmpty());
    CHECK(schema.ConnectReasonMessage(static_cast<uint32>(Code::WrongDomain)).IsEmpty());
}

} // namespace control_rig_schema_tests
