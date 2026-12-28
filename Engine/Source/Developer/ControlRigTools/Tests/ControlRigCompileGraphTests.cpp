#include <ControlRigTools/Tests/ControlRigRandomGraph.h>

#include <ContentHashing/ContentHasher.h>
#include <ControlRig/RigProgramTables.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <TestSupport/NFailAllocator.h>

using namespace rocks;
using namespace rocks::rig_tools_test;

// 그래프 전체에 걸친 성질이다: 무작위 그래프, 결정성, 소스 맵, 접힌 그래프, 할당 실패.

namespace {

constexpr Guid InnerGraphId{0x5249474752415048ull, 2};

// 노드의 id를 모두 바꾸고 문서 안의 차례를 뒤집는다. 뜻은 같다.
void Renumber(GraphScene& scene) noexcept {
    const auto renew = [](Guid& id) noexcept {
        // 홀수를 곱하면 서로 다른 번호는 서로 다르게 남는다.
        id.low = id.low * 0x9E3779B97F4A7C15ull;
    };
    for (nodegraph::GraphNode& node : scene.Main().nodes) {
        renew(node.id);
    }

    for (nodegraph::GraphEdge& edge : scene.Main().edges) {
        renew(edge.fromNode);
        renew(edge.toNode);
    }

    const auto reverse = [](auto& items) noexcept {
        for (usize index = 0; index < items.Size() / 2; ++index) {
            auto& last = items[items.Size() - 1 - index];
            auto moved = Move(items[index]);
            items[index] = Move(last);
            last = Move(moved);
        }
    };
    reverse(scene.Main().nodes);
    reverse(scene.Main().edges);
}

bool AreBytesEqual(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    return left.Size() == right.Size() &&
           ContentHasher::Hash(left.View()) == ContentHasher::Hash(right.View());
}

// 작은 그래프와 큰 그래프를 섞는다. 작은 것은 틀렸을 때 까닭을 찾기 쉽다.
uint32 NodeCount(uint32 seed) noexcept {
    return seed % 4 == 0 ? 220 : 8 + seed % 60;
}

// 실행 줄 하나와 수 하나가 드나드는 접힌 그래프다.
nodegraph::Graph MakeInnerGraph(ToolsEnv& env) noexcept {
    const auto boundary = [&](StringView key, StringView type, nodegraph::PinKind kind) noexcept {
        nodegraph::GraphBoundaryPin pin;
        pin.key = env.N(key);
        pin.type = env.N(type);
        pin.kind = kind;
        return pin;
    };
    nodegraph::Graph inner(env.allocator);
    inner.id = InnerGraphId;
    inner.role = nodegraph::GraphRole::Collapsed;
    CHECK(inner.inputs.TryPushBack(boundary("Run", "Execution", nodegraph::PinKind::Flow)));
    CHECK(inner.inputs.TryPushBack(boundary("Amount", "Float", nodegraph::PinKind::Data)));
    CHECK(inner.outputs.TryPushBack(boundary("Done", "Execution", nodegraph::PinKind::Flow)));
    CHECK(inner.outputs.TryPushBack(boundary("Sum", "Float", nodegraph::PinKind::Data)));
    return inner;
}

} // namespace

namespace {

struct RandomTotals {
    uint32 warned = 0;
    usize logged = 0;
    // 규칙대로면 계산하는데 프로그램은 계산하지 않은 값의 수다.
    uint32 skipped = 0;
};

// 컴파일한 것이 규칙과 같은 값을 적는지다. 디버그 노드를 뺐으면 값을 덜 계산할 수 있다.
void CheckRandomGraphs(uint32 debugPercent, ControlRigDebugNodes debugNodes,
                       RandomTotals& totals) noexcept {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (uint32 seed = 1; seed <= 400; ++seed) {
        RandomGraph graph(env, seed, NodeCount(seed), debugPercent);
        CompileScene& scene = graph.scene;
        scene.debugNodes = debugNodes;
        const ErrorCode compiled = scene.Compile();
        if (compiled != ErrorCode::None) {
            scene.PrintDiagnostics();
        }

        REQUIRE(compiled == ErrorCode::None);
        totals.warned += scene.diagnostics.items.IsEmpty() ? 0 : 1;
        REQUIRE(scene.Start(scene.diagnostics.items.Size()));
        // 두 번 돌아 변수와 결과가 남는 것도 본다.
        for (uint32 turn = 0; turn < 2; ++turn) {
            graph.Evaluate();
            const uint32 failures = scene.Run().failureCount;
            const RigValueSlot written = scene.Variable("log");
            const Span<const double> found = written.Values<double>();
            const bool isCountRight = debugNodes == ControlRigDebugNodes::Keep
                                          ? failures == graph.probes
                                          : failures <= graph.probes;
            bool isSame = isCountRight && found.Size() == graph.log.Size();
            for (usize index = 0; isSame && index < found.Size(); ++index) {
                isSame = found[index] == graph.log[index];
            }

            isSame = isSame && scene.Variable("v0").Get<double>() == graph.VariableValue(0) &&
                     scene.Variable("v2").Get<double>() == graph.VariableValue(2);
            if (!isSame) {
                printf("  seed %u turn %u: %u failures, expected %u\n", seed, turn, failures,
                       graph.probes);
            }

            REQUIRE(isSame);
            totals.logged += found.Size();
            totals.skipped += graph.probes - failures;
            written.Clear();
        }

        if (debugNodes == ControlRigDebugNodes::Remove) {
            REQUIRE(scene.CountNodes("Test.Debug") == 0);
        }
    }
}

} // namespace

// 컴파일한 것이 규칙과 같은 값을 적고, 값을 계산하는 횟수도 같다.
TEST(ControlRigCompile_RandomGraphsFollowTheRules) {
    RandomTotals totals;
    CheckRandomGraphs(0, ControlRigDebugNodes::Keep, totals);
    // 시험이 헛돌지 않았는지 본다.
    CHECK(totals.warned > 50 && totals.logged > 1000);
}

// 디버그 노드를 빼도 남은 노드가 적는 값은 디버그 노드가 있을 때의 규칙 그대로다.
TEST(ControlRigCompile_RemovingDebugNodesKeepsTheResults) {
    RandomTotals kept;
    CheckRandomGraphs(35, ControlRigDebugNodes::Keep, kept);
    CHECK(kept.logged > 500 && kept.skipped == 0);
    RandomTotals removed;
    CheckRandomGraphs(35, ControlRigDebugNodes::Remove, removed);
    CHECK(removed.logged == kept.logged && removed.skipped > 100);
    CHECK(removed.warned < kept.warned);
}

TEST(ControlRigCompile_TheProgramDoesNotDependOnIds) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (uint32 seed = 1; seed <= 60; ++seed) {
        RandomGraph graph(env, seed, NodeCount(seed));
        REQUIRE(graph.scene.Compile() == ErrorCode::None);
        Array<uint8> first(env.allocator);
        REQUIRE(first.TryAppend(graph.scene.bytes.View()));
        REQUIRE(graph.scene.Compile() == ErrorCode::None);
        CHECK(AreBytesEqual(first, graph.scene.bytes));
        Renumber(graph.scene);
        REQUIRE(graph.scene.Compile() == ErrorCode::None);
        CHECK(AreBytesEqual(first, graph.scene.bytes));
    }
}

TEST(ControlRigCompile_SourceMapPointsAtTheNodes) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (uint32 seed = 1; seed <= 40; ++seed) {
        RandomGraph graph(env, seed, NodeCount(seed));
        CompileScene& scene = graph.scene;
        REQUIRE(scene.Compile() == ErrorCode::None);
        CHECK(scene.map.program == ContentHasher::Hash(scene.bytes.View()));
        RigProgramFile file(env.allocator);
        REQUIRE(file.Read(scene.bytes.View(), env.names));
        const RigProgramTables tables = file.Tables();
        REQUIRE(scene.map.nodes.Size() == tables.nodes.Size());
        REQUIRE(scene.map.instructions.Size() == tables.instructions.Size());
        bool matches = true;
        for (usize index = 0; index < tables.nodes.Size(); ++index) {
            const ControlRigSourceNode& source = scene.map.nodes[index];
            matches = matches && source.graph == MainGraphId &&
                      scene.Node(source.node).type == env.N(tables.nodes[index].key);
        }

        // 부르는 명령과 흐름 노드의 명령은 그 노드의 것이다. 끝은 이벤트 노드다.
        for (usize index = 0; index < tables.instructions.Size(); ++index) {
            const RigInstruction& instruction = tables.instructions[index];
            const Guid source = scene.map.instructions[index].node;
            const Name type = scene.Node(source).type;
            switch (instruction.opcode) {
            case RigOpcode::Call:
                matches = matches && source == scene.map.nodes[instruction.first].node;
                break;
            case RigOpcode::End:
                matches = matches && type == env.N(ControlRigForwardNodeKey);
                break;
            case RigOpcode::LoopBegin:
            case RigOpcode::LoopEnd:
                matches = matches && type == env.N(ControlRigForLoopNodeKey);
                break;
            case RigOpcode::JumpIfFalse:
                matches = matches && (type == env.N(ControlRigBranchNodeKey) ||
                                      type == env.N(ControlRigIfNodeKey));
                break;
            default:
                break;
            }
        }

        CHECK(matches);
    }
}

// 접힌 그래프는 편 것과 같다. 진단과 소스 맵은 접힌 그래프 안의 자리를 가리킨다.
TEST(ControlRigCompile_CollapsedGraphs) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const bool isBroken : {false, true}) {
        CompileScene scene(env);
        const Array<uint8> none(env.allocator);
        nodegraph::Graph inner = MakeInnerGraph(env);
        const Guid entry = scene.AddTo(inner, nodegraph::GraphInputNodeTypeName, none);
        const Guid exit = scene.AddTo(inner, nodegraph::GraphOutputNodeTypeName, none);
        const Guid echo = scene.AddTo(inner, "Test.Echo", none);
        const Guid add = scene.AddTo(inner, isBroken ? "Test.Missing" : "Test.Add", none);
        scene.ConnectIn(inner, entry, "Run", echo, "Execute");
        scene.ConnectIn(inner, echo, "Then", exit, "Done");
        scene.ConnectIn(inner, entry, "Amount", echo, "Value");
        scene.ConnectIn(inner, echo, "Result", add, "A");
        scene.ConnectIn(inner, entry, "Amount", add, "B");
        scene.ConnectIn(inner, add, "Result", exit, "Sum");

        const Guid owner = scene.Add(nodegraph::CollapsedNodeTypeName, none);
        inner.ownerNode = owner;
        CHECK(scene.document.graphs.TryPushBack(::rocks::Move(inner)));
        const Guid probe = scene.Add("Test.Probe");
        scene.SetNumber(probe, "Value", 4.0);
        scene.Connect(scene.lineNode, "Then", owner, "Run");
        scene.Connect(probe, "Result", owner, "Amount");
        scene.From(owner, "Done");
        const Guid log = scene.Log(owner, "Sum");
        if (isBroken) {
            CHECK(scene.Compile() == ErrorCode::InvalidArgument);
            REQUIRE(scene.diagnostics.items.Size() == 1);
            CHECK(scene.Has(Code::UnknownNodeType, add));
            CHECK(scene.diagnostics.items[0].graph == InnerGraphId);
            continue;
        }

        REQUIRE(scene.Start());
        CHECK(scene.Run().failureCount == 1);
        CHECK(scene.TakeLog(8.0));
        REQUIRE(scene.map.nodes.Size() == 4);
        CHECK(scene.map.nodes[0] == (ControlRigSourceNode{MainGraphId, probe}));
        CHECK(scene.map.nodes[1] == (ControlRigSourceNode{InnerGraphId, echo}));
        CHECK(scene.map.nodes[2] == (ControlRigSourceNode{InnerGraphId, add}));
        CHECK(scene.map.nodes[3] == (ControlRigSourceNode{MainGraphId, log}));
    }
}

// 접은 노드에 적은 값은 안의 핀에 바로 닿으면 쓰이고, 성분이나 재경유로 가면 말없이 사라지지 않고
// 오류다.
TEST(ControlRigCompile_ValuesOfCollapsedNodes) {
    enum class Route : uint8 {
        Pin,
        Component,
        Reroute
    };

    ToolsEnv env;
    REQUIRE(env.ready);
    for (const Route route : {Route::Pin, Route::Component, Route::Reroute}) {
        for (const bool isWritten : {true, false}) {
            CompileScene scene(env);
            const Array<uint8> none(env.allocator);
            nodegraph::Graph inner = MakeInnerGraph(env);
            const Guid entry = scene.AddTo(inner, nodegraph::GraphInputNodeTypeName, none);
            const Guid exit = scene.AddTo(inner, nodegraph::GraphOutputNodeTypeName, none);
            const bool isPlace = route == Route::Component;
            const Guid step = scene.AddTo(inner, isPlace ? "Test.Place" : "Test.Echo", none);
            const StringView target = isPlace ? "Place.X" : "Value";
            scene.ConnectIn(inner, entry, "Run", step, "Execute");
            scene.ConnectIn(inner, step, "Then", exit, "Done");
            if (route == Route::Reroute) {
                const Guid reroute = scene.AddTo(inner, nodegraph::RerouteNodeTypeName, none);
                scene.ConnectIn(inner, entry, "Amount", reroute, "In");
                scene.ConnectIn(inner, reroute, "Out", step, target);
            } else {
                scene.ConnectIn(inner, entry, "Amount", step, target);
            }

            if (!isPlace) {
                scene.ConnectIn(inner, step, "Result", exit, "Sum");
            }

            const Guid owner = scene.Add(nodegraph::CollapsedNodeTypeName, none);
            inner.ownerNode = owner;
            CHECK(scene.document.graphs.TryPushBack(::rocks::Move(inner)));
            scene.Connect(scene.lineNode, "Then", owner, "Run");
            if (isWritten) {
                scene.SetNumber(owner, "Amount", 5.0);
            }

            scene.From(owner, "Done");
            const Guid log = scene.LogNode();
            if (!isPlace) {
                scene.Connect(owner, "Sum", log, "Value");
            }

            if (isWritten && route != Route::Pin) {
                CHECK(scene.FailsWith(Code::CollapsedInvalid, step, target));
                CHECK(scene.diagnostics.items[0].graph == InnerGraphId);
                continue;
            }

            REQUIRE(scene.Compile() == ErrorCode::None);
            if (!isPlace) {
                REQUIRE(scene.Start());
                CHECK(scene.Logs(isWritten ? 5.0 : 0.0));
            }
        }
    }
}

TEST(ControlRigCompile_ReroutesAreTransparent) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    const Array<uint8> none(env.allocator);
    const Guid line = scene.Add(nodegraph::RerouteNodeTypeName, none);
    const Guid value = scene.Add(nodegraph::RerouteNodeTypeName, none);
    const Guid probe = scene.Add("Test.Probe");
    scene.SetNumber(probe, "Value", 4.0);
    scene.Connect(probe, "Result", value, "In");
    scene.Connect(scene.lineNode, "Then", line, "In");
    scene.From(line, "Out");
    scene.Log(value, "Out");
    scene.Log(value, "Out");
    // 이어지지 않은 재경유에서 오는 것은 이어지지 않은 것과 같다.
    const Guid loose = scene.Add(nodegraph::RerouteNodeTypeName, none);
    scene.SetNumber(scene.Log(loose, "Out"), "Value", 6.0);
    REQUIRE(scene.Start());
    CHECK(scene.Run().failureCount == 1);
    CHECK(scene.TakeLog(4.0, 4.0, 6.0));
}

TEST(ControlRigCompile_NeedsTheCurrentCatalog) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    REQUIRE(scene.Start());
    CHECK(env.nodes.Register(rig_test::PureNode("Test.Late", ProbePins, &EvaluateProbe),
                             ModuleLease()));
    CHECK(scene.Compile() == ErrorCode::NotReady);
    CHECK(scene.diagnostics.items.IsEmpty() && scene.bytes.IsEmpty());
}

namespace {

void CheckAllocationFailures(uint32 debugPercent, ControlRigDebugNodes debugNodes) noexcept {
    ToolsEnv env;
    REQUIRE(env.ready);
    // 갈래, 반복, 고르기, 끼워 넣은 기본값이 모두 있는 것을 고른다.
    RandomGraph graph(env, 7, 24, debugPercent);
    CompileScene& scene = graph.scene;
    scene.debugNodes = debugNodes;
    scene.Connect(scene.Add(ControlRigNamedEventNodeKey, env.EventName("Other")), "Then",
                  scene.Add(ControlRigCallEventNodeKey, env.EventName("More")), "Execute");
    (void)scene.Add(ControlRigNamedEventNodeKey, env.EventName("More"));
    REQUIRE(scene.Compile() == ErrorCode::None);
    Array<uint8> expected(env.allocator);
    REQUIRE(expected.TryAppend(scene.bytes.View()));
    test::NFailAllocator failing(env.allocator);
    failing.DisableFailure();
    REQUIRE(scene.Compile(failing));
    const uint64 attempts = failing.Attempts();
    uint32 failed = 0;
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        failing.FailOnAttempt(attempt);
        const auto compiled = scene.Compile(failing);
        // 배열은 두 배로 늘리지 못하면 딱 맞는 크기로 다시 잡으므로 성공할 수도 있다.
        const bool isExpected = compiled ? AreBytesEqual(expected, scene.bytes)
                                         : compiled.Error() == ErrorCode::OutOfMemory &&
                                               scene.bytes.IsEmpty() && scene.map.nodes.IsEmpty() &&
                                               scene.map.instructions.IsEmpty();
        REQUIRE(isExpected);
        failed += compiled ? 0 : 1;
    }

    CHECK(failed > attempts / 2);
}

} // namespace

TEST(ControlRigCompile_EveryAllocationFailureIsReported) {
    CheckAllocationFailures(0, ControlRigDebugNodes::Keep);
    CheckAllocationFailures(35, ControlRigDebugNodes::Remove);
}
