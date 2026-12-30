#include "../Private/GraphViewIcons.h"
#include "GraphCanvasTestBench.h"
#include "GraphForwardingModel.h"
#include "GraphViewTestIconProbe.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphWireCurve.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>

// 캔버스 연결 drag 시험이다(Docs/Design/NodeGraph 11.4절 NG5d1 — 입력 시뮬레이션): 출력 → 입력·입력
// → 출력 연결(Execute 하나·undo 하나), 찬 입력 핀 바꾸기, 종류가 다른 핀 Deny(문서 불변·피드백),
// 흐림 (시작 핀 제외·흐린 핀 그림 색·끝나면 지움), 자기 핀에 놓기, 핀 밖 drop(처리기 인자·처리기
// 없으면 불변), Esc·capture 상실, 읽기 전용, 끄는 동안 시작 노드가 밖에서 지워짐, 자동 pan,
// 미리보기 선 끝점. NG5d2 수식키: Alt 끊기(핀·연결선), Ctrl 옮기기(핀·연결선 가까운 끝 — bracket,
// 되돌림 넷), Shift 복사, 읽기 전용.

using namespace rocks;

namespace graph_canvas_connect_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::GraphCanvas;
using editor::GraphNodeElement;
using editor::GraphNodePinContent;
using editor::GraphPinRef;
using editor::GraphPreviewWire;
using editor::GraphViewTransform;
using editor::test::CanvasBench;
using editor::test::CanvasViewport;
using ui::PointerEventType;

namespace {

constexpr float Tolerance = 1e-3f;
// 1:1 보기의 노드 자리다(800 × 600 안 — 서로 겹치지 않는다).
constexpr Vec2 PlaceParamA{64, 64};
constexpr Vec2 PlaceParamB{64, 224};
constexpr Vec2 PlaceAdd{384, 64};
constexpr Vec2 PlaceDefaults{384, 224};
constexpr Vec2 PlaceSequence{64, 400};
constexpr Vec2 PlaceStepA{384, 400};
// 그 밖의 노드는 화면 밖에 둔다.
constexpr Vec2 FarOrigin{3200, 3200};
constexpr float FarSpacing = 400;
// 노드가 없는 패널 점이다.
constexpr Vec2 EmptyPoint{700, 560};
// 핀 목록이 늘 실패하는 늦은 종류의 노드다(읽기 전용 모델 만들기).
constexpr Guid LateNode = Id(95);

bool Near(Vec2 a, Vec2 b) noexcept {
    return math::Abs(a.x - b.x) <= Tolerance && math::Abs(a.y - b.y) <= Tolerance;
}

Vec2 ConnectPlace(Guid node, usize index) noexcept {
    if (node == SampleParamA) {
        return PlaceParamA;
    }

    if (node == SampleParamB) {
        return PlaceParamB;
    }

    if (node == SampleAdd) {
        return PlaceAdd;
    }

    if (node == SampleDefaults) {
        return PlaceDefaults;
    }

    if (node == SampleSequence) {
        return PlaceSequence;
    }

    if (node == SampleStepA) {
        return PlaceStepA;
    }

    return {FarOrigin.x + FarSpacing * static_cast<float>(index), FarOrigin.y};
}

Result<void> ConnectFailingPins(const DynamicPinsInput& input, PinList& out) noexcept {
    (void)input;
    (void)out;
    return Result<void>::Failure(ErrorCode::Unsupported);
}

// 고아 핀 Add.Gone(값 없음)에 잇는 간선이다(NG5d2 — 끊으면 고아 핀이 사라져 시작 핀을 잃는다).
enum class OrphanLink : uint8 {
    // 표본 그대로다.
    None,
    // ParamB.Value → Add.Gone을 더한다(ParamB.Value 간선 둘).
    Added,
    // ParamB.Value → Reroute.In을 ParamB.Value → Add.Gone으로 바꾼다(ParamB.Value 간선 하나).
    Only
};

struct ConnectBench {
    explicit ConnectBench(bool withLate = false, OrphanLink orphan = OrphanLink::None,
                          bool bothEnds = false) noexcept {
        ok = (!bothEnds || UseBothEnds()) && Setup(withLate, orphan);
    }

    // Add를 양 끝이 있어야 하는 종류로 바꾼다(NodeGraph 10.2절). 핀은 같고, 들어오는 간선은
    // ParamA.Value → Add.A 하나만 남긴다.
    bool UseBothEnds() noexcept {
        TestEnv& env = bench.env;
        const PinDescriptor pins[] = {InputPin(env.pinA, TestFloatType, "A"),
                                      InputPin(env.pinB, TestFloatType, "B"),
                                      OutputPin(env.pinResult, TestFloatType, "Result")};
        NodeTypeDescriptor link;
        link.type = env.Intern("Test.ConnectLink");
        link.staticPins = pins;
        link.capabilities = DefaultNodeCapabilities | NodeCapabilities::RequiresBothEnds;
        if (!env.Register(link)) {
            return false;
        }

        bench.sample.Node(SampleAdd).type = link.type;
        Array<GraphEdge>& edges = bench.sample.Main().edges;
        for (usize at = edges.Size(); at > 0; --at) {
            if (edges[at - 1].toNode == SampleAdd && edges[at - 1].toPin == env.pinB &&
                !edges.TryRemoveAt(at - 1)) {
                return false;
            }
        }

        return bench.sample.ok;
    }

    bool LinkOrphan(OrphanLink orphan) noexcept {
        TestEnv& env = bench.env;
        bool cleared = false;
        for (RetainedPin& retained : bench.sample.Node(SampleAdd).retainedPins) {
            if (retained.key == env.pinGone) {
                retained.value.bytes.Clear();
                cleared = true;
            }
        }

        Graph& main = bench.sample.Main();
        if (orphan == OrphanLink::Only) {
            for (GraphEdge& edge : main.edges) {
                if (edge.fromNode == SampleParamB && edge.toNode == SampleReroute) {
                    edge.toNode = SampleAdd;
                    edge.toPin = env.pinGone;
                }
            }
        } else if (!main.edges.TryPushBack(
                       MakeEdge(SampleParamB, env.pinValue, SampleAdd, env.pinGone))) {
            return false;
        }

        return cleared && bench.sample.ok &&
               static_cast<bool>(CanonicalizeGraphDocument(
                   bench.sample.document, &bench.sample.layout, env.names, env.allocator));
    }

    bool Setup(bool withLate, OrphanLink orphan) noexcept {
        if (orphan != OrphanLink::None && !LinkOrphan(orphan)) {
            return false;
        }

        if (withLate) {
            lateType = bench.env.Intern("Test.ConnectLate");
            if (!bench.sample.Main().nodes.TryPushBack(MakeNode(bench.env, LateNode, lateType)) ||
                !bench.sample.layout.graphs[0].nodes.TryPushBack(
                    MakeLayout(bench.env, LateNode, FarOrigin.x, FarOrigin.y + FarSpacing))) {
                return false;
            }
        }

        usize index = 0;
        for (NodeLayout& layout : bench.sample.layout.graphs[0].nodes) {
            layout.position = ConnectPlace(layout.node, index++);
        }

        if (!bench.Make()) {
            return false;
        }

        bench.canvas->SetView(GraphViewTransform{});
        return bench.Paint();
    }

    // 모델을 읽기 전용으로 만든다(늦은 종류의 핀 목록이 실패 — 고장 mutator).
    bool MakeReadOnly() noexcept {
        NodeTypeDescriptor late;
        late.type = lateType;
        late.dynamicPins = &ConnectFailingPins;
        return bench.env.registry.RegisterNodeType(bench.env.domain, late, ModuleLease()) &&
               bench.model->IsReadOnly() && bench.Paint();
    }

    // drop 처리기를 단다(부른 횟수·그래프 점·핀을 기억한다).
    void BindDrop() noexcept {
        bench.canvas->SetOnConnectionDrop(GraphCanvas::ConnectionDropHandler::CreateLambda(
            [this](Vec2 graphPoint, Span<const GraphPinRef> pins) noexcept {
                ++drops;
                dropPoint = graphPoint;
                dropPins.Clear();
                (void)dropPins.TryAppend(pins);
            }));
    }

    GraphCanvas& Canvas() noexcept {
        return *bench.canvas;
    }

    // node의 direction 핀 key 위젯 가운데 패널 점이다(없으면 (-1, -1)).
    Vec2 Pin(Guid node, PinDirection direction, Name key) noexcept {
        const GraphNodeElement* element = bench.canvas->FindNodeElement(node);
        if (element == nullptr) {
            return {-1, -1};
        }

        const bool input = direction == PinDirection::Input;
        const Array<GraphNodePinContent>& pins =
            input ? element->Content().inputs : element->Content().outputs;
        const auto& rows = input ? element->Layout().inputs : element->Layout().outputs;
        for (usize index = 0; index < pins.Size() && index < rows.Size(); ++index) {
            if (pins[index].key == key) {
                return bench.canvas->View().GraphToPanel(element->GraphPosition() +
                                                         rows[index].widget.Center());
            }
        }

        return {-1, -1};
    }

    // 노드 제목 칸 안의 패널 점이다(노드 몸통 — 핀 아님).
    Vec2 Body(Guid node) noexcept {
        const GraphNodeElement* element = bench.canvas->FindNodeElement(node);
        return element != nullptr
                   ? bench.canvas->View().GraphToPanel(element->GraphPosition() + Vec2{12, 6})
                   : Vec2{-1, -1};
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

    bool Drag(Vec2 from, Vec2 to) noexcept {
        return Down(from) && Move(to) && Up(to);
    }

    // 수식키를 누르거나 뗀다(사용자 0).
    bool Key(input::Key key, bool down) noexcept {
        return static_cast<bool>(bench.app.RouteKey(0, down ? input::InputEvent::KeyDown(key)
                                                            : input::InputEvent::KeyUp(key)));
    }

    // 지금 보기에서 간선 연결선 위 t 자리의 패널 점이다(곡선 — 끝점이 없으면 (-1, -1)).
    Vec2 WirePoint(Guid fromNode, Name fromPin, Guid toNode, Name toPin, float t) noexcept {
        const Optional<Vec2> start =
            bench.canvas->PinEndpoint(GraphPinRef{fromNode, fromPin, PinDirection::Output});
        const Optional<Vec2> end =
            bench.canvas->PinEndpoint(GraphPinRef{toNode, toPin, PinDirection::Input});
        if (!start || !end) {
            return {-1, -1};
        }

        return editor::EvaluateWireCurve(editor::ComputeWireCurve(*start, *end), t);
    }

    // control·shift는 chord에 담는 쥔 수식키다(실제 앱이 담는다 — 몸짓 중 Esc는 수식키와 상관없이
    // 취소).
    bool Escape(bool control = false, bool shift = false) noexcept {
        ui::KeyChord chord;
        chord.key = input::Key::Escape;
        chord.control = control;
        chord.shift = shift;
        return bench.canvas->SendKey(0, input::InputEvent::KeyDown(input::Key::Escape), chord)
            .IsHandled();
    }

    // 지금 그래프에 from → to 간선이 있는지다.
    bool HasEdge(Guid fromNode, Name fromPin, Guid toNode, Name toPin) noexcept {
        auto read = bench.model->Read();
        if (!read) {
            return false;
        }

        for (const GraphEdge& edge : read.Value().Document().graphs[0].edges) {
            if (edge.fromNode == fromNode && edge.fromPin == fromPin && edge.toNode == toNode &&
                edge.toPin == toPin) {
                return true;
            }
        }

        return false;
    }

    usize EdgeCount() noexcept {
        auto read = bench.model->Read();
        return read ? read.Value().Document().graphs[0].edges.Size() : 0;
    }

    bool HasNode(Guid node) noexcept {
        auto read = bench.model->Read();
        if (!read) {
            return false;
        }

        for (const GraphNode& candidate : read.Value().Document().graphs[0].nodes) {
            if (candidate.id == node) {
                return true;
            }
        }

        return false;
    }

    bool FeedbackSays(StringView text) noexcept {
        GraphCanvas& canvas = *bench.canvas;
        for (usize index = 0; index < canvas.ConnectFeedbackCount(); ++index) {
            if (canvas.ConnectFeedbackText(index).SourcePattern() == text) {
                return true;
            }
        }

        return false;
    }

    CanvasBench bench;
    Name lateType;
    uint32 drops = 0;
    Vec2 dropPoint{};
    Array<GraphPinRef> dropPins{bench.env.allocator};
    bool ok = false;
};

// 노드의 한 출력 핀 그림 아이콘 색이 핀 색(dimmed면 GraphIncompatiblePinTint를 성분마다 곱한
// 색)인지 본다(그림 상자와 같은 크기의 아이콘 기록 — 11.4.10절 ME0b).
bool OutputPinIconTinted(const GraphNodeElement& element, Name pin, bool dimmed,
                         Allocator& allocator) noexcept {
    const editor::GraphNodeContent& content = element.Content();
    const editor::GraphNodeLayout& layout = element.Layout();
    for (usize index = 0; index < content.outputs.Size() && index < layout.outputs.Size();
         ++index) {
        if (content.outputs[index].key != pin) {
            continue;
        }

        const GraphNodePinContent& found = content.outputs[index];
        const LinearColor tint =
            dimmed ? editor::GraphIncompatiblePinTint : LinearColor{1, 1, 1, 1};
        const LinearColor expected{found.color.r * tint.r, found.color.g * tint.g,
                                   found.color.b * tint.b, found.color.a * tint.a};
        const ui::VectorImageKey key =
            found.connected ? editor::graph_icons::PinDataConnected : editor::graph_icons::PinData;
        const Vec2 size = layout.outputs[index].icon.Size();
        ui::PaintList list(allocator);
        editor::test::GraphViewTestIconProbe probe;
        list.SetVectorImageResolver(&probe);
        if (!element.OnPaint(list, 0)) {
            return false;
        }

        for (const ui::PaintBox& box : list.Boxes()) {
            if (box.resource != editor::test::GraphViewTestIconProbe::ResourceOf(key) ||
                math::Abs(box.geometry.size.x - size.x) > Tolerance ||
                math::Abs(box.geometry.size.y - size.y) > Tolerance) {
                continue;
            }

            if (math::Abs(box.color.r - expected.r) <= Tolerance &&
                math::Abs(box.color.g - expected.g) <= Tolerance &&
                math::Abs(box.color.b - expected.b) <= Tolerance &&
                math::Abs(box.color.a - expected.a) <= Tolerance) {
                return true;
            }
        }

        return false;
    }

    return false;
}

} // namespace

TEST(GraphView_CanvasConnectOutputToInput) {
    ConnectBench connect;
    REQUIRE(connect.ok);
    GraphCanvas& canvas = connect.Canvas();
    const TestEnv& env = connect.bench.env;
    const usize edges = connect.EdgeCount();

    // 출력 핀을 누르면 바로 연결 drag다(문턱 없음 — 미리보기 선 하나, 시작 핀 자신은 피드백 없음).
    const Vec2 from = connect.Pin(SampleParamB, PinDirection::Output, env.pinValue);
    const Vec2 to = connect.Pin(SampleDefaults, PinDirection::Input, env.pinA);
    REQUIRE(connect.Down(from));
    CHECK(canvas.ConnectDragOpen());
    CHECK(connect.bench.app.HasPointerCapture(ui::PointerSource::Mouse, 0, 0));
    CHECK(canvas.ConnectFeedbackCount() == 0);
    REQUIRE(canvas.PreviewWireCount() == 1);

    // 빈 입력 핀 위는 "Connect"다. 미리보기 선은 핀 → 커서다.
    REQUIRE(connect.Move(to));
    REQUIRE(canvas.ConnectTarget());
    CHECK(canvas.ConnectTarget()->node == SampleDefaults);
    CHECK(canvas.ConnectFeedbackCount() == 1);
    CHECK(connect.FeedbackSays("Connect"));
    const Optional<GraphPreviewWire> preview = canvas.PreviewWireAt(0);
    REQUIRE(preview);
    const Optional<Vec2> endpoint =
        canvas.PinEndpoint(GraphPinRef{SampleParamB, env.pinValue, PinDirection::Output});
    REQUIRE(endpoint);
    CHECK(Near(preview->start, *endpoint));
    CHECK(Near(preview->end, to));
    CHECK(connect.EdgeCount() == edges);

    // 놓으면 간선 하나·undo 하나이고 drag 상태가 지워진다.
    REQUIRE(connect.Up(to));
    CHECK(!canvas.ConnectDragOpen());
    CHECK(!connect.bench.app.HasPointerCapture(ui::PointerSource::Mouse, 0, 0));
    CHECK(canvas.PreviewWireCount() == 0);
    CHECK(canvas.ConnectFeedbackCount() == 0);
    CHECK(connect.HasEdge(SampleParamB, env.pinValue, SampleDefaults, env.pinA));
    CHECK(connect.EdgeCount() == edges + 1);
    REQUIRE(connect.bench.model->Undo().IsSuccess());
    REQUIRE(connect.bench.Paint());
    CHECK(connect.EdgeCount() == edges);
    CHECK(!connect.bench.model->CanUndo());
}

TEST(GraphView_CanvasConnectInputToOutput) {
    ConnectBench connect;
    REQUIRE(connect.ok);
    GraphCanvas& canvas = connect.Canvas();
    const TestEnv& env = connect.bench.env;

    // 입력 핀에서 끌면 미리보기 선은 커서 → 핀이고 간선은 출력 → 입력이다.
    const Vec2 from = connect.Pin(SampleDefaults, PinDirection::Input, env.pinA);
    const Vec2 to = connect.Pin(SampleParamB, PinDirection::Output, env.pinValue);
    REQUIRE(connect.Down(from));
    REQUIRE(connect.Move(to));
    const Optional<GraphPreviewWire> preview = canvas.PreviewWireAt(0);
    REQUIRE(preview);
    const Optional<Vec2> endpoint =
        canvas.PinEndpoint(GraphPinRef{SampleDefaults, env.pinA, PinDirection::Input});
    REQUIRE(endpoint);
    CHECK(Near(preview->start, to));
    CHECK(Near(preview->end, *endpoint));
    CHECK(connect.FeedbackSays("Connect"));
    REQUIRE(connect.Up(to));
    CHECK(connect.HasEdge(SampleParamB, env.pinValue, SampleDefaults, env.pinA));
}

TEST(GraphView_CanvasConnectReplaceAndDeny) {
    ConnectBench connect;
    REQUIRE(connect.ok);
    GraphCanvas& canvas = connect.Canvas();
    const TestEnv& env = connect.bench.env;
    const usize edges = connect.EdgeCount();

    // 찬 입력 핀은 바꾸기다(이전 간선이 빠진다 — 간선 수 그대로, undo 하나).
    const Vec2 paramB = connect.Pin(SampleParamB, PinDirection::Output, env.pinValue);
    const Vec2 addA = connect.Pin(SampleAdd, PinDirection::Input, env.pinA);
    REQUIRE(connect.Down(paramB));
    REQUIRE(connect.Move(addA));
    CHECK(connect.FeedbackSays("Replace existing input connections"));
    REQUIRE(connect.Up(addA));
    CHECK(connect.HasEdge(SampleParamB, env.pinValue, SampleAdd, env.pinA));
    CHECK(!connect.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));
    CHECK(connect.EdgeCount() == edges);
    REQUIRE(connect.bench.model->Undo().IsSuccess());
    REQUIRE(connect.bench.Paint());
    CHECK(connect.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));

    // 데이터 → 흐름 핀은 Deny다(피드백 Error 문구, 놓아도 문서 불변).
    const Vec2 stepIn = connect.Pin(SampleStepA, PinDirection::Input, env.pinIn);
    REQUIRE(connect.Down(paramB));
    REQUIRE(connect.Move(stepIn));
    CHECK(connect.FeedbackSays("Pin types are not compatible"));
    CHECK(canvas.ConnectFeedbackCount() == 1);
    REQUIRE(connect.Up(stepIn));
    CHECK(connect.EdgeCount() == edges);
    CHECK(!connect.bench.model->CanUndo());

    // 이미 있는 간선과 같은 방향 핀은 막힘 문구다.
    const Vec2 paramA = connect.Pin(SampleParamA, PinDirection::Output, env.pinValue);
    REQUIRE(connect.Down(paramA));
    REQUIRE(connect.Move(addA));
    CHECK(connect.FeedbackSays("Already connected"));
    REQUIRE(connect.Move(paramB));
    CHECK(connect.FeedbackSays("Directions are not compatible"));
    REQUIRE(connect.Up(paramB));
    CHECK(connect.EdgeCount() == edges);
    CHECK(!connect.bench.model->CanUndo());
}

TEST(GraphView_CanvasConnectDimming) {
    ConnectBench connect;
    REQUIRE(connect.ok);
    GraphCanvas& canvas = connect.Canvas();
    const TestEnv& env = connect.bench.env;
    const GraphPinRef start{SampleParamB, env.pinValue, PinDirection::Output};
    const GraphPinRef flowIn{SampleStepA, env.pinIn, PinDirection::Input};
    const GraphPinRef dataIn{SampleDefaults, env.pinA, PinDirection::Input};
    const GraphPinRef otherOut{SampleParamA, env.pinValue, PinDirection::Output};

    // 끄는 동안 이을 수 없는 핀(흐름 입력·같은 방향 출력)만 흐리고 시작 핀은 흐리지 않는다.
    REQUIRE(connect.Down(connect.Pin(SampleParamB, PinDirection::Output, env.pinValue)));
    CHECK(canvas.IsPinDimmed(flowIn));
    CHECK(canvas.IsPinDimmed(otherOut));
    CHECK(!canvas.IsPinDimmed(dataIn));
    CHECK(!canvas.IsPinDimmed(start));
    // 흐린 핀 그림은 핀 색에 GraphIncompatiblePinTint를 곱해 칠한다(GD-V29, 11.4.10절 ME0b).
    const GraphNodeElement* other = canvas.FindNodeElement(SampleParamA);
    REQUIRE(other != nullptr);
    CHECK(OutputPinIconTinted(*other, env.pinValue, true, connect.bench.env.allocator));

    // 끝나면 지운다.
    REQUIRE(connect.Up(EmptyPoint));
    CHECK(!canvas.IsPinDimmed(flowIn));
    CHECK(!canvas.IsPinDimmed(otherOut));
    other = canvas.FindNodeElement(SampleParamA);
    REQUIRE(other != nullptr);
    CHECK(OutputPinIconTinted(*other, env.pinValue, false, connect.bench.env.allocator));
}

TEST(GraphView_CanvasConnectDrops) {
    ConnectBench connect;
    REQUIRE(connect.ok);
    GraphCanvas& canvas = connect.Canvas();
    const TestEnv& env = connect.bench.env;
    const usize edges = connect.EdgeCount();
    const Vec2 from = connect.Pin(SampleParamB, PinDirection::Output, env.pinValue);

    // 자기 핀에 놓기는 아무것도 하지 않는다.
    REQUIRE(connect.Down(from));
    REQUIRE(connect.Up(from));
    CHECK(connect.EdgeCount() == edges);
    CHECK(!connect.bench.model->CanUndo());

    // 처리기가 없으면 빈 곳 drop은 내장 노드 생성 메뉴다(NG5e1 GD-V49 — 문서는 그대로, 메뉴 시험은
    // GraphCanvasMenuTests). "새 노드" 피드백이 보인다.
    REQUIRE(connect.Down(from));
    REQUIRE(connect.Move(EmptyPoint));
    CHECK(!canvas.ConnectTarget());
    CHECK(canvas.ConnectFeedbackCount() == 1);
    CHECK(connect.FeedbackSays("Place a new node."));
    REQUIRE(connect.Up(EmptyPoint));
    CHECK(connect.drops == 0);
    CHECK(canvas.ActionMenuOpen());
    CHECK(connect.EdgeCount() == edges);
    canvas.CloseActionMenu();
    REQUIRE(connect.bench.Paint());

    // 처리기가 있으면 빈 곳·노드 몸통 drop은 처리기다(그래프 점·시작 핀).
    connect.BindDrop();
    REQUIRE(connect.Down(from));
    REQUIRE(connect.Move(EmptyPoint));
    CHECK(canvas.ConnectFeedbackCount() == 1);
    CHECK(connect.FeedbackSays("Place a new node."));
    REQUIRE(connect.Up(EmptyPoint));
    CHECK(connect.drops == 1);
    CHECK(Near(connect.dropPoint, canvas.View().PanelToGraph(EmptyPoint)));
    REQUIRE(connect.dropPins.Size() == 1);
    CHECK(connect.dropPins[0] == (GraphPinRef{SampleParamB, env.pinValue, PinDirection::Output}));
    CHECK(!canvas.ConnectDragOpen());

    const Vec2 body = connect.Body(SampleAdd);
    REQUIRE(connect.Down(from));
    REQUIRE(connect.Move(body));
    REQUIRE(connect.Up(body));
    CHECK(connect.drops == 2);
    CHECK(connect.EdgeCount() == edges);
    CHECK(!connect.bench.model->CanUndo());
}

TEST(GraphView_CanvasConnectCancel) {
    ConnectBench connect;
    REQUIRE(connect.ok);
    GraphCanvas& canvas = connect.Canvas();
    const TestEnv& env = connect.bench.env;
    const usize edges = connect.EdgeCount();
    const Vec2 from = connect.Pin(SampleParamB, PinDirection::Output, env.pinValue);
    const Vec2 to = connect.Pin(SampleDefaults, PinDirection::Input, env.pinA);
    const GraphPinRef flowIn{SampleStepA, env.pinIn, PinDirection::Input};

    // Esc는 버린다(놓아도 잇지 않는다 — capture는 뗄 때 놓는다).
    REQUIRE(connect.Down(from));
    REQUIRE(connect.Move(to));
    CHECK(connect.Escape());
    CHECK(!canvas.ConnectDragOpen());
    CHECK(canvas.PreviewWireCount() == 0);
    CHECK(!canvas.IsPinDimmed(flowIn));
    REQUIRE(connect.Up(to));
    CHECK(connect.EdgeCount() == edges);
    CHECK(!connect.bench.app.HasPointerCapture(ui::PointerSource::Mouse, 0, 0));

    // capture 상실도 버린다.
    REQUIRE(connect.Down(from));
    REQUIRE(connect.Move(to));
    connect.bench.app.CancelAllPointers();
    REQUIRE(connect.bench.Paint());
    CHECK(!canvas.ConnectDragOpen());
    CHECK(canvas.PreviewWireCount() == 0);
    CHECK(connect.EdgeCount() == edges);
    CHECK(!connect.bench.model->CanUndo());

    // 끄는 동안 시작 노드가 밖에서 지워지면 몸짓이 끝난다(놓아도 잇지 않는다).
    REQUIRE(connect.Down(from));
    REQUIRE(connect.Move(to));
    GraphCommandList remove(connect.bench.env.allocator);
    const Guid doomed[] = {SampleParamB};
    REQUIRE(remove.RemoveNodes(SampleMain, doomed));
    REQUIRE(connect.bench.model->Execute(remove, Text::FromValue("Remove")).IsSuccess());
    REQUIRE(connect.bench.Paint());
    CHECK(!canvas.ConnectDragOpen());
    CHECK(canvas.PreviewWireCount() == 0);
    REQUIRE(connect.Up(to));
    CHECK(!connect.HasNode(SampleParamB));
    CHECK(!connect.HasEdge(SampleParamB, env.pinValue, SampleDefaults, env.pinA));
    CHECK(!connect.bench.app.HasPointerCapture(ui::PointerSource::Mouse, 0, 0));
}

// 끄는 동안 모델이 바뀌거나(다시 판정·흐림 유지) 캔버스 모델이 바뀌거나 닫히면(버림) 어떻게
// 되는지다.
TEST(GraphView_CanvasConnectModelChanges) {
    ConnectBench connect;
    REQUIRE(connect.ok);
    GraphCanvas& canvas = connect.Canvas();
    const TestEnv& env = connect.bench.env;
    const Vec2 from = connect.Pin(SampleParamB, PinDirection::Output, env.pinValue);
    const Vec2 to = connect.Pin(SampleDefaults, PinDirection::Input, env.pinA);
    const GraphPinRef flowIn{SampleStepA, env.pinIn, PinDirection::Input};

    // 밖에서 대상 입력 핀을 채우면 피드백이 바꾸기로 바뀌고 흐림은 그대로다. 놓으면 바꾼다.
    REQUIRE(connect.Down(from));
    REQUIRE(connect.Move(to));
    CHECK(connect.FeedbackSays("Connect"));
    GraphCommandList fill(connect.bench.env.allocator);
    REQUIRE(
        fill.Connect(SampleMain, MakeEdge(SampleParamA, env.pinValue, SampleDefaults, env.pinA)));
    REQUIRE(connect.bench.model->Execute(fill, Text::FromValue("Fill")).IsSuccess());
    REQUIRE(connect.bench.Paint());
    CHECK(canvas.ConnectDragOpen());
    CHECK(connect.FeedbackSays("Replace existing input connections"));
    CHECK(canvas.IsPinDimmed(flowIn));
    REQUIRE(connect.Up(to));
    CHECK(connect.HasEdge(SampleParamB, env.pinValue, SampleDefaults, env.pinA));
    CHECK(!connect.HasEdge(SampleParamA, env.pinValue, SampleDefaults, env.pinA));
    const usize edges = connect.EdgeCount();

    // 같은 노드의 출력 → 입력은 Deny 문구이고 놓아도 문서 불변이다.
    const Vec2 addResult = connect.Pin(SampleAdd, PinDirection::Output, env.pinResult);
    const Vec2 addB = connect.Pin(SampleAdd, PinDirection::Input, env.pinB);
    REQUIRE(connect.Down(addResult));
    REQUIRE(connect.Move(addB));
    CHECK(connect.FeedbackSays("Both pins are on the same node"));
    REQUIRE(connect.Up(addB));
    CHECK(connect.EdgeCount() == edges);

    // 끄는 동안 같은 모델을 다시 달면 drag를 버린다(놓아도 잇지 않고 capture는 뗄 때 놓는다).
    REQUIRE(connect.Down(from));
    REQUIRE(connect.Move(to));
    REQUIRE(canvas.SetModel(connect.bench.model));
    REQUIRE(connect.bench.Paint());
    CHECK(!canvas.ConnectDragOpen());
    CHECK(canvas.PreviewWireCount() == 0);
    REQUIRE(connect.Up(to));
    CHECK(connect.EdgeCount() == edges);
    CHECK(!connect.bench.app.HasPointerCapture(ui::PointerSource::Mouse, 0, 0));

    // 모델이 닫히면 drag를 버린다(감싼 모델의 닫힘 통지 — 세션 패키지 닫기 대역).
    auto closing = SharedPtr<editor::test::GraphForwardingModel>::TryMake(
        connect.bench.env.allocator, connect.bench.env.allocator, connect.bench.model);
    REQUIRE(closing);
    REQUIRE(closing.Value()->Listen());
    REQUIRE(canvas.SetModel(SharedPtr<editor::GraphViewModel>(closing.Value())));
    canvas.SetView(GraphViewTransform{});
    REQUIRE(connect.bench.Paint());
    REQUIRE(connect.Down(connect.Pin(SampleParamB, PinDirection::Output, env.pinValue)));
    REQUIRE(canvas.ConnectDragOpen());
    closing.Value()->Close();
    CHECK(!canvas.ConnectDragOpen());
    CHECK(canvas.PreviewWireCount() == 0);
    CHECK(canvas.ConnectFeedbackCount() == 0);
    REQUIRE(connect.Up(EmptyPoint));
    CHECK(connect.EdgeCount() == edges);
    CHECK(!connect.bench.app.HasPointerCapture(ui::PointerSource::Mouse, 0, 0));
}

// Alt 핀 누름은 그 핀의 간선을 모두 끊는다(Execute 하나 — undo하면 돌아온다, drag 없음). 간선
// 없는 핀은 불변이다. 움직이지 않은 Alt 연결선 클릭은 그 간선 하나만 끊는다(NG5d2 GD-V38,
// 11.4.15절 GD-V128 — 놓을 때다).
TEST(GraphView_CanvasConnectBreak) {
    ConnectBench connect;
    REQUIRE(connect.ok);
    GraphCanvas& canvas = connect.Canvas();
    const TestEnv& env = connect.bench.env;
    const usize edges = connect.EdgeCount();
    REQUIRE(connect.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));
    REQUIRE(connect.HasEdge(SampleParamA, env.pinValue, SampleDynamic, env.pinItem1));

    // 간선 없는 핀(Defaults.A)은 아무것도 하지 않는다.
    REQUIRE(connect.Key(input::Key::LeftAlt, true));
    const Vec2 free = connect.Pin(SampleDefaults, PinDirection::Input, env.pinA);
    REQUIRE(connect.Down(free));
    CHECK(!canvas.ConnectDragOpen());
    REQUIRE(connect.Up(free));
    CHECK(connect.EdgeCount() == edges);
    CHECK(!connect.bench.model->CanUndo());

    // ParamA.Value의 간선 둘이 함께 끊긴다.
    const Vec2 from = connect.Pin(SampleParamA, PinDirection::Output, env.pinValue);
    REQUIRE(connect.Down(from));
    CHECK(!canvas.ConnectDragOpen());
    CHECK(!connect.bench.app.HasPointerCapture(ui::PointerSource::Mouse, 0, 0));
    REQUIRE(connect.Up(from));
    CHECK(connect.EdgeCount() == edges - 2);
    CHECK(!connect.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));
    CHECK(!connect.HasEdge(SampleParamA, env.pinValue, SampleDynamic, env.pinItem1));
    REQUIRE(connect.bench.model->Undo().IsSuccess());
    REQUIRE(connect.bench.Paint());
    CHECK(connect.EdgeCount() == edges);
    CHECK(!connect.bench.model->CanUndo());

    // Alt 연결선 클릭은 그 간선만 끊는다(같은 출력 핀의 다른 간선은 남는다).
    const Vec2 wire = connect.WirePoint(SampleParamA, env.pinValue, SampleAdd, env.pinA, 0.5f);
    REQUIRE(canvas.HitTestGraph(wire).kind == editor::GraphHitKind::Wire);
    REQUIRE(connect.Down(wire));
    CHECK(!canvas.ConnectDragOpen());
    CHECK(connect.EdgeCount() == edges);
    REQUIRE(connect.Up(wire));
    REQUIRE(connect.Key(input::Key::LeftAlt, false));
    CHECK(connect.EdgeCount() == edges - 1);
    CHECK(!connect.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));
    CHECK(connect.HasEdge(SampleParamA, env.pinValue, SampleDynamic, env.pinItem1));
    REQUIRE(connect.bench.model->Undo().IsSuccess());
    CHECK(!connect.bench.model->CanUndo());
}

// 읽기 전용 모델은 수식키 누름도 아무것도 하지 않는다(Alt 끊기·Ctrl 옮기기 없음).
TEST(GraphView_CanvasConnectModifierReadOnly) {
    ConnectBench connect(true);
    REQUIRE(connect.ok);
    REQUIRE(connect.MakeReadOnly());
    const TestEnv& env = connect.bench.env;
    const usize edges = connect.EdgeCount();
    const Vec2 from = connect.Pin(SampleParamA, PinDirection::Output, env.pinValue);
    const input::Key keys[] = {input::Key::LeftAlt, input::Key::LeftControl, input::Key::LeftShift};
    const Vec2 wire = connect.WirePoint(SampleParamA, env.pinValue, SampleAdd, env.pinA, 0.5f);
    for (const input::Key key : keys) {
        REQUIRE(connect.Key(key, true));
        REQUIRE(connect.Down(from));
        CHECK(!connect.Canvas().ConnectDragOpen());
        REQUIRE(connect.Up(from));
        // 연결선 누름은 marquee다(끊기·옮기기 없음 — GD-V39).
        REQUIRE(connect.Down(wire));
        CHECK(!connect.Canvas().ConnectDragOpen());
        REQUIRE(connect.Up(wire));
        REQUIRE(connect.Key(key, false));
    }

    CHECK(connect.EdgeCount() == edges);
}

// Ctrl 핀 누름은 옮기기다: 누르면 bracket 안에서 간선이 빠지고 건너편 핀에서 끈다. 놓으면 undo
// 하나에 끊기·잇기, Esc·capture 상실·밖에서 bracket 취소·SetModel은 원래대로다(GD-V41·GD-V42).
TEST(GraphView_CanvasConnectMove) {
    ConnectBench connect;
    REQUIRE(connect.ok);
    connect.BindDrop();
    GraphCanvas& canvas = connect.Canvas();
    const TestEnv& env = connect.bench.env;
    const usize edges = connect.EdgeCount();
    const GraphPinRef paramA{SampleParamA, env.pinValue, PinDirection::Output};
    const Vec2 addA = connect.Pin(SampleAdd, PinDirection::Input, env.pinA);
    const Vec2 defaultsA = connect.Pin(SampleDefaults, PinDirection::Input, env.pinA);
    REQUIRE(connect.Key(input::Key::LeftControl, true));

    // 누르면 끊고 건너편 핀(ParamA.Value)에서 끈다.
    REQUIRE(connect.Down(addA));
    CHECK(canvas.ConnectDragOpen());
    CHECK(canvas.ConnectMoveOpen());
    REQUIRE(canvas.ConnectStartPins().Size() == 1);
    CHECK(canvas.ConnectStartPins()[0] == paramA);
    CHECK(canvas.PreviewWireCount() == 1);
    CHECK(!connect.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));

    // 같은 타입 다른 입력 핀에 놓으면 옮겨지고 undo 하나다.
    REQUIRE(connect.Move(defaultsA));
    REQUIRE(connect.Up(defaultsA));
    CHECK(!canvas.ConnectDragOpen());
    CHECK(connect.EdgeCount() == edges);
    CHECK(connect.HasEdge(SampleParamA, env.pinValue, SampleDefaults, env.pinA));
    CHECK(!connect.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));
    REQUIRE(connect.bench.model->Undo().IsSuccess());
    REQUIRE(connect.bench.Paint());
    CHECK(!connect.bench.model->CanUndo());
    CHECK(connect.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));
    CHECK(!connect.HasEdge(SampleParamA, env.pinValue, SampleDefaults, env.pinA));

    // Esc(Ctrl을 쥔 채)는 원래대로다(undo 없음).
    REQUIRE(connect.Down(addA));
    REQUIRE(connect.Move(defaultsA));
    CHECK(connect.Escape(true));
    CHECK(!canvas.ConnectDragOpen());
    REQUIRE(connect.Up(defaultsA));
    CHECK(connect.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));
    CHECK(connect.bench.model->InteractionOwner() == nullptr);
    CHECK(!connect.bench.model->CanUndo());

    // capture 상실도 원래대로다.
    REQUIRE(connect.Down(addA));
    REQUIRE(connect.Move(defaultsA));
    connect.bench.app.CancelAllPointers();
    REQUIRE(connect.bench.Paint());
    CHECK(!canvas.ConnectDragOpen());
    CHECK(connect.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));
    CHECK(!connect.bench.model->CanUndo());

    // 밖에서 bracket이 취소되면 다음 이동에서 끝나고 놓아도 불변이다.
    REQUIRE(connect.Down(addA));
    REQUIRE(connect.bench.model->CancelInteraction(connect.bench.canvas.Get()).IsSuccess());
    REQUIRE(connect.Move(defaultsA));
    CHECK(!canvas.ConnectDragOpen());
    REQUIRE(connect.Up(defaultsA));
    CHECK(connect.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));
    CHECK(!connect.HasEdge(SampleParamA, env.pinValue, SampleDefaults, env.pinA));
    CHECK(!connect.bench.model->CanUndo());

    // 이을 수 없는 핀(같은 방향 출력)에 놓으면 끊기만 남는다(UE).
    const Vec2 paramB = connect.Pin(SampleParamB, PinDirection::Output, env.pinValue);
    REQUIRE(connect.Down(addA));
    REQUIRE(connect.Move(paramB));
    REQUIRE(connect.Up(paramB));
    CHECK(connect.EdgeCount() == edges - 1);
    CHECK(!connect.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));
    REQUIRE(connect.bench.model->Undo().IsSuccess());
    REQUIRE(connect.bench.Paint());
    CHECK(!connect.bench.model->CanUndo());

    // 빈 곳에 놓으면 끊기를 commit하고 처리기가 건너편 핀으로 불린다.
    REQUIRE(connect.Down(addA));
    REQUIRE(connect.Move(EmptyPoint));
    REQUIRE(connect.Up(EmptyPoint));
    CHECK(connect.drops == 1);
    REQUIRE(connect.dropPins.Size() == 1);
    CHECK(connect.dropPins[0] == paramA);
    CHECK(!connect.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));
    CHECK(connect.bench.model->CanUndo());
    REQUIRE(connect.bench.model->Undo().IsSuccess());
    REQUIRE(connect.bench.Paint());

    // 움직이지 않고 누른 핀에 그대로 놓으면 바뀐 것이 없다(undo 없음).
    REQUIRE(connect.Down(addA));
    REQUIRE(connect.Up(addA));
    CHECK(connect.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));
    CHECK(connect.bench.model->InteractionOwner() == nullptr);
    CHECK(!connect.bench.model->CanUndo());

    // 간선 둘인 출력 핀(ParamA.Value)은 건너편 핀 둘에서 끈다(미리보기 선 둘).
    const Vec2 paramAValue = connect.Pin(SampleParamA, PinDirection::Output, env.pinValue);
    REQUIRE(connect.Down(paramAValue));
    REQUIRE(canvas.ConnectMoveOpen());
    CHECK(canvas.ConnectStartPins().Size() == 2);
    CHECK(canvas.PreviewWireCount() == 2);
    CHECK(connect.EdgeCount() == edges - 2);
    CHECK(connect.Escape(true));
    REQUIRE(connect.Up(paramAValue));
    CHECK(connect.EdgeCount() == edges);
    CHECK(!connect.bench.model->CanUndo());

    // 다른 bracket이 열려 있으면 옮기기를 시작하지 않는다(GD-V43 — 간선 그대로).
    const int otherOwner = 0;
    REQUIRE(
        connect.bench.model->BeginInteraction(Text::FromValue("Other"), &otherOwner).IsSuccess());
    REQUIRE(connect.Down(addA));
    CHECK(!canvas.ConnectDragOpen());
    REQUIRE(connect.Up(addA));
    REQUIRE(connect.bench.model->CancelInteraction(&otherOwner).IsSuccess());
    CHECK(connect.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));
    CHECK(!connect.bench.model->CanUndo());

    // 간선 없는 Ctrl 핀은 보통 연결 drag다.
    const GraphPinRef freePin{SampleDefaults, env.pinA, PinDirection::Input};
    REQUIRE(connect.Down(defaultsA));
    CHECK(canvas.ConnectDragOpen());
    CHECK(!canvas.ConnectMoveOpen());
    REQUIRE(canvas.ConnectStartPins().Size() == 1);
    CHECK(canvas.ConnectStartPins()[0] == freePin);
    REQUIRE(connect.Up(defaultsA));
    CHECK(connect.EdgeCount() == edges);
    CHECK(!connect.bench.model->CanUndo());

    // 끄는 동안 SetModel은 되돌린다(SetModel이 보기를 다시 맞추므로 마지막에 본다).
    REQUIRE(connect.Down(addA));
    REQUIRE(canvas.ConnectMoveOpen());
    REQUIRE(canvas.SetModel(connect.bench.model));
    CHECK(!canvas.ConnectDragOpen());
    CHECK(connect.bench.model->InteractionOwner() == nullptr);
    REQUIRE(connect.bench.Paint());
    REQUIRE(connect.Up(EmptyPoint));
    REQUIRE(connect.Key(input::Key::LeftControl, false));
    CHECK(connect.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));
    CHECK(connect.EdgeCount() == edges);
    CHECK(!connect.bench.model->CanUndo());
}

// 양 끝이 있어야 하는 노드(상태 기계의 전이)의 간선: 옮기기가 끝을 채우지 못하면 되돌리고, 채우면
// 남는다. 끊기는 그 노드까지 한 편집으로 지운다(NodeGraph 10.2절).
TEST(GraphView_CanvasConnectBothEnds) {
    ConnectBench connect(false, OrphanLink::None, true);
    REQUIRE(connect.ok);
    connect.BindDrop();
    GraphCanvas& canvas = connect.Canvas();
    const TestEnv& env = connect.bench.env;
    const usize edges = connect.EdgeCount();
    const Vec2 addA = connect.Pin(SampleAdd, PinDirection::Input, env.pinA);
    const Vec2 defaultsA = connect.Pin(SampleDefaults, PinDirection::Input, env.pinA);
    const Vec2 paramB = connect.Pin(SampleParamB, PinDirection::Output, env.pinValue);
    const auto unchanged = [&]() noexcept {
        return connect.EdgeCount() == edges && connect.HasNode(SampleAdd) &&
               connect.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA) &&
               connect.bench.model->InteractionOwner() == nullptr &&
               !connect.bench.model->CanUndo();
    };

    // 빈 곳, 이을 수 없는 핀, 다른 노드의 핀에 놓으면 끝이 비므로 되돌린다.
    REQUIRE(connect.Key(input::Key::LeftControl, true));
    for (const Vec2 target : {EmptyPoint, paramB, defaultsA}) {
        REQUIRE(connect.Down(addA));
        CHECK(canvas.ConnectMoveOpen());
        REQUIRE(connect.Move(target));
        REQUIRE(connect.Up(target));
        CHECK(!canvas.ConnectDragOpen());
        CHECK(unchanged());
    }

    CHECK(connect.drops == 0);

    // 반대쪽 끝을 옮기면 노드의 끝이 다시 찬다. 편집 하나다.
    const Vec2 nearOutput =
        connect.WirePoint(SampleParamA, env.pinValue, SampleAdd, env.pinA, 0.2f);
    REQUIRE(connect.Down(nearOutput));
    REQUIRE(connect.Move(paramB));
    REQUIRE(connect.Up(paramB));
    REQUIRE(connect.Key(input::Key::LeftControl, false));
    CHECK(connect.HasEdge(SampleParamB, env.pinValue, SampleAdd, env.pinA));
    CHECK(!connect.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));
    REQUIRE(connect.bench.model->Undo().IsSuccess());
    REQUIRE(connect.bench.Paint());
    CHECK(unchanged());

    // Alt 끊기와 메뉴의 끊기 셋은 노드도 지우고 되돌리기 한 번이다.
    const GraphPinRef pin{SampleAdd, env.pinA, PinDirection::Input};
    const GraphEdge edge = MakeEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA);
    const Guid source = SampleParamA;
    for (uint32 way = 0; way < 4; ++way) {
        if (way == 0) {
            REQUIRE(connect.Key(input::Key::LeftAlt, true));
            REQUIRE(connect.Down(addA));
            REQUIRE(connect.Up(addA));
            REQUIRE(connect.Key(input::Key::LeftAlt, false));
        } else if (way == 1) {
            CHECK(canvas.BreakPinLinks(pin));
        } else if (way == 2) {
            CHECK(canvas.BreakPinLink(pin, edge));
        } else {
            CHECK(canvas.BreakNodeLinks(Span<const Guid>(&source, 1)));
        }

        CHECK(!connect.HasNode(SampleAdd));
        REQUIRE(connect.bench.model->Undo().IsSuccess());
        REQUIRE(connect.bench.Paint());
        CHECK(unchanged());
    }
}

// Ctrl 연결선 누름은 커서에 가까운 끝을 떼고 다른 끝 핀에서 끈다(GD-V39·GD-V40).
TEST(GraphView_CanvasConnectMoveWire) {
    ConnectBench connect;
    REQUIRE(connect.ok);
    GraphCanvas& canvas = connect.Canvas();
    const TestEnv& env = connect.bench.env;
    const GraphPinRef paramA{SampleParamA, env.pinValue, PinDirection::Output};
    const GraphPinRef addA{SampleAdd, env.pinA, PinDirection::Input};
    const Vec2 nearInput = connect.WirePoint(SampleParamA, env.pinValue, SampleAdd, env.pinA, 0.8f);
    const Vec2 nearOutput =
        connect.WirePoint(SampleParamA, env.pinValue, SampleAdd, env.pinA, 0.2f);
    const editor::GraphHit inputHit = canvas.HitTestGraph(nearInput);
    const editor::GraphHit outputHit = canvas.HitTestGraph(nearOutput);
    REQUIRE(inputHit.kind == editor::GraphHitKind::Wire);
    REQUIRE(outputHit.kind == editor::GraphHitKind::Wire);
    CHECK(inputHit.direction == PinDirection::Input);
    CHECK(outputHit.direction == PinDirection::Output);
    REQUIRE(connect.Key(input::Key::LeftControl, true));

    // 입력 끝 가까이: 출력 핀(ParamA.Value)에서 끈다. Esc는 원래대로다.
    REQUIRE(connect.Down(nearInput));
    CHECK(canvas.ConnectMoveOpen());
    REQUIRE(canvas.ConnectStartPins().Size() == 1);
    CHECK(canvas.ConnectStartPins()[0] == paramA);
    CHECK(!connect.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));
    CHECK(connect.Escape());
    REQUIRE(connect.Up(nearInput));
    CHECK(connect.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));
    CHECK(!connect.bench.model->CanUndo());

    // 출력 끝 가까이: 입력 핀(Add.A)에서 끌어 ParamB.Value에 놓으면 출력 끝이 옮겨진다.
    const Vec2 paramB = connect.Pin(SampleParamB, PinDirection::Output, env.pinValue);
    REQUIRE(connect.Down(nearOutput));
    CHECK(canvas.ConnectMoveOpen());
    REQUIRE(canvas.ConnectStartPins().Size() == 1);
    CHECK(canvas.ConnectStartPins()[0] == addA);
    REQUIRE(connect.Move(paramB));
    REQUIRE(connect.Up(paramB));
    REQUIRE(connect.Key(input::Key::LeftControl, false));
    CHECK(connect.HasEdge(SampleParamB, env.pinValue, SampleAdd, env.pinA));
    CHECK(!connect.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));
    REQUIRE(connect.bench.model->Undo().IsSuccess());
    CHECK(!connect.bench.model->CanUndo());
    CHECK(connect.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));
}

// Shift 핀 끌기는 복사다(문턱을 넘으면 문서 불변으로 건너편 핀에서 끌고, 놓으면 새 간선만
// 더한다). 간선 없는 Shift 핀과 Shift 연결선 끌기는 연결 drag가 아니다. 움직이지 않은 Shift 클릭은
// 핀 표시다(GraphCanvasPinMarkTests).
TEST(GraphView_CanvasConnectCopy) {
    ConnectBench connect;
    REQUIRE(connect.ok);
    GraphCanvas& canvas = connect.Canvas();
    const TestEnv& env = connect.bench.env;
    const usize edges = connect.EdgeCount();
    const GraphPinRef paramA{SampleParamA, env.pinValue, PinDirection::Output};
    const Vec2 addA = connect.Pin(SampleAdd, PinDirection::Input, env.pinA);
    const Vec2 defaultsA = connect.Pin(SampleDefaults, PinDirection::Input, env.pinA);
    REQUIRE(connect.Key(input::Key::LeftShift, true));

    REQUIRE(connect.Down(addA));
    CHECK(!canvas.ConnectDragOpen());
    REQUIRE(connect.Move(defaultsA));
    CHECK(canvas.ConnectDragOpen());
    CHECK(!canvas.ConnectMoveOpen());
    REQUIRE(canvas.ConnectStartPins().Size() == 1);
    CHECK(canvas.ConnectStartPins()[0] == paramA);
    CHECK(connect.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));
    REQUIRE(connect.Up(defaultsA));
    CHECK(connect.EdgeCount() == edges + 1);
    CHECK(connect.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));
    CHECK(connect.HasEdge(SampleParamA, env.pinValue, SampleDefaults, env.pinA));
    REQUIRE(connect.bench.model->Undo().IsSuccess());
    REQUIRE(connect.bench.Paint());
    CHECK(!connect.bench.model->CanUndo());

    // Shift를 쥔 채 Esc는 복사 drag를 버린다. 간선 둘인 핀은 건너편 핀 둘에서 끈다.
    const Vec2 paramAValue = connect.Pin(SampleParamA, PinDirection::Output, env.pinValue);
    REQUIRE(connect.Down(paramAValue));
    REQUIRE(connect.Move(EmptyPoint));
    CHECK(canvas.ConnectStartPins().Size() == 2);
    CHECK(canvas.PreviewWireCount() == 2);
    CHECK(connect.Escape(false, true));
    CHECK(!canvas.ConnectDragOpen());
    REQUIRE(connect.Up(EmptyPoint));
    CHECK(connect.EdgeCount() == edges);

    // 간선 없는 Shift 핀은 끌어도 연결 drag가 아니고, 표시하지도 않는다(UE MarkedPin은 클릭이다).
    REQUIRE(connect.Down(defaultsA));
    REQUIRE(connect.Move(EmptyPoint));
    CHECK(!canvas.ConnectDragOpen());
    REQUIRE(connect.Up(EmptyPoint));
    CHECK(!canvas.MarkedPin());

    // Shift 연결선 끌기는 marquee다(연결 drag·끊기 없음).
    const Vec2 wire = connect.WirePoint(SampleParamA, env.pinValue, SampleAdd, env.pinA, 0.5f);
    REQUIRE(connect.Down(wire));
    CHECK(!canvas.ConnectDragOpen());
    REQUIRE(connect.Move(EmptyPoint));
    CHECK(canvas.MarqueeBox());
    REQUIRE(connect.Up(EmptyPoint));
    CHECK(!canvas.MarkedPin());
    REQUIRE(connect.Key(input::Key::LeftShift, false));
    CHECK(connect.EdgeCount() == edges);
    CHECK(!connect.bench.model->CanUndo());
}

// 옮기기 중 SetGraph·모델 닫힘은 끊은 것을 되돌린다(GD-V42).
TEST(GraphView_CanvasConnectMoveEnds) {
    ConnectBench connect;
    REQUIRE(connect.ok);
    GraphCanvas& canvas = connect.Canvas();
    const TestEnv& env = connect.bench.env;
    REQUIRE(connect.Key(input::Key::LeftControl, true));

    // 모델이 닫히면(감싼 모델 — 아래 모델의 bracket은 열린 채) 되돌린다.
    auto closing = SharedPtr<editor::test::GraphForwardingModel>::TryMake(
        connect.bench.env.allocator, connect.bench.env.allocator, connect.bench.model);
    REQUIRE(closing);
    REQUIRE(closing.Value()->Listen());
    REQUIRE(canvas.SetModel(SharedPtr<editor::GraphViewModel>(closing.Value())));
    canvas.SetView(GraphViewTransform{});
    REQUIRE(connect.bench.Paint());
    const Vec2 addA = connect.Pin(SampleAdd, PinDirection::Input, env.pinA);
    REQUIRE(connect.Down(addA));
    REQUIRE(canvas.ConnectMoveOpen());
    CHECK(!connect.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));
    closing.Value()->Close();
    CHECK(!canvas.ConnectDragOpen());
    CHECK(connect.bench.model->InteractionOwner() == nullptr);
    CHECK(connect.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));
    REQUIRE(connect.Up(EmptyPoint));
    CHECK(!connect.bench.model->CanUndo());

    // SetGraph는 되돌린다.
    REQUIRE(canvas.SetModel(connect.bench.model));
    canvas.SetView(GraphViewTransform{});
    REQUIRE(connect.bench.Paint());
    REQUIRE(connect.Down(connect.Pin(SampleAdd, PinDirection::Input, env.pinA)));
    REQUIRE(canvas.ConnectMoveOpen());
    REQUIRE(canvas.SetGraph(SampleCollapsed));
    CHECK(!canvas.ConnectDragOpen());
    CHECK(connect.bench.model->InteractionOwner() == nullptr);
    CHECK(connect.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));
    REQUIRE(connect.Up(EmptyPoint));
    REQUIRE(connect.Key(input::Key::LeftControl, false));
    CHECK(!connect.bench.model->CanUndo());
}

// 끊기로 고아 핀이 사라지면 그 시작 핀을 뺀다. 시작 핀을 모두 잃으면 옮기기를 되돌리고 되돌린
// 간선·핀을 같은 배치에서 다시 그린다(GD-V42).
TEST(GraphView_CanvasConnectMoveLosesPins) {
    {
        ConnectBench connect(false, OrphanLink::Added);
        REQUIRE(connect.ok);
        GraphCanvas& canvas = connect.Canvas();
        const TestEnv& env = connect.bench.env;
        const GraphPinRef rerouteIn{SampleReroute, env.pinIn, PinDirection::Input};
        REQUIRE(connect.HasEdge(SampleParamB, env.pinValue, SampleAdd, env.pinGone));
        REQUIRE(connect.Key(input::Key::LeftControl, true));
        const Vec2 from = connect.Pin(SampleParamB, PinDirection::Output, env.pinValue);
        REQUIRE(connect.Down(from));
        REQUIRE(canvas.ConnectMoveOpen());
        REQUIRE(canvas.ConnectStartPins().Size() == 1);
        CHECK(canvas.ConnectStartPins()[0] == rerouteIn);
        CHECK(connect.Escape(true));
        REQUIRE(connect.Up(from));
        REQUIRE(connect.Key(input::Key::LeftControl, false));
        CHECK(connect.HasEdge(SampleParamB, env.pinValue, SampleAdd, env.pinGone));
        CHECK(!connect.bench.model->CanUndo());
    }

    ConnectBench connect(false, OrphanLink::Only);
    REQUIRE(connect.ok);
    GraphCanvas& canvas = connect.Canvas();
    const TestEnv& env = connect.bench.env;
    const usize edges = connect.EdgeCount();
    REQUIRE(connect.Key(input::Key::LeftControl, true));
    const Vec2 from = connect.Pin(SampleParamB, PinDirection::Output, env.pinValue);
    REQUIRE(connect.Down(from));
    CHECK(!canvas.ConnectDragOpen());
    CHECK(connect.bench.model->InteractionOwner() == nullptr);
    CHECK(connect.EdgeCount() == edges);
    CHECK(connect.HasEdge(SampleParamB, env.pinValue, SampleAdd, env.pinGone));
    // 되돌린 고아 핀 줄이 같은 배치에서 돌아온다.
    const GraphNodeElement* add = canvas.FindNodeElement(SampleAdd);
    REQUIRE(add != nullptr);
    bool gone = false;
    for (const GraphNodePinContent& pin : add->Content().inputs) {
        gone = gone || pin.key == env.pinGone;
    }

    CHECK(gone);
    REQUIRE(connect.Up(from));
    REQUIRE(connect.Key(input::Key::LeftControl, false));
    CHECK(!connect.bench.model->CanUndo());
}

TEST(GraphView_CanvasConnectReadOnlyAndPan) {
    {
        ConnectBench connect(true);
        REQUIRE(connect.ok);
        REQUIRE(connect.MakeReadOnly());
        const TestEnv& env = connect.bench.env;

        // 읽기 전용은 연결 drag가 없다.
        REQUIRE(connect.Down(connect.Pin(SampleParamB, PinDirection::Output, env.pinValue)));
        CHECK(!connect.Canvas().ConnectDragOpen());
        CHECK(connect.Canvas().PreviewWireCount() == 0);
        REQUIRE(connect.Up(EmptyPoint));
    }

    ConnectBench connect;
    REQUIRE(connect.ok);
    GraphCanvas& canvas = connect.Canvas();
    const TestEnv& env = connect.bench.env;

    // 끄는 동안 가장자리에서 보기가 따라가고 미리보기 선 시작은 핀을 따라간다.
    const Vec2 from = connect.Pin(SampleParamB, PinDirection::Output, env.pinValue);
    const Vec2 edge{CanvasViewport.x - 2, from.y};
    REQUIRE(connect.Down(from));
    const GraphViewTransform before = canvas.View();
    REQUIRE(connect.Move(edge));
    CHECK(!(canvas.View().GraphToPanel({}) == before.GraphToPanel({})));
    const Optional<GraphPreviewWire> preview = canvas.PreviewWireAt(0);
    const Optional<Vec2> endpoint =
        canvas.PinEndpoint(GraphPinRef{SampleParamB, env.pinValue, PinDirection::Output});
    REQUIRE(preview);
    REQUIRE(endpoint);
    CHECK(Near(preview->start, *endpoint));
    CHECK(Near(preview->end, edge));
    REQUIRE(connect.Up(edge));
}

} // namespace graph_canvas_connect_tests_file
