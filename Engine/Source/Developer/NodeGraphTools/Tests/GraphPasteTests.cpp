#include "GraphToolsTestSupport.h"

#include <Base/InitializerList.h>
#include <NodeGraphTools/GraphPaste.h>

// 복사·붙여넣기 시험이다(Docs/Design/NodeGraph 9.4절, 13절 GT5): id 재발급·간선 재연결·위치
// 이동·주석, undo 1개, 같은 seed면 같은 바이트, 텍스트를 거친 왕복, 다른 도메인 거부, 노드 판정
// 진단(미해석·버전·속성·복제 불가·문서당 하나·schema 거부), 자리 노드 바이트 보존, 바깥 간선 정책,
// 값 없는 고아 핀 정리, 복사 오류.
using namespace rocks;
namespace graph_paste_tests_file {

using namespace rocks::nodegraph_tools_test;

constexpr uint64 PasteSeed = 0x5041535445ull;
constexpr Guid SourceAsset{0x5ADE, 1};
constexpr Guid OtherAsset{0x5ADE, 2};

const Graph& GraphOf(Sample& sample, Guid id) noexcept {
    for (const Graph& graph : sample.document.graphs) {
        if (graph.id == id) {
            return graph;
        }
    }

    return sample.document.graphs[0];
}

const GraphNode* FindNode(const Graph& graph, Guid id) noexcept {
    for (const GraphNode& node : graph.nodes) {
        if (node.id == id) {
            return &node;
        }
    }

    return nullptr;
}

Guid MappedNode(const GraphPasteResult& result, Guid from) noexcept {
    for (const GraphIdMapping& mapping : result.nodes) {
        if (mapping.from == from) {
            return mapping.to;
        }
    }

    return Guid{};
}

bool HasCode(const GraphPasteResult& result, GraphPasteCode code, Guid node) noexcept {
    for (const GraphDiagnostic& diagnostic : result.diagnostics.items) {
        if (diagnostic.code == static_cast<uint32>(code) && diagnostic.node == node &&
            diagnostic.severity == GraphDiagnosticSeverity::Warning) {
            return true;
        }
    }

    return false;
}

// Sequence·StepA·StepB와 주석을 복사해 하위 그래프에 붙인다.
struct SequencePaste {
    explicit SequencePaste(ToolsEnv& tools) noexcept
        : m(tools.env), fragment(tools.env.allocator), result(tools.env.allocator),
          ids(PasteSeed, SourceAsset) {
        const Guid selected[] = {SampleSequence, SampleStepA, SampleStepB};
        const Guid comments[] = {SampleComment};
        ready =
            m.ready && CopyGraphFragment(m.sample.document, &m.sample.layout, tools.env.registry,
                                         SampleMain, Span<const Guid>(selected, 3),
                                         Span<const Guid>(comments, 1), SourceAsset, fragment);
        GraphPasteOptions options;
        options.targetAsset = SourceAsset;
        options.graph = SampleCollapsed;
        options.position = Vec2(500, 600);
        ready = ready && BuildPasteCommands(fragment, m.sample.document, tools.env.registry,
                                            options, ids, result);
    }

    MutatorEnv m;
    GraphFragment fragment;
    GraphPasteResult result;
    SeededGraphIdSource ids;
    bool ready = false;
};

TEST(GraphPaste_CopyPasteRoundTrip) {
    ToolsEnv tools;
    REQUIRE(tools.ready);
    SequencePaste paste(tools);
    REQUIRE(paste.ready);
    CHECK(paste.fragment.nodes.Size() == 3 && paste.fragment.edges.Size() == 2 &&
          paste.fragment.externalEdges.IsEmpty() && paste.fragment.comments.Size() == 1);
    CHECK(paste.result.diagnostics.items.IsEmpty());
    REQUIRE(paste.result.nodes.Size() == 3 && paste.result.comments.Size() == 1);
    MutatorEnv& m = paste.m;
    const Array<uint8> before = m.Bytes();
    auto patch = m.Run(paste.result.commands);
    REQUIRE(patch);

    // 새 id로 옮겨졌고 순번이 원래대로다(StepA 0, StepB 1). 원래 노드는 그대로다.
    const Graph& inner = GraphOf(m.sample, SampleCollapsed);
    const Guid sequence = MappedNode(paste.result, SampleSequence);
    const Guid stepA = MappedNode(paste.result, SampleStepA);
    const Guid stepB = MappedNode(paste.result, SampleStepB);
    REQUIRE(FindNode(inner, sequence) && FindNode(inner, stepA) && FindNode(inner, stepB));
    CHECK(!(sequence == SampleSequence) && FindNode(m.sample.Main(), SampleSequence));
    uint32 found = 0;
    for (const GraphEdge& edge : inner.edges) {
        if (edge.fromNode == sequence) {
            CHECK((edge.toNode == stepA && edge.order == 0) ||
                  (edge.toNode == stepB && edge.order == 1));
            ++found;
        }
    }

    CHECK(found == 2);

    // 붙인 노드·주석의 왼쪽 위가 붙이는 위치다.
    float minX = NumericLimits<float>::Max();
    float minY = NumericLimits<float>::Max();
    for (const GraphLayout& graph : m.sample.layout.graphs) {
        if (!(graph.graph == SampleCollapsed)) {
            continue;
        }

        for (const NodeLayout& node : graph.nodes) {
            if (node.node == sequence || node.node == stepA || node.node == stepB) {
                minX = node.position.x < minX ? node.position.x : minX;
                minY = node.position.y < minY ? node.position.y : minY;
            }
        }

        REQUIRE(graph.comments.Size() == 1);
        CHECK(graph.comments[0].id == paste.result.comments[0].to);
        minX = graph.comments[0].position.x < minX ? graph.comments[0].position.x : minX;
        minY = graph.comments[0].position.y < minY ? graph.comments[0].position.y : minY;
    }

    CHECK(minX == 500.0f && minY == 600.0f);
    REQUIRE(m.mutator.Undo(TestSource, patch.Value()));
    CHECK(SameBytes(m.Bytes(), before));
    REQUIRE(m.mutator.Redo(TestSource, patch.Value()));
    const Array<uint8> after = m.Bytes();

    // 같은 seed·조각·문서면 같은 바이트다.
    SequencePaste again(tools);
    REQUIRE(again.ready);
    REQUIRE(again.m.Run(again.result.commands));
    CHECK(SameBytes(again.m.Bytes(), after));

    // 텍스트를 거쳐도 같다.
    StringBuilder<> text(tools.env.allocator);
    REQUIRE(WriteGraphFragmentJson(tools.context, paste.fragment, {}, text));
    GraphFragment read(tools.env.allocator);
    GraphTextDiagnostics diagnostics(tools.env.allocator);
    REQUIRE(ReadGraphFragmentJson(tools.context, text.View(), read, diagnostics));
    MutatorEnv viaText(tools.env);
    REQUIRE(viaText.ready);
    SeededGraphIdSource ids(PasteSeed, SourceAsset);
    GraphPasteOptions options;
    options.targetAsset = SourceAsset;
    options.graph = SampleCollapsed;
    options.position = Vec2(500, 600);
    GraphPasteResult fromText(tools.env.allocator);
    REQUIRE(BuildPasteCommands(read, viaText.sample.document, tools.env.registry, options, ids,
                               fromText));
    REQUIRE(viaText.Run(fromText.commands));
    CHECK(SameBytes(viaText.Bytes(), after));
}

// 노드 판정 진단과 자리 노드 보존, 다른 도메인·없는 그래프.
TEST(GraphPaste_NodeDecisions) {
    ToolsEnv tools;
    REQUIRE(tools.ready);
    TestEnv& env = tools.env;
    NodeTypeDescriptor single;
    single.type = env.Intern("Test.Single");
    single.capabilities = DefaultNodeCapabilities | NodeCapabilities::SinglePerDocument;
    NodeTypeDescriptor noCopy;
    noCopy.type = env.Intern("Test.NoCopy");
    noCopy.capabilities = NodeCapabilities::CanDelete;
    REQUIRE(env.registry.RegisterNodeType(env.domain, single, ModuleLease()));
    REQUIRE(env.registry.RegisterNodeType(env.domain, noCopy, ModuleLease()));
    env.schema.deniedPasteType = env.typeToggle;
    MutatorEnv m(env);
    REQUIRE(m.ready);

    GraphFragment fragment(env.allocator);
    fragment.domain = env.domain;
    fragment.sourceGraph = SampleMain;
    const auto add = [&](GraphNode node) noexcept {
        auto entry = fragment.nodes.TryEmplaceBack(env.allocator);
        if (!entry) {
            return static_cast<GraphFragmentNode*>(nullptr);
        }

        entry.Value()->layout.node = node.id;
        entry.Value()->node = Move(node);
        return entry.Value();
    };

    GraphFragmentNode* unresolved = add(MakeNode(env, Id(70), env.typeAdd));
    REQUIRE(unresolved && unresolved->unresolvedType.TryAssign("Gone.Type"));
    REQUIRE(add(MakeNode(env, Id(71), env.typeAdd)));
    REQUIRE(add(MakeNode(env, Id(72), env.typeAdd, 2)));
    GraphNode badParam = MakeNode(env, Id(73), env.typeParam, TestParamVersion);
    REQUIRE(FillRecord(badParam.properties.bytes, TestValueStruct, 1, 1));
    REQUIRE(add(Move(badParam)));
    REQUIRE(add(MakeNode(env, Id(74), noCopy.type)));
    REQUIRE(add(MakeNode(env, Id(75), single.type)));
    REQUIRE(add(MakeNode(env, Id(76), single.type)));
    REQUIRE(add(MakeNode(env, Id(77), env.typeToggle)));
    GraphNode placeholder = MakeNode(env, Id(78), env.typeUnknown, 9);
    REQUIRE(FillRecord(placeholder.properties.bytes, TestValueStruct, 5, 55));
    REQUIRE(add(Move(placeholder)));
    REQUIRE(fragment.edges.TryPushBack(MakeEdge(Id(70), env.pinResult, Id(71), env.pinA)));

    SeededGraphIdSource ids(PasteSeed, SourceAsset);
    GraphPasteOptions options;
    options.graph = SampleMain;
    GraphPasteResult result(env.allocator);
    REQUIRE(BuildPasteCommands(fragment, m.sample.document, env.registry, options, ids, result));
    CHECK(HasCode(result, GraphPasteCode::UnresolvedProperties, Id(70)));
    CHECK(HasCode(result, GraphPasteCode::EdgeDropped, Id(70)));
    CHECK(HasCode(result, GraphPasteCode::TypeVersion, Id(72)));
    CHECK(HasCode(result, GraphPasteCode::PropertiesSchema, Id(73)));
    CHECK(HasCode(result, GraphPasteCode::CannotDuplicate, Id(74)));
    CHECK(HasCode(result, GraphPasteCode::SinglePerDocument, Id(76)));
    CHECK(HasCode(result, GraphPasteCode::PasteDenied, Id(77)));
    CHECK(result.diagnostics.items.Size() == 7);
    REQUIRE(result.nodes.Size() == 3);
    REQUIRE(m.Run(result.commands));
    const GraphNode* pasted = FindNode(m.sample.Main(), MappedNode(result, Id(78)));
    REQUIRE(pasted);
    GraphNode expected = MakeNode(env, Id(78), env.typeUnknown, 9);
    REQUIRE(FillRecord(expected.properties.bytes, TestValueStruct, 5, 55));
    CHECK(pasted->typeSchemaVersion == 9 &&
          SameBytes(pasted->properties.bytes, expected.properties.bytes));

    // 다른 도메인은 전체 거부, 없는 대상 그래프는 NotFound다.
    fragment.domain = env.Intern("Other");
    auto domain =
        BuildPasteCommands(fragment, m.sample.document, env.registry, options, ids, result);
    CHECK(!domain && domain.Error() == ErrorCode::InvalidArgument);
    fragment.domain = env.domain;
    options.graph = Id(99);
    auto graph =
        BuildPasteCommands(fragment, m.sample.document, env.registry, options, ids, result);
    CHECK(!graph && graph.Error() == ErrorCode::NotFound);
}

// 바깥 간선은 같은 에셋이고 schema가 허락하며 판정이 Make일 때만 다시 잇는다.
TEST(GraphPaste_ExternalEdges) {
    ToolsEnv tools;
    REQUIRE(tools.ready);
    TestEnv& env = tools.env;
    MutatorEnv m(env);
    REQUIRE(m.ready);
    GraphFragment fragment(env.allocator);
    const Guid selected[] = {SampleAdd};
    REQUIRE(CopyGraphFragment(m.sample.document, &m.sample.layout, env.registry, SampleMain,
                              Span<const Guid>(selected, 1), Span<const Guid>(), SourceAsset,
                              fragment));
    REQUIRE(fragment.externalEdges.Size() == 3);

    const auto paste = [&](Guid target, bool reconnect, GraphPasteResult& result) noexcept {
        env.schema.reconnectExternal = reconnect;
        SeededGraphIdSource ids(PasteSeed, SourceAsset);
        GraphPasteOptions options;
        options.targetAsset = target;
        options.graph = SampleMain;
        return static_cast<bool>(
            BuildPasteCommands(fragment, m.sample.document, env.registry, options, ids, result));
    };

    // 같은 에셋·허락: ParamA.Value → A, Reroute.Out → B는 잇고, Toggle.In은 입력이 차 있어(바꾸기
    // 판정) 끊는다.
    GraphPasteResult same(env.allocator);
    REQUIRE(paste(SourceAsset, true, same));
    uint32 connects = 0;
    for (const GraphCommand& command : same.commands.View()) {
        connects += command.kind == GraphCommandKind::Connect ? 1u : 0u;
    }

    CHECK(connects == 2);
    CHECK(same.diagnostics.items.Size() == 1 &&
          same.diagnostics.items[0].code ==
              static_cast<uint32>(GraphPasteCode::ExternalEdgeDropped));
    auto patch = m.Run(same.commands);
    REQUIRE(patch);
    const Guid pasted = MappedNode(same, SampleAdd);
    uint32 incoming = 0;
    for (const GraphEdge& edge : m.sample.Main().edges) {
        incoming += edge.toNode == pasted ? 1u : 0u;
    }

    CHECK(incoming == 2);
    REQUIRE(m.mutator.Undo(TestSource, patch.Value()));

    // 다른 에셋이거나 schema가 허락하지 않으면 모두 끊는다.
    GraphPasteResult other(env.allocator);
    REQUIRE(paste(OtherAsset, true, other));
    CHECK(other.diagnostics.items.Size() == 3);
    GraphPasteResult denied(env.allocator);
    REQUIRE(paste(SourceAsset, false, denied));
    CHECK(denied.diagnostics.items.Size() == 3);
    env.schema.reconnectExternal = false;
}

// 경계 노드는 따로 고르면 복사에서 빠진다(10.1절). 접힌 노드는 자기 그래프와 함께 복사된다
// (10.2절). 그 그래프의 경계 노드는 그래프와 함께 간다.
TEST(GraphPaste_ExcludesBoundaryNodes) {
    ToolsEnv tools;
    REQUIRE(tools.ready);
    TestEnv& env = tools.env;
    MutatorEnv m(env);
    REQUIRE(m.ready);
    GraphFragment fragment(env.allocator);
    const Guid main[] = {SampleCollapsedNode, SampleAdd};
    REQUIRE(CopyGraphFragment(m.sample.document, &m.sample.layout, env.registry, SampleMain,
                              Span<const Guid>(main, 2), Span<const Guid>(), SourceAsset,
                              fragment));
    REQUIRE(fragment.nodes.Size() == 2);
    CHECK(fragment.nodes[0].node.id == SampleAdd);
    CHECK(fragment.nodes[1].node.id == SampleCollapsedNode);
    REQUIRE(fragment.graphs.Size() == 1);
    CHECK(fragment.graphs[0].id == SampleCollapsed);
    CHECK(fragment.graphs[0].ownerNode == SampleCollapsedNode);
    CHECK(fragment.graphs[0].nodes.Size() == 3);

    GraphFragment inner(env.allocator);
    const Guid boundary[] = {SampleInnerInput, SampleInnerOutput, SampleInner};
    REQUIRE(CopyGraphFragment(m.sample.document, &m.sample.layout, env.registry, SampleCollapsed,
                              Span<const Guid>(boundary, 3), Span<const Guid>(), SourceAsset,
                              inner));
    REQUIRE(inner.nodes.Size() == 1);
    CHECK(inner.nodes[0].node.id == SampleInner);
    CHECK(inner.graphs.IsEmpty());
}

// 복사를 거치지 않은 조각(손으로 고친 클립보드 텍스트 등)에 따로 고른 경계 노드나 그래프가 없는
// 접힌 노드가 들어 있어도 붙여넣기는 그 노드와 간선을 뺀다. 경계 노드는 CannotDuplicate, 접힌
// 노드는 SubgraphInvalid다. 주 그래프와 하위 그래프 어느 쪽에 붙여도 전체 불변식 검사(GI15·GI16)를
// 지나고 undo가 바이트를 되돌린다 (NG3 리뷰가 미룬 시험 — 8.7절).
TEST(GraphPaste_DropsBoundaryNodesFromFragment) {
    ToolsEnv tools;
    REQUIRE(tools.ready);
    TestEnv& env = tools.env;
    GraphFragment fragment(env.allocator);
    fragment.domain = env.domain;
    fragment.sourceGraph = SampleCollapsed;
    const auto add = [&](GraphNode node) noexcept {
        auto entry = fragment.nodes.TryEmplaceBack(env.allocator);
        if (!entry) {
            return false;
        }

        entry.Value()->layout.node = node.id;
        entry.Value()->node = Move(node);
        return true;
    };

    constexpr Guid Collapsed = Id(80);
    constexpr Guid Input = Id(81);
    constexpr Guid Output = Id(82);
    constexpr Guid Kept = Id(83);
    REQUIRE(add(MakeNode(env, Collapsed, env.registry.CollapsedType())));
    REQUIRE(add(MakeNode(env, Input, env.registry.GraphInputType())));
    REQUIRE(add(MakeNode(env, Output, env.registry.GraphOutputType())));
    REQUIRE(add(MakeNode(env, Kept, env.typeAdd)));
    REQUIRE(fragment.edges.TryPushBack(MakeEdge(Input, env.pinValue, Kept, env.pinA)));
    REQUIRE(fragment.edges.TryPushBack(MakeEdge(Kept, env.pinResult, Output, env.pinValue)));

    const Guid targets[] = {SampleMain, SampleCollapsed};
    for (const Guid target : targets) {
        MutatorEnv m(env);
        REQUIRE(m.ready);
        SeededGraphIdSource ids(PasteSeed, SourceAsset);
        GraphPasteOptions options;
        options.targetAsset = SourceAsset;
        options.graph = target;
        GraphPasteResult result(env.allocator);
        REQUIRE(
            BuildPasteCommands(fragment, m.sample.document, env.registry, options, ids, result));
        CHECK(HasCode(result, GraphPasteCode::SubgraphInvalid, Collapsed));
        CHECK(HasCode(result, GraphPasteCode::CannotDuplicate, Input));
        CHECK(HasCode(result, GraphPasteCode::CannotDuplicate, Output));
        CHECK(HasCode(result, GraphPasteCode::EdgeDropped, Input));
        CHECK(HasCode(result, GraphPasteCode::EdgeDropped, Output));
        CHECK(result.diagnostics.items.Size() == 5);
        REQUIRE(result.nodes.Size() == 1);
        CHECK(result.nodes[0].from == Kept);

        const Array<uint8> before = m.Bytes();
        auto patch = m.Run(result.commands);
        REQUIRE(patch);
        const Graph& graph = GraphOf(m.sample, target);
        const GraphNode* pasted = FindNode(graph, result.nodes[0].to);
        REQUIRE(pasted);
        CHECK(pasted->type == env.typeAdd);
        REQUIRE(m.mutator.Undo(TestSource, patch.Value()));
        CHECK(SameBytes(m.Bytes(), before));
    }
}

// 값 없는 고아 핀은 붙는 간선이 남지 않으면 뺀다(GI7). 값 있는 고아 핀은 남는다.
TEST(GraphPaste_PrunesValuelessRetainedPins) {
    ToolsEnv tools;
    REQUIRE(tools.ready);
    TestEnv& env = tools.env;
    MutatorEnv m(env);
    REQUIRE(m.ready);
    GraphFragment fragment(env.allocator);
    fragment.domain = env.domain;
    fragment.sourceGraph = SampleMain;
    auto entry = fragment.nodes.TryEmplaceBack(env.allocator);
    REQUIRE(entry);
    entry.Value()->node = MakeNode(env, Id(80), env.typeAdd);
    entry.Value()->layout.node = Id(80);
    RetainedPin spare(env.allocator);
    spare.key = env.Intern("Spare");
    RetainedPin kept(env.allocator);
    kept.key = env.Intern("Kept");
    REQUIRE(FillRecord(kept.value.bytes, TestValueStruct, 1, 4));
    REQUIRE(entry.Value()->node.retainedPins.TryPushBack(Move(kept)));
    REQUIRE(entry.Value()->node.retainedPins.TryPushBack(Move(spare)));
    REQUIRE(fragment.externalEdges.TryPushBack(
        MakeEdge(SampleParamA, env.pinValue, Id(80), env.Intern("Spare"))));
    SeededGraphIdSource ids(PasteSeed, SourceAsset);
    GraphPasteOptions options;
    options.graph = SampleMain;
    GraphPasteResult result(env.allocator);
    REQUIRE(BuildPasteCommands(fragment, m.sample.document, env.registry, options, ids, result));
    REQUIRE(m.Run(result.commands));
    const GraphNode* pasted = FindNode(m.sample.Main(), MappedNode(result, Id(80)));
    REQUIRE(pasted && pasted->retainedPins.Size() == 1);
    CHECK(pasted->retainedPins[0].key == env.Intern("Kept"));
}

TEST(GraphPaste_CopyErrors) {
    ToolsEnv tools;
    REQUIRE(tools.ready);
    TestEnv& env = tools.env;
    Sample sample(env);
    REQUIRE(sample.ok);
    GraphFragment fragment(env.allocator);
    const Guid missing[] = {Id(99)};
    auto node =
        CopyGraphFragment(sample.document, &sample.layout, env.registry, SampleMain,
                          Span<const Guid>(missing, 1), Span<const Guid>(), Guid{}, fragment);
    CHECK(!node && node.Error() == ErrorCode::NotFound);
    auto comment =
        CopyGraphFragment(sample.document, &sample.layout, env.registry, SampleMain,
                          Span<const Guid>(), Span<const Guid>(missing, 1), Guid{}, fragment);
    CHECK(!comment && comment.Error() == ErrorCode::NotFound);
    auto graph = CopyGraphFragment(sample.document, &sample.layout, env.registry, Id(99),
                                   Span<const Guid>(), Span<const Guid>(), Guid{}, fragment);
    CHECK(!graph && graph.Error() == ErrorCode::NotFound);
    const Guid twice[] = {SampleAdd, SampleAdd};
    auto duplicate =
        CopyGraphFragment(sample.document, &sample.layout, env.registry, SampleMain,
                          Span<const Guid>(twice, 2), Span<const Guid>(), Guid{}, fragment);
    CHECK(!duplicate && duplicate.Error() == ErrorCode::InvalidArgument);

    // 배치 없이 복사하면 기본 배치다.
    const Guid one[] = {SampleAdd};
    REQUIRE(CopyGraphFragment(sample.document, nullptr, env.registry, SampleMain,
                              Span<const Guid>(one, 1), Span<const Guid>(), Guid{}, fragment));
    REQUIRE(fragment.nodes.Size() == 1);
    CHECK(fragment.nodes[0].layout.position.x == 0.0f &&
          fragment.nodes[0].layout.node == SampleAdd);
}

// 도메인은 함께 붙는 노드를 문서에 들어가기 전에 고친다(GD-V147): 원래 노드와 다른 종류는
// 그대로이고, 고치기에 실패하면 붙여넣기 전체가 실패한다.
TEST(GraphPaste_AdjustsPastedNodes) {
    ToolsEnv tools;
    REQUIRE(tools.ready);
    TestEnv& env = tools.env;
    MutatorEnv m(env);
    REQUIRE(m.ready);
    GraphFragment fragment(env.allocator);
    const Guid selected[] = {SampleParamA, SampleAdd, SampleParamB};
    REQUIRE(CopyGraphFragment(m.sample.document, &m.sample.layout, env.registry, SampleMain,
                              Span<const Guid>(selected, 3), Span<const Guid>(), SourceAsset,
                              fragment));

    Array<uint8> original(env.allocator);
    const GraphNode* source = FindNode(m.sample.Main(), SampleParamA);
    REQUIRE(source != nullptr);
    REQUIRE(original.TryAppend(source->properties.bytes.View()));
    constexpr uint32 AdjustedPayload = 77;
    Array<uint8> adjusted(env.allocator);
    REQUIRE(FillRecord(adjusted, TestParamStruct, TestParamVersion, AdjustedPayload));
    env.schema.adjustPasteType = source->type;
    env.schema.adjustedProperties = adjusted.View();

    SeededGraphIdSource ids(PasteSeed, SourceAsset);
    GraphPasteOptions options;
    options.targetAsset = SourceAsset;
    options.graph = SampleMain;
    GraphPasteResult result(env.allocator);
    REQUIRE(BuildPasteCommands(fragment, m.sample.document, env.registry, options, ids, result));
    REQUIRE(m.Run(result.commands));
    for (Guid param : {SampleParamA, SampleParamB}) {
        const GraphNode* pasted = FindNode(m.sample.Main(), MappedNode(result, param));
        REQUIRE(pasted != nullptr);
        CHECK(SameBytes(pasted->properties.bytes, adjusted));
    }

    const GraphNode* add = FindNode(m.sample.Main(), MappedNode(result, SampleAdd));
    CHECK(add != nullptr && add->type == env.typeAdd && add->properties.bytes.IsEmpty());
    source = FindNode(m.sample.Main(), SampleParamA);
    CHECK(source != nullptr && SameBytes(source->properties.bytes, original));

    env.schema.pasteAdjustError = ErrorCode::OutOfMemory;
    GraphPasteResult failed(env.allocator);
    auto built =
        BuildPasteCommands(fragment, m.sample.document, env.registry, options, ids, failed);
    CHECK(!built && built.Error() == ErrorCode::OutOfMemory);
}

// 다른 에셋에서 온 노드는 도메인이 AdjustPastedNodes보다 먼저 한 번 본다(GD-V154). 같은 에셋이거나
// 어느 쪽인지 모르면 부르지 않는다.
TEST(GraphPaste_AdjustsForeignNodes) {
    ToolsEnv tools;
    REQUIRE(tools.ready);
    TestEnv& env = tools.env;
    MutatorEnv m(env);
    REQUIRE(m.ready);
    GraphFragment fragment(env.allocator);
    REQUIRE(CopyGraphFragment(m.sample.document, &m.sample.layout, env.registry, SampleMain,
                              Span<const Guid>(&SampleParamA, 1), Span<const Guid>(), SourceAsset,
                              fragment));
    const Guid otherAsset{SourceAsset.high, SourceAsset.low + 1};
    SeededGraphIdSource ids(PasteSeed, SourceAsset);
    GraphPasteOptions options;
    options.graph = SampleMain;
    GraphPasteResult result(env.allocator);
    for (const Guid target : {SourceAsset, Guid{}}) {
        options.targetAsset = target;
        REQUIRE(
            BuildPasteCommands(fragment, m.sample.document, env.registry, options, ids, result));
    }

    options.targetAsset = otherAsset;
    fragment.sourceAsset = Guid{};
    REQUIRE(BuildPasteCommands(fragment, m.sample.document, env.registry, options, ids, result));
    CHECK(env.schema.foreignPastes == 0);

    // 뒤에 부르는 AdjustPastedNodes가 고친 것이 남는다.
    fragment.sourceAsset = SourceAsset;
    REQUIRE(fragment.nodes.Size() == 1);
    env.schema.foreignPasteType = fragment.nodes[0].node.type;
    REQUIRE(BuildPasteCommands(fragment, m.sample.document, env.registry, options, ids, result));
    CHECK(env.schema.foreignPastes == 1 && env.schema.foreignSource == SourceAsset &&
          env.schema.foreignTarget == otherAsset);
    REQUIRE(result.commands.Size() == 1);
    CHECK(result.commands.View()[0].nodeData.properties.bytes.IsEmpty());
    env.schema.adjustPasteType = env.schema.foreignPasteType;
    env.schema.adjustedProperties = fragment.nodes[0].node.properties.bytes.View();
    REQUIRE(BuildPasteCommands(fragment, m.sample.document, env.registry, options, ids, result));
    REQUIRE(result.commands.Size() == 1);
    CHECK(SameBytes(result.commands.View()[0].nodeData.properties.bytes,
                    fragment.nodes[0].node.properties.bytes));

    env.schema.foreignPasteError = ErrorCode::OutOfMemory;
    auto built =
        BuildPasteCommands(fragment, m.sample.document, env.registry, options, ids, result);
    CHECK(!built && built.Error() == ErrorCode::OutOfMemory);
}

// InsertNode·InsertEdge 규칙에 걸릴 노드·간선은 붙여넣기가 미리 빼고 진단한다(목록 전체가 거부되지
// 않는다). 같은 조각을 이어 쓰는 발급기로 두 번 붙일 수 있다.
TEST(GraphPaste_PrechecksAndRepeats) {
    ToolsEnv tools;
    REQUIRE(tools.ready);
    TestEnv& env = tools.env;
    MutatorEnv m(env);
    REQUIRE(m.ready);
    GraphFragment fragment(env.allocator);
    fragment.domain = env.domain;
    fragment.sourceGraph = SampleMain;
    const auto add = [&](GraphNode node) noexcept {
        auto entry = fragment.nodes.TryEmplaceBack(env.allocator);
        if (!entry) {
            return static_cast<GraphFragmentNode*>(nullptr);
        }

        entry.Value()->layout.node = node.id;
        entry.Value()->node = Move(node);
        return entry.Value();
    };

    GraphNode disabled = MakeNode(env, Id(90), env.typeAdd);
    disabled.enableState = NodeEnableState::Disabled;
    REQUIRE(add(Move(disabled)));
    GraphNode wrongDefault = MakeNode(env, Id(91), env.typeAdd);
    PinValueEntry entry(env.allocator);
    entry.pin = env.Intern("Nope");
    REQUIRE(FillRecord(entry.value.bytes, TestValueStruct, 1, 1));
    REQUIRE(wrongDefault.inputDefaults.TryPushBack(Move(entry)));
    REQUIRE(add(Move(wrongDefault)));
    REQUIRE(add(MakeNode(env, Id(92), env.typeAdd)));
    REQUIRE(add(MakeNode(env, Id(93), env.typeAdd)));
    REQUIRE(fragment.edges.TryPushBack(MakeEdge(Id(92), env.Intern("Nope"), Id(93), env.pinA)));
    REQUIRE(fragment.edges.TryPushBack(MakeEdge(Id(92), env.pinResult, Id(93), env.pinB)));

    SeededGraphIdSource ids(PasteSeed, SourceAsset);
    GraphPasteOptions options;
    options.graph = SampleMain;
    GraphPasteResult result(env.allocator);
    REQUIRE(BuildPasteCommands(fragment, m.sample.document, env.registry, options, ids, result));
    CHECK(HasCode(result, GraphPasteCode::NodeData, Id(90)));
    CHECK(HasCode(result, GraphPasteCode::NodeData, Id(91)));
    CHECK(HasCode(result, GraphPasteCode::EdgeDropped, Id(93)));
    CHECK(result.diagnostics.items.Size() == 3);
    REQUIRE(m.Run(result.commands));

    // 같은 발급기로 한 번 더 붙이면 새 id라 겹치지 않는다.
    GraphPasteResult again(env.allocator);
    REQUIRE(BuildPasteCommands(fragment, m.sample.document, env.registry, options, ids, again));
    REQUIRE(m.Run(again.commands));
    CHECK(!(MappedNode(again, Id(92)) == MappedNode(result, Id(92))));
}

} // namespace graph_paste_tests_file
