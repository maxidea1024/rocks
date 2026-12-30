#include <NodeGraph/Tests/NodeGraphMutatorTestSupport.h>
#include <NodeGraphTools/GraphReconnect.h>
#include <TestSupport/Test.h>

// Delete and Reconnect 명령 목록 시험이다(Docs/Design/NodeGraph 11.4.8절 NG5f2 GD-V74): 재경유
// 하나·사슬(지울 순서와 상관없음), Flow 사슬과 순번 출력 끝 덧붙이기, 비통과 노드가 사슬을 끊음,
// m×n 쌍의 결정적 순서와 입력 한도(NotMake), schema 거부(NotMake), 고아 핀(MissingPin), 재경유
// 순환(WouldCycle), 이미 있는 간선은 조용히 건너뜀, Flow 순환·자기 고리에서 끝남, 실행과 undo,
// 호출자 문서 그대로, 없는 그래프·노드(NotFound), hook 오류·None 핀, 중복 id(쌍 없어도), 자리
// 노드 끝(MissingPin).

using namespace rocks;

namespace graph_reconnect_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;

constexpr Guid ReconnectExtraA = Id(50);
constexpr Guid ReconnectExtraB = Id(51);
constexpr Guid ReconnectExtraC = Id(52);
constexpr Guid ReconnectExtraD = Id(53);
constexpr Guid ReconnectMissing = Id(999);

// 표본 주 그래프에 노드와 배치를 더한다.
bool AddSampleNode(TestEnv& env, Sample& sample, Guid id, Name type) noexcept {
    NodeLayout position(env.allocator);
    position.node = id;
    position.position = Vec2(static_cast<float>(id.low) * 10.0f, 40.0f);
    return sample.Main().nodes.TryPushBack(MakeNode(env, id, type)) &&
           sample.layout.graphs[0].graph == SampleMain &&
           sample.layout.graphs[0].nodes.TryPushBack(Move(position));
}

// from → to 간선(toPin 기준)을 찾는다.
GraphEdge* FindEdge(Graph& graph, Guid from, Name fromPin, Guid to, Name toPin) noexcept {
    for (GraphEdge& edge : graph.edges) {
        if (edge.fromNode == from && edge.fromPin == fromPin && edge.toNode == to &&
            edge.toPin == toPin) {
            return &edge;
        }
    }

    return nullptr;
}

bool HasNode(Graph& graph, Guid id) noexcept {
    for (const GraphNode& node : graph.nodes) {
        if (node.id == id) {
            return true;
        }
    }

    return false;
}

Result<void> Build(MutatorEnv& m, Span<const Guid> nodes, GraphReconnectResult& out,
                   Guid graph = SampleMain) noexcept {
    return BuildDeleteAndReconnectCommands(m.sample.document, m.sample.layout, m.env.registry,
                                           graph, nodes, m.env.allocator, out);
}

// index번째 명령이 from → to Connect(requireMake)인가.
bool IsConnect(const GraphReconnectResult& result, usize index, Guid from, Name fromPin, Guid to,
               Name toPin) noexcept {
    if (index >= result.commands.Size()) {
        return false;
    }

    const GraphCommand& command = result.commands.View()[index];
    return command.kind == GraphCommandKind::Connect && command.graph == SampleMain &&
           command.requireMake && command.edge.fromNode == from &&
           command.edge.fromPin == fromPin && command.edge.toNode == to &&
           command.edge.toPin == toPin;
}

// 첫 명령이 nodes(그 순서)를 지우는 RemoveNodes인가.
bool IsRemove(const GraphReconnectResult& result, Span<const Guid> nodes) noexcept {
    if (result.commands.Size() == 0) {
        return false;
    }

    const GraphCommand& command = result.commands.View()[0];
    if (command.kind != GraphCommandKind::RemoveNodes || command.graph != SampleMain ||
        command.nodes.Size() != nodes.Size()) {
        return false;
    }

    for (usize index = 0; index < nodes.Size(); ++index) {
        if (command.nodes[index] != nodes[index]) {
            return false;
        }
    }

    return true;
}

// 진단 하나가 Info·code·아래쪽 끝(node, pin)이고 메시지가 위쪽 끝 핀(prefix — 핀 원문)을 말하는가.
bool IsDiagnostic(const GraphReconnectResult& result, usize index, GraphReconnectCode code,
                  Guid node, Name pin,
                  StringView prefix = "The link from pin Value of graph node ") noexcept {
    if (index >= result.diagnostics.items.Size()) {
        return false;
    }

    const GraphDiagnostic& diagnostic = result.diagnostics.items[index];
    return diagnostic.severity == GraphDiagnosticSeverity::Info &&
           diagnostic.code == static_cast<uint32>(code) && diagnostic.graph == SampleMain &&
           diagnostic.node == node && diagnostic.pin == pin &&
           diagnostic.message.View().StartsWith(prefix);
}

// ParamB.Value → R2.In → R2.Out → Reroute.In(재경유 둘 사슬).
bool PrepareRerouteChain(TestEnv& env, Sample& sample) noexcept {
    GraphEdge* edge = FindEdge(sample.Main(), SampleParamB, env.pinValue, SampleReroute, env.pinIn);
    if (edge == nullptr || !AddSampleNode(env, sample, ReconnectExtraA, env.reroute)) {
        return false;
    }

    edge->toNode = ReconnectExtraA;
    return static_cast<bool>(sample.Main().edges.TryPushBack(
        MakeEdge(ReconnectExtraA, env.pinOut, SampleReroute, env.pinIn)));
}

// StepA.Then → Extra(Sequence).In.
bool PrepareFlowChain(TestEnv& env, Sample& sample) noexcept {
    return AddSampleNode(env, sample, ReconnectExtraA, env.typeSequence) &&
           sample.Main().edges.TryPushBack(
               MakeEdge(SampleStepA, env.pinThen, ReconnectExtraA, env.pinIn, 0));
}

// Multi(통과 쌍 Items → Result — 시험 hook): ParamA·ParamB → Items, Result → D1.A·D2.A.
bool PrepareFanInOut(TestEnv& env, Sample& sample) noexcept {
    return AddSampleNode(env, sample, ReconnectExtraA, env.typeMulti) &&
           AddSampleNode(env, sample, ReconnectExtraB, env.typeAdd) &&
           AddSampleNode(env, sample, ReconnectExtraC, env.typeAdd) &&
           sample.Main().edges.TryPushBack(
               MakeEdge(SampleParamA, env.pinValue, ReconnectExtraA, env.pinItems)) &&
           sample.Main().edges.TryPushBack(
               MakeEdge(SampleParamB, env.pinValue, ReconnectExtraA, env.pinItems)) &&
           sample.Main().edges.TryPushBack(
               MakeEdge(ReconnectExtraA, env.pinResult, ReconnectExtraB, env.pinA)) &&
           sample.Main().edges.TryPushBack(
               MakeEdge(ReconnectExtraA, env.pinResult, ReconnectExtraC, env.pinA));
}

// Multi.Items ← ParamB.Value, Multi.Items ← Reroute.Out(재경유를 지우면 ParamB → Items는 이미
// 있다).
bool PrepareExisting(TestEnv& env, Sample& sample) noexcept {
    return AddSampleNode(env, sample, ReconnectExtraA, env.typeMulti) &&
           sample.Main().edges.TryPushBack(
               MakeEdge(SampleParamB, env.pinValue, ReconnectExtraA, env.pinItems)) &&
           sample.Main().edges.TryPushBack(
               MakeEdge(SampleReroute, env.pinOut, ReconnectExtraA, env.pinItems));
}

// X(Add).Result → R.In, R.Out → X.A(위쪽·아래쪽 끝이 같은 노드).
bool PrepareSameNodeEnds(TestEnv& env, Sample& sample) noexcept {
    return AddSampleNode(env, sample, ReconnectExtraA, env.typeAdd) &&
           AddSampleNode(env, sample, ReconnectExtraB, env.reroute) &&
           sample.Main().edges.TryPushBack(
               MakeEdge(ReconnectExtraA, env.pinResult, ReconnectExtraB, env.pinIn)) &&
           sample.Main().edges.TryPushBack(
               MakeEdge(ReconnectExtraB, env.pinOut, ReconnectExtraA, env.pinA));
}

// Flow 한 쌍과 Data 출력이 섞인 종류 M: StepA.Then → M.In, M.Then → S(Sequence).In, M.Result →
// D(Add).A. M을 지우면 Flow 쌍만 잇고 Data 출력의 간선은 끊긴다.
bool PrepareMixedPassThrough(TestEnv& env, Sample& sample) noexcept {
    const Name type = env.Intern("Test.ReconnectMixed");
    const PinDescriptor pins[] = {InputPin(env.pinIn, TestFlowType, "In", PinKind::Flow),
                                  OutputPin(env.pinThen, TestFlowType, "Then", PinKind::Flow),
                                  OutputPin(env.pinResult, TestFloatType, "Result")};
    NodeTypeDescriptor mixed;
    mixed.type = type;
    mixed.staticPins = pins;
    return env.Register(mixed) && AddSampleNode(env, sample, ReconnectExtraA, type) &&
           AddSampleNode(env, sample, ReconnectExtraB, env.typeSequence) &&
           AddSampleNode(env, sample, ReconnectExtraC, env.typeAdd) &&
           sample.Main().edges.TryPushBack(
               MakeEdge(SampleStepA, env.pinThen, ReconnectExtraA, env.pinIn, 0)) &&
           sample.Main().edges.TryPushBack(
               MakeEdge(ReconnectExtraA, env.pinThen, ReconnectExtraB, env.pinIn)) &&
           sample.Main().edges.TryPushBack(
               MakeEdge(ReconnectExtraA, env.pinResult, ReconnectExtraC, env.pinA));
}

// Reroute.Out → Add.B를 Reroute.Out → Unknown.In(자리 노드 — 핀을 모른다)으로 바꾼다.
bool PreparePlaceholderEnd(TestEnv& env, Sample& sample) noexcept {
    GraphEdge* edge = FindEdge(sample.Main(), SampleReroute, env.pinOut, SampleAdd, env.pinB);
    if (edge == nullptr) {
        return false;
    }

    edge->toNode = SampleUnknown;
    edge->toPin = env.pinIn;
    return true;
}

// Reroute.Out → Add.B를 Reroute.Out → Add.Gone(값 있는 고아 입력 핀)으로 바꾼다.
bool PrepareOrphanEnd(TestEnv& env, Sample& sample) noexcept {
    GraphEdge* edge = FindEdge(sample.Main(), SampleReroute, env.pinOut, SampleAdd, env.pinB);
    if (edge == nullptr) {
        return false;
    }

    edge->toPin = env.pinGone;
    return true;
}

// R1.Out → T(Toggle).In, T.Out → R2.In, R2.Out → R1.In(T가 시험 hook의 통과 노드면 T를 지운 뒤
// R1 → R2가 재경유 순환을 닫는다).
bool PrepareRerouteLoop(TestEnv& env, Sample& sample) noexcept {
    return AddSampleNode(env, sample, ReconnectExtraA, env.reroute) &&
           AddSampleNode(env, sample, ReconnectExtraB, env.reroute) &&
           AddSampleNode(env, sample, ReconnectExtraC, env.typeToggle) &&
           sample.Main().edges.TryPushBack(
               MakeEdge(ReconnectExtraA, env.pinOut, ReconnectExtraC, env.pinIn)) &&
           sample.Main().edges.TryPushBack(
               MakeEdge(ReconnectExtraC, env.pinOut, ReconnectExtraB, env.pinIn)) &&
           sample.Main().edges.TryPushBack(
               MakeEdge(ReconnectExtraB, env.pinOut, ReconnectExtraA, env.pinIn));
}

// Flow 순환 S1(A) ↔ S2(B)와 그 바깥 끝 D(C), 자기 고리 S3(D): A.Then → B.In, B.Then → A.In,
// B.Then → C.In, D.Then → D.In.
bool PrepareFlowLoops(TestEnv& env, Sample& sample) noexcept {
    return AddSampleNode(env, sample, ReconnectExtraA, env.typeSequence) &&
           AddSampleNode(env, sample, ReconnectExtraB, env.typeSequence) &&
           AddSampleNode(env, sample, ReconnectExtraC, env.typeSequence) &&
           AddSampleNode(env, sample, ReconnectExtraD, env.typeSequence) &&
           sample.Main().edges.TryPushBack(
               MakeEdge(ReconnectExtraA, env.pinThen, ReconnectExtraB, env.pinIn, 0)) &&
           sample.Main().edges.TryPushBack(
               MakeEdge(ReconnectExtraB, env.pinThen, ReconnectExtraA, env.pinIn, 0)) &&
           sample.Main().edges.TryPushBack(
               MakeEdge(ReconnectExtraB, env.pinThen, ReconnectExtraC, env.pinIn, 1)) &&
           sample.Main().edges.TryPushBack(
               MakeEdge(ReconnectExtraD, env.pinThen, ReconnectExtraD, env.pinIn, 0));
}

TEST(GraphReconnect_RerouteRunAndUndo) {
    TestEnv env;
    REQUIRE(env.ready);
    MutatorEnv m(env);
    REQUIRE(m.ready);
    const Array<uint8> before = m.Bytes();

    GraphReconnectResult result(env.allocator);
    const Guid doomed[] = {SampleReroute};
    REQUIRE(Build(m, doomed, result));
    // 호출자 문서는 그대로다(시험 실행은 사본에서).
    CHECK(SameBytes(m.Bytes(), before));
    REQUIRE(result.commands.Size() == 2);
    CHECK(IsRemove(result, doomed));
    CHECK(IsConnect(result, 1, SampleParamB, env.pinValue, SampleAdd, env.pinB));
    CHECK(result.diagnostics.items.IsEmpty());

    auto patch = m.Run(result.commands);
    REQUIRE(patch);
    CHECK(!HasNode(m.sample.Main(), SampleReroute));
    CHECK(FindEdge(m.sample.Main(), SampleParamB, env.pinValue, SampleAdd, env.pinB) != nullptr);
    // undo 하나로 지우기와 다시 잇기가 함께 돌아간다.
    REQUIRE(m.mutator.Undo(TestSource, patch.Value()));
    CHECK(SameBytes(m.Bytes(), before));
}

TEST(GraphReconnect_RerouteChainOrderFree) {
    TestEnv env;
    REQUIRE(env.ready);
    MutatorEnv first(env, &PrepareRerouteChain);
    MutatorEnv second(env, &PrepareRerouteChain);
    REQUIRE(first.ready);
    REQUIRE(second.ready);

    GraphReconnectResult forward(env.allocator);
    GraphReconnectResult backward(env.allocator);
    const Guid ab[] = {SampleReroute, ReconnectExtraA};
    const Guid ba[] = {ReconnectExtraA, SampleReroute};
    REQUIRE(Build(first, ab, forward));
    REQUIRE(Build(second, ba, backward));
    REQUIRE(forward.commands.Size() == 2);
    REQUIRE(backward.commands.Size() == 2);
    CHECK(IsConnect(forward, 1, SampleParamB, env.pinValue, SampleAdd, env.pinB));
    CHECK(IsConnect(backward, 1, SampleParamB, env.pinValue, SampleAdd, env.pinB));

    REQUIRE(first.Run(forward.commands));
    REQUIRE(second.Run(backward.commands));
    CHECK(SameBytes(first.Bytes(), second.Bytes()));
}

TEST(GraphReconnect_FlowChainAppendsOrdered) {
    TestEnv env;
    REQUIRE(env.ready);
    MutatorEnv m(env, &PrepareFlowChain);
    REQUIRE(m.ready);

    GraphReconnectResult result(env.allocator);
    const Guid doomed[] = {SampleStepA};
    REQUIRE(Build(m, doomed, result));
    REQUIRE(result.commands.Size() == 2);
    CHECK(IsConnect(result, 1, SampleSequence, env.pinThen, ReconnectExtraA, env.pinIn));
    REQUIRE(m.Run(result.commands));

    // 순번 출력에는 끝(이미 있는 StepB 뒤)에 붙는다.
    const GraphEdge* stepB =
        FindEdge(m.sample.Main(), SampleSequence, env.pinThen, SampleStepB, env.pinIn);
    const GraphEdge* extra =
        FindEdge(m.sample.Main(), SampleSequence, env.pinThen, ReconnectExtraA, env.pinIn);
    REQUIRE(stepB != nullptr);
    REQUIRE(extra != nullptr);
    CHECK(extra->order > stepB->order);
}

TEST(GraphReconnect_NonPassThroughCutsChain) {
    TestEnv env;
    REQUIRE(env.ready);
    MutatorEnv m(env);
    REQUIRE(m.ready);

    // Add는 통과 핀이 없다 — Reroute의 아래쪽 끝 Add.B가 지울 집합 안이라 끝이 없다.
    GraphReconnectResult result(env.allocator);
    const Guid doomed[] = {SampleReroute, SampleAdd};
    REQUIRE(Build(m, doomed, result));
    REQUIRE(result.commands.Size() == 1);
    CHECK(IsRemove(result, doomed));
    CHECK(result.diagnostics.items.IsEmpty());

    // 통과 핀 없는 노드만 지우면 지우기만이다.
    const Guid param[] = {SampleParamA};
    REQUIRE(Build(m, param, result));
    REQUIRE(result.commands.Size() == 1);
    CHECK(IsRemove(result, param));
    REQUIRE(m.Run(result.commands));
    CHECK(!HasNode(m.sample.Main(), SampleParamA));
}

TEST(GraphReconnect_FanInOutOrderAndInputLimit) {
    TestEnv env;
    REQUIRE(env.ready);
    MutatorEnv m(env, &PrepareFanInOut);
    REQUIRE(m.ready);
    env.schema.passThroughType = env.typeMulti;
    env.schema.passThroughPins = PassThroughPair{env.pinItems, env.pinResult};

    // 위쪽 끝(Items 입력 간선 순서) × 아래쪽 끝(Result 출력 간선 순서): ParamA → D1·D2는 잇고,
    // ParamB → D1·D2는 입력 A가 이미 찼다(Make 아님).
    GraphReconnectResult result(env.allocator);
    const Guid doomed[] = {ReconnectExtraA};
    REQUIRE(Build(m, doomed, result));
    REQUIRE(result.commands.Size() == 3);
    CHECK(IsConnect(result, 1, SampleParamA, env.pinValue, ReconnectExtraB, env.pinA));
    CHECK(IsConnect(result, 2, SampleParamA, env.pinValue, ReconnectExtraC, env.pinA));
    REQUIRE(result.diagnostics.items.Size() == 2);
    CHECK(IsDiagnostic(result, 0, GraphReconnectCode::NotMake, ReconnectExtraB, env.pinA));
    CHECK(IsDiagnostic(result, 1, GraphReconnectCode::NotMake, ReconnectExtraC, env.pinA));

    // 같은 입력이면 같은 목록이다(out은 먼저 비운다).
    GraphReconnectResult again(env.allocator);
    REQUIRE(Build(m, doomed, again));
    REQUIRE(Build(m, doomed, again));
    REQUIRE(again.commands.Size() == 3);
    CHECK(IsConnect(again, 1, SampleParamA, env.pinValue, ReconnectExtraB, env.pinA));
    CHECK(IsConnect(again, 2, SampleParamA, env.pinValue, ReconnectExtraC, env.pinA));
    CHECK(again.diagnostics.items.Size() == 2);
    REQUIRE(m.Run(result.commands));
}

TEST(GraphReconnect_SchemaDenied) {
    TestEnv env;
    REQUIRE(env.ready);
    MutatorEnv m(env);
    REQUIRE(m.ready);
    env.schema.connect = TestConnect::Deny;

    GraphReconnectResult result(env.allocator);
    const Guid doomed[] = {SampleReroute};
    REQUIRE(Build(m, doomed, result));
    REQUIRE(result.commands.Size() == 1);
    CHECK(IsRemove(result, doomed));
    REQUIRE(result.diagnostics.items.Size() == 1);
    CHECK(IsDiagnostic(result, 0, GraphReconnectCode::NotMake, SampleAdd, env.pinB));
    env.schema.connect = TestConnect::Default;
}

TEST(GraphReconnect_OrphanEndAndExistingEdge) {
    TestEnv env;
    REQUIRE(env.ready);
    {
        MutatorEnv m(env, &PrepareOrphanEnd);
        REQUIRE(m.ready);
        GraphReconnectResult result(env.allocator);
        const Guid doomed[] = {SampleReroute};
        REQUIRE(Build(m, doomed, result));
        REQUIRE(result.commands.Size() == 1);
        REQUIRE(result.diagnostics.items.Size() == 1);
        CHECK(IsDiagnostic(result, 0, GraphReconnectCode::MissingPin, SampleAdd, env.pinGone));
    }

    {
        // ParamB → Items는 이미 있다 — 진단 없이 건너뛴다.
        MutatorEnv m(env, &PrepareExisting);
        REQUIRE(m.ready);
        GraphReconnectResult result(env.allocator);
        const Guid doomed[] = {SampleReroute};
        REQUIRE(Build(m, doomed, result));
        REQUIRE(result.commands.Size() == 2);
        CHECK(IsConnect(result, 1, SampleParamB, env.pinValue, SampleAdd, env.pinB));
        CHECK(result.diagnostics.items.IsEmpty());
    }
}

TEST(GraphReconnect_RerouteCycle) {
    TestEnv env;
    REQUIRE(env.ready);
    MutatorEnv m(env, &PrepareRerouteLoop);
    REQUIRE(m.ready);
    env.schema.passThroughType = env.typeToggle;
    env.schema.passThroughPins = PassThroughPair{env.pinIn, env.pinOut};

    GraphReconnectResult result(env.allocator);
    const Guid doomed[] = {ReconnectExtraC};
    REQUIRE(Build(m, doomed, result));
    REQUIRE(result.commands.Size() == 1);
    REQUIRE(result.diagnostics.items.Size() == 1);
    CHECK(IsDiagnostic(result, 0, GraphReconnectCode::WouldCycle, ReconnectExtraB, env.pinIn,
                       "The link from pin Out of graph node "));
}

TEST(GraphReconnect_FlowLoopsEnd) {
    TestEnv env;
    REQUIRE(env.ready);
    MutatorEnv m(env, &PrepareFlowLoops);
    REQUIRE(m.ready);

    // S1 ↔ S2 순환: 위쪽 끝이 없어 쌍이 없다(S2 → D 아래쪽 끝만 있다). 자기 고리 S3도 끝난다.
    GraphReconnectResult result(env.allocator);
    const Guid loop[] = {ReconnectExtraA, ReconnectExtraB};
    REQUIRE(Build(m, loop, result));
    REQUIRE(result.commands.Size() == 1);
    CHECK(IsRemove(result, loop));
    const Guid self[] = {ReconnectExtraD};
    REQUIRE(Build(m, self, result));
    REQUIRE(result.commands.Size() == 1);
    CHECK(IsRemove(result, self));
    CHECK(result.diagnostics.items.IsEmpty());
}

TEST(GraphReconnect_Errors) {
    TestEnv env;
    REQUIRE(env.ready);
    MutatorEnv m(env);
    REQUIRE(m.ready);

    GraphReconnectResult result(env.allocator);
    const Guid reroute[] = {SampleReroute};
    auto noGraph = Build(m, reroute, result, ReconnectMissing);
    REQUIRE(!noGraph);
    CHECK(noGraph.Error() == ErrorCode::NotFound);
    const Guid missing[] = {SampleReroute, ReconnectMissing};
    auto noNode = Build(m, missing, result);
    REQUIRE(!noNode);
    CHECK(noNode.Error() == ErrorCode::NotFound);

    // hook 오류는 그대로 올라온다.
    env.schema.passThroughError = ErrorCode::OutOfMemory;
    auto failed = Build(m, reroute, result);
    REQUIRE(!failed);
    CHECK(failed.Error() == ErrorCode::OutOfMemory);
    env.schema.passThroughError = ErrorCode::None;

    // 중복 id는 쌍이 있든 없든 시험 실행의 RemoveNodes가 거부한다.
    const Guid twice[] = {SampleReroute, SampleReroute};
    auto duplicated = Build(m, twice, result);
    REQUIRE(!duplicated);
    CHECK(duplicated.Error() == ErrorCode::InvalidArgument);
    const Guid paramTwice[] = {SampleParamA, SampleParamA};
    auto plain = Build(m, paramTwice, result);
    REQUIRE(!plain);
    CHECK(plain.Error() == ErrorCode::InvalidArgument);

    // hook이 None 핀을 준 통과 쌍은 계약 위반이다(모든 출력으로 퍼지지 않게 거부).
    env.schema.passThroughType = env.typeToggle;
    env.schema.passThroughPins = PassThroughPair{env.pinIn, Name()};
    const Guid toggle[] = {SampleToggle};
    auto none = Build(m, toggle, result);
    REQUIRE(!none);
    CHECK(none.Error() == ErrorCode::InvalidArgument);
    env.schema.passThroughType = Name();
}

// 위쪽·아래쪽 끝이 같은 노드면 schema 판정(기본은 같은 노드 Deny)에 따라 NotMake다.
TEST(GraphReconnect_SameNodeEnds) {
    TestEnv env;
    REQUIRE(env.ready);
    MutatorEnv m(env, &PrepareSameNodeEnds);
    REQUIRE(m.ready);

    GraphReconnectResult result(env.allocator);
    const Guid doomed[] = {ReconnectExtraB};
    REQUIRE(Build(m, doomed, result));
    REQUIRE(result.commands.Size() == 1);
    REQUIRE(result.diagnostics.items.Size() == 1);
    CHECK(IsDiagnostic(result, 0, GraphReconnectCode::NotMake, ReconnectExtraA, env.pinA,
                       "The link from pin Result of graph node "));
}

// 통과 핀 노드의 비통과 출력(Data Result)에서 나간 간선은 다시 잇지 않는다.
TEST(GraphReconnect_NonPassThroughOutputCut) {
    TestEnv env;
    REQUIRE(env.ready);
    MutatorEnv m(env, &PrepareMixedPassThrough);
    REQUIRE(m.ready);

    GraphReconnectResult result(env.allocator);
    const Guid doomed[] = {ReconnectExtraA};
    REQUIRE(Build(m, doomed, result));
    REQUIRE(result.commands.Size() == 2);
    CHECK(IsConnect(result, 1, SampleStepA, env.pinThen, ReconnectExtraB, env.pinIn));
    CHECK(result.diagnostics.items.IsEmpty());
    REQUIRE(m.Run(result.commands));
    CHECK(FindEdge(m.sample.Main(), SampleStepA, env.pinThen, ReconnectExtraB, env.pinIn) !=
          nullptr);
}

// 아래쪽 끝이 자리 노드(등록되지 않은 종류)면 MissingPin 진단이고 지우기는 된다.
TEST(GraphReconnect_PlaceholderEnd) {
    TestEnv env;
    REQUIRE(env.ready);
    MutatorEnv m(env, &PreparePlaceholderEnd);
    REQUIRE(m.ready);

    GraphReconnectResult result(env.allocator);
    const Guid doomed[] = {SampleReroute};
    REQUIRE(Build(m, doomed, result));
    REQUIRE(result.commands.Size() == 1);
    REQUIRE(result.diagnostics.items.Size() == 1);
    CHECK(IsDiagnostic(result, 0, GraphReconnectCode::MissingPin, SampleUnknown, env.pinIn));
    REQUIRE(m.Run(result.commands));
    CHECK(!HasNode(m.sample.Main(), SampleReroute));
}

} // namespace graph_reconnect_tests_file
