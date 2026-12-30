#include "GraphLinkedNodeTestBench.h"
#include "../Private/GraphArrowLayer.h"

#include <Core/Math/MathUtility.h>
#include <GraphView/GraphPinPresenter.h>
#include <GraphView/GraphWireLook.h>
#include <TestSupport/Test.h>

// 연결 노드의 자리와 화살표 시험이다(Docs/Design/NodeGraph 11.4.23절 GD-V169–GD-V172).

using namespace rocks;

namespace graph_linked_node_arrow_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using namespace rocks::editor::test::linked;
using editor::GraphArrowEntry;
using editor::GraphArrowLayer;
using editor::GraphArrowPath;
using editor::GraphCanvas;
using editor::GraphHit;
using editor::GraphHitKind;
using editor::GraphNodeElement;
using editor::GraphNodePresentation;
using editor::GraphPinPresentation;
using editor::GraphPinPresentationQuery;
using editor::GraphPinPresenter;
using editor::GraphPlacedLink;
using editor::GraphViewTransform;

namespace {

inline constexpr Guid SecondLink = Id(220);
inline constexpr Guid ThirdLink = Id(221);
inline constexpr Guid Holder = Id(230);
inline constexpr float PlaceTolerance = 0.01f;

// 연결 노드의 차례와 반투명, 함께 올릴 노드를 시험이 정한다.
class ArrowPresenter final : public GraphPinPresenter {
public:
    bool Update(const GraphReadView& view, Guid graph) noexcept override {
        (void)view;
        (void)graph;
        const bool changed = dirty;
        dirty = false;
        return changed;
    }

    void Present(const GraphPinPresentationQuery& query,
                 GraphPinPresentation& out) const noexcept override {
        (void)query;
        (void)out;
    }

    void PresentNode(const GraphReadView& view, const GraphNode& node,
                     GraphNodePresentation& out) const noexcept override {
        (void)view;
        out.order = node.id == front ? -1 : 0;
        out.translucent = allTranslucent || node.id == translucent;
    }

    Result<void> CollectRelatedNodes(const GraphReadView& view, const GraphNode& node,
                                     Array<Guid>& out) const noexcept override {
        (void)view;
        return node.id == Lone ? out.TryPushBack(StateB) : Result<void>::Success();
    }

    Guid front;
    Guid translucent;
    bool allTranslucent = false;
    bool dirty = false;
};

const GraphArrowLayer& Layer(LinkedBench& linked) noexcept {
    return *linked.Canvas().ArrowLayer();
}

// 두 상자에서 계산한 자리에 있는가다. 연결 노드가 하나인 화살표에 쓴다.
bool SitsBetween(LinkedBench& linked, Guid from, Guid link, Guid to) noexcept {
    const Optional<Box2<float>> fromBox = linked.Canvas().NodeBounds(from);
    const Optional<Box2<float>> toBox = linked.Canvas().NodeBounds(to);
    const GraphNodeElement* element = linked.Node(link);
    if (!fromBox || !toBox || element == nullptr) {
        return false;
    }

    const GraphArrowPath path = editor::ComputeGraphArrowPath(*fromBox, *toBox);
    GraphPlacedLink placed[1];
    placed[0].node = link;
    placed[0].size = element->Layout().size;
    editor::PlaceGraphLinks(path, placed);
    return element->GraphPosition().Equals(placed[0].position, PlaceTolerance) &&
           element->LinkDirection().Equals(path.direction, PlaceTolerance);
}

Vec2 CenterOf(LinkedBench& linked, Guid node) noexcept {
    const Optional<Box2<float>> bounds = linked.Canvas().NodeBounds(node);
    return bounds ? linked.Canvas().View().GraphToPanel(bounds->Center()) : Vec2{-1, -1};
}

bool SamePaint(const Optional<LinearColor>& painted, LinearColor expected) noexcept {
    return painted && *painted == expected;
}

} // namespace

TEST(GraphView_LinksSitBetweenTheirEnds) {
    LinkedBench linked;
    REQUIRE(linked.Start());
    CHECK(linked.Canvas().IsLinkNode(AToB) && !linked.Canvas().IsLinkNode(StateA));
    CHECK(SitsBetween(linked, StateA, AToB, StateB));
    CHECK(SitsBetween(linked, StateB, BToA, StateA));
    // 마주 보는 두 화살표는 서로 다른 쪽에 놓인다.
    const float middle = CenterOf(linked, StateA).y;
    CHECK(CenterOf(linked, AToB).y < middle && CenterOf(linked, BToA).y > middle);

    const GraphArrowLayer& layer = Layer(linked);
    CHECK(layer.Arrows().Size() == 3);
    const GraphArrowEntry* forward = layer.FindArrow(StateA, StateB, true);
    const GraphArrowEntry* entry = layer.FindArrow(Entry, StateA, false);
    REQUIRE(forward != nullptr && entry != nullptr);
    CHECK(forward->placed && forward->links.Size() == 1 && forward->painted);
    CHECK(entry->placed && entry->links.IsEmpty() && entry->painted);
    CHECK(layer.FindArrow(StateB, StateA, true) != nullptr);

    // 간선은 표에 남고 곡선으로는 그리지 않는다.
    GraphCanvas& canvas = linked.Canvas();
    CHECK(canvas.WireCount() == linked.EdgeCount());
    auto read = linked.bench.model->Read();
    REQUIRE(read);
    for (const GraphEdge& edge : read.Value().Document().graphs[0].edges) {
        CHECK(!canvas.PaintedWireLook(edge));
    }
}

TEST(GraphView_LinksFollowMovedEnds) {
    LinkedBench linked;
    REQUIRE(linked.Start());
    GraphCanvas& canvas = linked.Canvas();
    const Vec2 body = linked.Body(StateB);
    REQUIRE(linked.Down(body) && linked.Move(body + Vec2{64, 128}));
    REQUIRE(canvas.NodeDragOpen());
    CHECK(SitsBetween(linked, StateA, AToB, StateB));
    CHECK(SitsBetween(linked, StateB, BToA, StateA));
    REQUIRE(linked.Up(body + Vec2{64, 128}));
    REQUIRE(linked.bench.model->Undo().IsSuccess() && linked.bench.Paint());
    CHECK(SitsBetween(linked, StateA, AToB, StateB));

    // B를 옮기면 B에 닿은 화살표 둘만 다시 계산한다.
    const Guid chosen[] = {StateB};
    canvas.SetSelection(chosen);
    REQUIRE(linked.bench.Paint());
    uint64 before = Layer(linked).placeCount;
    REQUIRE(canvas.NudgeSelection({0, 16}).IsSuccess() && linked.bench.Paint());
    CHECK(Layer(linked).placeCount == before + 2);
    CHECK(SitsBetween(linked, StateA, AToB, StateB));

    // 아무 화살표도 닿지 않은 노드와 보기는 계산을 부르지 않는다.
    const Guid lone[] = {Lone};
    canvas.SetSelection(lone);
    before = Layer(linked).placeCount;
    REQUIRE(canvas.NudgeSelection({0, 16}).IsSuccess() && linked.bench.Paint());
    GraphViewTransform moved = canvas.View();
    moved.viewOffset = moved.viewOffset + Vec2{40, 24};
    canvas.SetView(moved);
    REQUIRE(linked.bench.Paint() && linked.bench.Wheel(LinkedEmptyPoint, 1.0f) &&
            linked.bench.Paint());
    CHECK(Layer(linked).placeCount == before);
}

TEST(GraphView_ParallelLinksKeepTheirOrder) {
    LinkedBench linked;
    REQUIRE(linked.AddNode(SecondLink, linked.link, PlaceStale));
    REQUIRE(linked.AddNode(ThirdLink, linked.link, PlaceStale));
    REQUIRE(linked.AddEdge(StateA, SecondLink) && linked.AddEdge(SecondLink, StateB));
    REQUIRE(linked.AddEdge(StateA, ThirdLink) && linked.AddEdge(ThirdLink, StateB));
    REQUIRE(linked.Start());
    const auto presenter = SharedPtr<ArrowPresenter>::TryMake(linked.bench.env.allocator);
    REQUIRE(presenter);
    presenter.Value()->front = ThirdLink;
    linked.Canvas().SetPinPresenter(presenter.Value());
    REQUIRE(linked.bench.Paint());

    // 차례가 앞선 것이 출발에 가깝다. 같으면 id 순이다.
    const GraphArrowEntry* arrow = Layer(linked).FindArrow(StateA, StateB, true);
    REQUIRE(arrow != nullptr && arrow->links.Size() == 3);
    const float third = CenterOf(linked, ThirdLink).x;
    const float first = CenterOf(linked, AToB).x;
    const float second = CenterOf(linked, SecondLink).x;
    CHECK(third < first && first < second);
    CHECK(math::Abs(CenterOf(linked, ThirdLink).y - CenterOf(linked, SecondLink).y) <
          PlaceTolerance);

    // 모양만 바뀌어도 줄을 다시 세운다.
    presenter.Value()->front = SecondLink;
    presenter.Value()->dirty = true;
    linked.Canvas().RefreshPinPresentation();
    REQUIRE(linked.bench.Paint());
    CHECK(CenterOf(linked, SecondLink).x < CenterOf(linked, AToB).x);
}

TEST(GraphView_ArrowsFollowEdgeEdits) {
    LinkedBench linked;
    REQUIRE(linked.Start());
    GraphCanvas& canvas = linked.Canvas();
    const Guid doomed[] = {AToB};
    canvas.SetSelection(doomed);
    REQUIRE(canvas.DeleteSelection().IsSuccess() && linked.bench.Paint());
    CHECK(Layer(linked).FindArrow(StateA, StateB, true) == nullptr);
    CHECK(Layer(linked).Arrows().Size() == 2);
    REQUIRE(linked.bench.model->Undo().IsSuccess() && linked.bench.Paint());
    CHECK(Layer(linked).FindArrow(StateA, StateB, true) != nullptr);
    CHECK(SitsBetween(linked, StateA, AToB, StateB));

    // 상태를 지우면 닿은 화살표가 모두 사라진다.
    const Guid state[] = {StateB};
    canvas.SetSelection(state);
    REQUIRE(canvas.DeleteSelection().IsSuccess() && linked.bench.Paint());
    CHECK(Layer(linked).Arrows().Size() == 1);
}

// 처음 맞추기와 찾아가기는 문서에 적힌 옛 자리가 아니라 계산한 자리를 쓴다.
TEST(GraphView_FitUsesComputedLinkPlaces) {
    constexpr Vec2 FarAway{20000, 20000};
    LinkedBench linked;
    REQUIRE(linked.AddNode(SecondLink, linked.link, FarAway));
    REQUIRE(linked.AddEdge(StateA, SecondLink) && linked.AddEdge(SecondLink, StateB));
    REQUIRE(linked.Start());
    GraphCanvas& canvas = linked.Canvas();
    REQUIRE(canvas.FitAll() && linked.bench.Paint());
    const Guid nodes[] = {Entry, StateA, StateB, Lone, SecondLink};
    for (const Guid& node : nodes) {
        CHECK(canvas.IsNodeInView(node));
    }

    REQUIRE(canvas.JumpToNode(SecondLink) && linked.bench.Paint());
    CHECK(CenterOf(linked, SecondLink).Equals(editor::test::CanvasViewport * 0.5f, 1.0f));
}

TEST(GraphView_LinksDoNotMove) {
    LinkedBench linked;
    REQUIRE(linked.Start());
    GraphCanvas& canvas = linked.Canvas();

    // 누르고 끌면 고르기만 한다.
    const Vec2 at = CenterOf(linked, AToB);
    REQUIRE(linked.Drag(at, at + Vec2{0, -80}));
    CHECK(canvas.IsSelected(AToB) && canvas.Selection().Count() == 1);
    CHECK(!linked.bench.model->CanUndo());
    CHECK(SitsBetween(linked, StateA, AToB, StateB));
    CHECK(canvas.NudgeSelection({16, 0}).IsSuccess());
    CHECK(!linked.bench.model->CanUndo());

    // 상태와 함께 골라도 적힌 자리는 그대로다.
    const Guid both[] = {StateA, AToB};
    canvas.SetSelection(both);
    REQUIRE(linked.bench.Paint());
    CHECK(!canvas.CanAlignSelection() && !canvas.CanAutoArrange());
    REQUIRE(canvas.NudgeSelection({16, 0}).IsSuccess() && linked.bench.Paint());
    REQUIRE(linked.Stored(StateA) && linked.Stored(AToB));
    CHECK((*linked.Stored(StateA) == PlaceA + Vec2{16, 0}));
    CHECK(*linked.Stored(AToB) == PlaceStale);
    const Vec2 body = linked.Body(StateA);
    REQUIRE(linked.Drag(body, body + Vec2{0, 32}));
    CHECK(*linked.Stored(AToB) == PlaceStale);

    const Guid three[] = {StateA, StateB, AToB};
    canvas.SetSelection(three);
    REQUIRE(linked.bench.Paint());
    CHECK(canvas.CanAlignSelection() && !canvas.CanDistributeSelection());
    REQUIRE(canvas.AlignSelection(GraphAlignment::Top).IsSuccess() && linked.bench.Paint());
    CHECK(linked.Stored(StateA)->y == linked.Stored(StateB)->y);
    CHECK(*linked.Stored(AToB) == PlaceStale);
    // 연결 노드에 닿은 간선은 곧게 펼 선이 아니다.
    CHECK(!canvas.CanStraightenConnections());
}

// 주석은 적힌 자리가 안에 있는 연결 노드를 데리고 가지 않는다.
TEST(GraphView_CommentsLeaveLinks) {
    LinkedBench linked;
    CommentBox comment(linked.bench.env.allocator);
    comment.id = Holder;
    comment.position = PlaceStale - Vec2{32, 32};
    comment.size = {128, 128};
    REQUIRE(linked.bench.sample.layout.graphs[0].comments.TryPushBack(Move(comment)));
    REQUIRE(linked.Start());
    GraphCanvas& canvas = linked.Canvas();
    const Guid comments[] = {Holder};
    canvas.SetSelection({}, comments);
    REQUIRE(canvas.NudgeSelection({32, 0}).IsSuccess() && linked.bench.Paint());
    REQUIRE(linked.Stored(AToB));
    CHECK(*linked.Stored(AToB) == PlaceStale);
}

TEST(GraphView_AutoArrangeFollowsLinks) {
    LinkedBench linked;
    REQUIRE(linked.RemoveEdge(StateB, BToA) && linked.RemoveEdge(BToA, StateA));
    REQUIRE(linked.bench.sample.Main().nodes.Size() == 6);
    (void)linked.bench.sample.Main().nodes.TryPopBack();
    (void)linked.bench.sample.layout.graphs[0].nodes.TryPopBack();
    // 도착을 출발의 왼쪽에 둔다.
    linked.bench.sample.layout.graphs[0].nodes[2].position = {-400, 256};
    REQUIRE(linked.Start());
    GraphCanvas& canvas = linked.Canvas();
    REQUIRE(canvas.CanAutoArrange());
    REQUIRE(canvas.AutoArrange().IsSuccess() && linked.bench.Paint());
    REQUIRE(linked.Stored(Entry) && linked.Stored(StateA) && linked.Stored(StateB));
    CHECK(linked.Stored(Entry)->x < linked.Stored(StateA)->x);
    CHECK(linked.Stored(StateA)->x < linked.Stored(StateB)->x);
    CHECK(*linked.Stored(AToB) == PlaceStale);
    CHECK(SitsBetween(linked, StateA, AToB, StateB));
}

TEST(GraphView_LinksPaintAndHitInFront) {
    LinkedBench linked;
    REQUIRE(linked.Start());
    GraphCanvas& canvas = linked.Canvas();
    const Guid chosen[] = {StateA, StateB, Entry, Lone};
    canvas.SetSelection(chosen);
    REQUIRE(linked.bench.Paint());
    // 고른 상태보다도 뒤에 그린다(앞에 보인다).
    REQUIRE(canvas.PaintedNodeAt(4) != nullptr && canvas.PaintedNodeAt(5) != nullptr);
    CHECK(canvas.PaintedNodeAt(4)->Content().node == AToB);
    CHECK(canvas.PaintedNodeAt(5)->Content().node == BToA);
    REQUIRE(canvas.VisibleNodeCount() == 6);
    CHECK(canvas.VisibleNodeAt(5)->Content().node == BToA);

    const Vec2 at = CenterOf(linked, AToB);
    GraphHit hit = canvas.HitTestGraph(at);
    CHECK(hit.kind == GraphHitKind::Node && hit.node == AToB);

    // B를 A에 붙이면 연결 노드가 두 상태를 덮는다. 잇는 동안은 그 아래의 상태에 놓는다.
    const Optional<Box2<float>> boxA = canvas.NodeBounds(StateA);
    REQUIRE(boxA);
    const Guid second[] = {StateB};
    canvas.SetSelection(second);
    REQUIRE(canvas.NudgeSelection({boxA->max.x + 2.0f - PlaceB.x, 0}).IsSuccess() &&
            linked.bench.Paint());
    const Optional<Box2<float>> boxB = canvas.NodeBounds(StateB);
    REQUIRE(boxB);
    const Vec2 over =
        canvas.View().GraphToPanel({boxB->min.x + 3.0f, canvas.NodeBounds(AToB)->max.y - 6.0f});
    REQUIRE(canvas.HitTestGraph(over).node == AToB);
    REQUIRE(linked.Down(linked.Border(Lone)) && linked.Move(over));
    REQUIRE(canvas.ConnectDragOpen() && canvas.ConnectTarget());
    CHECK(canvas.ConnectTarget()->node == StateB);
}

TEST(GraphView_ArrowsLightUnderThePointer) {
    LinkedBench linked;
    REQUIRE(linked.Start());
    GraphCanvas& canvas = linked.Canvas();
    const GraphArrowLayer& layer = Layer(linked);
    const LinearColor plain = canvas.NodeStyle().titleTextColor;
    const LinearColor accent = canvas.NodeStyle().selectionColor;
    CHECK(SamePaint(layer.FindArrow(StateA, StateB, true)->painted, plain));

    // 상태를 올리면 나가는 화살표와 그 연결 노드다. 들어오는 것은 아니다.
    REQUIRE(linked.Move(linked.Body(StateA)));
    CHECK(SamePaint(layer.FindArrow(StateA, StateB, true)->painted, accent));
    CHECK(linked.Node(AToB)->LinkLit() && !linked.Node(BToA)->LinkLit());
    // 다른 화살표는 곡선의 시간이 지난 뒤에 어두워진다.
    CHECK(SamePaint(layer.FindArrow(StateB, StateA, true)->painted, plain));
    linked.bench.clock.Advance(editor::GraphWireHoverFadeDelay + editor::GraphWireHoverFadePeriod);
    linked.bench.app.BeginFrame();
    REQUIRE(linked.bench.Paint());
    const Optional<LinearColor> dark = layer.FindArrow(StateB, StateA, true)->painted;
    REQUIRE(dark);
    CHECK(dark->r < plain.r);
    CHECK(SamePaint(layer.FindArrow(StateA, StateB, true)->painted, accent));

    // 연결 노드를 올리면 자기와 자기 화살표만이다.
    REQUIRE(linked.Move(CenterOf(linked, BToA)));
    CHECK(linked.Node(BToA)->LinkLit() && !linked.Node(AToB)->LinkLit());
    CHECK(SamePaint(layer.FindArrow(StateB, StateA, true)->painted, accent));
    CHECK(!layer.FindArrow(StateA, StateB, true)->lit);

    REQUIRE(linked.Move(LinkedEmptyPoint));
    CHECK(!linked.Node(BToA)->LinkLit());
    CHECK(SamePaint(layer.FindArrow(StateB, StateA, true)->painted, plain));
    CHECK(SamePaint(layer.FindArrow(StateA, StateB, true)->painted, plain));

    // 고른 연결 노드의 화살표도 강조색이다. 다른 것을 어둡게 하지는 않는다.
    const Guid chosen[] = {AToB};
    canvas.SetSelection(chosen);
    REQUIRE(linked.bench.Paint());
    CHECK(SamePaint(layer.FindArrow(StateA, StateB, true)->painted, accent));
    CHECK(SamePaint(layer.FindArrow(StateB, StateA, true)->painted, plain));
    canvas.ClearSelection();
    REQUIRE(linked.bench.Paint());
    CHECK(SamePaint(layer.FindArrow(StateA, StateB, true)->painted, plain));
}

TEST(GraphView_RelatedNodesLightTogether) {
    LinkedBench linked;
    REQUIRE(linked.Start());
    const auto presenter = SharedPtr<ArrowPresenter>::TryMake(linked.bench.env.allocator);
    REQUIRE(presenter);
    linked.Canvas().SetPinPresenter(presenter.Value());
    REQUIRE(linked.bench.Paint());
    REQUIRE(linked.Move(linked.Body(Lone)));
    CHECK(linked.Node(Lone)->Hovered() && linked.Node(StateB)->Hovered());
    // 함께 올렸던 노드로 옮기면 그 노드만 남는다.
    REQUIRE(linked.Move(linked.Body(StateB)));
    CHECK(!linked.Node(Lone)->Hovered() && linked.Node(StateB)->Hovered());
    REQUIRE(linked.Move(linked.Body(Lone)) && linked.Move(LinkedEmptyPoint));
    CHECK(!linked.Node(Lone)->Hovered() && !linked.Node(StateB)->Hovered());
}

TEST(GraphView_ArrowsFadeWithTheirNodes) {
    LinkedBench linked;
    REQUIRE(linked.AddNode(SecondLink, linked.link, PlaceStale));
    REQUIRE(linked.AddEdge(StateA, SecondLink) && linked.AddEdge(SecondLink, StateB));
    REQUIRE(linked.Start());
    GraphCanvas& canvas = linked.Canvas();
    const GraphArrowLayer& layer = Layer(linked);
    const float alpha = canvas.NodeStyle().titleTextColor.a;
    const auto presenter = SharedPtr<ArrowPresenter>::TryMake(linked.bench.env.allocator);
    REQUIRE(presenter);
    presenter.Value()->translucent = AToB;
    canvas.SetPinPresenter(presenter.Value());
    REQUIRE(linked.bench.Paint());
    // 하나라도 불투명하면 화살표도 그렇다.
    REQUIRE(layer.FindArrow(StateA, StateB, true)->painted);
    CHECK(layer.FindArrow(StateA, StateB, true)->painted->a == alpha);
    presenter.Value()->allTranslucent = true;
    presenter.Value()->dirty = true;
    canvas.RefreshPinPresentation();
    REQUIRE(linked.bench.Paint());
    const float translucent = alpha * canvas.NodeStyle().disabledBodyAlpha;
    REQUIRE(layer.FindArrow(StateA, StateB, true)->painted);
    CHECK(layer.FindArrow(StateA, StateB, true)->painted->a == translucent);

    // 두 끝 가운데 하나라도 흐리면 흐리다.
    const Guid faded[] = {StateB};
    REQUIRE(canvas.SetFadedItems(faded, {}) && linked.bench.Paint());
    CHECK(layer.FindArrow(StateA, StateB, true)->painted->a ==
          translucent * editor::GraphFadedOpacity);
    CHECK(layer.FindArrow(Entry, StateA, false)->painted->a == alpha);
    REQUIRE(canvas.SetFadedItems({}, {}) && linked.bench.Paint());
    CHECK(layer.FindArrow(StateA, StateB, true)->painted->a == translucent);
}

// 화살표의 가운데는 적중하지 않고 자르기 선도 지나친다.
TEST(GraphView_ArrowsAreNotCut) {
    LinkedBench linked;
    REQUIRE(linked.Start());
    GraphCanvas& canvas = linked.Canvas();
    const GraphArrowEntry* arrow = Layer(linked).FindArrow(StateA, StateB, true);
    REQUIRE(arrow != nullptr);
    // 연결 노드와 떨어진 선 위의 점이다.
    const Vec2 on = canvas.View().GraphToPanel(Lerp(arrow->shape.start, arrow->shape.tip, 0.15f));
    CHECK(canvas.HitTestGraph(on).kind == GraphHitKind::None);
    const usize edges = linked.EdgeCount();
    REQUIRE(linked.Key(input::Key::LeftAlt, true));
    REQUIRE(linked.Drag(on - Vec2{0, 60}, on + Vec2{0, 60}));
    REQUIRE(linked.Key(input::Key::LeftAlt, false));
    CHECK(linked.EdgeCount() == edges && linked.NodeCount() == 6);
}

TEST(GraphView_BorderPreviewIsAnArrow) {
    LinkedBench linked;
    REQUIRE(linked.Start());
    GraphCanvas& canvas = linked.Canvas();
    REQUIRE(linked.Down(linked.Border(StateA)) && linked.Move(LinkedEmptyPoint));
    REQUIRE(canvas.ConnectDragOpen());
    CHECK(canvas.PreviewWireCount() == 0);
    REQUIRE(Layer(linked).Previews().Size() == 1);
    const Vec2 cursor = canvas.View().PanelToGraph(LinkedEmptyPoint);
    CHECK(Layer(linked).Previews()[0].end.Equals(cursor, PlaceTolerance));

    // 놓을 수 있는 상태 위면 두 상자 사이다.
    REQUIRE(linked.Move(linked.Body(Lone)));
    const GraphArrowPath expected =
        editor::ComputeGraphArrowPath(*canvas.NodeBounds(StateA), *canvas.NodeBounds(Lone));
    REQUIRE(Layer(linked).Previews().Size() == 1);
    CHECK(Layer(linked).Previews()[0].start.Equals(expected.start, PlaceTolerance));
    CHECK(Layer(linked).Previews()[0].end.Equals(expected.end, PlaceTolerance));

    // 이을 수 없는 입구 위면 포인터까지다.
    const Vec2 entry = linked.Body(Entry);
    REQUIRE(linked.Move(entry));
    CHECK(
        Layer(linked).Previews()[0].end.Equals(canvas.View().PanelToGraph(entry), PlaceTolerance));
    REQUIRE(linked.Up(entry));
    CHECK(Layer(linked).Previews().IsEmpty());
}

} // namespace graph_linked_node_arrow_tests_file
