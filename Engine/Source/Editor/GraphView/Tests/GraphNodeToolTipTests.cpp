#include "GraphLinkedNodeTestBench.h"
#include "../Private/GraphThumbnail.h"

#include <GraphView/GraphNodeToolTip.h>
#include <GraphView/GraphPinPresenter.h>
#include <TestSupport/Test.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/TextLabel.h>

// 노드의 툴팁과 작은 그림의 시험이다(Docs/Design/NodeGraph 11.4.23절 GD-V174).

using namespace rocks;

namespace graph_node_tooltip_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using namespace rocks::editor::test::linked;
using editor::GraphCanvas;
using editor::GraphNodeToolTip;
using editor::GraphNodeToolTipLine;
using editor::GraphPinPresentation;
using editor::GraphPinPresentationQuery;
using editor::GraphPinPresenter;
using editor::GraphThumbnail;

namespace {

constexpr double ToolTipDelay = 0.5;
constexpr Guid MissingGraph = Id(900);

// 상태에만 툴팁을 준다.
class ToolTipPresenter final : public GraphPinPresenter {
public:
    explicit ToolTipPresenter(uint32& siblingCount) noexcept : siblings(siblingCount) {
    }

    bool Update(const GraphReadView& view, Guid graph) noexcept override {
        (void)view;
        (void)graph;
        return false;
    }

    void Present(const GraphPinPresentationQuery& query,
                 GraphPinPresentation& out) const noexcept override {
        (void)query;
        (void)out;
    }

    bool HasNodeToolTips() const noexcept override {
        return true;
    }

    Result<bool> DescribeNodeToolTip(const GraphReadView& view, const GraphNode& node,
                                     GraphNodeToolTip& out) const noexcept override {
        (void)view;
        ++asked;
        if (node.id == Entry) {
            return Result<bool>::Success(false);
        }

        out.title = Text::FromValue("Title");
        GraphNodeToolTipLine warning{Text::FromValue("Broken"), true};
        GraphNodeToolTipLine line{Text::FromValue("Line")};
        if (!out.lines.TryPushBack(Move(warning)) || !out.lines.TryPushBack(Move(line))) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }

        out.thumbnailGraph = picture;
        out.thumbnailLabel = Text::FromValue("Corner");
        return Result<bool>::Success(true);
    }

    Result<SharedPtr<GraphPinPresenter>> MakeSibling(Allocator& allocator) const noexcept override {
        ++siblings;
        auto made = SharedPtr<ToolTipPresenter>::TryMake(allocator, siblings);
        return made ? Result<SharedPtr<GraphPinPresenter>>::Success(
                          SharedPtr<GraphPinPresenter>(made.Value()))
                    : Result<SharedPtr<GraphPinPresenter>>::Failure(made.Error());
    }

    Guid picture = SampleMain;
    mutable uint32 asked = 0;
    uint32& siblings;
};

struct ToolTipBench : LinkedBench {
    bool Open() noexcept {
        auto made = SharedPtr<ToolTipPresenter>::TryMake(bench.env.allocator, siblings);
        if (!made || !Start() || !bench.app.SetToolTipTiming(ToolTipDelay, 0.0)) {
            return false;
        }

        presenter = made.Value();
        Canvas().SetPinPresenter(SharedPtr<GraphPinPresenter>(presenter));
        return Frame(0.0);
    }

    bool Frame(double seconds) noexcept {
        bench.clock.Advance(seconds);
        bench.app.BeginFrame();
        return bench.Paint();
    }

    bool Wait() noexcept {
        return Frame(ToolTipDelay * 2.0) && Frame(0.0);
    }

    bool IsOpen() const noexcept {
        return bench.app.IsToolTipOpen(0);
    }

    // 캔버스보다 늦게 부서진다.
    uint32 siblings = 0;
    SharedPtr<ToolTipPresenter> presenter;
};

// 툴팁 안의 줄과 그림을 담은 칸이다.
ui::Element* ColumnOf(const Result<SharedPtr<ui::Element>>& tip) noexcept {
    return tip && tip.Value()->ChildCount() == 1 ? tip.Value()->ChildAt(0) : nullptr;
}

StringView LabelText(ui::Element* element) noexcept {
    const auto* label = ui::ElementCast<ui::TextLabel>(element);
    return label != nullptr ? label->GetText() : StringView();
}

} // namespace

TEST(GraphView_NodeToolTipOpens) {
    ToolTipBench linked;
    REQUIRE(linked.Open());
    GraphCanvas& canvas = linked.Canvas();
    CHECK(!canvas.HasToolTip());
    REQUIRE(linked.Move(linked.Body(StateA)));
    CHECK(canvas.HasToolTip() && !linked.IsOpen() && linked.presenter->asked == 0);
    REQUIRE(linked.Wait());
    CHECK(linked.IsOpen() && linked.presenter->asked == 1);

    // 같은 노드의 테두리로 가도 그대로다.
    REQUIRE(linked.Move(linked.Border(StateA)) && linked.Frame(0.0));
    REQUIRE(canvas.HoveredPin());
    CHECK(linked.IsOpen() && linked.presenter->asked == 1);

    // 연결 노드로 가면 닫고 다시 기다린다.
    REQUIRE(linked.Move(linked.Body(AToB)) && linked.Frame(0.0));
    CHECK(!linked.IsOpen());
    REQUIRE(linked.Wait());
    CHECK(linked.IsOpen() && linked.presenter->asked == 2);

    // 처리기가 줄 것이 없다고 하면 뜨지 않는다.
    REQUIRE(linked.Move(linked.Body(Entry)) && linked.Wait());
    CHECK(linked.presenter->asked == 3 && !linked.IsOpen());
    REQUIRE(linked.Move(LinkedEmptyPoint) && linked.Wait());
    CHECK(!canvas.HasToolTip() && !linked.IsOpen());
}

TEST(GraphView_NodeToolTipContent) {
    ToolTipBench linked;
    REQUIRE(linked.Open());
    REQUIRE(linked.Move(linked.Body(StateA)));
    const auto tip = linked.Canvas().MakeToolTip();
    REQUIRE(tip);
    ui::Element* column = ColumnOf(tip);
    REQUIRE(column != nullptr && column->ChildCount() == 4);
    CHECK(LabelText(column->ChildAt(0)) == "Title");
    CHECK(LabelText(column->ChildAt(1)) == "Broken");
    CHECK(LabelText(column->ChildAt(2)) == "Line");
    const auto* warning = ui::ElementCast<ui::TextLabel>(column->ChildAt(1));
    const auto* line = ui::ElementCast<ui::TextLabel>(column->ChildAt(2));
    CHECK(!(warning->GetColor() == line->GetColor()));

    // 그림은 읽기 전용이고 전체가 들어온다. 처리기는 자기 것이다.
    auto* thumbnail = ui::ElementCast<GraphThumbnail>(column->ChildAt(3));
    REQUIRE(thumbnail != nullptr && thumbnail->Canvas() != nullptr);
    CHECK(linked.siblings == 1);
    REQUIRE(thumbnail->Arrange(ui::Geometry::Root(editor::GraphThumbnailSize, {})));
    const GraphCanvas& picture = *thumbnail->Canvas();
    CHECK(picture.IsReadOnly() && !linked.Canvas().IsReadOnly());
    CHECK(picture.Graph() == SampleMain);
    const Guid shown[] = {Entry, StateA, StateB, Lone};
    for (const Guid& node : shown) {
        const Optional<Box2<float>> bounds = picture.NodeBounds(node);
        REQUIRE(bounds);
        const Vec2 low = picture.View().GraphToPanel(bounds->min);
        const Vec2 high = picture.View().GraphToPanel(bounds->max);
        CHECK(low.x >= 0.0f && low.y >= 0.0f);
        CHECK(high.x <= editor::GraphThumbnailSize.x && high.y <= editor::GraphThumbnailSize.y);
    }

    // 처리기를 떼면 그림도 모델과 처리기를 놓는다.
    linked.Canvas().SetPinPresenter({});
    CHECK(picture.PinPresenter().Get() == nullptr);

    // 없는 그래프면 글만 있다.
    linked.presenter->picture = MissingGraph;
    linked.Canvas().SetPinPresenter(SharedPtr<GraphPinPresenter>(linked.presenter));
    REQUIRE(linked.Frame(0.0) && linked.Move(linked.Body(StateA)));
    const auto plain = linked.Canvas().MakeToolTip();
    REQUIRE(ColumnOf(plain) != nullptr);
    CHECK(ColumnOf(plain)->ChildCount() == 3);
}

// 진단의 글은 맨 위에 있다. 처리기가 줄 것이 없는 노드에도 뜬다.
TEST(GraphView_NodeToolTipShowsDiagnostics) {
    ToolTipBench linked;
    REQUIRE(linked.Open());
    Allocator& allocator = linked.bench.env.allocator;
    const auto make = [&](Guid node, GraphDiagnosticSeverity severity, StringView text) noexcept {
        GraphDiagnostic diagnostic(allocator);
        diagnostic.graph = SampleMain;
        diagnostic.node = node;
        diagnostic.severity = severity;
        CHECK(diagnostic.message.TryAppend(text));
        return diagnostic;
    };
    const GraphDiagnostic marks[] = {make(StateA, GraphDiagnosticSeverity::Error, "No pose"),
                                     make(Entry, GraphDiagnosticSeverity::Warning, "Unused")};
    REQUIRE(linked.Move(linked.Body(StateA)) && linked.Wait());
    REQUIRE(linked.IsOpen());

    // 떠 있는 동안 진단이 바뀌면 닫고, 같은 진단이면 그대로 둔다.
    REQUIRE(linked.Canvas().SetDiagnostics(marks) && linked.Frame(0.0));
    CHECK(!linked.IsOpen());
    REQUIRE(linked.Move(linked.Body(StateA) + Vec2{1, 0}) && linked.Wait());
    REQUIRE(linked.IsOpen());
    REQUIRE(linked.Canvas().SetDiagnostics(marks) && linked.Frame(0.0));
    CHECK(linked.IsOpen());

    const auto tip = linked.Canvas().MakeToolTip();
    ui::Element* const column = ColumnOf(tip);
    REQUIRE(column != nullptr && column->ChildCount() == 5);
    CHECK(LabelText(column->ChildAt(0)) == "No pose");
    CHECK(LabelText(column->ChildAt(1)) == "Title");

    REQUIRE(linked.Move(linked.Body(Entry)));
    const auto alone = linked.Canvas().MakeToolTip();
    REQUIRE(ColumnOf(alone) != nullptr);
    CHECK(ColumnOf(alone)->ChildCount() == 1);
    CHECK(LabelText(ColumnOf(alone)->ChildAt(0)) == "Unused");
}

TEST(GraphView_NodeToolTipFollowsTheGraph) {
    ToolTipBench linked;
    REQUIRE(linked.Open());
    REQUIRE(linked.Drag(linked.Border(StateA), linked.Body(Lone)));
    REQUIRE(linked.Move(linked.Body(StateB)) && linked.Wait());
    REQUIRE(linked.IsOpen());
    const uint32 asked = linked.presenter->asked;

    // 문서가 바뀌면 닫는다. 포인터가 다시 움직이면 새 글을 묻는다.
    REQUIRE(linked.bench.model->Undo().IsSuccess() && linked.Frame(0.0));
    CHECK(!linked.IsOpen());
    REQUIRE(linked.Move(linked.Body(StateB) + Vec2{1, 0}) && linked.Wait());
    CHECK(linked.IsOpen() && linked.presenter->asked == asked + 1);

    // 끄는 동안에는 뜨지 않는다.
    REQUIRE(linked.Down(linked.Body(StateB)));
    REQUIRE(linked.Move(linked.Body(StateB) + Vec2{32, 0}) && linked.Wait());
    CHECK(!linked.IsOpen() && linked.presenter->asked == asked + 1);
    REQUIRE(linked.Up(linked.Body(StateB)));
}

// 그래프나 노드를 모두 다시 만들면 옛 노드의 툴팁도 닫는다. 돌아온 같은 노드에는 다시 뜬다.
TEST(GraphView_NodeToolTipClosesWithTheNodes) {
    ToolTipBench linked;
    REQUIRE(linked.Open());
    GraphCanvas& canvas = linked.Canvas();
    REQUIRE(linked.Move(linked.Body(StateA)) && linked.Wait());
    REQUIRE(linked.IsOpen());
    const uint32 asked = linked.presenter->asked;

    // 툴팁은 다음 프레임의 처음에 닫힌다.
    REQUIRE(canvas.SetModel({}) && linked.Frame(0.0) && linked.Frame(0.0));
    CHECK(!canvas.HasToolTip() && !linked.IsOpen());
    REQUIRE(canvas.SetModel(linked.bench.model) && linked.Frame(0.0));
    REQUIRE(linked.Move(linked.Body(StateA) + Vec2{1, 0}) && linked.Wait());
    CHECK(linked.IsOpen() && linked.presenter->asked == asked + 1);

    canvas.SetReadOnly(true);
    REQUIRE(linked.Frame(0.0) && linked.Frame(0.0));
    CHECK(!linked.IsOpen());
}

TEST(GraphView_ReadOnlyCanvas) {
    LinkedBench linked;
    REQUIRE(linked.Start());
    GraphCanvas& canvas = linked.Canvas();
    REQUIRE(linked.Down(linked.Border(StateA)) && linked.Move(linked.Body(Lone)));
    REQUIRE(canvas.ConnectDragOpen());
    canvas.SetReadOnly(true);
    CHECK(canvas.IsReadOnly() && !canvas.ConnectDragOpen());
    CHECK(!linked.bench.model->IsReadOnly());
    REQUIRE(linked.Up(linked.Body(Lone)) && linked.bench.Paint());

    // 잇지도 옮기지도 지우지도 못한다. 고르기는 된다.
    REQUIRE(linked.Drag(linked.Border(StateA), linked.Body(Lone)));
    REQUIRE(linked.Drag(linked.Body(StateB), LinkedEmptyPoint));
    REQUIRE(linked.Click(linked.Body(StateA)));
    CHECK(canvas.IsSelected(StateA));
    CHECK(!linked.bench.model->CanUndo());

    canvas.SetReadOnly(false);
    REQUIRE(linked.bench.Paint());
    REQUIRE(linked.Drag(linked.Border(StateA), linked.Body(Lone)));
    CHECK(linked.bench.model->CanUndo());
}

} // namespace graph_node_tooltip_tests_file
