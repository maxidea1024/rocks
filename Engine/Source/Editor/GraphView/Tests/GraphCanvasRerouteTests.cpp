#include "../Private/GraphViewIcons.h"
#include "GraphCanvasTestBench.h"
#include "GraphViewTestIconProbe.h"

#include <Base/InitializerList.h>
#include <Core/Delegate.h>
#include <Core/Move.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphNodeLayout.h>
#include <GraphView/GraphPinPresenter.h>
#include <GraphView/GraphWireCurve.h>
#include <GraphView/GraphWireLook.h>
#include <NodeGraph/GraphValidation.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>

// 재경유 점 시험이다(Docs/Design/NodeGraph 11.4.15절 NG6c1): 배치(크기·두 핀의 자리·오류 줄),
// 적중과 커서, 채운 점과 빈 점, 사슬을 지난 색과 쓰이지 않는 핀, 거꾸로 흐를 때의 방향, 좌우로
// 끌기와 놓기, Alt·Ctrl 누름, 읽기 전용, 사슬 강조, 남는 제목.

using namespace rocks;

namespace graph_canvas_reroute_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::ComputeWirePath;
using editor::GraphCanvas;
using editor::GraphHit;
using editor::GraphHitKind;
using editor::GraphNodeElement;
using editor::GraphNodeLayout;
using editor::GraphNodeLayoutInput;
using editor::GraphNodeStyle;
using editor::GraphPinRef;
using editor::GraphPinRowInput;
using editor::GraphViewTransform;
using editor::GraphWireForm;
using editor::GraphWireLook;
using editor::test::CanvasBench;
using ui::PointerEventType;

namespace {

constexpr float Tolerance = 1e-3f;
// 첫 재경유 뒤에 잇는 두 번째 재경유다.
constexpr Guid SecondReroute = Id(97);
// 핀 목록이 늘 실패하는 늦은 종류의 노드다(읽기 전용 모델 만들기).
constexpr Guid LateNode = Id(95);
// 1:1 보기의 노드 자리다. 서로 겹치지 않고 재경유는 이어진 노드 사이에 있다.
constexpr Vec2 PlaceParamA{40, 40};
constexpr Vec2 PlaceParamB{40, 260};
constexpr Vec2 PlaceReroute{260, 300};
constexpr Vec2 PlaceSecond{380, 420};
constexpr Vec2 PlaceAdd{520, 40};
constexpr Vec2 PlaceDefaults{520, 260};
constexpr Vec2 FarOrigin{3200, 3200};
constexpr float FarSpacing = 400;
// 노드도 연결선도 없는 점이다.
constexpr Vec2 EmptyPoint{300, 560};
// 점의 핀 상자 밖, 노드 상자 안이다(왼쪽 위 모서리 근처).
constexpr Vec2 RimInset{3, 3};
// 시험 도메인의 핀 타입 색이다(도메인 기본 색과 다르다).
constexpr LinearColor RerouteTypeColor{0.1f, 0.8f, 0.3f, 1.0f};

bool Near(float a, float b) noexcept {
    return math::Abs(a - b) <= Tolerance;
}

bool Near(Vec2 a, Vec2 b) noexcept {
    return Near(a.x, b.x) && Near(a.y, b.y);
}

bool SameColor(LinearColor a, LinearColor b) noexcept {
    return Near(a.r, b.r) && Near(a.g, b.g) && Near(a.b, b.b) && Near(a.a, b.a);
}

Vec2 ReroutePlaceFor(Guid node, usize index) noexcept {
    if (node == SampleParamA) {
        return PlaceParamA;
    }

    if (node == SampleParamB) {
        return PlaceParamB;
    }

    if (node == SampleReroute) {
        return PlaceReroute;
    }

    if (node == SecondReroute) {
        return PlaceSecond;
    }

    if (node == SampleAdd) {
        return PlaceAdd;
    }

    if (node == SampleDefaults) {
        return PlaceDefaults;
    }

    return {FarOrigin.x + FarSpacing * static_cast<float>(index), FarOrigin.y};
}

Result<void> RerouteFailingPins(const DynamicPinsInput& input, PinList& out) noexcept {
    (void)input;
    (void)out;
    return Result<void>::Failure(ErrorCode::Unsupported);
}

// 한 노드의 모든 출력 핀을 쓰이지 않는 핀으로 보인다.
class InactivePinPresenter final : public editor::GraphPinPresenter {
public:
    explicit InactivePinPresenter(Guid node) noexcept : node_(node) {
    }

    bool Update(const GraphReadView&, Guid) noexcept override {
        return false;
    }

    void Present(const editor::GraphPinPresentationQuery& query,
                 editor::GraphPinPresentation& out) const noexcept override {
        out.inactive = query.node.id == node_ && query.pin.direction == PinDirection::Output;
    }

private:
    Guid node_;
};

// 표본에 재경유 사슬을 만든다: ParamB.Value → Reroute → (Add.B, Second → Defaults.B).
struct RerouteBench {
    explicit RerouteBench(bool withLate = false) noexcept {
        ok = Setup(withLate);
    }

    bool Setup(bool withLate) noexcept {
        TestEnv& env = bench.env;
        Graph& main = bench.sample.Main();
        Array<NodeLayout>& places = bench.sample.layout.graphs[0].nodes;
        bench.sample.layout.graphs[0].comments.Clear();
        bool changed = false;
        for (GraphEdge& edge : main.edges) {
            if (edge.toNode == SampleDefaults) {
                edge.fromNode = SecondReroute;
                edge.fromPin = env.pinOut;
                changed = true;
            }
        }

        if (!changed || !main.nodes.TryPushBack(MakeNode(env, SecondReroute, env.reroute)) ||
            !places.TryPushBack(MakeLayout(env, SecondReroute, 0, 0)) ||
            !main.edges.TryPushBack(
                MakeEdge(SampleReroute, env.pinOut, SecondReroute, env.pinIn))) {
            return false;
        }

        if (withLate) {
            lateType = env.Intern("Test.RerouteLate");
            if (!main.nodes.TryPushBack(MakeNode(env, LateNode, lateType)) ||
                !places.TryPushBack(MakeLayout(env, LateNode, 0, 0))) {
                return false;
            }
        }

        usize index = 0;
        for (NodeLayout& layout : places) {
            layout.position = ReroutePlaceFor(layout.node, index++);
        }

        if (!CanonicalizeGraphDocument(bench.sample.document, &bench.sample.layout, env.names,
                                       env.allocator) ||
            !bench.Make()) {
            return false;
        }

        bench.canvas->SetView(GraphViewTransform{});
        return bench.Paint();
    }

    bool MakeReadOnly() noexcept {
        NodeTypeDescriptor late;
        late.type = lateType;
        late.dynamicPins = &RerouteFailingPins;
        return bench.env.registry.RegisterNodeType(bench.env.domain, late, ModuleLease()) &&
               bench.model->IsReadOnly() && bench.Paint();
    }

    GraphCanvas& Canvas() noexcept {
        return *bench.canvas;
    }

    // 재경유 점의 가운데(패널)다.
    Vec2 Dot(Guid node) noexcept {
        return Canvas()
            .PinEndpoint(GraphPinRef{node, bench.env.pinOut, PinDirection::Output})
            .ValueOr(Vec2{-1, -1});
    }

    // 핀 위젯의 가운데(패널)다.
    Vec2 Pin(Guid node, PinDirection direction, Name key) noexcept {
        const GraphNodeElement* element = Canvas().FindNodeElement(node);
        if (element == nullptr) {
            return {-1, -1};
        }

        const bool input = direction == PinDirection::Input;
        const auto& pins = input ? element->Content().inputs : element->Content().outputs;
        const auto& rows = input ? element->Layout().inputs : element->Layout().outputs;
        for (usize index = 0; index < pins.Size() && index < rows.Size(); ++index) {
            if (pins[index].key == key) {
                return Canvas().View().GraphToPanel(element->GraphPosition() +
                                                    rows[index].widget.Center());
            }
        }

        return {-1, -1};
    }

    bool Down(Vec2 at) noexcept {
        return bench.Pointer(PointerEventType::Down, at, input::MouseButton::Left) && bench.Paint();
    }

    bool Move(Vec2 at) noexcept {
        return bench.Pointer(PointerEventType::Move, at, input::MouseButton::Left) && bench.Paint();
    }

    bool Up(Vec2 at) noexcept {
        return bench.Pointer(PointerEventType::Up, at, input::MouseButton::Left) && bench.Paint();
    }

    bool Click(Vec2 at) noexcept {
        return Down(at) && Up(at);
    }

    bool Key(input::Key key, bool down) noexcept {
        return static_cast<bool>(bench.app.RouteKey(0, down ? input::InputEvent::KeyDown(key)
                                                            : input::InputEvent::KeyUp(key)));
    }

    bool HasEdge(const GraphEdge& edge) noexcept {
        auto read = bench.model->Read();
        if (!read) {
            return false;
        }

        for (const GraphEdge& found : read.Value().Document().graphs[0].edges) {
            if (editor::SameGraphEdgeEnds(found, edge)) {
                return true;
            }
        }

        return false;
    }

    bool MoveNode(Guid node, Vec2 position) noexcept {
        TestEnv& env = bench.env;
        GraphCommandList list(env.allocator);
        return static_cast<bool>(list.SetLayout(SampleMain, node,
                                                MakeLayout(env, node, position.x, position.y))) &&
               bench.model->Execute(list, Text::FromValue("Move")).IsSuccess() && bench.Paint();
    }

    bool Disconnect(const GraphEdge& edge) noexcept {
        GraphCommandList list(bench.env.allocator);
        return static_cast<bool>(list.Disconnect(SampleMain, edge)) &&
               bench.model->Execute(list, Text::FromValue("Cut")).IsSuccess() && bench.Paint();
    }

    // 간선이 두 끝에서 정한 방향으로 휘는지다(그 모양의 점이 선 위다).
    bool Bends(const GraphEdge& edge, PinDirection start, PinDirection end) noexcept {
        const Optional<Vec2> from =
            Canvas().PinEndpoint(GraphPinRef{edge.fromNode, edge.fromPin, PinDirection::Output});
        const Optional<Vec2> to =
            Canvas().PinEndpoint(GraphPinRef{edge.toNode, edge.toPin, PinDirection::Input});
        if (!from || !to) {
            return false;
        }

        const auto curve = ComputeWirePath(*from, *to, GraphWireForm{}, start, end);
        // 끝 근처는 노드에 가려질 수 있어 가운데 구간만 본다.
        for (const float t : BendSamples) {
            const GraphHit hit = Canvas().HitTestGraph(editor::EvaluateWireCurve(curve, t));
            if (hit.kind != GraphHitKind::Wire || !editor::SameGraphEdgeEnds(hit.edge, edge)) {
                return false;
            }
        }

        return true;
    }

    static constexpr float BendSamples[] = {0.3f, 0.7f};

    // ParamB.Value → Reroute.In, Reroute.Out → Add.B, Reroute.Out → Second.In, Second.Out →
    // Defaults.B, 사슬 밖 ParamA.Value → Add.A다.
    GraphEdge IntoFirst() const noexcept {
        return MakeEdge(SampleParamB, bench.env.pinValue, SampleReroute, bench.env.pinIn);
    }

    GraphEdge FirstToAdd() const noexcept {
        return MakeEdge(SampleReroute, bench.env.pinOut, SampleAdd, bench.env.pinB);
    }

    GraphEdge FirstToSecond() const noexcept {
        return MakeEdge(SampleReroute, bench.env.pinOut, SecondReroute, bench.env.pinIn);
    }

    GraphEdge SecondToDefaults() const noexcept {
        return MakeEdge(SecondReroute, bench.env.pinOut, SampleDefaults, bench.env.pinB);
    }

    GraphEdge Outside() const noexcept {
        return MakeEdge(SampleParamA, bench.env.pinValue, SampleAdd, bench.env.pinA);
    }

    CanvasBench bench;
    Name lateType;
    bool ok = false;
};

} // namespace

// 배치: 크기는 고정이고 모든 핀의 그림과 끝점이 가운데다. 오류 줄은 상자 아래 가운데에 붙고 크기에
// 들지 않는다. 제목·이름·편집기·화살표는 자리를 갖지 않는다.
TEST(GraphView_RerouteLayout) {
    const GraphNodeStyle style;
    SystemAllocator allocator;
    const GraphPinRowInput rows[] = {{{40, 10}, {60, 12}, PinKind::Data}};
    GraphNodeLayoutInput input;
    input.titleSize = {90, 12};
    input.inputs = rows;
    input.outputs = rows;
    input.errorSize = {80, 20};
    input.advancedArrow = true;
    input.reroute = true;
    GraphNodeLayout layout(allocator);
    REQUIRE(ComputeGraphNodeLayout(style, input, layout));
    const Vec2 center = style.rerouteSize * 0.5f;
    CHECK(layout.size == style.rerouteSize);
    CHECK(!layout.hasAdvancedArrow && !layout.hasBanner);
    REQUIRE(layout.inputs.Size() == 1 && layout.outputs.Size() == 1);
    for (const auto* row : {&layout.inputs[0], &layout.outputs[0]}) {
        CHECK(Near(row->endpoint, center));
        CHECK(Near(row->icon.Center(), center));
        CHECK(Near(row->icon.Size(), style.dataPinIconSize));
        CHECK(Near(row->widget.Center(), center));
        CHECK(Near(row->widget.Size().x, style.dataPinIconSize.x + style.pinWidgetInset * 2.0f));
        CHECK(Near(row->label.Size(), {}) && Near(row->editor.Size(), {}));
    }

    REQUIRE(layout.hasError);
    CHECK(Near(layout.error.min.y, style.rerouteSize.y));
    CHECK(Near(layout.error.Center().x, center.x));
    CHECK(Near(layout.error.Size(), input.errorSize));
}

// 그림: 본문도 제목도 없이 핀 그림 하나다. 제목 글은 내용에 남는다. 연결이 하나도 없으면 빈
// 고리다.
TEST(GraphView_RerouteDot) {
    RerouteBench reroute;
    REQUIRE(reroute.ok);
    GraphCanvas& canvas = reroute.Canvas();
    const GraphNodeElement* dot = canvas.FindNodeElement(SampleReroute);
    REQUIRE(dot != nullptr);
    REQUIRE(dot->Content().reroute);
    CHECK(!dot->Content().title.IsEmpty());
    CHECK(dot->Content().inputs[0].name.IsEmpty() && dot->Content().outputs[0].name.IsEmpty());
    CHECK(dot->ChildCount() == 0);
    // 핀 그림은 resolver가 있어야 기록된다.
    editor::test::GraphViewTestIconProbe probe;
    ui::PaintList list(reroute.bench.env.allocator);
    list.SetVectorImageResolver(&probe);
    REQUIRE(dot->OnPaint(list, 0));
    REQUIRE(list.Boxes().Size() == 1);
    CHECK(list.Boxes()[0].resource ==
          editor::test::GraphViewTestIconProbe::ResourceOf(editor::graph_icons::PinDataConnected));

    // 점은 핀(출력), 둘레는 노드다. 둘레의 커서는 이동 모양이다.
    const Vec2 center = reroute.Dot(SampleReroute);
    CHECK(Near(center, PlaceReroute + canvas.NodeStyle().rerouteSize * 0.5f));
    GraphHit hit = canvas.HitTestGraph(center);
    CHECK(hit.kind == GraphHitKind::Pin && hit.node == SampleReroute);
    CHECK(hit.direction == PinDirection::Output && hit.pin == reroute.bench.env.pinOut);
    hit = canvas.HitTestGraph(PlaceReroute + RimInset);
    CHECK(hit.kind == GraphHitKind::Node && hit.node == SampleReroute);
    CHECK(canvas.QueryMouseCursor(PlaceReroute + RimInset) == input::MouseCursor::Move);
    CHECK(canvas.QueryMouseCursor(center) != input::MouseCursor::Move);

    // 고르면 테두리만 더한다(그림자 없음).
    const Guid selected[] = {SampleReroute};
    canvas.SetSelection(selected);
    REQUIRE(reroute.bench.Paint());
    ui::PaintList outlined(reroute.bench.env.allocator);
    outlined.SetVectorImageResolver(&probe);
    REQUIRE(dot->OnPaint(outlined, 0));
    CHECK(outlined.Boxes().Size() == 2);
}

// 색: 점과 그 뒤의 선은 거슬러 처음 나온 핀의 색이고, 들어오는 연결이 없으면 도메인 기본 색이다.
TEST(GraphView_RerouteColor) {
    RerouteBench reroute;
    REQUIRE(reroute.ok);
    GraphCanvas& canvas = reroute.Canvas();
    // 타입 색과 도메인 기본 색이 달라야 가려진다.
    const LinearColor typeColors[] = {RerouteTypeColor, RerouteTypeColor};
    editor::GraphDomainVisuals domain;
    domain.domain = reroute.bench.env.domain;
    domain.pinTypeColors = Span<const LinearColor>(typeColors);
    auto visuals = SharedPtr<editor::GraphVisualRegistry>::TryMake(reroute.bench.env.allocator,
                                                                   reroute.bench.env.allocator);
    REQUIRE(visuals);
    REQUIRE(visuals.Value()->RegisterDomain(domain));
    canvas.SetVisuals(SharedPtr<const editor::GraphVisualRegistry>(visuals.Value()));
    REQUIRE(reroute.bench.Paint());
    const GraphNodeElement* source = canvas.FindNodeElement(SampleParamB);
    const GraphNodeElement* first = canvas.FindNodeElement(SampleReroute);
    const GraphNodeElement* second = canvas.FindNodeElement(SecondReroute);
    REQUIRE(source != nullptr && first != nullptr && second != nullptr);
    const LinearColor color = source->Content().outputs[0].color;
    const LinearColor fallback = editor::GraphDefaultPinColor;
    REQUIRE(!SameColor(color, fallback));
    CHECK(SameColor(first->RerouteColor(), color));
    CHECK(SameColor(second->RerouteColor(), color));
    for (const GraphEdge& edge :
         {reroute.IntoFirst(), reroute.FirstToAdd(), reroute.SecondToDefaults()}) {
        const Optional<GraphWireLook> look = canvas.PaintedWireLook(edge);
        REQUIRE(look);
        CHECK(SameColor(look->color, color));
    }

    // 맨 앞을 끊으면 사슬 전체가 기본 색으로 돌아간다. 되돌리면 다시 받는다.
    REQUIRE(reroute.Disconnect(reroute.IntoFirst()));
    CHECK(SameColor(first->RerouteColor(), fallback));
    CHECK(SameColor(second->RerouteColor(), fallback));
    CHECK(SameColor(canvas.PaintedWireLook(reroute.SecondToDefaults())->color, fallback));
    REQUIRE(reroute.bench.model->Undo().IsSuccess());
    REQUIRE(reroute.bench.Paint());
    CHECK(SameColor(second->RerouteColor(), color));

    // 쓰이지 않는 핀에서 온 선은 재경유 뒤에서도 쓰이지 않는 색이다.
    const GraphWireLook active = *canvas.PaintedWireLook(reroute.SecondToDefaults());
    auto presenter =
        SharedPtr<InactivePinPresenter>::TryMake(reroute.bench.env.allocator, SampleParamB);
    REQUIRE(presenter);
    canvas.SetPinPresenter(presenter.Value());
    REQUIRE(reroute.bench.Paint());
    second = canvas.FindNodeElement(SecondReroute);
    REQUIRE(second != nullptr);
    CHECK(SameColor(second->RerouteColor(), canvas.NodeStyle().inactivePinColor));
    const GraphWireLook faded = *canvas.PaintedWireLook(reroute.SecondToDefaults());
    CHECK(!SameColor(faded.color, active.color));
    CHECK(SameColor(faded.color, canvas.PaintedWireLook(reroute.IntoFirst())->color));
}

// 방향: 나가는 쪽이 들어오는 쪽보다 왼쪽이면 점에 닿은 선의 휘는 방향을 뒤집는다.
TEST(GraphView_RerouteReversed) {
    RerouteBench reroute;
    REQUIRE(reroute.ok);
    constexpr PinDirection In = PinDirection::Input;
    constexpr PinDirection Out = PinDirection::Output;
    CHECK(reroute.Bends(reroute.IntoFirst(), Out, In));
    CHECK(reroute.Bends(reroute.SecondToDefaults(), Out, In));

    // 첫 재경유의 나가는 끝(둘째 재경유·Add)을 모두 왼쪽으로 옮긴다. 둘째 재경유의 앞은 이제
    // 오른쪽이고 뒤(Defaults)는 그보다 오른쪽이라 그대로다.
    REQUIRE(reroute.MoveNode(SampleParamB, {520, 480}));
    REQUIRE(reroute.MoveNode(SampleAdd, {40, 170}));
    REQUIRE(reroute.MoveNode(SecondReroute, {120, 460}));
    CHECK(reroute.Bends(reroute.IntoFirst(), Out, Out));
    CHECK(reroute.Bends(reroute.FirstToSecond(), In, In));
    CHECK(!reroute.Bends(reroute.FirstToSecond(), Out, In));
    CHECK(reroute.Bends(reroute.SecondToDefaults(), Out, In));

    // 한쪽만 이어졌으면 점의 자리와 견준다. 나가는 끝이 점보다 왼쪽이라 그대로 뒤집힌다.
    REQUIRE(reroute.Disconnect(reroute.IntoFirst()));
    CHECK(reroute.Bends(reroute.FirstToSecond(), In, In));
    REQUIRE(reroute.MoveNode(SampleAdd, {520, 40}));
    REQUIRE(reroute.MoveNode(SecondReroute, {420, 460}));
    CHECK(reroute.Bends(reroute.FirstToSecond(), Out, In));
}

// 끌기: 오른쪽으로 끌면 출력, 왼쪽으로 끌면 입력에서 나온다. 여느 핀 위에서는 그 핀에 이을 수 있는
// 쪽이다. 재경유에 놓으면 시작 핀과 반대 방향의 핀에 잇는다.
TEST(GraphView_RerouteDrag) {
    RerouteBench reroute;
    REQUIRE(reroute.ok);
    GraphCanvas& canvas = reroute.Canvas();
    TestEnv& env = reroute.bench.env;
    const GraphPinRef out{SecondReroute, env.pinOut, PinDirection::Output};
    const GraphPinRef in{SecondReroute, env.pinIn, PinDirection::Input};
    const Vec2 dot = reroute.Dot(SecondReroute);
    REQUIRE(reroute.Down(dot));
    REQUIRE(canvas.ConnectDragOpen());
    REQUIRE(canvas.ConnectStartPins().Size() == 1);
    CHECK(canvas.ConnectStartPins()[0] == out);
    CHECK(canvas.ConnectFeedbackCount() == 0);
    REQUIRE(reroute.Move(dot + Vec2{40, 60}));
    CHECK(canvas.ConnectStartPins()[0] == out);
    REQUIRE(reroute.Move(dot + Vec2{-40, 60}));
    CHECK(canvas.ConnectStartPins()[0] == in);
    REQUIRE(canvas.PreviewWireAt(0));
    CHECK(Near(canvas.PreviewWireAt(0)->end, dot));
    // 왼쪽에 있어도 입력 핀 위면 출력에서 잇는다.
    const Vec2 addA = reroute.Pin(SampleAdd, PinDirection::Input, env.pinA);
    REQUIRE(reroute.Move(addA));
    CHECK(canvas.ConnectStartPins()[0] == out);
    REQUIRE(canvas.ConnectTarget());
    CHECK(canvas.ConnectTarget()->node == SampleAdd);
    REQUIRE(reroute.Up(addA));
    CHECK(reroute.HasEdge(MakeEdge(SecondReroute, env.pinOut, SampleAdd, env.pinA)));
    CHECK(!reroute.HasEdge(reroute.Outside()));
    REQUIRE(reroute.bench.model->Undo().IsSuccess());
    REQUIRE(reroute.bench.Paint());

    // 출력 핀에서 끌어 점에 놓으면 입력에 잇는다(앞 연결을 바꾼다).
    const Vec2 value = reroute.Pin(SampleParamA, PinDirection::Output, env.pinValue);
    REQUIRE(reroute.Down(value));
    REQUIRE(reroute.Move(dot));
    REQUIRE(canvas.ConnectTarget());
    CHECK(*canvas.ConnectTarget() == in);
    REQUIRE(reroute.Up(dot));
    CHECK(reroute.HasEdge(MakeEdge(SampleParamA, env.pinValue, SecondReroute, env.pinIn)));
    CHECK(!reroute.HasEdge(reroute.FirstToSecond()));
    REQUIRE(reroute.bench.model->Undo().IsSuccess());
    REQUIRE(reroute.bench.Paint());

    // 입력 핀에서 끌어 점에 놓으면 출력에 잇는다.
    REQUIRE(reroute.Down(addA));
    REQUIRE(reroute.Move(dot));
    REQUIRE(canvas.ConnectTarget());
    CHECK(*canvas.ConnectTarget() == out);
    REQUIRE(reroute.Up(dot));
    CHECK(reroute.HasEdge(MakeEdge(SecondReroute, env.pinOut, SampleAdd, env.pinA)));
    REQUIRE(reroute.bench.model->Undo().IsSuccess());
    REQUIRE(reroute.bench.Paint());

    // 재경유끼리 이으면 고리라 막힌다. 움직이지 않고 놓으면 바뀐 것이 없다.
    REQUIRE(reroute.Down(dot));
    REQUIRE(reroute.Move(reroute.Dot(SampleReroute)));
    CHECK(canvas.ConnectStartPins()[0] == in);
    REQUIRE(reroute.Up(reroute.Dot(SampleReroute)));
    CHECK(reroute.HasEdge(reroute.FirstToSecond()));
    REQUIRE(reroute.Click(dot));
    CHECK(!reroute.bench.model->CanUndo());
}

// 수식키: Alt는 그 노드를 지우고(undo 하나), Ctrl은 노드 누름이라 고른다. 둘레를 끌면 옮긴다.
// 읽기 전용이면 지우지 않는다.
TEST(GraphView_ReroutePress) {
    {
        RerouteBench reroute;
        REQUIRE(reroute.ok);
        GraphCanvas& canvas = reroute.Canvas();
        const Vec2 dot = reroute.Dot(SecondReroute);
        REQUIRE(reroute.Key(input::Key::LeftControl, true));
        REQUIRE(reroute.Click(dot));
        REQUIRE(reroute.Key(input::Key::LeftControl, false));
        CHECK(canvas.IsSelected(SecondReroute));
        CHECK(!canvas.ConnectDragOpen());

        const Vec2 rim = PlaceSecond + RimInset;
        REQUIRE(reroute.Down(rim));
        REQUIRE(reroute.Move(rim + Vec2{32, 0}));
        CHECK(canvas.NodeDragOpen());
        REQUIRE(reroute.Up(rim + Vec2{32, 0}));
        CHECK(!Near(reroute.Dot(SecondReroute), dot));
        REQUIRE(reroute.bench.model->Undo().IsSuccess());
        REQUIRE(reroute.bench.Paint());

        REQUIRE(reroute.Key(input::Key::LeftAlt, true));
        REQUIRE(reroute.Click(dot));
        REQUIRE(reroute.Key(input::Key::LeftAlt, false));
        CHECK(canvas.FindNodeElement(SecondReroute) == nullptr);
        CHECK(!reroute.HasEdge(reroute.SecondToDefaults()));
        REQUIRE(reroute.bench.model->Undo().IsSuccess());
        REQUIRE(reroute.bench.Paint());
        CHECK(canvas.FindNodeElement(SecondReroute) != nullptr);
        CHECK(reroute.HasEdge(reroute.SecondToDefaults()));
        CHECK(!reroute.bench.model->CanUndo());

        // 지우기 전에 묻는 처리기도 이 길을 본다.
        Delegate<void()> answer;
        Guid asked{};
        canvas.SetOnConfirmDelete(GraphCanvas::ConfirmDeleteHandler::CreateLambda(
            [&answer, &asked](Span<const Guid> doomed, Delegate<void()>&& proceed) noexcept {
                asked = doomed[0];
                answer = Move(proceed);
                return true;
            }));
        REQUIRE(reroute.Key(input::Key::LeftAlt, true));
        REQUIRE(reroute.Click(dot));
        REQUIRE(reroute.Key(input::Key::LeftAlt, false));
        CHECK(asked == SecondReroute && canvas.FindNodeElement(SecondReroute) != nullptr);
        REQUIRE(answer.IsBound());
        answer.Execute();
        REQUIRE(reroute.bench.Paint());
        CHECK(canvas.FindNodeElement(SecondReroute) == nullptr);
        canvas.SetOnConfirmDelete({});
    }

    RerouteBench closed(true);
    REQUIRE(closed.ok);
    REQUIRE(closed.MakeReadOnly());
    const Vec2 dot = closed.Dot(SecondReroute);
    REQUIRE(closed.Key(input::Key::LeftAlt, true));
    REQUIRE(closed.Click(dot));
    REQUIRE(closed.Key(input::Key::LeftAlt, false));
    CHECK(closed.Canvas().FindNodeElement(SecondReroute) != nullptr);
    REQUIRE(closed.Down(dot));
    CHECK(!closed.Canvas().ConnectDragOpen());
    REQUIRE(closed.Up(dot));
}

// 강조: 핀 위에서는 재경유를 거쳐 이어진 선을 모두, 점 위에서는 앞뒤를 모두 강조한다. 입력 핀에서는
// 거슬러 가는 선만이다. 연결선 위에서는 그 선 하나다.
TEST(GraphView_RerouteEmphasis) {
    RerouteBench reroute;
    REQUIRE(reroute.ok);
    GraphCanvas& canvas = reroute.Canvas();
    TestEnv& env = reroute.bench.env;
    const GraphEdge edges[] = {reroute.IntoFirst(), reroute.FirstToAdd(), reroute.FirstToSecond(),
                               reroute.SecondToDefaults(), reroute.Outside()};
    // 빈 곳으로 옮긴 뒤의 평소 두께와 견준다. 강조된 선은 두껍다.
    const auto shows = [&](Vec2 at, const bool (&expected)[5]) noexcept {
        if (!reroute.Move(EmptyPoint)) {
            return false;
        }

        GraphWireLook plain[5];
        for (usize index = 0; index < 5; ++index) {
            plain[index] = canvas.PaintedWireLook(edges[index]).ValueOr(GraphWireLook{});
        }

        if (!reroute.Move(at)) {
            return false;
        }

        reroute.bench.clock.Advance(editor::GraphWireHoverFadeDelay +
                                    editor::GraphWireHoverFadePeriod);
        if (!reroute.bench.Paint()) {
            return false;
        }

        for (usize index = 0; index < 5; ++index) {
            const GraphWireLook look =
                canvas.PaintedWireLook(edges[index]).ValueOr(GraphWireLook{});
            if ((look.thickness > plain[index].thickness + Tolerance) != expected[index]) {
                return false;
            }
        }

        return true;
    };
    CHECK(shows(reroute.Pin(SampleParamB, PinDirection::Output, env.pinValue),
                {true, true, true, true, false}));
    CHECK(shows(reroute.Pin(SampleDefaults, PinDirection::Input, env.pinB),
                {true, false, true, true, false}));
    CHECK(shows(reroute.Dot(SecondReroute), {true, false, true, true, false}));
    const Vec2 middle = (reroute.Dot(SampleReroute) + reroute.Dot(SecondReroute)) * 0.5f;
    REQUIRE(canvas.HitTestGraph(middle).kind == GraphHitKind::Wire);
    CHECK(shows(middle, {false, false, true, false, false}));
}

// 재경유 점의 표시: 점을 Shift+클릭하면 출력 핀을 표시한다. 표시한 핀이 출력이면 점의 입력에 잇고,
// 표시한 점에서 입력 핀을 누르면 출력에서 잇는다. 같은 점은 지운다.
TEST(GraphView_RerouteMark) {
    RerouteBench reroute;
    REQUIRE(reroute.ok);
    GraphCanvas& canvas = reroute.Canvas();
    TestEnv& env = reroute.bench.env;
    REQUIRE(reroute.Key(input::Key::LeftShift, true));
    REQUIRE(reroute.Click(reroute.Pin(SampleParamA, PinDirection::Output, env.pinValue)));
    REQUIRE(canvas.MarkedPin());
    REQUIRE(reroute.Click(reroute.Dot(SecondReroute)));
    CHECK(!canvas.MarkedPin());
    CHECK(reroute.HasEdge(MakeEdge(SampleParamA, env.pinValue, SecondReroute, env.pinIn)));
    CHECK(!reroute.HasEdge(reroute.FirstToSecond()));

    REQUIRE(reroute.Click(reroute.Dot(SampleReroute)));
    REQUIRE(canvas.MarkedPin());
    CHECK(canvas.MarkedPin()->direction == PinDirection::Output);
    REQUIRE(reroute.Click(reroute.Dot(SampleReroute)));
    CHECK(!canvas.MarkedPin());
    REQUIRE(reroute.Click(reroute.Dot(SampleReroute)));
    REQUIRE(reroute.Click(reroute.Pin(SampleAdd, PinDirection::Input, env.pinA)));
    CHECK(reroute.HasEdge(MakeEdge(SampleReroute, env.pinOut, SampleAdd, env.pinA)));
    REQUIRE(reroute.Key(input::Key::LeftShift, false));
}

} // namespace graph_canvas_reroute_tests_file
