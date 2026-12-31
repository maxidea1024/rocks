#include "GraphToolsTestSupport.h"

#include <Base/InitializerList.h>
#include <NodeGraph/GraphPasteContext.h>
#include <NodeGraph/Tests/NodeGraphMachineTestSupport.h>
#include <NodeGraphTools/GraphActions.h>
#include <NodeGraphTools/GraphBreakLinks.h>
#include <NodeGraphTools/GraphFragmentPlacement.h>
#include <NodeGraphTools/GraphPaste.h>

// 하위 그래프를 가진 노드의 도구 시험이다(Docs/Design/NodeGraph 10.2절): 여러 층의 복사·붙여넣기와
// 되돌리기, 속성 안의 노드 참조, 텍스트 왕복, 조각 확인, 빠진 노드의 하위 그래프, 문서당 하나, 양
// 끝이 있어야 하는 노드, 놓을 수 있는 그래프, 할당 실패, 연결 끊기, 노드 메뉴.
using namespace rocks;
namespace graph_subgraph_paste_tests {

using namespace rocks::nodegraph_tools_test;

constexpr uint64 SubgraphSeed = 0x5355425041535445ull;
constexpr Guid SubgraphAsset{0x5ADE, 11};
constexpr Guid SubgraphOtherAsset{0x5ADE, 12};

struct SubgraphEnv {
    SubgraphEnv() noexcept : machine(tools.env), m(tools.env, &AddMachine) {
        ready = tools.ready && machine.ready && m.ready;
    }

    TestEnv& Env() noexcept {
        return tools.env;
    }

    bool Copy(Guid graph, Span<const Guid> nodes, GraphFragment& out) noexcept {
        return static_cast<bool>(CopyGraphFragment(m.sample.document, &m.sample.layout,
                                                   tools.env.registry, graph, nodes,
                                                   Span<const Guid>(), SubgraphAsset, out));
    }

    Result<void> Build(const GraphFragment& fragment, Guid target, GraphPasteResult& out,
                       Guid asset = SubgraphAsset) noexcept {
        SeededGraphIdSource ids(SubgraphSeed, SubgraphAsset);
        GraphPasteOptions options;
        options.targetAsset = asset;
        options.graph = target;
        options.position = Vec2(1000.0f, 2000.0f);
        return BuildPasteCommands(fragment, m.sample.document, tools.env.registry, options, ids,
                                  out);
    }

    ToolsEnv tools;
    MachineEnv machine;
    MutatorEnv m;
    bool ready = false;
};

Guid SubgraphMapped(const Array<GraphIdMapping>& list, Guid from) noexcept {
    for (const GraphIdMapping& mapping : list) {
        if (mapping.from == from) {
            return mapping.to;
        }
    }

    return Guid{};
}

bool SubgraphHasCode(const GraphPasteResult& result, GraphPasteCode code, Guid node) noexcept {
    for (const GraphDiagnostic& diagnostic : result.diagnostics.items) {
        if (diagnostic.code == static_cast<uint32>(code) && diagnostic.node == node) {
            return true;
        }
    }

    return false;
}

GraphFragmentGraph* SubgraphOf(GraphFragment& fragment, Guid id) noexcept {
    for (GraphFragmentGraph& graph : fragment.graphs) {
        if (graph.id == id) {
            return &graph;
        }
    }

    return nullptr;
}

GraphFragmentNode* SubgraphNode(GraphFragmentGraph& graph, Guid id) noexcept {
    for (GraphFragmentNode& entry : graph.nodes) {
        if (entry.node.id == id) {
            return &entry;
        }
    }

    return nullptr;
}

const NodeLayout* SubgraphLayout(const GraphDocumentLayout& layout, Guid graph,
                                 Guid node) noexcept {
    return FindNodeLayout(layout, graph, node);
}

TEST(GraphSubgraphPaste_Machine) {
    SubgraphEnv s;
    REQUIRE(s.ready);
    TestEnv& env = s.Env();
    Bookmark bookmark;
    bookmark.number = 4;
    bookmark.zoom = 2.0f;
    GraphCommandList setup(env.allocator);
    REQUIRE(setup.SetBookmark(MachineGraph, bookmark));
    REQUIRE(s.m.Run(setup));
    GraphFragment fragment(env.allocator);
    REQUIRE(s.Copy(SampleMain, Span<const Guid>(&MachineHost, 1), fragment));
    REQUIRE(fragment.nodes.Size() == 1 && fragment.graphs.Size() == 5);
    for (usize index = 1; index < fragment.graphs.Size(); ++index) {
        CHECK(CompareGuid(fragment.graphs[index - 1].id, fragment.graphs[index].id) < 0);
    }

    GraphPasteResult result(env.allocator);
    REQUIRE(s.Build(fragment, SampleMain, result));
    CHECK(result.diagnostics.items.IsEmpty());
    REQUIRE(result.nodes.Size() == 1 && result.graphs.Size() == 5);
    CHECK(result.subgraphNodes.Size() == 11);
    const Array<uint8> before = s.m.Bytes();
    const usize graphs = s.m.sample.document.graphs.Size();
    auto patch = s.m.Run(result.commands);
    REQUIRE(patch);
    CHECK(IsValidDocument(env, s.m.sample));
    CHECK(s.m.sample.document.graphs.Size() == graphs + 5);

    // 주인과 간선이 새 id로 이어진다.
    const GraphDocument& document = s.m.sample.document;
    const Graph* machine = FindOwnedGraph(document, result.nodes[0].to, MachineRole);
    REQUIRE(machine != nullptr);
    CHECK(machine->id == SubgraphMapped(result.graphs, MachineGraph));
    CHECK(machine->edges.Size() == 2);
    const Guid stateA = SubgraphMapped(result.subgraphNodes, MachineStateA);
    const Guid transition = SubgraphMapped(result.subgraphNodes, MachineTransition);
    CHECK(FindOwnedGraph(document, transition, ConditionRole) != nullptr);
    CHECK(FindOwnedGraph(document, stateA, StateRole) != nullptr);

    // 별칭은 새 상태를 가리킨다. 원래 별칭은 그대로다.
    const GraphNode* alias = NodeById(*machine, SubgraphMapped(result.subgraphNodes, MachineAlias));
    REQUIRE(alias != nullptr);
    CHECK(ReadAliasRecord(env.allocator, alias->properties.bytes.View()) == stateA);
    const GraphNode* original = NodeById(*GraphById(document, MachineGraph), MachineAlias);
    REQUIRE(original != nullptr);
    CHECK(ReadAliasRecord(env.allocator, original->properties.bytes.View()) == MachineStateA);

    // 고른 노드만 옮기고 하위 그래프 안의 위치는 그대로다. 제목, 주석, 북마크도 따라온다.
    const NodeLayout* host = SubgraphLayout(s.m.sample.layout, SampleMain, result.nodes[0].to);
    REQUIRE(host != nullptr);
    CHECK(host->position.x == 1000.0f && host->position.y == 2000.0f);
    const NodeLayout* state = SubgraphLayout(s.m.sample.layout, machine->id, stateA);
    REQUIRE(state != nullptr);
    CHECK(state->position.x == static_cast<float>(MachineStateA.low));
    uint32 titled = 0;
    for (const GraphLayout& layout : s.m.sample.layout.graphs) {
        if (layout.graph == machine->id) {
            ++titled;
            CHECK(layout.title.View() == StringView("Machine"));
            REQUIRE(layout.comments.Size() == 1);
            CHECK(!(layout.comments[0].id == MachineComment));
            REQUIRE(layout.bookmarks.Size() == 1);
            CHECK(layout.bookmarks[0].number == 4 && layout.bookmarks[0].zoom == 2.0f);
        }
    }

    CHECK(titled == 1);
    REQUIRE(s.m.mutator.Undo(TestSource, patch.Value()));
    CHECK(SameBytes(s.m.Bytes(), before));
    REQUIRE(s.m.mutator.Redo(TestSource, patch.Value()));
    const Array<uint8> after = s.m.Bytes();

    // 같은 문서에 같은 seed로 다시 붙이면 같은 byte다.
    REQUIRE(s.m.mutator.Undo(TestSource, patch.Value()));
    GraphPasteResult repeated(env.allocator);
    REQUIRE(s.Build(fragment, SampleMain, repeated));
    REQUIRE(s.m.Run(repeated.commands));
    CHECK(SameBytes(s.m.Bytes(), after));

    // 다른 문서에도 붙는다.
    SubgraphEnv other;
    REQUIRE(other.ready);
    GraphFragment copied(other.Env().allocator);
    REQUIRE(other.Copy(SampleMain, Span<const Guid>(&MachineHost, 1), copied));
    GraphPasteResult again(other.Env().allocator);
    REQUIRE(other.Build(copied, SampleMain, again, SubgraphOtherAsset));
    REQUIRE(other.m.Run(again.commands));
    CHECK(IsValidDocument(other.Env(), other.m.sample));
    CHECK(again.graphs.Size() == 5 && again.subgraphNodes.Size() == 11);
}

// 도메인이 붙인 노드를 고치는 hook은 하위 그래프 안의 노드도 받는다(9.4절 GD-V147). 속성 안의 노드
// 참조를 옮긴 다음이므로 hook이 쓴 값이 그대로 남는다.
TEST(GraphSubgraphPaste_AdjustsInnerNodes) {
    SubgraphEnv s;
    REQUIRE(s.ready);
    TestEnv& env = s.Env();
    GraphFragment fragment(env.allocator);
    REQUIRE(s.Copy(SampleMain, Span<const Guid>(&MachineHost, 1), fragment));
    Array<uint8> adjusted(env.allocator);
    REQUIRE(WriteAliasRecord(MachineStateA, adjusted));
    env.schema.adjustPasteType = env.Intern("Test.Alias");
    env.schema.adjustedProperties = adjusted.View();
    GraphPasteResult result(env.allocator);
    REQUIRE(s.Build(fragment, SampleMain, result));
    REQUIRE(s.m.Run(result.commands));

    const Graph* machine = FindOwnedGraph(s.m.sample.document, result.nodes[0].to, MachineRole);
    REQUIRE(machine != nullptr);
    const GraphNode* alias = NodeById(*machine, SubgraphMapped(result.subgraphNodes, MachineAlias));
    REQUIRE(alias != nullptr);
    CHECK(SameBytes(alias->properties.bytes, adjusted));
}

// 붙인 노드를 고칠 때 노드마다 놓일 그래프와 함께 붙는 그래프를 안다(11.4.23절 GD-V176).
TEST(GraphSubgraphPaste_TellsWhereNodesGo) {
    SubgraphEnv s;
    REQUIRE(s.ready);
    TestEnv& env = s.Env();
    struct Seen {
        const GraphPasteResult* result = nullptr;
        bool isSourceGraph = false;
        uint32 calls = 0;
        uint32 inner = 0;
    };

    Seen seen;
    env.schema.pasteContextUser = &seen;
    env.schema.onPasteContext = [](void* user, const GraphPasteContext& context) noexcept {
        Seen& out = *static_cast<Seen*>(user);
        ++out.calls;
        out.isSourceGraph = context.isSourceGraph;
        out.inner = 0;
        const GraphPasteResult& result = *out.result;
        REQUIRE(context.ids.Size() == context.nodeGraphs.Size());
        CHECK(context.subgraphs.Size() == result.graphs.Size());
        for (usize index = 0; index < context.ids.Size(); ++index) {
            const bool isInner = !(context.nodeGraphs[index] == context.graph);
            out.inner += isInner ? 1 : 0;
            CHECK((SubgraphMapped(result.nodes, context.ids[index].from) == Guid{}) == isInner);
        }

        const auto graphOf = [&](Guid old) noexcept {
            for (usize index = 0; index < context.ids.Size(); ++index) {
                if (context.ids[index].from == old) {
                    return context.nodeGraphs[index];
                }
            }

            return Guid{};
        };
        const Guid machine = SubgraphMapped(result.graphs, MachineGraph);
        const Guid condition = SubgraphMapped(result.graphs, MachineCondition);
        CHECK(graphOf(MachineTransition) == machine && graphOf(MachineAlias) == machine);
        CHECK(graphOf(MachineConditionOutput) == condition);
        bool foundMachine = false;
        bool foundCondition = false;
        for (const GraphPasteSubgraph& each : context.subgraphs) {
            if (each.graph == machine) {
                foundMachine = true;
                CHECK(each.role == GraphRole::DomainDefined && each.domainRole == MachineRole);
                CHECK(each.ownerNode == SubgraphMapped(result.nodes, MachineHost));
                CHECK(each.ownerGraph == context.graph);
            } else if (each.graph == condition) {
                foundCondition = true;
                CHECK(each.domainRole == ConditionRole);
                CHECK(each.ownerNode == SubgraphMapped(result.subgraphNodes, MachineTransition));
                CHECK(each.ownerGraph == machine);
            }
        }

        CHECK(foundMachine && foundCondition);
    };

    GraphFragment fragment(env.allocator);
    REQUIRE(s.Copy(SampleMain, Span<const Guid>(&MachineHost, 1), fragment));
    GraphPasteResult same(env.allocator);
    seen.result = &same;
    REQUIRE(s.Build(fragment, SampleMain, same));
    CHECK(seen.calls == 1 && seen.isSourceGraph && seen.inner == 11);

    // 같은 문서의 다른 그래프와 다른 문서의 같은 그래프는 조각이 나온 곳이 아니다.
    GraphPasteResult folded(env.allocator);
    seen.result = &folded;
    REQUIRE(s.Build(fragment, SampleCollapsed, folded));
    CHECK(seen.calls == 2 && !seen.isSourceGraph);
    GraphPasteResult other(env.allocator);
    seen.result = &other;
    REQUIRE(s.Build(fragment, SampleMain, other, SubgraphOtherAsset));
    CHECK(seen.calls == 3 && !seen.isSourceGraph);
}

// 양 끝이 있어야 하는 노드의 자리는 기준점에 들지 않는다(11.4.23절 GD-V169).
TEST(GraphSubgraphPaste_LinksDoNotMoveTheOrigin) {
    SubgraphEnv s;
    REQUIRE(s.ready);
    TestEnv& env = s.Env();
    const Guid selected[] = {MachineStateA, MachineStateB, MachineTransition};
    GraphFragment fragment(env.allocator);
    REQUIRE(s.Copy(MachineGraph, Span<const Guid>(selected, 3), fragment));
    for (GraphFragmentNode& entry : fragment.nodes) {
        entry.layout.position = entry.node.id == MachineStateA   ? Vec2(100.0f, 200.0f)
                                : entry.node.id == MachineStateB ? Vec2(300.0f, 100.0f)
                                                                 : Vec2(-5000.0f, -9000.0f);
    }

    const auto placement = MeasureGraphFragment(fragment, env.registry);
    REQUIRE(placement);
    CHECK(placement->topLeft == Vec2(100.0f, 100.0f) && placement->center == Vec2(200.0f, 150.0f));
    GraphPasteResult result(env.allocator);
    REQUIRE(s.Build(fragment, MachineGraph, result));
    REQUIRE(s.m.Run(result.commands));
    const NodeLayout* state = SubgraphLayout(s.m.sample.layout, MachineGraph,
                                             SubgraphMapped(result.nodes, MachineStateA));
    REQUIRE(state != nullptr);
    CHECK(state->position == Vec2(1000.0f, 2100.0f));

    // 주석은 왼쪽 위에는 들고, 노드가 있으면 평균에는 들지 않는다.
    auto comment = fragment.comments.TryEmplaceBack(env.allocator);
    REQUIRE(comment);
    comment.Value()->position = Vec2(0.0f, 500.0f);
    const auto commented = MeasureGraphFragment(fragment, env.registry);
    REQUIRE(commented);
    CHECK(commented->topLeft == Vec2(0.0f, 100.0f) && commented->center == Vec2(200.0f, 150.0f));

    // 셀 노드가 없으면 주석, 주석도 없으면 양 끝이 있어야 하는 노드다.
    for (usize at = fragment.nodes.Size(); at > 0; --at) {
        if (!(fragment.nodes[at - 1].node.id == MachineTransition)) {
            REQUIRE(fragment.nodes.TryRemoveAt(at - 1));
        }
    }

    const auto commentOnly = MeasureGraphFragment(fragment, env.registry);
    REQUIRE(commentOnly);
    CHECK(commentOnly->topLeft == Vec2(0.0f, 500.0f) && commentOnly->center == Vec2(0.0f, 500.0f));
    fragment.comments.Clear();
    const auto linkOnly = MeasureGraphFragment(fragment, env.registry);
    REQUIRE(linkOnly);
    CHECK(linkOnly->topLeft == Vec2(-5000.0f, -9000.0f));
    fragment.nodes.Clear();
    CHECK(!MeasureGraphFragment(fragment, env.registry));
}

// 붙인 것을 다시 복사해 접힌 그래프 안에 붙인다.
TEST(GraphSubgraphPaste_Twice) {
    SubgraphEnv s;
    REQUIRE(s.ready);
    TestEnv& env = s.Env();
    GraphFragment fragment(env.allocator);
    REQUIRE(s.Copy(SampleMain, Span<const Guid>(&MachineHost, 1), fragment));
    SeededGraphIdSource ids(SubgraphSeed, SubgraphAsset);
    for (const Guid target : {SampleMain, SampleCollapsed}) {
        GraphPasteOptions options;
        options.targetAsset = SubgraphAsset;
        options.graph = target;
        GraphPasteResult result(env.allocator);
        REQUIRE(
            BuildPasteCommands(fragment, s.m.sample.document, env.registry, options, ids, result));
        CHECK(result.diagnostics.items.IsEmpty());
        REQUIRE(s.m.Run(result.commands));
        GraphFragment next(env.allocator);
        const Guid pasted = result.nodes[0].to;
        REQUIRE(s.Copy(target, Span<const Guid>(&pasted, 1), next));
        CHECK(next.graphs.Size() == 5);
        fragment = Move(next);
    }

    CHECK(IsValidDocument(env, s.m.sample));
}

// 접힌 노드의 핀은 그 그래프에서 온다. 바깥 간선과 입력 기본값이 함께 붙는다.
TEST(GraphSubgraphPaste_CollapsedPins) {
    SubgraphEnv s;
    REQUIRE(s.ready);
    TestEnv& env = s.Env();
    GraphBoundaryPin inputs[2];
    inputs[0].key = env.pinA;
    inputs[1].key = env.pinB;
    for (GraphBoundaryPin& pin : inputs) {
        pin.type = env.Intern("Float");
    }

    Array<uint8> value(env.allocator);
    REQUIRE(FillRecord(value, TestValueStruct, 1, 21));
    GraphCommandList setup(env.allocator);
    REQUIRE(setup.SetGraphBoundary(SampleCollapsed, Span<const GraphBoundaryPin>(inputs, 2),
                                   Span<const GraphBoundaryPin>()));
    REQUIRE(setup.Connect(SampleMain,
                          MakeEdge(SampleParamA, env.pinValue, SampleCollapsedNode, env.pinA)));
    REQUIRE(setup.SetInputDefault(SampleMain, SampleCollapsedNode, env.pinB, value.View()));
    REQUIRE(s.m.Run(setup));

    GraphFragment fragment(env.allocator);
    const Guid selected[] = {SampleParamA, SampleCollapsedNode};
    REQUIRE(s.Copy(SampleMain, Span<const Guid>(selected, 2), fragment));
    GraphPasteResult result(env.allocator);
    REQUIRE(s.Build(fragment, SampleMain, result));
    // 바깥 간선(ParamA에서 나가는 둘)만 끊긴다.
    CHECK(result.diagnostics.items.Size() == 2);
    for (const GraphDiagnostic& diagnostic : result.diagnostics.items) {
        CHECK(diagnostic.code == static_cast<uint32>(GraphPasteCode::ExternalEdgeDropped));
    }

    REQUIRE(s.m.Run(result.commands));
    const Guid pasted = SubgraphMapped(result.nodes, SampleCollapsedNode);
    const GraphNode* node = NodeById(s.m.sample.Main(), pasted);
    REQUIRE(node != nullptr);
    REQUIRE(node->inputDefaults.Size() == 1);
    CHECK(node->inputDefaults[0].pin == env.pinB);
    CHECK(SameBytes(node->inputDefaults[0].value.bytes, value));
    uint32 incoming = 0;
    for (const GraphEdge& edge : s.m.sample.Main().edges) {
        incoming += edge.toNode == pasted && edge.toPin == env.pinA ? 1u : 0u;
    }

    CHECK(incoming == 1);
}

// 텍스트를 거쳐도 같은 것이 붙는다. 하위 그래프가 없는 조각의 텍스트에는 graphs 키가 없다.
TEST(GraphSubgraphPaste_TextRoundTrip) {
    SubgraphEnv s;
    REQUIRE(s.ready);
    TestEnv& env = s.Env();
    NodeTypeDescriptor point;
    point.type = env.Intern("Test.Point");
    point.propertiesStruct = GeneratedType<InstancedPoint>::Schema().id;
    REQUIRE(env.Register(point));
    GraphNode node = MakeNode(env, Id(310), point.type);
    node.properties.bytes = s.tools.PointRecord(9, "folded");
    GraphCommandList setup(env.allocator);
    REQUIRE(setup.AddNode(MachineFold, node, MakeLayout(env, Id(310), 7, 8)));
    REQUIRE(s.m.Run(setup));

    GraphFragment fragment(env.allocator);
    REQUIRE(s.Copy(MachineGraph, Span<const Guid>(&MachineStateA, 1), fragment));
    REQUIRE(fragment.graphs.Size() == 2);
    fragment.externalEdges.Clear();
    StringBuilder<> text(env.allocator);
    REQUIRE(WriteGraphFragmentJson(s.tools.context, fragment, {}, text));
    CHECK(Contains(text.View(), "\"graphs\""));
    GraphFragment read(env.allocator);
    GraphTextDiagnostics diagnostics(env.allocator);
    REQUIRE(ReadGraphFragmentJson(s.tools.context, text.View(), read, diagnostics));
    StringBuilder<> again(env.allocator);
    REQUIRE(WriteGraphFragmentJson(s.tools.context, read, {}, again));
    CHECK(text.View() == again.View());

    GraphPasteResult direct(env.allocator);
    REQUIRE(s.Build(fragment, MachineGraph, direct));
    auto patch = s.m.Run(direct.commands);
    REQUIRE(patch);
    const Array<uint8> expected = s.m.Bytes();
    REQUIRE(s.m.mutator.Undo(TestSource, patch.Value()));
    GraphPasteResult viaText(env.allocator);
    REQUIRE(s.Build(read, MachineGraph, viaText));
    CHECK(viaText.diagnostics.items.IsEmpty());
    REQUIRE(s.m.Run(viaText.commands));
    CHECK(SameBytes(s.m.Bytes(), expected));

    GraphFragment plain(env.allocator);
    REQUIRE(s.Copy(SampleMain, Span<const Guid>(&SampleAdd, 1), plain));
    StringBuilder<> plainText(env.allocator);
    REQUIRE(WriteGraphFragmentJson(s.tools.context, plain, {}, plainText));
    CHECK(!Contains(plainText.View(), "\"graphs\""));
}

// id가 겹치거나 고른 노드에서 닿지 않는 그래프가 있는 조각은 읽기 오류이고 붙이지 않는다.
TEST(GraphSubgraphPaste_RejectedFragments) {
    SubgraphEnv s;
    REQUIRE(s.ready);
    TestEnv& env = s.Env();
    using Change = bool (*)(GraphFragment&) noexcept;
    const Change changes[] = {// 그래프 id가 겹친다.
                              [](GraphFragment& fragment) noexcept {
                                  fragment.graphs[1].id = fragment.graphs[0].id;
                                  return true;
                              },
                              // 하위 그래프의 노드가 고른 노드와 겹친다.
                              [](GraphFragment& fragment) noexcept {
                                  GraphFragmentNode& entry = fragment.graphs[1].nodes[0];
                                  entry.node.id = fragment.nodes[0].node.id;
                                  entry.layout.node = entry.node.id;
                                  return true;
                              },
                              // 주인이 조각에 없다.
                              [](GraphFragment& fragment) noexcept {
                                  fragment.graphs[1].ownerNode = Id(998);
                                  return true;
                              },
                              // 자기 안의 노드가 주인이다.
                              [](GraphFragment& fragment) noexcept {
                                  fragment.graphs[1].ownerNode =
                                      fragment.graphs[1].nodes[0].node.id;
                                  return true;
                              }};
    for (const Change change : changes) {
        GraphFragment fragment(env.allocator);
        REQUIRE(s.Copy(MachineGraph, Span<const Guid>(&MachineStateA, 1), fragment));
        REQUIRE(change(fragment));
        GraphPasteResult result(env.allocator);
        auto built = s.Build(fragment, MachineGraph, result);
        REQUIRE(!built);
        CHECK(built.Error() == ErrorCode::InvalidArgument);
        StringBuilder<> text(env.allocator);
        REQUIRE(WriteGraphFragmentJson(s.tools.context, fragment, {}, text));
        GraphFragment read(env.allocator);
        GraphTextDiagnostics diagnostics(env.allocator);
        CHECK(!ReadGraphFragmentJson(s.tools.context, text.View(), read, diagnostics));
        REQUIRE(diagnostics.items.Size() == 1);
        CHECK(diagnostics.items[0].code == GraphTextCode::InvalidValue);
    }
}

// 주석 id가 겹치는 조각도 거부한다.
TEST(GraphSubgraphPaste_RepeatedComments) {
    SubgraphEnv s;
    REQUIRE(s.ready);
    TestEnv& env = s.Env();
    GraphFragment fragment(env.allocator);
    REQUIRE(s.Copy(SampleMain, Span<const Guid>(&MachineHost, 1), fragment));
    GraphFragmentGraph* graph = SubgraphOf(fragment, MachineGraph);
    REQUIRE(graph != nullptr);
    CommentBox comment(env.allocator);
    comment.id = MachineComment;
    REQUIRE(graph->comments.TryPushBack(Move(comment)));
    GraphPasteResult result(env.allocator);
    auto built = s.Build(fragment, SampleMain, result);
    REQUIRE(!built);
    CHECK(built.Error() == ErrorCode::InvalidArgument);
}

// 겹친 간선, 상한을 넘는 간선, 재경유의 고리, 너무 큰 값은 그것만 빠진다. 나머지는 붙는다.
TEST(GraphSubgraphPaste_EdgeRules) {
    SubgraphEnv s;
    REQUIRE(s.ready);
    TestEnv& env = s.Env();
    const Guid selected[] = {SampleParamA, SampleParamB, SampleAdd, SampleReroute};
    GraphFragment fragment(env.allocator);
    REQUIRE(s.Copy(SampleMain, Span<const Guid>(selected, 4), fragment));
    fragment.externalEdges.Clear();
    REQUIRE(fragment.edges.Size() == 3);
    REQUIRE(fragment.edges.TryPushBack(MakeEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA)));
    REQUIRE(fragment.edges.TryPushBack(MakeEdge(SampleParamB, env.pinValue, SampleAdd, env.pinA)));
    // 재경유 둘이 서로를 잇는다. 뒤의 간선이 빠진다.
    const Guid loop[] = {Id(340), Id(341)};
    for (const Guid id : loop) {
        auto entry = fragment.nodes.TryEmplaceBack(env.allocator);
        REQUIRE(entry);
        entry.Value()->node = MakeNode(env, id, env.reroute);
        entry.Value()->layout.node = id;
    }

    REQUIRE(fragment.edges.TryPushBack(MakeEdge(loop[0], env.pinOut, loop[1], env.pinIn)));
    REQUIRE(fragment.edges.TryPushBack(MakeEdge(loop[1], env.pinOut, loop[0], env.pinIn)));
    const Array<uint8> before = s.m.Bytes();
    {
        GraphPasteResult result(env.allocator);
        REQUIRE(s.Build(fragment, SampleMain, result));
        CHECK(result.diagnostics.items.Size() == 3);
        for (const GraphDiagnostic& diagnostic : result.diagnostics.items) {
            CHECK(diagnostic.code == static_cast<uint32>(GraphPasteCode::EdgeDropped));
        }

        CHECK(result.nodes.Size() == 6);
        auto patch = s.m.Run(result.commands);
        REQUIRE(patch);
        CHECK(IsValidDocument(env, s.m.sample));
        const Guid add = SubgraphMapped(result.nodes, SampleAdd);
        uint32 incoming = 0;
        for (const GraphEdge& edge : s.m.sample.Main().edges) {
            if (edge.toNode == add && edge.toPin == env.pinA) {
                ++incoming;
                CHECK(edge.fromNode == SubgraphMapped(result.nodes, SampleParamA));
            }
        }

        CHECK(incoming == 1);
        REQUIRE(s.m.mutator.Undo(TestSource, patch.Value()));
        CHECK(SameBytes(s.m.Bytes(), before));
    }

    for (GraphFragmentNode& entry : fragment.nodes) {
        if (entry.node.id == SampleAdd) {
            REQUIRE(entry.node.retainedPins.Size() == 1);
            REQUIRE(entry.node.retainedPins[0].value.bytes.TryResize(MaxPropertyRecordBytes + 1));
        }
    }

    GraphPasteResult large(env.allocator);
    REQUIRE(s.Build(fragment, SampleMain, large));
    CHECK(SubgraphHasCode(large, GraphPasteCode::NodeData, SampleAdd));
    CHECK(large.nodes.Size() == 5);
    REQUIRE(s.m.Run(large.commands));
}

// 하위 그래프의 모양이 맞지 않으면 주인과 그 아래를 모두 빼고 진단은 하나다.
TEST(GraphSubgraphPaste_InvalidSubgraphs) {
    SubgraphEnv s;
    REQUIRE(s.ready);
    TestEnv& env = s.Env();
    struct Case {
        bool (*change)(TestEnv&, GraphFragment&) noexcept;
        Guid owner;
    };

    const Case cases[] = {
        // 접힌 노드의 그래프가 둘이다.
        {[](TestEnv& testEnv, GraphFragment& fragment) noexcept {
             auto second = fragment.graphs.TryEmplaceBack(testEnv.allocator);
             if (!second) {
                 return false;
             }

             second.Value()->id = Id(320);
             second.Value()->ownerNode = MachineFoldNode;
             return true;
         },
         MachineFoldNode},
        // 경계 노드가 모자란다.
        {[](TestEnv&, GraphFragment& fragment) noexcept {
             GraphFragmentGraph* fold = SubgraphOf(fragment, MachineFold);
             GraphFragmentNode* input =
                 fold != nullptr ? SubgraphNode(*fold, MachineFoldInput) : nullptr;
             return input != nullptr && static_cast<bool>(fold->nodes.TryRemoveAt(
                                            static_cast<usize>(input - fold->nodes.Data())));
         },
         MachineFoldNode},
        // 경계 핀의 키가 겹친다.
        {[](TestEnv&, GraphFragment& fragment) noexcept {
             GraphFragmentGraph* fold = SubgraphOf(fragment, MachineFold);
             if (fold == nullptr) {
                 return false;
             }

             const GraphBoundaryPin repeated = fold->outputs[0];
             return static_cast<bool>(fold->inputs.TryPushBack(repeated));
         },
         MachineFoldNode},
        // 도메인 그래프에 경계 목록이 있다.
        {[](TestEnv&, GraphFragment& fragment) noexcept {
             GraphFragmentGraph* fold = SubgraphOf(fragment, MachineFold);
             GraphFragmentGraph* state = SubgraphOf(fragment, MachineGraphB);
             if (fold == nullptr || state == nullptr) {
                 return false;
             }

             const GraphBoundaryPin pin = fold->outputs[0];
             return static_cast<bool>(state->outputs.TryPushBack(pin));
         },
         MachineStateB},
        // 주인의 종류가 받지 않는 역할이다.
        {[](TestEnv&, GraphFragment& fragment) noexcept {
             GraphFragmentGraph* state = SubgraphOf(fragment, MachineGraphB);
             if (state == nullptr) {
                 return false;
             }

             state->domainRole = ConditionRole;
             return true;
         },
         MachineStateB},
        // 같은 주인과 역할의 그래프가 둘이다.
        {[](TestEnv&, GraphFragment& fragment) noexcept {
             GraphFragmentGraph* state = SubgraphOf(fragment, MachineGraphA);
             if (state == nullptr) {
                 return false;
             }

             state->ownerNode = MachineStateB;
             return true;
         },
         MachineStateB}};
    for (const Case& item : cases) {
        GraphFragment fragment(env.allocator);
        REQUIRE(s.Copy(SampleMain, Span<const Guid>(&MachineHost, 1), fragment));
        REQUIRE(item.change(env, fragment));
        GraphPasteResult result(env.allocator);
        REQUIRE(s.Build(fragment, SampleMain, result));
        CHECK(SubgraphHasCode(result, GraphPasteCode::SubgraphInvalid, item.owner));
        uint32 invalid = 0;
        for (const GraphDiagnostic& diagnostic : result.diagnostics.items) {
            invalid +=
                diagnostic.code == static_cast<uint32>(GraphPasteCode::SubgraphInvalid) ? 1u : 0u;
        }

        CHECK(invalid == 1);
        CHECK(SubgraphMapped(result.subgraphNodes, item.owner) == Guid{});
        const Array<uint8> before = s.m.Bytes();
        auto patch = s.m.Run(result.commands);
        REQUIRE(patch);
        CHECK(IsValidDocument(env, s.m.sample));
        REQUIRE(s.m.mutator.Undo(TestSource, patch.Value()));
        CHECK(SameBytes(s.m.Bytes(), before));
    }
}

// 판정에서 빠진 노드는 가진 그래프까지 빠지고 진단은 그 노드의 것이다.
TEST(GraphSubgraphPaste_DroppedNodes) {
    SubgraphEnv s;
    REQUIRE(s.ready);
    TestEnv& env = s.Env();
    GraphFragment fragment(env.allocator);
    REQUIRE(s.Copy(SampleMain, Span<const Guid>(&MachineHost, 1), fragment));

    // 고른 노드가 빠진다. 하위 그래프 안의 종류에는 붙여넣기 허락을 묻지 않는다.
    env.schema.deniedPasteType = s.machine.schema.machine;
    {
        GraphPasteResult result(env.allocator);
        REQUIRE(s.Build(fragment, SampleMain, result));
        CHECK(SubgraphHasCode(result, GraphPasteCode::PasteDenied, MachineHost));
        CHECK(result.diagnostics.items.Size() == 1);
        CHECK(result.commands.Size() == 0 && result.graphs.IsEmpty());
    }

    env.schema.deniedPasteType = s.machine.schema.state;
    {
        GraphPasteResult result(env.allocator);
        REQUIRE(s.Build(fragment, SampleMain, result));
        CHECK(result.diagnostics.items.IsEmpty());
    }

    env.schema.deniedPasteType = Name();

    // 안쪽 노드 하나만 빠진다. 닿은 간선은 진단으로 남는다.
    GraphFragmentGraph* fold = SubgraphOf(fragment, MachineFold);
    REQUIRE(fold != nullptr);
    GraphFragmentNode* add = SubgraphNode(*fold, MachineFoldAdd);
    REQUIRE(add != nullptr);
    add->node.typeSchemaVersion = 2;
    {
        GraphPasteResult result(env.allocator);
        REQUIRE(s.Build(fragment, SampleMain, result));
        CHECK(SubgraphHasCode(result, GraphPasteCode::TypeVersion, MachineFoldAdd));
        CHECK(SubgraphHasCode(result, GraphPasteCode::EdgeDropped, MachineFoldAdd));
        CHECK(result.diagnostics.items.Size() == 2);
        CHECK(result.graphs.Size() == 5);
        auto patch = s.m.Run(result.commands);
        REQUIRE(patch);
        REQUIRE(s.m.mutator.Undo(TestSource, patch.Value()));
    }

    // 경계 노드가 빠지면 접힌 그래프와 접힌 노드가 빠진다.
    add->node.typeSchemaVersion = 1;
    GraphFragmentNode* input = SubgraphNode(*fold, MachineFoldInput);
    REQUIRE(input != nullptr);
    input->node.typeSchemaVersion = 2;
    {
        GraphPasteResult result(env.allocator);
        REQUIRE(s.Build(fragment, SampleMain, result));
        CHECK(SubgraphHasCode(result, GraphPasteCode::TypeVersion, MachineFoldInput));
        CHECK(SubgraphHasCode(result, GraphPasteCode::EdgeDropped, MachineFoldNode));
        CHECK(result.diagnostics.items.Size() == 2);
        CHECK(result.graphs.Size() == 4);
        REQUIRE(s.m.Run(result.commands));
        CHECK(IsValidDocument(env, s.m.sample));
    }
}

TEST(GraphSubgraphPaste_SinglePerDocument) {
    SubgraphEnv s;
    REQUIRE(s.ready);
    TestEnv& env = s.Env();
    NodeTypeDescriptor single;
    single.type = env.Intern("Test.Single");
    single.capabilities = DefaultNodeCapabilities | NodeCapabilities::SinglePerDocument;
    REQUIRE(env.Register(single));
    GraphFragment fragment(env.allocator);
    REQUIRE(s.Copy(SampleMain, Span<const Guid>(&MachineHost, 1), fragment));
    // 서로 다른 그래프에 하나씩 둔다. 뒤의 것이 빠진다.
    const Guid graphs[] = {MachineGraphA, MachineGraphB};
    for (usize index = 0; index < 2; ++index) {
        GraphFragmentGraph* graph = SubgraphOf(fragment, graphs[index]);
        REQUIRE(graph != nullptr);
        auto entry = graph->nodes.TryEmplaceBack(env.allocator);
        REQUIRE(entry);
        entry.Value()->node = MakeNode(env, Id(330 + index), single.type);
        entry.Value()->layout.node = Id(330 + index);
    }

    GraphPasteResult result(env.allocator);
    REQUIRE(s.Build(fragment, SampleMain, result));
    CHECK(result.diagnostics.items.Size() == 1);
    CHECK(SubgraphHasCode(result, GraphPasteCode::SinglePerDocument, Id(331)));
    REQUIRE(s.m.Run(result.commands));
}

// 빠진 노드의 하위 그래프에 있던 노드는 자리를 차지하지 않는다.
TEST(GraphSubgraphPaste_SingleInDroppedGraph) {
    SubgraphEnv s;
    REQUIRE(s.ready);
    TestEnv& env = s.Env();
    NodeTypeDescriptor single;
    single.type = env.Intern("Test.Single");
    single.capabilities = DefaultNodeCapabilities | NodeCapabilities::SinglePerDocument;
    NodeTypeDescriptor host;
    host.type = env.Intern("Test.SingleHost");
    host.capabilities = single.capabilities;
    host.ownedGraphs = StateOwnedGraphs;
    REQUIRE(env.Register(single) && env.Register(host));
    GraphCommandList setup(env.allocator);
    REQUIRE(setup.AddNode(SampleMain, MakeNode(env, Id(193), host.type),
                          MakeLayout(env, Id(193), 0, 0)));
    REQUIRE(s.m.Run(setup));

    GraphFragment fragment(env.allocator);
    REQUIRE(s.Copy(SampleMain, Span<const Guid>(&MachineHost, 1), fragment));
    const auto add = [&env](Array<GraphFragmentNode>& nodes, Guid id, Name type) noexcept {
        auto entry = nodes.TryEmplaceBack(env.allocator);
        if (!entry) {
            return false;
        }

        entry.Value()->node = MakeNode(env, id, type);
        entry.Value()->layout.node = id;
        return true;
    };

    // 문서에 이미 있어 빠질 노드가 앞 그래프에 Single을 갖는다.
    REQUIRE(add(fragment.nodes, Id(190), host.type));
    GraphFragmentGraph dropped(env.allocator);
    dropped.id = Id(191);
    dropped.role = GraphRole::DomainDefined;
    dropped.domainRole = StateRole;
    dropped.ownerNode = Id(190);
    REQUIRE(add(dropped.nodes, Id(192), single.type));
    REQUIRE(fragment.graphs.TryInsert(Move(dropped), 0));
    GraphFragmentGraph* state = SubgraphOf(fragment, MachineGraphB);
    REQUIRE(state != nullptr && add(state->nodes, Id(194), single.type));

    GraphPasteResult result(env.allocator);
    REQUIRE(s.Build(fragment, SampleMain, result));
    CHECK(result.diagnostics.items.Size() == 1);
    CHECK(SubgraphHasCode(result, GraphPasteCode::SinglePerDocument, Id(190)));
    CHECK(!(SubgraphMapped(result.subgraphNodes, Id(194)) == Guid{}));
    CHECK(SubgraphMapped(result.subgraphNodes, Id(192)) == Guid{});
    REQUIRE(s.m.Run(result.commands));
}

TEST(GraphSubgraphPaste_MissingEnd) {
    SubgraphEnv s;
    REQUIRE(s.ready);
    TestEnv& env = s.Env();
    // 전이만, 한쪽 상태와 함께: 전이와 조건 그래프가 빠진다. 양쪽과 함께면 붙는다.
    const Guid selected[] = {MachineTransition, MachineStateA, MachineStateB};
    for (const usize count : {usize{1}, usize{2}, usize{3}}) {
        GraphFragment fragment(env.allocator);
        REQUIRE(s.Copy(MachineGraph, Span<const Guid>(selected, count), fragment));
        GraphPasteResult result(env.allocator);
        REQUIRE(s.Build(fragment, MachineGraph, result));
        const bool kept = count == 3;
        CHECK(SubgraphHasCode(result, GraphPasteCode::MissingEnd, MachineTransition) == !kept);
        CHECK((SubgraphMapped(result.graphs, MachineCondition) == Guid{}) == !kept);
        auto patch = s.m.Run(result.commands);
        REQUIRE(patch);
        CHECK(IsValidDocument(env, s.m.sample));
        REQUIRE(s.m.mutator.Undo(TestSource, patch.Value()));
    }

    // 전이의 조건 그래프에 있는 양 끝 노드에는 진단을 내지 않는다. 바깥 간선의 진단은 조각 쪽
    // 노드다.
    NodeTypeDescriptor link;
    link.type = env.Intern("Test.Link");
    const PinDescriptor linkPins[] = {InputPin(env.pinIn, TestFloatType, "In"),
                                      OutputPin(env.pinOut, TestFloatType, "Out")};
    link.staticPins = linkPins;
    link.capabilities = DefaultNodeCapabilities | NodeCapabilities::RequiresBothEnds;
    REQUIRE(env.Register(link));
    GraphFragment inner(env.allocator);
    REQUIRE(s.Copy(MachineGraph, Span<const Guid>(selected, 1), inner));
    GraphFragmentGraph* condition = SubgraphOf(inner, MachineCondition);
    REQUIRE(condition != nullptr);
    auto linkEntry = condition->nodes.TryEmplaceBack(env.allocator);
    REQUIRE(linkEntry);
    linkEntry.Value()->node = MakeNode(env, Id(350), link.type);
    linkEntry.Value()->layout.node = Id(350);
    GraphPasteResult once(env.allocator);
    REQUIRE(s.Build(inner, MachineGraph, once));
    CHECK(once.diagnostics.items.Size() == 3);
    CHECK(SubgraphHasCode(once, GraphPasteCode::MissingEnd, MachineTransition));
    for (const GraphDiagnostic& diagnostic : once.diagnostics.items) {
        CHECK(diagnostic.node == MachineTransition);
    }

    // 상태가 판정에서 빠지면 전이도 끝을 잃는다.
    GraphFragment fragment(env.allocator);
    REQUIRE(s.Copy(MachineGraph, Span<const Guid>(selected, 3), fragment));
    for (GraphFragmentNode& entry : fragment.nodes) {
        if (entry.node.id == MachineStateB) {
            entry.node.typeSchemaVersion = 2;
        }
    }

    GraphPasteResult dropped(env.allocator);
    REQUIRE(s.Build(fragment, MachineGraph, dropped));
    CHECK(SubgraphHasCode(dropped, GraphPasteCode::TypeVersion, MachineStateB));
    CHECK(SubgraphHasCode(dropped, GraphPasteCode::MissingEnd, MachineTransition));
    CHECK(dropped.nodes.Size() == 1);

    // 같은 문서에 바깥 간선을 다시 이으면 끝이 있다.
    env.schema.reconnectExternal = true;
    GraphFragment alone(env.allocator);
    REQUIRE(s.Copy(MachineGraph, Span<const Guid>(selected, 1), alone));
    GraphPasteResult reconnected(env.allocator);
    REQUIRE(s.Build(alone, MachineGraph, reconnected));
    CHECK(reconnected.diagnostics.items.IsEmpty());
    REQUIRE(reconnected.nodes.Size() == 1);
    REQUIRE(s.m.Run(reconnected.commands));
    CHECK(HasLinksAtBothEnds(s.m.mutator.View(), MachineGraph, reconnected.nodes[0].to));
    env.schema.reconnectExternal = false;
}

TEST(GraphSubgraphPaste_NodeNotAllowed) {
    SubgraphEnv s;
    REQUIRE(s.ready);
    TestEnv& env = s.Env();
    GraphFragment state(env.allocator);
    REQUIRE(s.Copy(MachineGraph, Span<const Guid>(&MachineStateB, 1), state));
    state.externalEdges.Clear();
    GraphPasteResult inMain(env.allocator);
    REQUIRE(s.Build(state, SampleMain, inMain));
    CHECK(SubgraphHasCode(inMain, GraphPasteCode::NodeNotAllowed, MachineStateB));
    CHECK(inMain.diagnostics.items.Size() == 1 && inMain.commands.Size() == 0);

    // 접힌 노드 안의 노드는 붙일 그래프의 규칙을 따른다.
    GraphFragment fold(env.allocator);
    REQUIRE(s.Copy(MachineGraphA, Span<const Guid>(&MachineFoldNode, 1), fold));
    fold.externalEdges.Clear();
    s.machine.schema.deniedInMain = env.typeAdd;
    GraphPasteResult folded(env.allocator);
    REQUIRE(s.Build(fold, SampleMain, folded));
    CHECK(SubgraphHasCode(folded, GraphPasteCode::NodeNotAllowed, MachineFoldAdd));
    CHECK(folded.nodes.Size() == 1);
    REQUIRE(s.m.Run(folded.commands));
    s.machine.schema.deniedInMain = Name();
}

// 할당이 어디서 실패해도 오류만 돌려준다.
TEST(GraphSubgraphPaste_AllocationFailure) {
    SubgraphEnv s;
    REQUIRE(s.ready);
    TestEnv& env = s.Env();
    GraphFragment fragment(env.allocator);
    REQUIRE(s.Copy(SampleMain, Span<const Guid>(&MachineHost, 1), fragment));
    FailFromAllocator failing(env.allocator);
    bool done = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt <= FailureAttemptLimit && !done; ++attempt) {
        GraphPasteResult result(failing);
        failing.FailFrom(attempt);
        auto built = s.Build(fragment, SampleMain, result);
        failing.FailFrom(0);
        if (built) {
            done = true;
            CHECK(s.m.Run(result.commands));
        } else {
            ++failures;
            CHECK(built.Error() == ErrorCode::OutOfMemory);
        }
    }

    CHECK(done && failures > 0);
}

TEST(GraphBreakLinks_RemovesNodesLosingEnds) {
    SubgraphEnv s;
    REQUIRE(s.ready);
    TestEnv& env = s.Env();
    const GraphReadView view = s.m.mutator.View();
    CHECK(HasLinksAtBothEnds(view, MachineGraph, MachineTransition));
    CHECK(!HasLinksAtBothEnds(view, MachineGraph, MachineStateA));
    CHECK(!HasLinksAtBothEnds(view, MachineGraph, Id(997)));

    const GraphEdge edge = MakeEdge(MachineStateA, env.pinOut, MachineTransition, env.pinIn);
    Array<Guid> losing(env.allocator);
    REQUIRE(CollectNodesLosingEnds(view, MachineGraph, Span<const GraphEdge>(&edge, 1), losing));
    REQUIRE(losing.Size() == 1);
    CHECK(losing[0] == MachineTransition);

    const Array<uint8> before = s.m.Bytes();
    GraphCommandList list(env.allocator);
    REQUIRE(BuildBreakLinkCommands(view, MachineGraph, Span<const GraphEdge>(&edge, 1), list));
    REQUIRE(list.Size() == 2);
    auto patch = s.m.Run(list);
    REQUIRE(patch);
    CHECK(GraphById(s.m.sample.document, MachineCondition) == nullptr);
    REQUIRE(s.m.mutator.Undo(TestSource, patch.Value()));
    CHECK(SameBytes(s.m.Bytes(), before));

    // 양 끝이 필요 없는 노드는 끊기만 한다.
    const GraphEdge plain = MakeEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA);
    GraphCommandList cut(env.allocator);
    REQUIRE(BuildBreakLinkCommands(view, SampleMain, Span<const GraphEdge>(&plain, 1), cut));
    CHECK(cut.Size() == 1);

    Array<Guid> none(env.allocator);
    auto missing = CollectNodesLosingEnds(view, Id(997), Span<const GraphEdge>(&edge, 1), none);
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::NotFound);
}

// 메뉴는 그 그래프에 놓을 수 있는 종류만 보이고, 고르면 하위 그래프도 만든다.
TEST(GraphActions_OwnedGraphs) {
    SubgraphEnv s;
    REQUIRE(s.ready);
    TestEnv& env = s.Env();
    const GraphReadView view = s.m.mutator.View();
    const auto find = [&](Guid graph, Name type, GraphActionEntry* out) noexcept {
        GraphMenuQuery query;
        query.view = &view;
        query.layout = &s.m.sample.layout;
        query.graph = graph;
        Array<GraphActionEntry> entries(env.allocator);
        if (!CollectGraphActions(query, env.allocator, entries)) {
            return false;
        }

        for (const GraphActionEntry& entry : entries) {
            if (entry.kind == GraphActionKind::NodeType && entry.nodeType == type) {
                if (out != nullptr) {
                    *out = entry;
                }

                return true;
            }
        }

        return false;
    };

    CHECK(find(SampleMain, env.typeAdd, nullptr));
    CHECK(!find(SampleMain, s.machine.schema.state, nullptr));
    CHECK(!find(MachineGraph, env.typeAdd, nullptr));
    CHECK(find(MachineFold, env.typeAdd, nullptr));
    GraphActionEntry state;
    REQUIRE(find(MachineGraph, s.machine.schema.state, &state));

    GraphMenuQuery query;
    query.view = &view;
    query.layout = &s.m.sample.layout;
    query.graph = MachineGraph;
    GraphCommandList list(env.allocator);
    REQUIRE(BuildGraphActionCommands(query, state, s.m.ids, env.allocator, list));
    const usize graphs = s.m.sample.document.graphs.Size();
    REQUIRE(s.m.Run(list));
    CHECK(s.m.sample.document.graphs.Size() == graphs + 1);
    CHECK(IsValidDocument(env, s.m.sample));
}

} // namespace graph_subgraph_paste_tests
