#include <ControlRigTools/Tests/ControlRigCompileTestScene.h>

#include <Collision/CollisionQuery.h>
#include <ControlRig/RigNodeRegistry.h>
#include <ControlRig/RigProgramTables.h>
#include <ControlRigTools/ControlRigConstantProperties.generated.h>
#include <ControlRigTools/ControlRigConstantProperties.h>

using namespace rocks;
using namespace rocks::rig_tools_test;

// 엔진의 값 노드를 문서에서 끝까지 돌리는 시험이다(Docs/Design/ControlRig 10장).

namespace {

// 엔진 노드까지 등록한 환경이다.
struct EngineNodesEnv : ToolsEnv {
    EngineNodesEnv() noexcept {
        ready = ready && RegisterBuiltInRigNodes(nodes) && documentNodes.Update();
    }

    Array<uint8> Constant(RigValueType type, bool isArray = false,
                          StringView enumType = StringView()) noexcept {
        return Properties<ControlRigConstantProperties>([&](auto& writer) noexcept {
            CHECK(writer.WriteEnum("type", type));
            CHECK(writer.WriteBool("isArray", isArray));
            CHECK(writer.WriteText("enumType", enumType));
        });
    }
};

} // namespace

// 반복의 번호를 나누면 비율이 나온다. Int와 Float가 하나씩 이어지면 Float로 계산한다.
TEST(ControlRigValueNodes_LoopIndexDividesIntoARatio) {
    EngineNodesEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    const Guid loop = scene.Step(ControlRigForLoopNodeKey);
    scene.SetNumber(loop, "Count", 4.0);
    scene.From(loop, "Body");
    const Guid divide = scene.Add("Rig.Math.Divide");
    scene.Connect(loop, "Index", divide, "A");
    scene.SetNumber(divide, "B", 4.0);
    scene.Log(divide, "Result");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(0.0, 0.25, 0.5, 0.75));
}

namespace {

// 변수 whole을 divisor로 나눠 다시 whole에 넣는다. 돌려주는 것은 나누는 노드다.
Guid AddWholeDivision(CompileScene& scene, double divisor) noexcept {
    scene.AddVariable("whole", RigValueType::Int, false, Span<const double>({7.0}));
    const Guid divide = scene.Add("Rig.Math.Divide");
    scene.Connect(scene.Get("whole", RigValueType::Int), "Value", divide, "A");
    scene.SetNumber(divide, "B", divisor);
    const Guid set = scene.Set("whole", RigValueType::Int);
    scene.Connect(divide, "Result", set, "Value");
    return divide;
}

} // namespace

// 양쪽이 모두 Int면 정수로 나눈다.
TEST(ControlRigValueNodes_IntConnectionsDivideWhole) {
    EngineNodesEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    (void)AddWholeDivision(scene, 2.0);
    scene.Log(scene.Get("whole", RigValueType::Int), "Value");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(3.0));
}

// 정수로 정해진 노드에 소수를 적으면 까닭과 고칠 방법을 알린다.
TEST(ControlRigValueNodes_FractionsOnIntNodesAreExplained) {
    EngineNodesEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    const Guid divide = AddWholeDivision(scene, 0.5);
    REQUIRE(scene.FailsWith(Code::InvalidPinValue, divide, "B"));
    const StringView message = scene.diagnostics.items[0].message.View();
    CHECK(message.Contains("To Float") && message.Contains("Round To Int"));
}

// 적지 않은 곱의 B는 1이다. 벡터면 성분마다 1이다.
TEST(ControlRigValueNodes_UnwrittenFactorsAreOne) {
    EngineNodesEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddVariable("place", RigValueType::Vec3, false, Span<const double>({2.0, 3.0, 4.0}));
    const Guid multiply = scene.Add("Rig.Math.Multiply");
    scene.Connect(scene.Get("place", RigValueType::Vec3), "Value", multiply, "A");
    const Guid split = scene.Add("Rig.Math.BreakVector");
    scene.Connect(multiply, "Result", split, "Value");
    scene.Log(split, "X");
    scene.Log(split, "Z");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(2.0, 4.0));

    // 0이라고 적은 것은 0이다.
    const double zeros[] = {0.0, 0.0, 0.0};
    scene.SetPin(multiply, "B", zeros);
    REQUIRE(scene.Start());
    CHECK(scene.Logs(0.0, 0.0));
}

// Bool은 Float에 1과 0으로 이어진다. 색의 성분에도 이어진다.
TEST(ControlRigValueNodes_BoolConnectsToFloat) {
    EngineNodesEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddVariable("isOn", RigValueType::Bool, false, Span<const double>({1.0}));
    scene.AddVariable("tint", RigValueType::Color);
    scene.Log(scene.Get("isOn", RigValueType::Bool), "Value");
    const Guid invert = scene.Add("Rig.Logic.Not");
    scene.Connect(scene.Get("isOn", RigValueType::Bool), "Value", invert, "Value");
    scene.Log(invert, "Result");
    const Guid tint = scene.Set("tint", RigValueType::Color);
    scene.Connect(scene.Get("isOn", RigValueType::Bool), "Value", tint, "Value.G");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(1.0, 0.0));
    CHECK(scene.Variable("tint").Get<LinearColor>() == LinearColor(0.0f, 1.0f, 0.0f, 0.0f));
}

// 적은 상수는 명령 없이 프로그램의 상수가 되고, 여러 곳이 함께 쓴다.
TEST(ControlRigValueNodes_ConstantsNeedNoInstruction) {
    EngineNodesEnv env;
    REQUIRE(env.ready);
    const auto instructions = [&env](bool usesConstant) noexcept {
        CompileScene scene(env);
        const Guid constant =
            scene.Add(ControlRigConstantNodeKey, env.Constant(RigValueType::Float));
        scene.SetNumber(constant, "Value", 2.5);
        for (uint32 index = 0; index < 2; ++index) {
            if (usesConstant) {
                scene.Log(constant, "Result");
            } else {
                scene.Log(2.5);
            }
        }

        CHECK(scene.Start() && scene.Logs(2.5, 2.5));
        RigProgramFile file(env.allocator);
        CHECK(file.Read(scene.bytes.View(), env.names));
        return file.Tables().instructions.Size();
    };
    CHECK(instructions(true) == instructions(false));
}

TEST(ControlRigValueNodes_ConstantsHoldEveryShape) {
    EngineNodesEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    // 상수가 타입을 정하므로 Any 노드만 이은 셈도 컴파일된다.
    const Guid place = scene.Add(ControlRigConstantNodeKey, env.Constant(RigValueType::Vec3));
    const double written[] = {3.0, 4.0, 0.0};
    scene.SetPin(place, "Value", written);
    const Guid length = scene.Add("Rig.Math.Length");
    scene.Connect(place, "Result", length, "Value");
    scene.Log(length, "Result");
    scene.Log(place, "Result.Y");
    // 배열은 적은 원소를 모두 담고, 적지 않으면 비어 있다.
    const Guid full = scene.Add(ControlRigConstantNodeKey, env.Constant(RigValueType::Float, true));
    const double items[] = {1.0, 2.0, 4.0};
    scene.SetPin(full, "Value", items);
    const Guid total = scene.Add("Rig.Math.Sum");
    scene.Connect(full, "Result", total, "Values");
    scene.Log(total, "Result");
    const Guid list = scene.Add(ControlRigConstantNodeKey, env.Constant(RigValueType::Float, true));
    const Guid sum = scene.Add("Rig.Math.Sum");
    scene.Connect(list, "Result", sum, "Values");
    scene.Log(sum, "Result");
    REQUIRE(scene.Start());
    // 열거형의 상수다. 재경유를 지나도 같다.
    const Guid order = scene.Add(ControlRigConstantNodeKey,
                                 env.Constant(RigValueType::Enum, false, OrderEnumName));
    scene.SetNumber(order, "Value", static_cast<double>(RigRotationOrder::ZYX));
    const Guid middle = scene.Add(nodegraph::RerouteNodeTypeName);
    scene.Connect(order, "Result", middle, nodegraph::ReroutePinIn);
    const Guid number = scene.Add("Rig.Math.EnumToInt");
    scene.Connect(middle, nodegraph::ReroutePinOut, number, "Value");
    scene.Log(number, "Result");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(5.0, 4.0, 7.0, 0.0, static_cast<double>(RigRotationOrder::ZYX)));
}

// 상수의 성분에 이은 값은 그 성분만 바꾼다. 갈래마다 써도 값이 같다.
TEST(ControlRigValueNodes_ConstantsTakeComponentsAndServeBranches) {
    EngineNodesEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddVariable("value", RigValueType::Float, false, Span<const double>({3.0}));
    scene.AddVariable("isOn", RigValueType::Bool, false, Span<const double>({1.0}));
    const Guid place = scene.Add(ControlRigConstantNodeKey, env.Constant(RigValueType::Vec3));
    const double written[] = {1.0, 2.0, 4.0};
    scene.SetPin(place, "Value", written);
    scene.Connect(scene.Get("value", RigValueType::Float), "Value", place, "Value.Y");
    const Guid branch = scene.Step(ControlRigBranchNodeKey);
    scene.Connect(scene.Get("isOn", RigValueType::Bool), "Value", branch, "Condition");
    scene.From(branch, "True");
    scene.Log(place, "Result.X");
    scene.Log(place, "Result.Y");
    scene.From(branch, "False");
    scene.Log(place, "Result.Z");
    scene.Log(place, "Result.Y");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(1.0, 3.0));
    scene.Variable("isOn").Get<bool>() = false;
    CHECK(scene.Logs(4.0, 3.0));
}

// 타입을 바꾼 뒤 남은 값은 알린다. 소수의 안내는 소수에만 붙는다.
TEST(ControlRigValueNodes_ValuesOfAnotherTypeAreReported) {
    EngineNodesEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    const Guid constant = scene.Add(ControlRigConstantNodeKey, env.Constant(RigValueType::Int));
    const double vector[] = {1.0, 2.0, 3.0};
    scene.SetPin(constant, "Value", vector);
    scene.Log(constant, "Result");
    CHECK(scene.FailsWith(Code::InvalidPinValue, constant, "Value"));

    CompileScene large(env);
    const Guid divide = AddWholeDivision(large, 3.0e9);
    REQUIRE(large.FailsWith(Code::InvalidPinValue, divide, "B"));
    CHECK(!large.diagnostics.items[0].message.View().Contains("To Float"));
}

// Int가 더 많이 이어져도 Float가 하나 있으면 비율이 나온다.
TEST(ControlRigValueNodes_IntMajorityStillGivesARatio) {
    EngineNodesEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddVariable("count", RigValueType::Int, false, Span<const double>({4.0}));
    const Guid loop = scene.Step(ControlRigForLoopNodeKey);
    scene.SetNumber(loop, "Count", 3.0);
    scene.From(loop, "Body");
    const Guid divide = scene.Add("Rig.Math.Divide");
    scene.Connect(loop, "Index", divide, "A");
    scene.Connect(scene.Get("count", RigValueType::Int), "Value", divide, "B");
    scene.Log(divide, "Result");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(0.0, 0.25, 0.5));
}

// 값을 이은 상수는 처음 쓸 때의 값을 담는다. 변수를 나중에 바꿔도 그대로다.
TEST(ControlRigValueNodes_ConnectedConstantsKeepTheirValue) {
    EngineNodesEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddVariable("value", RigValueType::Float, false, Span<const double>({3.0}));
    const Guid constant = scene.Add(ControlRigConstantNodeKey, env.Constant(RigValueType::Float));
    scene.Connect(scene.Get("value", RigValueType::Float), "Value", constant, "Value");
    scene.Log(constant, "Result");
    scene.SetTo("value", 8.0);
    scene.Log(constant, "Result");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(3.0, 3.0));
    CHECK(scene.Logs(8.0, 8.0));
}

// 엔진 노드는 모두 문서의 노드가 되고, 다른 엔진의 이름으로도 찾는다.
TEST(ControlRigValueNodes_EveryEngineNodeIsInTheCatalog) {
    EngineNodesEnv env;
    REQUIRE(env.ready);
    for (const RegisteredRigNode& node : EngineRigNodes().Nodes()) {
        const Name name = env.Catalog().FindName(node.type.key);
        CHECK(env.Catalog().Find(name) != nullptr);
        const nodegraph::RegisteredNodeType* found =
            env.documentNodes.Registry().FindNodeType(env.N(ControlRigDomainName), name);
        REQUIRE(found != nullptr);
        CHECK(found->descriptor.menu.keywords == node.type.keywords);
    }
}

// 이어진 것이 모두 Bool이면 표에서 앞인 Int로 계산한다. Float는 Float가 이어졌을 때만이다.
TEST(ControlRigValueNodes_BoolsComputeWithInt) {
    EngineNodesEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddVariable("flag", RigValueType::Bool, false, Span<const double>({1.0}));
    scene.AddVariable("isPositive", RigValueType::Bool, false, Span<const double>({1.0}));
    const Guid divide = scene.Add("Rig.Math.Divide");
    scene.Connect(scene.Get("flag", RigValueType::Bool), "Value", divide, "A");
    scene.SetNumber(divide, "B", 2.0);
    const Guid less = scene.Add("Rig.Logic.Less");
    scene.SetNumber(less, "A", 0.0);
    scene.Connect(divide, "Result", less, "B");
    scene.Connect(less, "Result", scene.Set("isPositive", RigValueType::Bool), "Value");
    REQUIRE(scene.Start());
    (void)scene.Run();
    CHECK(!scene.Variable("isPositive").Get<bool>());
}

// 손가락의 이름을 반복으로 만들어 배열에 모은다.
TEST(ControlRigValueNodes_LoopsCollectNumberedNames) {
    EngineNodesEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddVariable("names", RigValueType::Name, true);
    const Guid loop = scene.Step(ControlRigForLoopNodeKey);
    scene.SetNumber(loop, "Count", 5.0);
    scene.From(loop, "Body");
    const Guid append = scene.Add("Rig.Name.AppendNumber");
    const StringView finger = "finger";
    scene.SetPin(append, "Name", {}, Span<const StringView>(&finger, 1));
    scene.Connect(loop, "Index", append, "Number");
    scene.SetNumber(append, "Digits", 2.0);
    const Guid add = scene.Step("Rig.Array.Add");
    scene.Connect(scene.Get("names", RigValueType::Name, true), "Value", add, "Values");
    scene.Connect(append, "Result", add, "Value");
    scene.From(loop, "Completed");
    const Guid clear = scene.Step("Rig.Array.Reverse");
    scene.Connect(scene.Get("names", RigValueType::Name, true), "Value", clear, "Values");
    REQUIRE(scene.Start());
    CHECK(scene.Run().failureCount == 0);
    const Span<const Name> names = scene.Variable("names").AsArray().Values<Name>();
    REQUIRE(names.Size() == 5);
    CHECK(names[0] == env.N("finger04") && names[4] == env.N("finger00"));
}

// 원소의 수는 속성이 정하고, 원소의 핀에 이은 것이 타입을 정한다.
TEST(ControlRigValueNodes_MakeArrayTakesItsPinsFromTheCount) {
    EngineNodesEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddVariable("first", RigValueType::Float, false, Span<const double>({5.0}));
    const Guid make = scene.Add("Rig.Array.Make", env.PinCount(3));
    scene.Connect(scene.Get("first", RigValueType::Float), "Value", make, "Value0");
    scene.SetNumber(make, "Value1", 6.0);
    scene.SetNumber(make, "Value2", 7.0);
    const Guid sum = scene.Add("Rig.Math.Sum");
    scene.Connect(make, "Results", sum, "Values");
    scene.Log(sum, "Result");
    const Guid get = scene.Add("Rig.Array.GetAtIndex");
    scene.Connect(make, "Results", get, "Values");
    scene.SetNumber(get, "Index", -1.0);
    scene.Log(get, "Result");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(18.0, 7.0));
}

// 자세의 배열도 다른 배열처럼 변수에 담고, 세고, 돌 수 있다.
TEST(ControlRigValueNodes_PosesAreArrays) {
    EngineNodesEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddBone("root");
    scene.AddBone("hand");
    scene.AddVariable("kept", RigValueType::PoseItem, true);
    scene.AddVariable("one", RigValueType::PoseItem);
    (void)scene.MoveBone("hand", 5.0);
    const Guid stored = scene.Add("Rig.GetPose");
    scene.Connect(stored, "Pose", scene.Set("kept", RigValueType::PoseItem, true), "Value");
    (void)scene.MoveBone("hand", 9.0);
    const Guid restore = scene.Step("Rig.SetPose");
    scene.Connect(scene.Get("kept", RigValueType::PoseItem, true), "Value", restore, "Pose");
    scene.Log(scene.ReadBone("hand"), "Place.X");
    const Guid length = scene.Add("Rig.Array.Length");
    scene.Connect(scene.Get("kept", RigValueType::PoseItem, true), "Value", length, "Values");
    scene.Log(length, "Length");
    const Guid loop = scene.Step(ControlRigForEachNodeKey);
    scene.Connect(scene.Get("kept", RigValueType::PoseItem, true), "Value", loop, "Array");
    scene.From(loop, "Body");
    const Guid parts = scene.Add("Rig.BreakPoseItem");
    scene.Connect(loop, "Element", parts, "PoseItem");
    scene.Log(parts, "Global.Translation.X");
    scene.From(loop, "Completed");
    // 잇지 않은 변수는 빈 자세다.
    const Guid empty = scene.Add("Rig.BreakPoseItem");
    scene.Connect(scene.Get("one", RigValueType::PoseItem), "Value", empty, "PoseItem");
    scene.Log(empty, "Local.Scale.X");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(5.0, 2.0, 0.0, 5.0, 1.0));
}

// 자세의 핀과 변수에는 값을 적을 수 없다.
TEST(ControlRigValueNodes_PosesHaveNoWrittenValue) {
    EngineNodesEnv env;
    REQUIRE(env.ready);
    {
        CompileScene scene(env);
        scene.AddVariable("one", RigValueType::PoseItem, false, Span<const double>({1.0}));
        CHECK(scene.FailsWith(Code::InvalidVariable, Guid{}, "one"));
    }
    CompileScene scene(env);
    const Guid parts = scene.Add("Rig.BreakPoseItem");
    scene.SetNumber(parts, "PoseItem", 1.0);
    scene.Log(parts, "CurveValue");
    CHECK(scene.FailsWith(Code::InvalidPinValue, parts, "PoseItem"));
}

namespace {

// 물을 때마다 하나씩 높은 곳에 닿는다.
class RisingQuery final : public CollisionQuery {
public:
    CollisionTraceResult Trace(const CollisionTrace&,
                               CollisionTraceHit& hit) const noexcept override {
        ++count;
        hit.position = Vec3d(0.0, 0.0, static_cast<double>(count));
        hit.center = hit.position;
        hit.normal = Vec3d(0.0, 0.0, 1.0);
        return CollisionTraceResult::Hit;
    }

    mutable uint32 count = 0;
};

} // namespace

// 한 블록에서는 출력을 여럿 써도 한 번만 묻고, 반복의 몸통에서는 차례마다 묻는다.
TEST(ControlRigValueNodes_TracesAskOncePerBlock) {
    EngineNodesEnv env;
    REQUIRE(env.ready);
    const RisingQuery query;
    CompileScene scene(env);
    scene.collision = &query;
    const Guid trace = scene.Add("Rig.LineTrace");
    scene.Log(trace, "Position.Z");
    scene.Log(trace, "Normal.Z");
    scene.Log(trace, "Position.Z");
    const Guid loop = scene.Step(ControlRigForLoopNodeKey);
    scene.SetNumber(loop, "Count", 2.0);
    scene.From(loop, "Body");
    const Guid each = scene.Add("Rig.LineTrace");
    scene.Log(each, "Position.Z");
    scene.Log(each, "Position.Z");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(1.0, 1.0, 1.0, 2.0, 2.0, 3.0, 3.0));
    CHECK(query.count == 3);
    CHECK(scene.Logs(4.0, 1.0, 4.0, 5.0, 5.0, 6.0, 6.0));
}
