#pragma once

#include "GraphCanvasTestBench.h"
#include "GraphForwardingModel.h"

#include <Base/InitializerList.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphWireCurve.h>
#include <NodeGraph/GraphValidation.h>

// 연결선 편집 시험의 대역이다(Docs/Design/NodeGraph 11.4.15절 NG6c2). 1:1 보기에 여섯 노드를 놓고
// 간선을 넷만 둔다:
//   ParamA.Value → Add.A, ParamB.Value → Add.B, ParamB.Value → Defaults.A, Sequence.Then →
//   StepA.In(Flow)
namespace rocks::editor::test::wire_edit {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;

inline constexpr Vec2 WirePlaceParamA{64, 64};
inline constexpr Vec2 WirePlaceParamB{64, 224};
inline constexpr Vec2 WirePlaceAdd{448, 64};
inline constexpr Vec2 WirePlaceDefaults{448, 256};
inline constexpr Vec2 WirePlaceSequence{64, 416};
inline constexpr Vec2 WirePlaceStepA{448, 416};
// 그 밖의 노드는 화면 밖에 둔다.
inline constexpr Vec2 WireFarOrigin{3200, 3200};
inline constexpr float WireFarSpacing = 400;
// 노드도 연결선도 없는 패널 점이다.
inline constexpr Vec2 WireEmptyPoint{700, 560};
// 노드 제목에서 잡는 자리다.
inline constexpr Vec2 WireGrabInset{12, 6};
// 자르기 선이 시작하는 높이다(모든 연결선 위).
inline constexpr float WireAbove = 24;

struct WireEditBench {
    // comment가 있으면 그 상자를 더한다.
    explicit WireEditBench(Optional<Box2<float>> comment = {}) noexcept {
        ok = Setup(comment);
    }

    static Vec2 PlaceFor(Guid node, usize index) noexcept {
        const struct {
            Guid node;
            Vec2 place;
        } places[] = {{SampleParamA, WirePlaceParamA},     {SampleParamB, WirePlaceParamB},
                      {SampleAdd, WirePlaceAdd},           {SampleDefaults, WirePlaceDefaults},
                      {SampleSequence, WirePlaceSequence}, {SampleStepA, WirePlaceStepA}};
        for (const auto& entry : places) {
            if (entry.node == node) {
                return entry.place;
            }
        }

        return {WireFarOrigin.x + WireFarSpacing * static_cast<float>(index), WireFarOrigin.y};
    }

    bool Setup(Optional<Box2<float>> comment) noexcept {
        TestEnv& env = bench.env;
        Graph& main = bench.sample.Main();
        main.edges.Clear();
        for (const GraphEdge& edge : {AToAdd(), BToAdd(), BToDefaults(), Flow()}) {
            if (!main.edges.TryPushBack(edge)) {
                return false;
            }
        }

        GraphLayout& layout = bench.sample.layout.graphs[0];
        layout.comments.Clear();
        if (comment) {
            CommentBox box(env.allocator);
            box.id = SampleComment;
            box.position = comment->min;
            box.size = comment->Size();
            if (!layout.comments.TryPushBack(Move(box))) {
                return false;
            }
        }

        usize index = 0;
        for (NodeLayout& node : layout.nodes) {
            node.position = PlaceFor(node.node, index++);
        }

        if (!CanonicalizeGraphDocument(bench.sample.document, &bench.sample.layout, env.names,
                                       env.allocator) ||
            !bench.Make()) {
            return false;
        }

        auto wrapped =
            SharedPtr<GraphForwardingModel>::TryMake(env.allocator, env.allocator, bench.model);
        if (!wrapped || !wrapped.Value()->Listen()) {
            return false;
        }

        model = wrapped.Value();
        if (!bench.canvas->SetModel(SharedPtr<GraphViewModel>(model))) {
            return false;
        }

        bench.canvas->SetView(GraphViewTransform{});
        return bench.Paint();
    }

    GraphEdge AToAdd() const noexcept {
        return MakeEdge(SampleParamA, bench.env.pinValue, SampleAdd, bench.env.pinA);
    }

    GraphEdge BToAdd() const noexcept {
        return MakeEdge(SampleParamB, bench.env.pinValue, SampleAdd, bench.env.pinB);
    }

    GraphEdge BToDefaults() const noexcept {
        return MakeEdge(SampleParamB, bench.env.pinValue, SampleDefaults, bench.env.pinA);
    }

    GraphEdge Flow() const noexcept {
        return MakeEdge(SampleSequence, bench.env.pinThen, SampleStepA, bench.env.pinIn);
    }

    GraphCanvas& Canvas() noexcept {
        return *bench.canvas;
    }

    // 핀 위젯 가운데의 패널 점이다(없으면 (-1, -1)).
    Vec2 Pin(const GraphPinRef& pin) noexcept {
        const GraphNodeElement* element = bench.canvas->FindNodeElement(pin.node);
        if (element == nullptr) {
            return {-1, -1};
        }

        const bool input = pin.direction == PinDirection::Input;
        const auto& pins = input ? element->Content().inputs : element->Content().outputs;
        const auto& rows = input ? element->Layout().inputs : element->Layout().outputs;
        for (usize index = 0; index < pins.Size() && index < rows.Size(); ++index) {
            if (pins[index].key == pin.pin) {
                return bench.canvas->View().GraphToPanel(element->GraphPosition() +
                                                         rows[index].widget.Center());
            }
        }

        return {-1, -1};
    }

    // 간선 위 t 자리의 패널 점이다(지금 모양 — 끝점이 없으면 (-1, -1)).
    Vec2 WirePoint(const GraphEdge& edge, float t) noexcept {
        const Optional<Vec2> start = bench.canvas->PinEndpoint(
            GraphPinRef{edge.fromNode, edge.fromPin, PinDirection::Output});
        const Optional<Vec2> end =
            bench.canvas->PinEndpoint(GraphPinRef{edge.toNode, edge.toPin, PinDirection::Input});
        return start && end ? EvaluateWireCurve(ComputeWireCurve(*start, *end), t) : Vec2{-1, -1};
    }

    // 세 Data 연결선이 모두 지나는 x다(왼쪽 노드와 오른쪽 노드 사이).
    float Middle() noexcept {
        return WirePoint(AToAdd(), 0.5f).x;
    }

    // 세 Data 연결선 아래, Flow 연결선 위의 점이다.
    Vec2 BelowData() noexcept {
        return {Middle(), (WirePoint(BToDefaults(), 0.5f).y + WirePoint(Flow(), 0.5f).y) * 0.5f};
    }

    Vec2 AboveData() noexcept {
        return {Middle(), WireAbove};
    }

    Vec2 Grab(Guid node) noexcept {
        const GraphNodeElement* element = bench.canvas->FindNodeElement(node);
        return element != nullptr
                   ? bench.canvas->View().GraphToPanel(element->GraphPosition() + WireGrabInset)
                   : Vec2{-1, -1};
    }

    bool Press(Vec2 at, input::MouseButton button = input::MouseButton::Left,
               uint8 clicks = 1) noexcept {
        ui::PointerEvent event{ui::PointerEventType::Down, at};
        event.button = button;
        event.clickCount = clicks;
        return static_cast<bool>(bench.app.RoutePointer(event)) && bench.Paint();
    }

    bool MoveTo(Vec2 at) noexcept {
        return bench.Pointer(ui::PointerEventType::Move, at, input::MouseButton::Left) &&
               bench.Paint();
    }

    bool Release(Vec2 at, input::MouseButton button = input::MouseButton::Left) noexcept {
        return bench.Pointer(ui::PointerEventType::Up, at, button) && bench.Paint();
    }

    bool Click(Vec2 at) noexcept {
        return Press(at) && Release(at);
    }

    bool DoubleClick(Vec2 at) noexcept {
        return Click(at) && Press(at, input::MouseButton::Left, 2) && Release(at);
    }

    bool Drag(Vec2 from, Vec2 to) noexcept {
        return Press(from) && MoveTo(to) && Release(to);
    }

    // 초점이 있는 곳으로 키를 보낸다(수식키 상태도 여기서 바뀐다).
    bool Key(input::Key key, bool down) noexcept {
        return static_cast<bool>(bench.app.RouteKey(0, down ? input::InputEvent::KeyDown(key)
                                                            : input::InputEvent::KeyUp(key))) &&
               bench.Paint();
    }

    // 캔버스가 Escape를 처리했는지다.
    bool Escape() noexcept {
        ui::KeyChord chord;
        chord.key = input::Key::Escape;
        return bench.canvas->SendKey(0, input::InputEvent::KeyDown(input::Key::Escape), chord)
                   .IsHandled() &&
               bench.Paint();
    }

    bool HasEdge(const GraphEdge& edge) noexcept {
        auto read = model->Read();
        if (!read) {
            return false;
        }

        for (const GraphEdge& found : read.Value().Document().graphs[0].edges) {
            if (SameGraphEdgeEnds(found, edge)) {
                return true;
            }
        }

        return false;
    }

    usize EdgeCount() noexcept {
        auto read = model->Read();
        return read ? read.Value().Document().graphs[0].edges.Size() : 0;
    }

    usize NodeCount() noexcept {
        auto read = model->Read();
        return read ? read.Value().Document().graphs[0].nodes.Size() : 0;
    }

    // 고른 노드 하나의 id다(하나가 아니면 0).
    Guid OnlySelected() noexcept {
        const OrderedSet<Guid>& selected = bench.canvas->Selection();
        for (const Guid& node : selected) {
            return selected.Count() == 1 ? node : Guid{};
        }

        return Guid{};
    }

    // 되돌린 뒤 문서가 처음 상태인지다(편집이 undo 하나였다).
    bool UndoesToStart() noexcept {
        return model->Undo().IsSuccess() && bench.Paint() && !model->CanUndo() &&
               EdgeCount() == 4 && HasEdge(AToAdd()) && HasEdge(BToAdd()) &&
               HasEdge(BToDefaults()) && HasEdge(Flow());
    }

    CanvasBench bench;
    SharedPtr<GraphForwardingModel> model;
    bool ok = false;
};

} // namespace rocks::editor::test::wire_edit
