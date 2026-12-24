#include "GraphCanvasTestBench.h"

#include <Base/InitializerList.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphWireCurve.h>
#include <GraphView/GraphWireLook.h>
#include <TestSupport/Test.h>

// 큰 그래프의 색인과 증분 갱신 시험이다(Docs/Design/NodeGraph 11.4.16절 NG6f): 전체를 훑는 판정과
// 색인 판정의 결과가 같음, 말풍선만 화면에 걸친 노드, 상자가 연결선을 감쌈, 다시 정한 연결선 수가
// 문서 크기와 무관함, 화면에 들어온 노드의 핀 흐림.

using namespace rocks;

namespace graph_canvas_scale_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::ComputeWireBounds;
using editor::ComputeWireGraphBounds;
using editor::ComputeWirePath;
using editor::EvaluateWireCurve;
using editor::GraphCanvas;
using editor::GraphHit;
using editor::GraphHitKind;
using editor::GraphNodeElement;
using editor::GraphPinRef;
using editor::GraphViewTransform;
using editor::GraphWireCurve;
using editor::GraphWireForm;
using editor::GraphWireLook;
using editor::GraphWireShape;
using editor::test::CanvasBench;
using editor::test::CanvasViewport;
using ui::PointerEventType;

namespace {

constexpr uint64 FirstScaleNode = 1000;
constexpr uint32 ScaleNodes = 160;
// 노드를 흩어 놓는 정사각형의 반 변이다.
constexpr float ScaleSpread = 1600.0f;
constexpr uint32 PointsPerView = 60;
constexpr uint32 ScaleRounds = 24;
// 부동소수 끝자리로 갈릴 수 있는 거리다. 그 안의 결과는 견주지 않는다.
constexpr float EdgeSlack = 0.05f;
constexpr int32 CurveSamples = 64;
constexpr float CurveTolerance = 0.02f;

// 되풀이할 수 있는 난수다(xorshift64*).
class ScaleRandom {
public:
    explicit ScaleRandom(uint64 seed) noexcept : state_(seed) {
    }

    uint32 Below(uint32 limit) noexcept {
        state_ ^= state_ >> 12;
        state_ ^= state_ << 25;
        state_ ^= state_ >> 27;
        return static_cast<uint32>((state_ * 0x2545f4914f6cdd1dull) >> 32) % limit;
    }

    float Between(float low, float high) noexcept {
        constexpr uint32 Steps = 1u << 20;
        return low + (high - low) * static_cast<float>(Below(Steps)) / static_cast<float>(Steps);
    }

    Vec2 Point(float spread) noexcept {
        const float x = Between(-spread, spread);
        return {x, Between(-spread, spread)};
    }

private:
    uint64 state_;
};

Guid ScaleNode(uint32 index) noexcept {
    return Id(FirstScaleNode + index);
}

// 표본 문서에 노드를 흩어 더한다. 넷 가운데 하나는 재경유고, 나머지는 더하기다. 연결은 앞 번호에서
// 뒤 번호로만 간다(고리가 없다).
struct ScaleBench {
    explicit ScaleBench(uint32 nodeCount, uint64 seed) noexcept : count(nodeCount), random(seed) {
        ok = Setup();
    }

    bool IsReroute(uint32 index) const noexcept {
        return index % 4 == 1;
    }

    Name OutputOf(uint32 index) const noexcept {
        return IsReroute(index) ? bench.env.pinOut : bench.env.pinResult;
    }

    bool Setup() noexcept {
        TestEnv& env = bench.env;
        Graph& main = bench.sample.Main();
        Array<NodeLayout>& places = bench.sample.layout.graphs[0].nodes;
        bench.sample.layout.graphs[0].comments.Clear();
        for (uint32 index = 0; index < count; ++index) {
            const Guid id = ScaleNode(index);
            const Vec2 at = random.Point(ScaleSpread);
            NodeLayout place = MakeLayout(env, id, at.x, at.y);
            if (index % 5 == 0) {
                place.bubbleVisible = true;
                if (!place.bubble.TryAssign("A note above the node")) {
                    return false;
                }
            }

            if (!main.nodes.TryPushBack(
                    MakeNode(env, id, IsReroute(index) ? env.reroute : env.typeAdd)) ||
                !places.TryPushBack(Move(place))) {
                return false;
            }

            if (index == 0) {
                continue;
            }

            const uint32 first = random.Below(index);
            const Name firstPin = IsReroute(index) ? env.pinIn : env.pinA;
            if (!main.edges.TryPushBack(
                    MakeEdge(ScaleNode(first), OutputOf(first), id, firstPin))) {
                return false;
            }

            if (!IsReroute(index) && random.Below(2) == 0) {
                const uint32 second = random.Below(index);
                if (!main.edges.TryPushBack(
                        MakeEdge(ScaleNode(second), OutputOf(second), id, env.pinB))) {
                    return false;
                }
            }
        }

        if (!CanonicalizeGraphDocument(bench.sample.document, &bench.sample.layout, env.names,
                                       env.allocator) ||
            !bench.Make()) {
            return false;
        }

        bench.canvas->SetView(GraphViewTransform{});
        return bench.Paint();
    }

    GraphCanvas& Canvas() noexcept {
        return *bench.canvas;
    }

    // 지금 문서의 간선이다.
    bool Edges(Array<GraphEdge>& out) noexcept {
        out.Clear();
        auto read = bench.model->Read();
        return read &&
               static_cast<bool>(out.TryAppend(read.Value().Document().graphs[0].edges.View()));
    }

    bool Run(const GraphCommandList& list) noexcept {
        return bench.model->Execute(list, Text::FromValue("Change")).IsSuccess();
    }

    bool MoveNode(uint32 index, Vec2 at) noexcept {
        GraphCommandList list(bench.env.allocator);
        return list.SetLayout(SampleMain, ScaleNode(index),
                              MakeLayout(bench.env, ScaleNode(index), at.x, at.y)) &&
               Run(list);
    }

    // 문서를 되는대로 바꾼다(실패해도 되는 편집은 거절되면 그대로다).
    bool ChangeSomething() noexcept {
        const uint32 index = random.Below(count);
        const Guid id = ScaleNode(index);
        if (Canvas().FindNodeElement(id) == nullptr) {
            // 앞에서 지운 노드다. 되돌려 본다.
            return bench.model->Undo().IsSuccess();
        }

        GraphCommandList list(bench.env.allocator);
        switch (random.Below(5)) {
        case 0:
        case 1:
            return MoveNode(index, random.Point(ScaleSpread));

        case 2: {
            const Guid nodes[] = {id};
            return list.RemoveNodes(SampleMain, nodes) && Run(list);
        }

        case 3: {
            Array<GraphEdge> edges(bench.env.allocator);
            if (!Edges(edges) || edges.IsEmpty()) {
                return false;
            }

            const uint32 at = random.Below(static_cast<uint32>(edges.Size()));
            return list.Disconnect(SampleMain, edges[at]) && Run(list);
        }

        default:
            return bench.model->CanUndo() ? bench.model->Undo().IsSuccess()
                                          : MoveNode(index, random.Point(ScaleSpread));
        }
    }

    GraphViewTransform RandomView() noexcept {
        GraphViewTransform view;
        view.zoomLevel = static_cast<int32>(random.Below(editor::GraphDefaultZoomLevel + 1));
        view.SetCenter(random.Point(ScaleSpread), CanvasViewport);
        return view;
    }

    uint32 count;
    ScaleRandom random;
    CanvasBench bench;
    bool ok = false;
};

// 간선의 재경유 끝이 거꾸로 흐르는지를 정의대로 구한다(11.4.15절 GD-V123).
bool ScaleReversed(ScaleBench& scale, Span<const GraphEdge> edges, Guid node) noexcept {
    GraphCanvas& canvas = scale.Canvas();
    const GraphNodeElement* element = canvas.FindNodeElement(node);
    if (element == nullptr || !element->Content().reroute) {
        return false;
    }

    const Optional<Vec2> center =
        canvas.PinEndpoint(GraphPinRef{node, scale.bench.env.pinOut, PinDirection::Output});
    float sums[2]{};
    uint32 counts[2]{};
    for (const GraphEdge& edge : edges) {
        const bool in = edge.toNode == node;
        if (!in && !(edge.fromNode == node)) {
            continue;
        }

        const Optional<Vec2> other =
            in ? canvas.PinEndpoint(GraphPinRef{edge.fromNode, edge.fromPin, PinDirection::Output})
               : canvas.PinEndpoint(GraphPinRef{edge.toNode, edge.toPin, PinDirection::Input});
        if (other) {
            sums[in ? 0 : 1] += other->x;
            ++counts[in ? 0 : 1];
        }
    }

    const float left = counts[0] > 0 ? sums[0] / static_cast<float>(counts[0]) : center->x;
    const float right = counts[1] > 0 ? sums[1] / static_cast<float>(counts[1]) : center->x;
    return right < left;
}

GraphWireCurve ScalePath(ScaleBench& scale, Span<const GraphEdge> edges, const GraphEdge& edge,
                         GraphWireShape shape) noexcept {
    GraphCanvas& canvas = scale.Canvas();
    const Vec2 start =
        canvas.PinEndpoint(GraphPinRef{edge.fromNode, edge.fromPin, PinDirection::Output})
            .ValueOr(Vec2{});
    const Vec2 end = canvas.PinEndpoint(GraphPinRef{edge.toNode, edge.toPin, PinDirection::Input})
                         .ValueOr(Vec2{});
    return ComputeWirePath(
        start, end, GraphWireForm{shape, canvas.View().Zoom()},
        ScaleReversed(scale, edges, edge.fromNode) ? PinDirection::Input : PinDirection::Output,
        ScaleReversed(scale, edges, edge.toNode) ? PinDirection::Output : PinDirection::Input);
}

// 화면에 걸친 연결선이 간선을 모두 훑어 구한 것과 같은지다.
bool SameVisibleWires(ScaleBench& scale, GraphWireShape shape) noexcept {
    Array<GraphEdge> edges(scale.bench.env.allocator);
    Array<GraphEdge> visible(scale.bench.env.allocator);
    if (!scale.Edges(edges) || !scale.Canvas().CollectVisibleWires(visible)) {
        return false;
    }

    usize matched = 0;
    for (const GraphEdge& edge : edges) {
        bool shown = false;
        for (const GraphEdge& candidate : visible) {
            shown = shown || editor::SameGraphEdgeEnds(candidate, edge);
        }

        matched += shown ? 1 : 0;
        const Box2<float> bounds = ComputeWireBounds(ScalePath(scale, edges.View(), edge, shape));
        const float margin = editor::GraphDataWireThickness * editor::GraphWireEmphasisThinScale;
        const float outside = math::Max(math::Max(-bounds.max.x, bounds.min.x - CanvasViewport.x),
                                        math::Max(-bounds.max.y, bounds.min.y - CanvasViewport.y)) -
                              margin;
        if (math::Abs(outside) > EdgeSlack && shown != (outside < 0.0f)) {
            return false;
        }
    }

    return matched == visible.Size();
}

// 점 아래 맨 위 노드를 그리는 순서의 뒤에서부터 찾는다.
Guid BruteNodeAt(ScaleBench& scale, Vec2 point) noexcept {
    GraphCanvas& canvas = scale.Canvas();
    const Vec2 graph = canvas.View().PanelToGraph(point);
    for (usize step = canvas.NodeElementCount(); step > 0; --step) {
        const GraphNodeElement* node = canvas.PaintedNodeAt(step - 1);
        const Vec2 local = graph - node->GraphPosition();
        const Vec2 size = node->Layout().size;
        if (local.x >= 0.0f && local.y >= 0.0f && local.x < size.x && local.y < size.y) {
            return node->Content().node;
        }
    }

    return Guid{};
}

bool SameHits(ScaleBench& scale) noexcept {
    for (uint32 index = 0; index < PointsPerView; ++index) {
        const Vec2 point{scale.random.Between(0, CanvasViewport.x),
                         scale.random.Between(0, CanvasViewport.y)};
        const GraphHit hit = scale.Canvas().HitTestGraph(point);
        const bool node = hit.kind == GraphHitKind::Node || hit.kind == GraphHitKind::Pin ||
                          hit.kind == GraphHitKind::AdvancedArrow;
        if (!((node ? hit.node : Guid{}) == BruteNodeAt(scale, point))) {
            return false;
        }
    }

    return true;
}

// 처음부터 새로 만든 캔버스와 연결선의 색과 두께가 같은지다.
bool SameLooksAsFresh(ScaleBench& scale) noexcept {
    Allocator& allocator = scale.bench.env.allocator;
    auto made = SharedPtr<GraphCanvas>::TryMake(allocator, allocator,
                                                SharedPtr<ui::TextShaper>(scale.bench.shaper));
    if (!made || !made.Value()->SetModel(scale.bench.model)) {
        return false;
    }

    GraphCanvas& fresh = *made.Value();
    ui::Application app(allocator);
    app.SetClock(scale.bench.clock.Function());
    app.SetRoot(made.Value());
    fresh.SetView(scale.Canvas().View());
    if (!app.UpdatePaintCache(ui::Geometry::Root(CanvasViewport, {}), 1)) {
        return false;
    }

    Array<GraphEdge> visible(allocator);
    if (!fresh.CollectVisibleWires(visible)) {
        return false;
    }

    for (const GraphEdge& edge : visible) {
        const Optional<GraphWireLook> expected = fresh.PaintedWireLook(edge);
        const Optional<GraphWireLook> found = scale.Canvas().PaintedWireLook(edge);
        if (!expected || !found || expected->thickness != found->thickness ||
            !(expected->color == found->color)) {
            return false;
        }
    }

    for (usize index = 0; index < fresh.NodeElementCount(); ++index) {
        const GraphNodeElement* expected = fresh.NodeElementAt(index);
        const GraphNodeElement* found = scale.Canvas().NodeElementAt(index);
        if (found == nullptr || !(found->Content().node == expected->Content().node) ||
            !(found->RerouteColor() == expected->RerouteColor())) {
            return false;
        }
    }

    return fresh.NodeElementCount() == scale.Canvas().NodeElementCount();
}

} // namespace

// 문서와 보기를 되는대로 바꿔도 색인이 찾은 것이 전체를 훑은 것과 같다.
TEST(GraphView_ScaleMatchesFullScan) {
    for (const GraphWireShape shape : {GraphWireShape::Curve, GraphWireShape::Line}) {
        ScaleBench scale(ScaleNodes, shape == GraphWireShape::Curve ? 11 : 12);
        REQUIRE(scale.ok);
        scale.Canvas().SetWireShape(shape);
        for (uint32 round = 0; round < ScaleRounds; ++round) {
            CHECK(scale.ChangeSomething());
            const Guid selected[] = {ScaleNode(scale.random.Below(ScaleNodes)),
                                     ScaleNode(scale.random.Below(ScaleNodes))};
            scale.Canvas().SetSelection(selected);
            scale.Canvas().SetView(scale.RandomView());
            REQUIRE(scale.bench.Paint());
            CHECK(SameVisibleWires(scale, shape));
            CHECK(SameHits(scale));
        }

        CHECK(SameLooksAsFresh(scale));
    }
}

// marquee는 측정 상자가 겹치는 노드를 고른다.
TEST(GraphView_ScaleMarquee) {
    ScaleBench scale(ScaleNodes, 21);
    REQUIRE(scale.ok);
    GraphCanvas& canvas = scale.Canvas();
    GraphViewTransform view;
    view.SetZoomAmount(0.25f);
    view.SetCenter({0, 0}, CanvasViewport);
    canvas.SetView(view);
    REQUIRE(scale.bench.Paint());

    // 빈 곳에서 시작한다.
    Vec2 from{2, 2};
    while (canvas.HitTestGraph(from).kind != GraphHitKind::None && from.x < CanvasViewport.x) {
        from.x += 1.0f;
    }

    const Vec2 to{520, 410};
    REQUIRE(scale.bench.Pointer(PointerEventType::Down, from, input::MouseButton::Left));
    REQUIRE(scale.bench.Pointer(PointerEventType::Move, {300, 200}, input::MouseButton::Left));
    REQUIRE(scale.bench.Pointer(PointerEventType::Move, to, input::MouseButton::Left));
    REQUIRE(scale.bench.Pointer(PointerEventType::Up, to, input::MouseButton::Left));
    const Box2<float> area(view.PanelToGraph(from), view.PanelToGraph(to));
    usize expected = 0;
    for (usize index = 0; index < canvas.NodeElementCount(); ++index) {
        const Guid node = canvas.NodeElementAt(index)->Content().node;
        const bool touched = canvas.NodeBounds(node)->Overlaps(area);
        expected += touched ? 1 : 0;
        CHECK(canvas.Selection().Contains(node) == touched);
        CHECK(canvas.NodeElementAt(index)->Selected() == touched);
    }

    CHECK(expected > 0);
    CHECK(expected < canvas.NodeElementCount());
}

// 상자가 화면 밖이어도 말풍선이 걸치면 놓는다. 다른 노드에 들어오면 상세 등급을 맞춘다.
TEST(GraphView_ScaleBubbleKeepsNode) {
    ScaleBench scale(ScaleNodes, 31);
    REQUIRE(scale.ok);
    GraphCanvas& canvas = scale.Canvas();
    // 0번은 말풍선이 있고 2번은 없다. 둘을 같은 높이에 멀리 둔다.
    constexpr Vec2 Far{9000, 9000};
    REQUIRE(scale.bench.Paint());
    const Vec2 place = canvas.FindNodeElement(ScaleNode(0))->GraphPosition();
    REQUIRE(scale.MoveNode(2, place + Far));
    GraphViewTransform view;
    // 노드 상자는 패널 아래로 20만큼 벗어났다(그림자 여유보다 멀다).
    view.viewOffset = place - Vec2{100, CanvasViewport.y + 20};
    canvas.SetView(view);
    REQUIRE(scale.bench.Paint());
    const GraphNodeElement* noted = canvas.FindNodeElement(ScaleNode(0));
    REQUIRE(noted->PaintOverhang().top > 20.0f);
    CHECK(noted->GetGeometry().size.x > 0.0f);

    view.viewOffset = place + Far - Vec2{100, CanvasViewport.y + 20};
    canvas.SetView(view);
    REQUIRE(scale.bench.Paint());
    const GraphNodeElement* plain = canvas.FindNodeElement(ScaleNode(2));
    CHECK(plain->GetGeometry().size.x == 0.0f);

    // 작은 배율로 바꿔도 말풍선이 있는 노드의 상자는 같다.
    const float overhang = noted->PaintOverhang().top;
    view.viewOffset = place;
    view.zoomLevel = 0;
    canvas.SetView(view);
    REQUIRE(scale.bench.Paint());
    CHECK(noted->Detail() == editor::GraphDetail::Lowest);
    CHECK(noted->PaintOverhang().top == overhang);
}

// 등록하는 상자는 어느 배율, 모양, 방향에서도 연결선을 감싼다.
TEST(GraphView_ScaleWireBoxEncloses) {
    ScaleRandom random(41);
    const PinDirection directions[] = {PinDirection::Input, PinDirection::Output};
    for (uint32 round = 0; round < 400; ++round) {
        const float spread = round % 2 == 0 ? 120.0f : 3000.0f;
        const Vec2 start = random.Point(spread);
        const Vec2 end = random.Point(spread);
        const PinDirection startDirection = directions[random.Below(2)];
        const PinDirection endDirection = directions[random.Below(2)];
        const Box2<float> box = ComputeWireGraphBounds(start, end, startDirection, endDirection);
        for (const editor::GraphZoomLevel& level : editor::GraphZoomLevels) {
            for (const GraphWireShape shape : {GraphWireShape::Curve, GraphWireShape::Line}) {
                const GraphWireCurve path = ComputeWirePath(
                    start * level.amount, end * level.amount, GraphWireForm{shape, level.amount},
                    startDirection, endDirection);
                const Box2<float> panel = ComputeWireBounds(path);
                bool inside = true;
                for (int32 sample = 0; sample <= CurveSamples; ++sample) {
                    const Vec2 point =
                        EvaluateWireCurve(path, static_cast<float>(sample) / CurveSamples);
                    inside = inside &&
                             panel.ExpandedBy({CurveTolerance, CurveTolerance}).Contains(point) &&
                             box.ExpandedBy(
                                    {CurveTolerance / level.amount, CurveTolerance / level.amount})
                                 .Contains(point * (1.0f / level.amount));
                }

                CHECK(inside);
            }
        }
    }
}

// 노드 하나를 바꿀 때 다시 정하는 연결선은 그 노드에 닿은 것뿐이고, 보기는 아무것도 다시 정하지
// 않는다.
TEST(GraphView_ScaleTouchesOnlyChanged) {
    for (const uint32 count : {40u, 320u}) {
        ScaleBench scale(count, 51);
        REQUIRE(scale.ok);
        GraphCanvas& canvas = scale.Canvas();
        // 맨 끝 노드는 나가는 선이 없고, 들어오는 선의 시작이 재경유일 수 있다.
        const uint32 moved = count - 1;
        Array<GraphEdge> edges(scale.bench.env.allocator);
        REQUIRE(scale.Edges(edges));
        uint64 touched = 0;
        uint64 around = 0;
        for (const GraphEdge& edge : edges) {
            if (!(edge.toNode == ScaleNode(moved))) {
                continue;
            }

            ++touched;
            for (const GraphEdge& other : edges) {
                around += other.fromNode == edge.fromNode || other.toNode == edge.fromNode ? 1 : 0;
            }
        }

        REQUIRE(touched > 0);
        uint64 places = canvas.WirePlaceCount();
        const uint64 looks = canvas.WireLookCount();
        REQUIRE(scale.MoveNode(moved, {10, 10}));
        REQUIRE(scale.bench.Paint());
        CHECK(canvas.WirePlaceCount() >= places + touched);
        CHECK(canvas.WirePlaceCount() <= places + touched + around);
        CHECK(canvas.WireLookCount() == looks);

        places = canvas.WirePlaceCount();
        GraphViewTransform view = canvas.View();
        view.Pan({-300, 120});
        canvas.SetView(view);
        REQUIRE(scale.bench.Paint());
        view.zoomLevel = 0;
        canvas.SetView(view);
        REQUIRE(scale.bench.Paint());
        CHECK(canvas.WirePlaceCount() == places);
        CHECK(canvas.WireLookCount() == looks);

        // 다시 채운 노드에 닿은 선은 색도 다시 정한다.
        GraphCommandList list(scale.bench.env.allocator);
        NodeLayout noted = MakeLayout(scale.bench.env, ScaleNode(moved), 10, 10);
        noted.bubbleVisible = true;
        REQUIRE(noted.bubble.TryAssign("Changed"));
        REQUIRE(list.SetLayout(SampleMain, ScaleNode(moved), noted));
        REQUIRE(scale.Run(list));
        REQUIRE(scale.bench.Paint());
        CHECK(canvas.WireLookCount() == looks + touched);
    }
}

// 연결을 끄는 동안 화면에 들어온 노드의 핀도 흐린다. 놓으면 모두 지운다.
TEST(GraphView_ScaleConnectDimsEntering) {
    ScaleBench scale(8, 61);
    REQUIRE(scale.ok);
    GraphCanvas& canvas = scale.Canvas();
    const TestEnv& env = scale.bench.env;
    constexpr Vec2 Far{6000, 0};
    REQUIRE(scale.MoveNode(0, {4000, 4000}));
    REQUIRE(scale.MoveNode(2, Vec2{4000, 4000} + Far));
    GraphViewTransform view;
    view.viewOffset = {3800, 3800};
    canvas.SetView(view);
    REQUIRE(scale.bench.Paint());
    const GraphPinRef start{ScaleNode(0), env.pinResult, PinDirection::Output};
    const GraphPinRef other{ScaleNode(2), env.pinResult, PinDirection::Output};
    const Optional<Vec2> from = canvas.PinEndpoint(start);
    REQUIRE(from);
    // 끝점은 위젯 상자의 가장자리에 있다. 안쪽을 누른다.
    const Vec2 press = *from - Vec2{4, 0};
    REQUIRE(canvas.HitTestGraph(press).kind == GraphHitKind::Pin);
    REQUIRE(scale.bench.Pointer(PointerEventType::Down, press, input::MouseButton::Left));
    REQUIRE(scale.bench.Paint());
    CHECK(!canvas.IsPinDimmed(other));

    view.viewOffset += Far;
    canvas.SetView(view);
    REQUIRE(scale.bench.Paint());
    CHECK(canvas.IsPinDimmed(other));
    REQUIRE(scale.bench.Pointer(PointerEventType::Up, {780, 590}, input::MouseButton::Left));
    REQUIRE(scale.bench.Paint());
    CHECK(!canvas.IsPinDimmed(other));
}

} // namespace graph_canvas_scale_tests_file
