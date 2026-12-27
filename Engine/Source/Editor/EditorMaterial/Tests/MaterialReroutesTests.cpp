#include "../Private/GraphTools/MaterialReroutes.h"
#include "MaterialGraphToolsTestBench.h"

#include <Base/Compiler.h>
#include <MaterialSchema/Nodes/Utility/NamedRerouteDeclarationProperties.generated.h>
#include <MaterialSchema/Nodes/Utility/NamedRerouteDeclarationProperties.h>
#include <NodeGraphTools/GraphActions.h>
#include <TestSupport/Test.h>

// 이름 있는 재경유를 만들고 푸는 명령의 시험이다(Docs/Design/MaterialEditor 13.4절).
#if ROCKS_WITH_EDITOR_DATA

namespace material_reroutes_tests_file {

using namespace material_graph_tools_test;
using editor::BuildNamedReroute;
using editor::BuildPlainReroute;
using editor::BuildRerouteUsage;
using editor::CollectRerouteUsages;
using editor::FindRerouteDeclaration;
using editor::MaterialGraphEditContext;
using editor::MaterialNodePlace;

namespace {

constexpr Guid ColorNode = ToolNode(1);
constexpr Guid MiddleNode = ToolNode(2);
constexpr Guid LowerSum = ToolNode(3);
constexpr Guid UpperSum = ToolNode(4);

using RerouteBuilder = Result<Guid> (*)(const MaterialGraphEditContext&, Guid,
                                        GraphCommandList&) noexcept;

// Constant3 → 재경유 → 아래 Add.A와 위 Add.B다.
struct RerouteBench : GraphToolsBench {
    RerouteBench() noexcept {
        const Name reroute = nodes.catalog.Registry().RerouteType();
        ok = ok && Add(0, ColorNode, ColorType) && Add(0, MiddleNode, reroute, {}) &&
             Add(0, LowerSum, SumType) && Add(0, UpperSum, SumType) &&
             Wire(0, ColorNode, "Result", MiddleNode, RerouteInput) &&
             Wire(0, MiddleNode, RerouteOutput, LowerSum, "A") &&
             Wire(0, MiddleNode, RerouteOutput, UpperSum, "B");
        for (NodeLayout& place : layout.graphs[0].nodes) {
            place.position = place.node == LowerSum   ? Vec2(400, 200)
                             : place.node == UpperSum ? Vec2(400, -200)
                                                      : Vec2(100, 0);
        }

        ok = ok && Open();
    }

    // build를 실행하고 만든 노드를 준다(실패는 0).
    Guid Run(RerouteBuilder build, Guid node) noexcept {
        Guid made{};
        const bool edited =
            Edit([&](const MaterialGraphEditContext& context, GraphCommandList& list) noexcept {
                const Result<Guid> built = build(context, node, list);
                error = built ? ErrorCode::None : built.Error();
                made = built ? built.Value() : Guid{};
                return built.IsOk();
            });
        return edited ? made : Guid{};
    }

    // declaration의 사용 노드다(노드 id 순).
    Array<MaterialNodePlace> Usages(Guid declaration) noexcept {
        Array<MaterialNodePlace> out(nodes.env.allocator);
        auto read = model->Read();
        CHECK(read);
        CHECK(CollectRerouteUsages(read.Value().View(), declaration, nodes.env.allocator, out));
        return out;
    }

    // node에서 나가는 연결의 받는 노드다(없으면 0).
    Guid TargetOf(Guid node) const noexcept {
        for (const GraphEdge& edge : document.graphs[0].edges) {
            if (edge.fromNode == node) {
                return edge.toNode;
            }
        }

        return {};
    }

    Vec2 PlaceOf(Guid node) const noexcept {
        const NodeLayout* place = FindNodeLayout(layout, NodeAssetsGraph, node);
        return place != nullptr ? place->position : Vec2{};
    }

    bool HasName(Guid declaration, StringView name) noexcept {
        auto reader = NodePropertyReader::Open(
            nodes.env.allocator, Stored(declaration),
            GeneratedType<rocks::material::NamedRerouteDeclarationProperties>::Schema());
        auto text =
            reader ? reader.Value().ReadText("name") : Result<StringView>::Failure(reader.Error());
        return text && text.Value() == name;
    }

    static constexpr StringView RerouteInput = "In";
    static constexpr StringView RerouteOutput = "Out";
    ErrorCode error = ErrorCode::None;
};

} // namespace

// 재경유는 선언 하나와, 받는 노드의 세로 차례로 벌린 사용 노드들이 된다. 다시 바꾸면 처음 연결이다.
TEST(MaterialReroutes_RoundTrip) {
    RerouteBench bench;
    REQUIRE(bench.ok);
    const Guid declaration = bench.Run(&BuildNamedReroute, MiddleNode);
    REQUIRE(!(declaration == Guid{}));
    CHECK(!bench.Has(MiddleNode) && bench.Count() == 6);
    CHECK(bench.HasName(declaration, "Name"));
    CHECK(bench.HasWire(ColorNode, "Result", declaration, "Input"));
    CHECK(bench.PlaceOf(declaration) == Vec2(50, 0));
    const Array<MaterialNodePlace> usages = bench.Usages(declaration);
    REQUIRE(usages.Size() == 2);
    for (const MaterialNodePlace& usage : usages) {
        const bool isUpper = bench.TargetOf(usage.node) == UpperSum;
        CHECK(isUpper || bench.TargetOf(usage.node) == LowerSum);
        CHECK(bench.PlaceOf(usage.node) == Vec2(150, isUpper ? -25.0f : 25.0f));
    }

    // 사용 노드에서 불러도 선언과 모든 사용이 하나가 된다.
    const Guid reroute = bench.Run(&BuildPlainReroute, usages[1].node);
    REQUIRE(!(reroute == Guid{}));
    CHECK(bench.Count() == 4 && bench.PlaceOf(reroute) == Vec2(100, 0));
    CHECK(bench.HasWire(ColorNode, "Result", reroute, RerouteBench::RerouteInput));
    CHECK(bench.HasWire(reroute, RerouteBench::RerouteOutput, LowerSum, "A"));
    CHECK(bench.HasWire(reroute, RerouteBench::RerouteOutput, UpperSum, "B"));
    CHECK(bench.model->Undo().IsSuccess() && bench.model->Undo().IsSuccess());
    CHECK(bench.Has(MiddleNode) && bench.document.graphs[0].edges.Size() == 3);
}

// 종류에서 사라진 핀에 이은 재경유도 오갈 수 있다.
TEST(MaterialReroutes_KeepsWiresToVanishedPins) {
    GraphToolsBench bench;
    REQUIRE(bench.ok);
    const Name type = bench.nodes.catalog.Registry().RerouteType();
    REQUIRE(bench.Add(0, ColorNode, ColorType) && bench.Add(0, MiddleNode, type, {}) &&
            bench.Add(0, LowerSum, SumType) &&
            bench.Retain(ColorNode, "OldResult", PinDirection::Output) &&
            bench.Retain(LowerSum, "Gone", PinDirection::Input) &&
            bench.Wire(0, ColorNode, "OldResult", MiddleNode, RerouteBench::RerouteInput) &&
            bench.Wire(0, MiddleNode, RerouteBench::RerouteOutput, LowerSum, "Gone") &&
            bench.Open());
    Guid made = MiddleNode;
    const RerouteBuilder builders[] = {&BuildNamedReroute, &BuildPlainReroute};
    for (const RerouteBuilder build : builders) {
        const Guid source = made;
        REQUIRE(bench.Edit(
            [&](const MaterialGraphEditContext& context, GraphCommandList& list) noexcept {
                const Result<Guid> built = build(context, source, list);
                made = built ? built.Value() : Guid{};
                return built.IsOk();
            }));
        CHECK(!bench.Has(source));
    }

    CHECK(bench.HasWire(ColorNode, "OldResult", made, RerouteBench::RerouteInput));
    CHECK(bench.HasWire(made, RerouteBench::RerouteOutput, LowerSum, "Gone"));
    CHECK(bench.Count() == 3 && bench.document.graphs[0].edges.Size() == 2);
}

// 둘째 선언의 이름은 겹치지 않는다. 새 사용 노드는 선언의 오른쪽에 선다.
TEST(MaterialReroutes_NamesAndUsages) {
    RerouteBench bench;
    REQUIRE(bench.ok);
    const Guid first = bench.Run(&BuildNamedReroute, MiddleNode);
    REQUIRE(!(first == Guid{}));
    const Guid usage = bench.Run(&BuildRerouteUsage, first);
    REQUIRE(!(usage == Guid{}));
    CHECK(bench.Usages(first).Size() == 3);
    CHECK(bench.PlaceOf(usage) == Vec2(200, 0));
    {
        auto read = bench.model->Read();
        REQUIRE(read);
        const auto found = FindRerouteDeclaration(read.Value().View(), NodeAssetsGraph, usage,
                                                  bench.nodes.env.allocator);
        REQUIRE(found);
        CHECK(found.Value().node == first && found.Value().graph == NodeAssetsGraph);
        const auto none = FindRerouteDeclaration(read.Value().View(), NodeAssetsGraph, ColorNode,
                                                 bench.nodes.env.allocator);
        CHECK(none && none.Value().node == Guid{});
    }

    CHECK(bench.Run(&BuildRerouteUsage, usage) == Guid{} && bench.error == ErrorCode::NotFound);
    CHECK(bench.Run(&BuildNamedReroute, ColorNode) == Guid{} && bench.error == ErrorCode::NotFound);
    CHECK(bench.Run(&BuildPlainReroute, ColorNode) == Guid{} && bench.error == ErrorCode::NotFound);
}

TEST(MaterialReroutes_SecondNameIsUnique) {
    GraphToolsBench bench;
    REQUIRE(bench.ok);
    const Name reroute = bench.nodes.catalog.Registry().RerouteType();
    REQUIRE(bench.Add(0, ToolNode(1), DeclarationType) && bench.Add(0, ToolNode(2), reroute, {}));
    REQUIRE(bench.Open());
    // 기본 Record의 이름은 비어 있다. 두 번 만들어 겹치게 한다.
    Guid declarations[2]{};
    for (Guid& made : declarations) {
        const Guid source = &made == declarations ? ToolNode(2) : ToolNode(3);
        if (source == ToolNode(3)) {
            GraphNode node(bench.nodes.env.allocator);
            node.id = source;
            node.type = reroute;
            node.typeSchemaVersion = 1;
            NodeLayout place(bench.nodes.env.allocator);
            place.node = source;
            GraphCommandList list(bench.nodes.env.allocator);
            REQUIRE(list.InsertNode(NodeAssetsGraph, node, place));
            REQUIRE(bench.model->Execute(list, Text(Invariant("Add"))).IsSuccess());
        }

        REQUIRE(bench.Edit(
            [&](const MaterialGraphEditContext& context, GraphCommandList& list) noexcept {
                const Result<Guid> built = BuildNamedReroute(context, source, list);
                made = built ? built.Value() : Guid{};
                return built.IsOk();
            }));
    }

    const auto nameOf = [&bench](Guid declaration) noexcept {
        auto reader = NodePropertyReader::Open(
            bench.nodes.env.allocator, bench.Stored(declaration),
            GeneratedType<rocks::material::NamedRerouteDeclarationProperties>::Schema());
        String text(bench.nodes.env.allocator);
        auto name =
            reader ? reader.Value().ReadText("name") : Result<StringView>::Failure(reader.Error());
        CHECK(name && text.TryAppend(name.Value()));
        return text;
    };
    CHECK(nameOf(declarations[0]).View() == "Name");
    CHECK(nameOf(declarations[1]).View() == "Name_1");
}

// 사용 노드가 하위 그래프에 있으면 재경유 하나로 이을 수 없다.
TEST(MaterialReroutes_RefusesOtherGraphs) {
    GraphToolsBench bench;
    REQUIRE(bench.ok);
    const Guid declaration = ToolNode(1);
    REQUIRE(bench.Add(0, declaration, DeclarationType) &&
            bench.AddCollapsed(InnerGraph, ToolNode(2), ToolNode(3), ToolNode(4)) &&
            bench.AddUsage(1, ToolNode(5), declaration));
    REQUIRE(bench.Open());
    CHECK(
        !bench.Edit([&](const MaterialGraphEditContext& context, GraphCommandList& list) noexcept {
            const Result<Guid> built = BuildPlainReroute(context, declaration, list);
            CHECK(!built && built.Error() == ErrorCode::Unsupported);
            return built.IsOk();
        }));
}

} // namespace material_reroutes_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
