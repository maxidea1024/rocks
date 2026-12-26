#include "../../GraphView/Tests/GraphViewTestShaper.h"
#include "../Private/Functions/MaterialFunctionOutputs.h"
#include "../Private/MaterialEditorCommands.h"
#include "../Private/NodePreviews/MaterialNodeViewing.h"
#include "MaterialGraphToolsTestBench.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <GraphView/GraphCanvas.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <TestSupport/Test.h>

// 함수 창의 그래프 규칙 시험이다(Docs/Design/MaterialEditor 15.6절 "창"): 출력의 순서, 처음 보이는
// 출력과 노드 보기, Home이 가는 출력, 정리가 남기는 입력.
#if ROCKS_WITH_EDITOR_DATA

namespace material_function_graph_tests_file {

using namespace material_graph_tools_test;
using editor::GraphCanvas;
using editor::ListMaterialFunctionOutputs;
using editor::MaterialNodeViewing;

namespace {

constexpr StringView InputType = rocks::material::MaterialFunctionInputNodeTypeName;
constexpr StringView OutputType = rocks::material::MaterialFunctionOutputNodeTypeName;
constexpr Guid LowOutput = ToolNode(1);
constexpr Guid HighOutput = ToolNode(2);
constexpr Guid InnerOutput = ToolNode(3);
constexpr Guid Plain = ToolNode(4);
constexpr Guid Folded = ToolNode(5);
constexpr Guid FoldedIn = ToolNode(6);
constexpr Guid FoldedOut = ToolNode(7);

// 출력 셋(하나는 접은 노드 안)과 노드 하나가 있는 함수다.
struct FunctionGraphBench {
    ~FunctionGraphBench() {
        if (viewing) {
            viewing->Release();
        }

        if (canvas) {
            (void)canvas->SetModel({});
        }
    }

    bool Make() noexcept {
        tools.document.domain = tools.nodes.Intern(rocks::material::MaterialFunctionDomainName);
        return tools.ok && tools.Add(0, LowOutput, OutputType) &&
               tools.Add(0, HighOutput, OutputType) && tools.Add(0, Plain, ColorType) &&
               tools.AddCollapsed(InnerGraph, Folded, FoldedIn, FoldedOut) &&
               tools.Add(1, InnerOutput, OutputType) && Place(LowOutput, {0.0f, 300.0f}) &&
               Place(HighOutput, {400.0f, -200.0f}) && Place(Folded, {0.0f, 100.0f}) &&
               // 접은 노드 안의 자리는 순서에 들지 않는다.
               Place(InnerOutput, {0.0f, -900.0f}) && tools.Open();
    }

    bool Place(Guid node, Vec2 position) noexcept {
        for (GraphLayout& graph : tools.layout.graphs) {
            for (NodeLayout& place : graph.nodes) {
                if (place.node == node) {
                    place.position = position;
                    return true;
                }
            }
        }

        return false;
    }

    Guid FirstOutput() noexcept {
        Array<Guid> outputs(tools.nodes.env.allocator);
        CHECK(ListMaterialFunctionOutputs(tools.document, tools.layout, tools.nodes.env.names,
                                          outputs));
        return outputs.IsEmpty() ? Guid{} : outputs[0];
    }

    bool MakeViewing() noexcept {
        Allocator& allocator = tools.nodes.env.allocator;
        auto made = SharedPtr<MaterialNodeViewing>::TryMake(
            allocator, allocator,
            MaterialNodeViewing::Args{
                .model = SharedPtr<GraphViewModel>(tools.model),
                .catalog = tools.nodes.catalog.Catalog(),
                .readRevision =
                    Delegate<uint64()>::CreateLambda([this]() noexcept { return revision; }),
                .isAvailable = Delegate<bool()>::CreateLambda([]() noexcept { return true; }),
                .show = Delegate<bool(Guid, const Text&)>::CreateLambda(
                    [this](Guid node, const Text& banner) noexcept {
                        ++shows;
                        shown = node;
                        hasBanner = !banner.IsEmpty();
                        return true;
                    }),
                .readDefault = Delegate<Guid(Guid)>::CreateLambda([this](Guid current) noexcept {
                    return tools.Has(current) ? current : FirstOutput();
                })});
        if (!made) {
            return false;
        }

        viewing = Move(made.Value());
        viewing->Update();
        return true;
    }

    bool MakeCanvas() noexcept {
        Allocator& allocator = tools.nodes.env.allocator;
        auto shaper = SharedPtr<editor::test::GraphViewTestShaper>::TryMake(allocator, allocator);
        if (!shaper) {
            return false;
        }

        auto made = SharedPtr<GraphCanvas>::TryMake(allocator, allocator,
                                                    SharedPtr<ui::TextShaper>(shaper.Value()));
        if (!made || !made.Value()->SetModel(tools.model)) {
            return false;
        }

        canvas = Move(made.Value());
        return true;
    }

    bool Remove(Guid node) noexcept {
        return RemoveIn(NodeAssetsGraph, node);
    }

    bool RemoveIn(Guid graph, Guid node) noexcept {
        ++revision;
        return tools.Edit([graph, node](const editor::MaterialGraphEditContext&,
                                        GraphCommandList& list) noexcept {
            return list.RemoveNodes(graph, Span<const Guid>(&node, 1));
        });
    }

    // Home을 부르면 graph의 node 하나를 고르는지다.
    bool GoesHome(Guid graph, Guid node) noexcept {
        return editor::GoMaterialEditorHome(
                   *canvas, tools.nodes.Intern(rocks::material::MaterialOutputNodeTypeName),
                   viewing.Get()) &&
               canvas->Graph() == graph && canvas->Selection().Count() == 1 &&
               canvas->IsSelected(node);
    }

    GraphToolsBench tools;
    SharedPtr<GraphCanvas> canvas;
    SharedPtr<MaterialNodeViewing> viewing;
    uint64 revision = 1;
    int32 shows = 0;
    Guid shown{};
    bool hasBanner = false;
};

} // namespace

// 위에 있는 것이 먼저이고, 접은 노드 안의 출력은 접은 노드의 자리로 견준다.
TEST(MaterialFunctionOutputs_OrdersByPlace) {
    FunctionGraphBench bench;
    REQUIRE(bench.Make());
    Array<Guid> outputs(bench.tools.nodes.env.allocator);
    REQUIRE(ListMaterialFunctionOutputs(bench.tools.document, bench.tools.layout,
                                        bench.tools.nodes.env.names, outputs));
    REQUIRE(outputs.Size() == 3);
    CHECK(outputs[0] == HighOutput && outputs[1] == InnerOutput && outputs[2] == LowOutput);
}

// 처음에는 첫 출력을 띠 없이 보인다. 다른 노드를 보다 멈추면 그 출력으로 돌아가고, 그 출력을 지우면
// 다음 출력을 보인다.
TEST(MaterialNodeViewing_StartsWithTheFirstOutput) {
    FunctionGraphBench bench;
    REQUIRE(bench.Make() && bench.MakeViewing());
    MaterialNodeViewing& viewing = *bench.viewing;
    CHECK(bench.shown == HighOutput && !bench.hasBanner && viewing.IsViewingDefault());
    CHECK(viewing.DefaultNode() == HighOutput);
    viewing.Toggle(Plain);
    CHECK(bench.shown == Plain && bench.hasBanner && !viewing.IsViewingDefault());
    viewing.Toggle(Plain);
    CHECK(bench.shown == HighOutput && !bench.hasBanner);

    REQUIRE(bench.Remove(HighOutput));
    viewing.Update();
    CHECK(bench.shown == InnerOutput && viewing.DefaultNode() == InnerOutput);
    int32 shows = bench.shows;
    viewing.Update();
    CHECK(bench.shows == shows);

    // 다른 출력을 보다가 그것이 첫 출력이 되면 띠가 사라진다.
    viewing.Toggle(LowOutput);
    REQUIRE(bench.shown == LowOutput && bench.hasBanner);
    REQUIRE(bench.RemoveIn(InnerGraph, InnerOutput));
    viewing.Update();
    CHECK(viewing.DefaultNode() == LowOutput && viewing.IsViewingDefault());
    CHECK(bench.shown == LowOutput && !bench.hasBanner);
    shows = bench.shows;
    viewing.Update();
    CHECK(bench.shows == shows);
}

// Home은 보고 있는 출력으로 가고, 출력이 아닌 노드를 보고 있으면 첫 출력으로 간다. 출력이 접은
// 그래프 안이면 그 그래프로 옮긴다.
TEST(MaterialEditor_FunctionHomeGoesToTheOutput) {
    FunctionGraphBench bench;
    REQUIRE(bench.Make() && bench.MakeViewing() && bench.MakeCanvas());
    CHECK(bench.GoesHome(NodeAssetsGraph, HighOutput));
    bench.viewing->Toggle(LowOutput);
    CHECK(bench.GoesHome(NodeAssetsGraph, LowOutput));
    bench.viewing->Toggle(Plain);
    CHECK(bench.GoesHome(NodeAssetsGraph, HighOutput));
    REQUIRE(bench.Remove(HighOutput));
    bench.viewing->Update();
    CHECK(bench.GoesHome(InnerGraph, InnerOutput));
}

// 정리는 이어지지 않은 입력과 그 Preview에 이은 것을 남긴다. 접은 노드 안에 있으면 접은 노드도
// 남는다.
TEST(MaterialUnusedNodes_KeepsFunctionInputs) {
    GraphToolsBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.Add(0, LowOutput, OutputType) && bench.Add(0, ToolNode(20), InputType) &&
            bench.Add(0, ToolNode(21), ColorType) &&
            bench.AddCollapsed(InnerGraph, Folded, FoldedIn, FoldedOut) &&
            bench.Add(1, ToolNode(22), InputType) && bench.Add(1, ToolNode(23), ColorType) &&
            bench.AddCollapsed(SecondInnerGraph, ToolNode(24), ToolNode(25), ToolNode(26)) &&
            bench.Add(0, ToolNode(27), ColorType) &&
            bench.Wire(0, ToolNode(27), "Result", ToolNode(20), "Preview") && bench.Open());
    CHECK(bench.CleanUp() == 3);
    CHECK(bench.Has(ToolNode(20)) && bench.Has(ToolNode(22)) && bench.Has(Folded));
    CHECK(bench.Has(ToolNode(27)) &&
          bench.HasWire(ToolNode(27), "Result", ToolNode(20), "Preview"));
    CHECK(!bench.Has(ToolNode(21)) && !bench.Has(ToolNode(23)) && !bench.Has(ToolNode(24)));
}

} // namespace material_function_graph_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
