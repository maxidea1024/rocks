#include "GraphCommentTestBench.h"

#include <Core/Text/NamePool.h>
#include <GraphView/GraphTitleBar.h>
#include <Localization/Text.h>
#include <Localization/TextContext.h>
#include <NodeGraph/GraphFold.h>
#include <TestSupport/Test.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>

#include <Base/InitializerList.h>

// 접기와 펼치기 시험이다(Docs/Design/NodeGraph 11.4.27절): 접은 그래프의 자리와 경계 핀, 함께 가는
// 주석, 펼친 뒤의 자리와 선택, 접히지 않는 노드, 메뉴 항목, 접힌 노드의 제목과 이름 바꾸기.

using namespace rocks;

namespace graph_canvas_fold_tests_file {

using namespace rocks::editor::test::comment;
using editor::GraphCanvas;

// 고른 셋(ParamA, Add, 안쪽 주석)의 평균을 격자에 맞춘 자리다.
constexpr Vec2 FoldedPlace{224, 96};

struct FoldBench : CommentBench {
    // 지금 고른 노드가 하나면 그것이다.
    Guid Selected() noexcept {
        Guid only;
        for (const Guid& node : Canvas().Selection()) {
            only = node;
        }

        return Canvas().Selection().Count() == 1 ? only : Guid{};
    }

    // ParamA와 Add, 안쪽 주석을 접는다.
    bool Fold() noexcept {
        const Guid nodes[] = {SampleParamA, SampleAdd};
        const Guid comments[] = {InnerComment};
        Canvas().SetSelection(nodes, comments);
        if (!Canvas().CanCollapseSelection() || !Canvas().CollapseSelection().IsSuccess() ||
            !bench.Paint()) {
            return false;
        }

        folded = Selected();
        return folded != Guid{};
    }

    template <typename Visit>
    bool VisitFolded(Visit&& visit) noexcept {
        auto read = model->Read();
        if (!read) {
            return false;
        }

        for (const Graph& graph : read.Value().Document().graphs) {
            if (graph.role != GraphRole::Collapsed || graph.ownerNode != folded) {
                continue;
            }

            for (const GraphLayout& layout : read.Value().Layout().graphs) {
                if (layout.graph == graph.id) {
                    visit(graph, layout);
                    return true;
                }
            }
        }

        return false;
    }

    bool KeyIs(Name key, StringView text) noexcept {
        auto name = bench.env.names.Acquire(key);
        return name && name.Value().View() == text;
    }

    bool TitleIs(StringView expected) noexcept {
        const editor::GraphNodeElement* element = Canvas().FindNodeElement(folded);
        if (element == nullptr) {
            return false;
        }

        SourceTextContextProvider source;
        auto title = ResolveText(element->Content().title, source.Acquire());
        return title && title.Value().value.View() == expected;
    }

    ui::MenuRow* Row(StringView label) noexcept {
        ui::MenuPanel* panel = Canvas().OpenedContextMenu();
        for (usize index = 0; panel != nullptr && index < panel->ChildCount(); ++index) {
            ui::Element* child = panel->ChildAt(index);
            if (child != nullptr && child->IsA<ui::MenuRow>() &&
                ui::StaticElementCast<ui::MenuRow>(*child).LabelText() == label) {
                return &ui::StaticElementCast<ui::MenuRow>(*child);
            }
        }

        return nullptr;
    }

    Guid folded;
};

TEST(GraphView_CollapseSelection) {
    FoldBench fold;
    REQUIRE(fold.ok);
    REQUIRE(fold.Fold());
    CHECK(fold.NodeAt(fold.folded, FoldedPlace));
    CHECK(fold.SelectionIs({fold.folded}, {}));
    CHECK(!fold.DocumentBox(InnerComment) && fold.DocumentBox(OuterComment));
    CHECK(fold.model->lastTitle.View() == "Collapse Nodes");
    CHECK(fold.TitleIs(FoldedGraphTitle));

    // 경계 핀의 차례는 위에 있는 Add의 것이 먼저고, 이름은 안쪽 핀의 것이다.
    REQUIRE(fold.VisitFolded([&](const Graph& graph, const GraphLayout& layout) noexcept {
        CHECK(graph.nodes.Size() == 4 && layout.comments.Size() == 1);
        REQUIRE(graph.inputs.Size() == 1 && graph.outputs.Size() == 2);
        CHECK(fold.KeyIs(graph.inputs[0].key, "B"));
        CHECK(fold.KeyIs(graph.outputs[0].key, "Result"));
        CHECK(fold.KeyIs(graph.outputs[1].key, "Value"));
        const NodeTypeRegistry& registry = fold.bench.env.registry;
        for (const GraphNode& node : graph.nodes) {
            for (const NodeLayout& place : layout.nodes) {
                if (place.node != node.id) {
                    continue;
                }

                if (registry.IsGraphInput(node.type)) {
                    // 주석까지 센 왼쪽 끝 64에서 160 왼쪽이고, 오른쪽 끝 496에서 300 오른쪽이다.
                    CHECK(place.position == Vec2(-96, 96));
                } else if (registry.IsGraphOutput(node.type)) {
                    CHECK(place.position == Vec2(800, 96));
                }
            }
        }
    }));

    // 되돌리면 그대로다.
    REQUIRE(fold.Undo());
    CHECK(fold.NodeAt(SampleParamA, CommentPlaceA) && fold.NodeAt(SampleAdd, CommentPlaceAdd));
    CHECK(fold.DocumentBox(InnerComment).HasValue());
}

TEST(GraphView_ExpandSelection) {
    FoldBench fold;
    REQUIRE(fold.ok && fold.Fold());
    GraphCanvas& canvas = fold.Canvas();
    REQUIRE(canvas.CanExpandSelection());
    REQUIRE(canvas.ExpandSelection().IsSuccess() && fold.bench.Paint());
    CHECK(fold.SelectionIs({SampleParamA, SampleAdd}, {InnerComment}));
    // 평균이 접힌 노드의 자리에 오고 격자에 맞으므로 처음 자리로 돌아온다.
    CHECK(fold.NodeAt(SampleParamA, CommentPlaceA) && fold.NodeAt(SampleAdd, CommentPlaceAdd));
    const Optional<Box2<float>> box = fold.DocumentBox(InnerComment);
    REQUIRE(box);
    CHECK(box->min == InnerPlace);
    CHECK(!fold.VisitFolded([](const Graph&, const GraphLayout&) noexcept {}));
    CHECK(!canvas.CanExpandSelection());

    // 펼침은 되돌리기 하나다.
    REQUIRE(fold.Undo());
    CHECK(fold.VisitFolded([](const Graph&, const GraphLayout&) noexcept {}));
}

TEST(GraphView_ExpandConnectedCollapsedNodes) {
    // 서로 이어진 접힌 노드 둘을 한 번에 편다.
    FoldBench fold;
    REQUIRE(fold.ok);
    GraphCanvas& canvas = fold.Canvas();
    const Guid first[] = {SampleParamA};
    canvas.SetSelection(first);
    REQUIRE(canvas.CollapseSelection().IsSuccess() && fold.bench.Paint());
    const Guid left = fold.Selected();
    const Guid second[] = {SampleAdd};
    canvas.SetSelection(second);
    REQUIRE(canvas.CollapseSelection().IsSuccess() && fold.bench.Paint());
    const Guid both[] = {left, fold.Selected()};
    canvas.SetSelection(both);
    REQUIRE(canvas.ExpandSelection().IsSuccess() && fold.bench.Paint());
    CHECK(fold.SelectionIs({SampleParamA, SampleAdd}, {}));
    auto read = fold.model->Read();
    REQUIRE(read);
    const Graph* main = read.Value().View().FindGraph(SampleMain);
    REQUIRE(main != nullptr);
    bool linked = false;
    for (const GraphEdge& edge : main->edges) {
        linked = linked || (edge.fromNode == SampleParamA && edge.toNode == SampleAdd);
    }

    CHECK(linked);
}

TEST(GraphView_CollapseMenuAndRename) {
    FoldBench fold;
    REQUIRE(fold.ok);
    GraphCanvas& canvas = fold.Canvas();
    REQUIRE(canvas.OpenNodeContextMenu(SampleAdd, {0, 0}));
    REQUIRE(fold.bench.Paint());
    CHECK(fold.Row("Collapse Nodes") != nullptr && fold.Row("Expand Node") == nullptr);
    canvas.CloseContextMenu();

    REQUIRE(fold.Fold());
    REQUIRE(canvas.OpenNodeContextMenu(fold.folded, {0, 0}));
    REQUIRE(fold.bench.Paint());
    CHECK(fold.Row("Collapse Nodes") != nullptr && fold.Row("Expand Node") != nullptr);
    CHECK(fold.Row("Rename") != nullptr);
    canvas.CloseContextMenu();

    // 이름을 고치면 접은 그래프의 이름과 노드의 제목이 함께 바뀐다.
    REQUIRE(fold.bench.app.SetFocus(0, *fold.bench.canvas));
    REQUIRE(canvas.RenameNode(fold.folded) && fold.Type("Rust"));
    REQUIRE(fold.Press(input::Key::Enter));
    CHECK(canvas.RenamingNode() == Guid{} && fold.TitleIs("Rust"));
    CHECK(fold.VisitFolded([](const Graph&, const GraphLayout& layout) noexcept {
        CHECK(layout.title.View() == "Rust");
    }));
    REQUIRE(fold.Undo());
    CHECK(fold.TitleIs(FoldedGraphTitle));

    // 빈 이름은 버린다.
    REQUIRE(canvas.RenameNode(fold.folded) && fold.Type(" "));
    REQUIRE(fold.Press(input::Key::Enter));
    CHECK(canvas.RenamingNode() == fold.folded);
    REQUIRE(fold.Press(input::Key::Escape));
    CHECK(fold.TitleIs(FoldedGraphTitle));
}

TEST(GraphView_CollapseRefusals) {
    FoldBench fold;
    REQUIRE(fold.ok);
    GraphCanvas& canvas = fold.Canvas();
    canvas.SetSelection({});
    CHECK(!canvas.CanCollapseSelection() && !canvas.CanExpandSelection());
    const uint32 executes = fold.model->executes;
    CHECK(canvas.CollapseSelection().IsSuccess() && canvas.ExpandSelection().IsSuccess());
    // 종류를 모르는 노드는 접지 않는다.
    const Guid unknown[] = {SampleUnknown};
    canvas.SetSelection(unknown);
    CHECK(!canvas.CanCollapseSelection());
    CHECK(canvas.CollapseSelection().IsSuccess() && fold.model->executes == executes);

    // 접은 그래프 안의 입력과 출력은 접지 않는다.
    REQUIRE(canvas.SetGraph(SampleCollapsed) && fold.bench.Paint());
    const Guid boundary[] = {SampleInnerInput, SampleInnerOutput};
    canvas.SetSelection(boundary);
    CHECK(!canvas.CanCollapseSelection());
}

} // namespace graph_canvas_fold_tests_file
