#include "ControlRigConversionScene.h"
#include "ControlRigRandomGraph.h"

#include <Base/InitializerList.h>
#include <TestSupport/NFailAllocator.h>

// 다른 rig의 함수를 이 rig로 복사하는 명령의 시험이다(Docs/Design/ControlRig 16.8절).
namespace rocks::rig_tools_test {

namespace {

using Problem = ControlRigConversionProblem;
using InputProperties = ControlRigFunctionInputProperties;

// 문서에서 rig의 함수를 부르는 노드의 수다.
usize CountCallsTo(const GraphScene& scene, Guid rig) noexcept {
    usize count = 0;
    for (const nodegraph::Graph& graph : scene.document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.type != scene.env.N(ControlRigCallFunctionNodeKey)) {
                continue;
            }

            auto reader =
                Read<ControlRigCallFunctionProperties>(scene.env, node.properties.bytes.View());
            auto target = reader.ReadGuid("rig", Guid{});
            CHECK(target);
            count += target && target.Value() == rig ? 1 : 0;
        }
    }

    return count;
}

// 함수의 제목들을 문서의 차례와 관계없이 센다.
usize CountFunctions(GraphScene& scene, StringView name) noexcept {
    usize count = 0;
    for (const nodegraph::Graph& graph : scene.document.graphs) {
        const ControlRigFunctionNodes found =
            FindControlRigFunction(scene.document, graph.id, scene.env.Catalog());
        count += found.isValid && Title(scene, found.input->id).View() == name ? 1 : 0;
    }

    return count;
}

} // namespace

// 부르던 함수들과 접힌 그래프까지 복사한다. 그 뒤로는 다른 rig가 없어도 결과가 같다.
TEST(ControlRigLocalize_CopiesEverythingItCalls) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene library(env);
    FunctionGraph deep(library, 3);
    deep.name = "Deep";
    deep.isPublic = false;
    deep.SetNumber(deep.Set("speed"), "Value", 5.0);
    deep.Return();
    deep.Store();
    FunctionGraph sibling(library, 2);
    sibling.name = "Sibling";
    // 접힌 그래프 안에서 부른다.
    Inner nested(library, 1);
    const Guid nestedOwner = nested.Close(sibling.graph);
    nested.Input("Run", "Execution");
    nested.Output("Done", "Execution");
    const Guid deepCall = library.AddTo(nested.graph, ControlRigCallFunctionNodeKey,
                                        CallFunctionProperties(env, FunctionId(3)));
    nested.Connect(nested.entry, "Run", deepCall, "Execute");
    nested.Connect(deepCall, "Then", nested.exit, "Done");
    sibling.Connect(sibling.entry, "Then", nestedOwner, "Run");
    sibling.Connect(nestedOwner, "Done", sibling.exit, "Execute");
    sibling.Store();
    Store(library, nested);
    FunctionGraph reach(library, 1);
    const double two = 2.0;
    reach.Input(1, RigValueType::Float, false, Span<const double>(&two, 1));
    reach.Output(11);
    reach.Local("speed", RigValueType::Float, false, Span<const double>(&two, 1));
    reach.Join(reach.Call(2));
    reach.Join(reach.Call(3, OtherRig));
    reach.Log(reach.Get("speed"), "Value");
    // 이름이 같은 지역 변수는 그대로다.
    reach.Log(reach.GetLocal("speed"), "Value");
    reach.Return(11, reach.entry, PinKey(1));
    reach.Store();
    const TwoRigs functions(library);

    CompileScene scene(env);
    scene.functions = &functions;
    scene.AddVariable("fast", RigValueType::Float);
    FunctionGraph own(scene, 9);
    own.name = "deep";
    own.Store();
    const VariableLink links[] = {{"speed", "fast"}, {"log", "log"}};
    const Guid call = scene.Call(1, OtherRig, links);
    scene.Log(call, PinKey(11));
    REQUIRE(scene.Start() && scene.Logs(5.0, 2.0, 2.0));
    Conversion conversion(scene);
    const Array<uint8> before = conversion.edit.Bytes();
    REQUIRE(conversion.edit.ready && conversion.Localize(MainGraphId, call));
    CHECK(scene.document.graphs.Size() == 6 && CountCallsTo(scene, OtherRig) == 0);
    CHECK(CountFunctions(scene, "Reach") == 1 && CountFunctions(scene, "Sibling") == 1);
    CHECK(CountFunctions(scene, "Deep_1") == 1);
    CHECK(Title(scene, call).View() == "Reach");
    const ControlRigFunctionNodes made = conversion.Function();
    REQUIRE(made.isValid && made.graph->id != FunctionId(1));
    // 안에서 부르는 노드에도 새 이름을 적는다.
    usize renamed = 0;
    for (const nodegraph::GraphNode& node : made.graph->nodes) {
        renamed += node.type == env.N(ControlRigCallFunctionNodeKey) &&
                           Title(scene, node.id).View() == "Deep_1"
                       ? 1
                       : 0;
    }

    CHECK(renamed == 1);
    scene.functions = nullptr;
    CHECK(scene.Start() && scene.Logs(5.0, 2.0, 2.0));
    CHECK(scene.Variable("fast").Get<double>() == 5.0);
    CHECK(conversion.edit.Undo());
    CHECK(EditScene::IsSame(conversion.edit.Bytes(), before));
}

// 같은 이음으로 부르는 노드는 모두 사본을 부른다. 이음이 다르면 사본이 따로다.
TEST(ControlRigLocalize_RedirectsTheSameLinks) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene library(env);
    FunctionGraph sibling(library, 2);
    sibling.name = "Sibling";
    sibling.Log(sibling.Get("speed"), "Value");
    sibling.Store();
    FunctionGraph reach(library, 1);
    reach.Join(reach.Call(2));
    reach.Store();
    const TwoRigs functions(library);
    CompileScene scene(env);
    scene.functions = &functions;
    const double numbers[] = {1.0, 2.0};
    scene.AddVariable("fast", RigValueType::Float, false, Span<const double>(numbers, 1));
    scene.AddVariable("slow", RigValueType::Float, false, Span<const double>(numbers + 1, 1));
    const VariableLink fast[] = {{"speed", "fast"}, {"log", "log"}};
    const VariableLink again[] = {{"log", "LOG"}, {"unused", ""}, {"speed", "Fast"}};
    const VariableLink slow[] = {{"speed", "slow"}, {"log", "log"}};
    FunctionGraph own(scene, 5);
    own.name = "Own";
    own.Join(own.Call(1, OtherRig, again));
    own.Store();
    Inner inner(scene, 1);
    inner.Input("Run", "Execution");
    const Guid innerCall = scene.AddTo(inner.graph, ControlRigCallFunctionNodeKey,
                                       CallFunctionProperties(env, FunctionId(2), OtherRig, fast));
    inner.Connect(inner.entry, "Run", innerCall, "Execute");
    const Guid owner = inner.Close(scene.Main());
    Store(scene, inner);
    const Guid first = scene.Call(1, OtherRig, fast);
    const Guid other = scene.Call(1, OtherRig, slow);
    (void)scene.Call(5);
    scene.Connect(scene.lineNode, scene.linePin, owner, "Run");
    REQUIRE(scene.Start() && scene.Logs(1.0, 2.0, 1.0, 1.0));
    Conversion conversion(scene);
    REQUIRE(conversion.Localize(MainGraphId, first));
    CHECK(CountCallsTo(scene, OtherRig) == 1 && CountFunctions(scene, "Reach") == 1);
    CHECK(scene.Start() && scene.Logs(1.0, 2.0, 1.0, 1.0));
    REQUIRE(conversion.Localize(MainGraphId, other));
    CHECK(CountCallsTo(scene, OtherRig) == 0 && CountFunctions(scene, "Reach_1") == 1);
    CHECK(CountFunctions(scene, "Sibling_1") == 1);
    scene.functions = nullptr;
    CHECK(scene.Start() && scene.Logs(1.0, 2.0, 1.0, 1.0));
}

// 셋째 rig의 함수와 이 rig의 함수는 복사하지 않고 부른다.
TEST(ControlRigLocalize_KeepsTheOtherRigs) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene third(env);
    FunctionGraph distant(third, 3);
    distant.SetNumber(distant.Set("c"), "Value", 7.0);
    distant.Store();
    GraphScene library(env);
    FunctionGraph reach(library, 1);
    // 둘째는 그 함수가 더는 쓰지 않는 옛 이음이다. 이을 것이 없어도 된다.
    const VariableLink toThird[] = {{"c", "speed"}, {"gone", "lost"}};
    reach.Join(reach.Call(3, ThirdRig, toThird));
    const VariableLink toMain{"fast", "speed"};
    reach.Join(reach.Call(5, RigAssetId, Span<const VariableLink>(&toMain, 1)));
    reach.Store();
    const TwoRigs functions(library, &third);
    CompileScene scene(env);
    scene.functions = &functions;
    scene.AddVariable("fast", RigValueType::Float);
    FunctionGraph own(scene, 5);
    const Guid add = own.Add("Test.Add");
    own.Connect(own.Get("fast"), "Value", add, "A");
    own.SetNumber(add, "B", 1.0);
    own.Connect(add, "Result", own.Set("fast"), "Value");
    own.Store();
    const VariableLink link{"speed", "fast"};
    const Guid call = scene.Call(1, OtherRig, Span<const VariableLink>(&link, 1));
    scene.Log(scene.Get("fast", RigValueType::Float), "Value");
    REQUIRE(scene.Start() && scene.Logs(8.0));
    Conversion conversion(scene);
    REQUIRE(conversion.Localize(MainGraphId, call));
    CHECK(CountCallsTo(scene, ThirdRig) == 1 && CountCallsTo(scene, Guid{}) == 2);
    CHECK(CountCallsTo(scene, OtherRig) == 0 && scene.document.graphs.Size() == 3);
    CHECK(scene.Start() && scene.Logs(8.0));
}

// 부르는 노드에 적힌 핀이 옛것이면 지금 핀으로 맞춘다.
TEST(ControlRigLocalize_RefreshesTheCall) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene library(env);
    FunctionGraph old(library, 1);
    old.Input(1);
    old.Input(2);
    old.Input(3);
    old.Return();
    old.Store();
    const TwoRigs functions(library);
    CompileScene scene(env);
    scene.functions = &functions;
    const Guid call = scene.Call(1, OtherRig);
    for (const uint64 pin : {1, 2, 3}) {
        scene.SetNumber(call, PinKey(pin), 4.0);
    }

    REQUIRE(scene.Start());
    // 1은 두고 2의 타입을 바꾸고 3을 없애고 4를 더한다.
    CHECK(library.document.graphs.TryRemoveAt(library.document.graphs.Size() - 1));
    FunctionGraph now(library, 1);
    now.Input(1);
    now.Input(2, RigValueType::Vec3);
    now.Input(4);
    now.Output(11);
    now.name = "Now";
    now.Return(11, now.entry, PinKey(1));
    now.Store();
    library.Canonicalize();
    Conversion conversion(scene);
    REQUIRE(conversion.edit.ready && conversion.Localize(MainGraphId, call));
    CHECK(Title(scene, call).View() == "Now");
    CHECK(HasValue(conversion.edit, call, PinKey(1)));
    CHECK(!HasValue(conversion.edit, call, PinKey(2)));
    CHECK(HasPin(conversion.edit, MainGraphId, call, PinKey(4)));
    CHECK(HasPin(conversion.edit, MainGraphId, call, PinKey(11)));
    // 없어진 핀의 값은 고아 핀으로 남는다.
    CHECK(NodeOf(scene, call).retainedPins.Size() == 1);
}

TEST(ControlRigLocalize_Refuses) {
    ToolsEnv env;
    REQUIRE(env.ready);
    enum class Shape : uint8 {
        Variable,
        SiblingVariable,
        Otherwise,
        Sibling,
        Missing,
        NoRig
    };

    for (const Shape shape : {Shape::Variable, Shape::SiblingVariable, Shape::Otherwise,
                              Shape::Sibling, Shape::Missing, Shape::NoRig}) {
        GraphScene library(env);
        FunctionGraph sibling(library, 2);
        FunctionGraph reach(library, 1);
        Guid at;
        Problem problem = Problem::VariableNotLinked;
        if (shape == Shape::Variable) {
            at = reach.Get("lost");
        } else if (shape == Shape::SiblingVariable) {
            reach.Join(reach.Call(2));
            at = sibling.Get("lost");
        } else if (shape == Shape::Otherwise) {
            const VariableLink link{"fast", "speed"};
            at = reach.Join(reach.Call(5, RigAssetId, Span<const VariableLink>(&link, 1)));
            problem = Problem::VariableLinkedOtherwise;
        } else if (shape == Shape::Sibling) {
            at = reach.Join(reach.Call(8));
            problem = Problem::FunctionMissing;
        }

        reach.Store();
        sibling.Store();
        const TwoRigs functions(library);
        CompileScene scene(env);
        scene.functions = &functions;
        const bool isMissing = shape == Shape::Missing;
        const bool isHere = isMissing || shape == Shape::NoRig;
        const VariableLink links[] = {{"speed", "slow"}, {"lost", ""}};
        const Guid call =
            scene.Call(isMissing ? 7 : 1, shape == Shape::NoRig ? ThirdRig : OtherRig, links);
        (void)scene.Compile();
        Conversion conversion(scene);
        REQUIRE(conversion.edit.ready);
        CHECK(conversion.RefusesLocalize(call, isHere ? Problem::FunctionMissing : problem,
                                         isHere ? call : at, isHere ? Guid{} : OtherRig));
    }
}

// 이미 이 문서의 함수거나 부르는 노드가 아니면 오류다.
TEST(ControlRigLocalize_NeedsAForeignCall) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    FunctionGraph own(scene, 1);
    own.Store();
    const Guid call = scene.Call(1);
    const Guid self = scene.Call(1, RigAssetId);
    const Guid log = scene.Log(1.0);
    REQUIRE(scene.Start());
    EditScene edit(scene);
    nodegraph::GraphCommandList commands(env.allocator);
    for (const Guid node : {call, self, log}) {
        CHECK(BuildLocalizeFunctionCommands(edit.mutator.View(), env.Catalog(), RigAssetId, nullptr,
                                            MainGraphId, node, edit.ids, commands)
                  .Error() == ErrorCode::NotFound);
    }

    CHECK(commands.Size() == 0);
}

// 서로 부르는 함수도 끝난다. 사본도 서로 부르므로 컴파일이 그대로 알린다.
TEST(ControlRigLocalize_CopiesCycles) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene library(env);
    FunctionGraph first(library, 1);
    first.Join(first.Call(2));
    first.Store();
    FunctionGraph second(library, 2);
    second.Join(second.Call(1));
    second.Store();
    const TwoRigs functions(library);
    CompileScene scene(env);
    scene.functions = &functions;
    const Guid call = scene.Call(1, OtherRig);
    CHECK(scene.Compile() != ErrorCode::None);
    Conversion conversion(scene);
    REQUIRE(conversion.Localize(MainGraphId, call));
    CHECK(CountCallsTo(scene, OtherRig) == 0 && scene.document.graphs.Size() == 3);
    scene.functions = nullptr;
    CHECK(scene.Compile() != ErrorCode::None);
    CHECK(!scene.diagnostics.items.IsEmpty() &&
          scene.diagnostics.items[0].code == static_cast<uint32>(Code::FunctionCycle));
}

TEST(ControlRigLocalize_AllocationFailures) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene library(env);
    FunctionGraph sibling(library, 2);
    sibling.Store();
    FunctionGraph reach(library, 1);
    reach.Input(1);
    reach.Join(reach.Call(2));
    (void)reach.Get("speed");
    reach.Return();
    reach.Store();
    const TwoRigs functions(library);
    CompileScene scene(env);
    scene.functions = &functions;
    scene.AddVariable("fast", RigValueType::Float);
    const VariableLink link{"speed", "fast"};
    const Guid call = scene.Call(1, OtherRig, Span<const VariableLink>(&link, 1));
    (void)scene.Call(1, OtherRig, Span<const VariableLink>(&link, 1));
    REQUIRE(scene.Start());
    EditScene edit(scene);
    test::NFailAllocator failing(env.allocator);
    const auto build = [&](nodegraph::GraphCommandList& list) noexcept {
        nodegraph::SeededGraphIdSource ids(TestIdSeed, TestAssetId);
        return BuildLocalizeFunctionCommands(edit.mutator.View(), env.Catalog(), RigAssetId,
                                             &functions, MainGraphId, call, ids, list);
    };
    failing.DisableFailure();
    nodegraph::GraphCommandList commands(failing);
    REQUIRE(build(commands));
    const uint64 attempts = failing.Attempts();
    REQUIRE(attempts > 50);
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        nodegraph::GraphCommandList list(failing);
        failing.FailOnAttempt(attempt);
        const auto made = build(list);
        failing.DisableFailure();
        CHECK(!made && made.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(edit.Execute(commands));
    CHECK(CountCallsTo(scene, OtherRig) == 0);
}

// 무작위 그래프의 함수를 다른 rig로 옮겨 놓고 다시 가져온다. 그 뒤로는 다른 rig 없이 규칙과 같다.
TEST(ControlRigLocalize_RandomFunctions) {
    ToolsEnv env;
    REQUIRE(env.ready);
    const VariableLink links[] = {{"v0", "v0"}, {"v1", "v1"}, {"v2", "v2"}, {"log", "log"}};
    uint32 localized = 0;
    for (uint32 seed = 1; seed <= 150; ++seed) {
        RandomGraph graph(env, seed, 8 + seed % 40, 0, 4);
        CompileScene& scene = graph.scene;
        GraphScene library(env);
        Array<nodegraph::Graph>& graphs = scene.document.graphs;
        for (usize index = graphs.Size(); index-- > 0;) {
            if (IsControlRigFunction(graphs[index])) {
                CHECK(library.document.graphs.TryPushBack(Move(graphs[index])));
                CHECK(graphs.TryRemoveAt(index));
            }
        }

        Array<Guid> calls(env.allocator);
        for (nodegraph::GraphNode& node : scene.Main().nodes) {
            if (node.type != env.N(ControlRigCallFunctionNodeKey)) {
                continue;
            }

            Guid function;
            {
                auto reader =
                    Read<ControlRigCallFunctionProperties>(env, node.properties.bytes.View());
                auto called = reader.ReadGuid("function", Guid{});
                REQUIRE(called);
                function = called.Value();
            }

            node.properties.bytes = CallFunctionProperties(env, function, OtherRig, links);
            CHECK(calls.TryPushBack(node.id));
        }

        const TwoRigs functions(library);
        scene.functions = &functions;
        REQUIRE(scene.Compile() == ErrorCode::None);
        Conversion conversion(scene);
        REQUIRE(conversion.edit.ready);
        for (const Guid& call : calls) {
            auto reader = Read<ControlRigCallFunctionProperties>(
                env, NodeOf(scene, call).properties.bytes.View());
            auto rig = reader.ReadGuid("rig", Guid{});
            REQUIRE(rig);
            // 앞의 것과 함께 온 함수다.
            if (rig.Value() == Guid{}) {
                continue;
            }

            REQUIRE(conversion.Localize(MainGraphId, call));
            ++localized;
        }

        CHECK(CountCallsTo(scene, OtherRig) == 0);
        scene.functions = nullptr;
        const ErrorCode compiled = scene.Compile();
        if (compiled != ErrorCode::None) {
            scene.PrintDiagnostics();
        }

        REQUIRE(compiled == ErrorCode::None);
        REQUIRE(scene.Start(scene.diagnostics.items.Size()));
        graph.Evaluate();
        const uint32 failures = scene.Run().failureCount;
        const Span<const double> found = scene.Variable("log").Values<double>();
        bool isSame = failures == graph.probes && found.Size() == graph.log.Size();
        for (usize index = 0; isSame && index < found.Size(); ++index) {
            isSame = found[index] == graph.log[index];
        }

        if (!isSame) {
            printf("  seed %u: %u failures, expected %u\n", seed, failures, graph.probes);
        }

        CHECK(isSame);
    }

    printf("  %u localized\n", localized);
    CHECK(localized > 100);
}

} // namespace rocks::rig_tools_test
