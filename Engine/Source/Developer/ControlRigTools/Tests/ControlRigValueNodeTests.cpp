#include <ControlRigTools/Tests/ControlRigCompileTestScene.h>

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

    Array<uint8> Constant(RigValueType type, bool isArray = false) noexcept {
        return Properties<ControlRigConstantProperties>([&](auto& writer) noexcept {
            CHECK(writer.WriteEnum("type", type));
            CHECK(writer.WriteBool("isArray", isArray));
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
    CHECK(scene.diagnostics.items[0].message.View().Contains("To Float"));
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
    // 빈 배열이다.
    const Guid list = scene.Add(ControlRigConstantNodeKey, env.Constant(RigValueType::Float, true));
    const Guid sum = scene.Add("Rig.Math.Sum");
    scene.Connect(list, "Result", sum, "Values");
    scene.Log(sum, "Result");
    REQUIRE(scene.Start());
    CHECK(scene.Logs(5.0, 4.0, 0.0));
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
