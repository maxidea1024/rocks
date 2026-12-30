#include <ControlRigTools/Tests/ControlRigCompileTestScene.h>

#include <ControlRigTools/ControlRigConstantProperties.generated.h>
#include <ControlRigTools/ControlRigConstantProperties.h>

using namespace rocks;
using namespace rocks::rig_tools_test;

// 배포용 쿠킹이 디버그 노드를 빼는 규칙이다(Docs/Design/ControlRig 9.11절).

namespace {

constexpr ControlRigDebugNodes BothModes[] = {ControlRigDebugNodes::Keep,
                                              ControlRigDebugNodes::Remove};

// node의 pin을 읽는 디버그 노드를 잇는다.
Guid Watch(CompileScene& scene, Guid node, StringView pin) noexcept {
    const Guid debug = scene.Step("Test.Debug");
    scene.Connect(node, pin, debug, "Value");
    return debug;
}

Guid Sum(CompileScene& scene, Guid first, StringView pin, double second) noexcept {
    const Guid add = scene.Add("Test.Add");
    scene.Connect(first, pin, add, "A");
    scene.SetNumber(add, "B", second);
    return add;
}

// build가 만든 그래프가 디버그 노드가 있을 때와 뺐을 때 모두 values를 적는지다.
template <typename Build, typename... Numbers>
bool LogsBothWays(ToolsEnv& env, Build build, Numbers... values) noexcept {
    for (const ControlRigDebugNodes mode : BothModes) {
        CompileScene scene(env);
        scene.debugNodes = mode;
        scene.AddBone("hand");
        build(scene);
        if (!scene.Start() || !scene.Logs(values...)) {
            return false;
        }

        if ((scene.CountNodes("Test.Debug") == 0) != (mode == ControlRigDebugNodes::Remove)) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(ControlRigDebugRemoval_DropsTheNodeAndItsValues) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const ControlRigDebugNodes mode : BothModes) {
        CompileScene scene(env);
        scene.debugNodes = mode;
        (void)scene.Log(1.0);
        const Guid probe = scene.Add("Test.Probe");
        const Guid debug = Watch(scene, probe, "Result");
        (void)scene.Log(2.0);
        REQUIRE(scene.Start());
        const uint32 expected = mode == ControlRigDebugNodes::Keep ? 1 : 0;
        CHECK(scene.CountNodes("Test.Debug") == expected);
        CHECK(scene.CountNodes("Test.Probe") == expected);
        CHECK(scene.Run().failureCount == expected);
        CHECK(scene.TakeLog(1.0, 2.0));
        uint32 mapped = 0;
        for (const ControlRigSourceNode& node : scene.map.nodes) {
            mapped += node.node == debug || node.node == probe ? 1 : 0;
        }

        CHECK(mapped == 2 * expected);
    }
}

TEST(ControlRigDebugRemoval_ValuesKeepTheirPlace) {
    ToolsEnv env;
    REQUIRE(env.ready);
    // 디버그 노드가 먼저 읽은 값은 뒤의 노드에도 그때의 값이다.
    CHECK(LogsBothWays(
        env,
        [](CompileScene& scene) noexcept {
            (void)scene.MoveBone("hand", 3.0);
            const Guid place = scene.ReadBone("hand");
            (void)Watch(scene, place, "Place.X");
            (void)scene.MoveBone("hand", 5.0);
            (void)scene.Log(place, "Place.X");
        },
        3.0));

    // 빠지는 값 노드를 거쳐 읽은 것도 같다.
    CHECK(LogsBothWays(
        env,
        [](CompileScene& scene) noexcept {
            (void)scene.MoveBone("hand", 3.0);
            const Guid place = scene.ReadBone("hand");
            const Guid sum = Sum(scene, Sum(scene, place, "Place.X", 1.0), "Result", 1.0);
            (void)Watch(scene, sum, "Result");
            (void)scene.MoveBone("hand", 5.0);
            (void)scene.Log(place, "Place.X");
            (void)scene.Log(scene.ReadBone("hand"), "Place.X");
        },
        3.0, 5.0));

    // 닫힌 갈래에서 걸은 사슬도 밖의 디버그 노드가 다시 걷는다.
    CHECK(LogsBothWays(
        env,
        [](CompileScene& scene) noexcept {
            (void)scene.MoveBone("hand", 3.0);
            const Guid place = scene.ReadBone("hand");
            const Guid sum = Sum(scene, Sum(scene, place, "Place.X", 1.0), "Result", 1.0);
            const Guid branch = scene.Step(ControlRigBranchNodeKey);
            scene.SetNumber(branch, "Condition", 1.0);
            scene.From(branch, "True");
            (void)Watch(scene, sum, "Result");
            (void)Watch(scene, sum, "Result");
            scene.From(branch, "Completed");
            (void)Watch(scene, sum, "Result");
            (void)scene.MoveBone("hand", 5.0);
            (void)scene.Log(place, "Place.X");
        },
        3.0));

    // 디버그 노드가 없으면 처음 적는 노드가 처음 읽는다. 위의 시험이 뜻이 있는지 본다.
    CompileScene plain(env);
    plain.AddBone("hand");
    (void)plain.MoveBone("hand", 3.0);
    const Guid place = plain.ReadBone("hand");
    (void)plain.MoveBone("hand", 5.0);
    (void)plain.Log(place, "Place.X");
    REQUIRE(plain.Start());
    CHECK(plain.Logs(5.0));
}

TEST(ControlRigDebugRemoval_ChoicesReadOnlyTheirCondition) {
    ToolsEnv env;
    REQUIRE(env.ready);
    // 고르는 조건은 디버그 노드의 자리에서, 고른 값은 안쪽 블록에서 계산한다. 안쪽의 것은 뒤에서
    // 다시 읽는다.
    CHECK(LogsBothWays(
        env,
        [](CompileScene& scene) noexcept {
            (void)scene.MoveBone("hand", 3.0);
            const Guid tested = Sum(scene, scene.ReadBone("hand"), "Place.X", 0.0);
            const Guid chosen = Sum(scene, scene.ReadBone("hand"), "Place.X", 0.0);
            const Guid less = scene.Add("Test.Less");
            scene.Connect(tested, "Result", less, "A");
            scene.SetNumber(less, "B", 10.0);
            const Guid choose = scene.Add(ControlRigIfNodeKey);
            scene.Connect(less, "Result", choose, "Condition");
            scene.Connect(chosen, "Result", choose, "True");
            (void)Watch(scene, choose, "Result");
            (void)scene.MoveBone("hand", 5.0);
            (void)scene.Log(tested, "Result");
            (void)scene.Log(chosen, "Result");
        },
        3.0, 5.0));

    CHECK(LogsBothWays(
        env,
        [](CompileScene& scene) noexcept {
            const double one = 1.0;
            scene.AddVariable("which", RigValueType::Int, false, Span<const double>(&one, 1));
            // 상수 노드는 이은 값을 처음 쓰일 때 담는다.
            const Guid index = scene.Add(
                ControlRigConstantNodeKey,
                scene.env.Properties<ControlRigConstantProperties>([](auto& writer) noexcept {
                    CHECK(writer.WriteEnum("type", RigValueType::Int));
                }));
            scene.Connect(scene.Get("which", RigValueType::Int), "Value", index, "Value");
            const Guid chosen = Sum(scene, scene.ReadBone("hand"), "Place.X", 0.0);
            const Guid choose = scene.Add(ControlRigSelectNodeKey, scene.env.PinCount(2));
            scene.Connect(index, "Result", choose, "Index");
            scene.Connect(chosen, "Result", choose, "Value1");
            (void)Watch(scene, choose, "Result");
            const Guid set = scene.Set("which", RigValueType::Int);
            scene.SetNumber(set, "Value", 0.0);
            (void)scene.MoveBone("hand", 5.0);
            (void)scene.Log(index, "Result");
            (void)scene.Log(chosen, "Result");
        },
        1.0, 5.0));
}

TEST(ControlRigDebugRemoval_FlowNodesStay) {
    ToolsEnv env;
    REQUIRE(env.ready);
    // 디버그 노드만 있는 갈래와 반복은 빈 채로 남는다.
    CHECK(LogsBothWays(
        env,
        [](CompileScene& scene) noexcept {
            const Guid branch = scene.Step(ControlRigBranchNodeKey);
            scene.SetNumber(branch, "Condition", 1.0);
            scene.From(branch, "True");
            (void)scene.Step("Test.Debug");
            scene.From(branch, "Completed");
            const Guid loop = scene.Step(ControlRigForLoopNodeKey);
            scene.SetNumber(loop, "Count", 3.0);
            scene.From(loop, "Body");
            (void)Watch(scene, loop, "Index");
            (void)scene.Log(loop, "Index");
            (void)scene.Step("Test.Debug");
            scene.From(loop, "Completed");
            (void)scene.Step("Test.Debug");
            (void)scene.Log(7.0);
        },
        0.0, 1.0, 2.0, 7.0));

    // 디버그 노드만 있는 이벤트도 남아 부를 수 있다.
    CompileScene alone(env);
    alone.debugNodes = ControlRigDebugNodes::Remove;
    (void)alone.Step("Test.Debug");
    REQUIRE(alone.Start());
    CHECK(alone.Logs());
}

TEST(ControlRigDebugRemoval_WarningsAboutTheNodeGoAway) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const ControlRigDebugNodes mode : BothModes) {
        CompileScene scene(env);
        scene.debugNodes = mode;
        const Guid branch = scene.Step(ControlRigBranchNodeKey);
        scene.From(branch, "True");
        const Guid echo = scene.Step("Test.Echo");
        scene.From(branch, "Completed");
        const Guid debug = Watch(scene, echo, "Result");
        REQUIRE(scene.Start(mode == ControlRigDebugNodes::Keep ? 1 : 0));
        CHECK(scene.Has(Code::ValueMaybeMissing, debug, "Value") ==
              (mode == ControlRigDebugNodes::Keep));
    }
}

// 갈라졌다 모이는 긴 사슬을 노드마다 한 번만 걷고, 스택도 쓰지 않는다.
TEST(ControlRigDebugRemoval_LongChainsAreWalkedOnce) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.debugNodes = ControlRigDebugNodes::Remove;
    scene.AddBone("hand");
    (void)scene.MoveBone("hand", 3.0);
    const Guid place = scene.ReadBone("hand");
    Guid last = Sum(scene, place, "Place.X", 0.0);
    for (uint32 index = 0; index < 1500; ++index) {
        const Guid next = scene.Add("Test.Add");
        scene.Connect(last, "Result", next, "A");
        scene.Connect(last, "Result", next, "B");
        last = next;
    }

    // 디버그 노드가 여럿이어도 같은 사슬을 다시 걷지 않는다.
    for (uint32 index = 0; index < 1000; ++index) {
        (void)Watch(scene, last, "Result");
    }

    (void)scene.MoveBone("hand", 5.0);
    (void)scene.Log(place, "Place.X");
    REQUIRE(scene.Start());
    CHECK(scene.CountNodes("Test.Add") == 0);
    CHECK(scene.Logs(3.0));
}

// 상태를 갖는 값 노드도 같다. 남는 노드가 읽으면 디버그 노드의 자리에서 뽑고, 디버그 노드만 읽으면
// 빠진다. 다른 노드의 수열은 그대로다.
TEST(ControlRigDebugRemoval_StatefulValuesKeepTheirSequence) {
    ToolsEnv env;
    REQUIRE(env.ready && RegisterBuiltInRigNodes(env.nodes) && env.documentNodes.Update());
    double logs[2][6] = {};
    for (uint32 mode = 0; mode < 2; ++mode) {
        CompileScene scene(env);
        scene.debugNodes = BothModes[mode];
        const Guid watched = scene.Add("Rig.Math.Random");
        scene.SetNumber(watched, "Seed", 3.0);
        const Guid noise = scene.Add("Rig.Math.Noise");
        const Guid shared = scene.Add("Rig.Math.Random");
        (void)Watch(scene, watched, "Value");
        (void)Watch(scene, noise, "Result");
        (void)Watch(scene, shared, "Value");
        (void)scene.Log(shared, "Value");
        REQUIRE(scene.Start());
        CHECK(scene.CountNodes("Rig.Math.Random") == (mode == 0 ? 2u : 1u));
        CHECK(scene.CountNodes("Rig.Math.Noise") == (mode == 0 ? 1u : 0u));
        for (double& value : logs[mode]) {
            CHECK(scene.Run().failureCount == 0);
            const RigValueSlot written = scene.Variable("log");
            REQUIRE(written.Values<double>().Size() == 1);
            value = written.Values<double>()[0];
            written.Clear();
        }
    }

    for (uint32 run = 0; run < 6; ++run) {
        CHECK(logs[0][run] == logs[1][run]);
    }
}
