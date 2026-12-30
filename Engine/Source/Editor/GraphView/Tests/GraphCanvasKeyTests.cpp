#include "GraphCommentTestBench.h"

#include <GraphView/GraphWireCurve.h>
#include <TestSupport/Test.h>

// 키로 노드 만들기 시험이다(Docs/Design/NodeGraph 11.4.13절 GD-V106): 키를 누른 채 클릭하기, 조합
// 키가 다를 때, 키를 떼거나 초점을 잃은 뒤, 끌기 문턱, 읽기 전용, 선을 끌다가 만들기와 재경유에서
// 이어 가기.

using namespace rocks;

namespace graph_canvas_key_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using namespace rocks::editor::test::comment;
using editor::GraphCanvas;
using editor::GraphPinRef;

namespace {

// 노드와 주석이 없는 격자 위 점이다.
constexpr Vec2 KeyEmptyPoint{704, 496};
constexpr Vec2 KeyFocusPoint{720, 32};
// 바깥 주석의 몸통이다(제목·가장자리·안의 것 밖).
constexpr Vec2 KeyCommentBody{368, 304};
// 끌기 문턱을 확실히 넘는 거리다.
constexpr Vec2 KeyLongMove{-80, 40};
constexpr float KeyGridHalf = 8;

// M은 Add, Q는 Sequence(흐름 핀뿐), Shift+R은 재경유를 만든다.
struct KeyBench : CommentBench {
    KeyBench() noexcept {
        ok = ok && Click(KeyFocusPoint);
        bench.canvas->SetNodeKeySource(GraphCanvas::NodeKeySource::CreateLambda(
            [this](const ui::KeyChord& chord) noexcept { return EntryOf(chord); }));
    }

    Optional<GraphActionEntry> EntryOf(const ui::KeyChord& chord) const noexcept {
        GraphActionEntry entry;
        entry.displayName = "Key";
        if (chord == ui::KeyChord{.key = input::Key::M}) {
            entry.nodeType = bench.env.typeAdd;
        } else if (chord == ui::KeyChord{.key = input::Key::Q}) {
            entry.nodeType = bench.env.typeSequence;
        } else if (chord == ui::KeyChord{.key = input::Key::R, .shift = true}) {
            entry.nodeType = bench.env.reroute;
        } else {
            return {};
        }

        return entry;
    }

    bool Hold(input::Key key) noexcept {
        return Modifier(key, true);
    }

    bool Release(input::Key key) noexcept {
        return Modifier(key, false);
    }

    bool Repeat(input::Key key) noexcept {
        return static_cast<bool>(bench.app.RouteKey(0, input::InputEvent::KeyDown(key, true)));
    }

    usize NodeCount() noexcept {
        auto read = model->Read();
        return read ? read.Value().View().FindGraph(SampleMain)->nodes.Size() : usize{0};
    }

    usize EdgeCount() noexcept {
        auto read = model->Read();
        return read ? read.Value().View().FindGraph(SampleMain)->edges.Size() : usize{0};
    }

    bool HasEdge(Guid from, Name fromPin, Guid to, Name toPin) noexcept {
        auto read = model->Read();
        if (!read) {
            return false;
        }

        for (const GraphEdge& edge : read.Value().View().FindGraph(SampleMain)->edges) {
            if (edge.fromNode == from && edge.fromPin == fromPin && edge.toNode == to &&
                edge.toPin == toPin) {
                return true;
            }
        }

        return false;
    }

    // 하나만 고른 노드다(아니면 빈 Guid).
    Guid Chosen() noexcept {
        return bench.canvas->Selection().Count() == 1 ? *bench.canvas->Selection().begin() : Guid{};
    }

    // 고른 노드 하나의 왼쪽 위가 at인지다.
    bool ChosenAt(Vec2 at) noexcept {
        const Optional<Box2<float>> bounds = bench.canvas->NodeBounds(Chosen());
        return bounds && bounds->min == at;
    }

    // 핀 끝이 at에서 격자 반 칸 안인지다.
    bool PinNear(Guid node, Name pin, PinDirection direction, Vec2 at) noexcept {
        const Optional<Vec2> end = bench.canvas->PinEndpoint(GraphPinRef{node, pin, direction});
        return end && math::Abs(end->x - at.x) <= KeyGridHalf &&
               math::Abs(end->y - at.y) <= KeyGridHalf;
    }
};

} // namespace

// 키를 누른 채 빈 곳을 클릭하면 그 자리에 하나 만든다. 한 번 만들면 다시 누르기 전에는 만들지
// 않고, 반복 입력이 오면 이어서 만든다.
TEST(GraphView_KeyClickPlacesNode) {
    KeyBench keys;
    REQUIRE(keys.ok);
    const usize before = keys.NodeCount();
    REQUIRE(keys.Hold(input::Key::M));
    REQUIRE(keys.Click(KeyEmptyPoint));
    CHECK(keys.NodeCount() == before + 1 && keys.ChosenAt(KeyEmptyPoint));
    CHECK(keys.CanvasFocused());

    const Vec2 second = KeyEmptyPoint - Vec2{0, 160};
    REQUIRE(keys.Click(second));
    CHECK(keys.NodeCount() == before + 1 && keys.Canvas().Selection().IsEmpty());
    REQUIRE(keys.Repeat(input::Key::M));
    REQUIRE(keys.Click(second));
    CHECK(keys.NodeCount() == before + 2 && keys.ChosenAt(second));
    REQUIRE(keys.Release(input::Key::M));
    REQUIRE(keys.Undo());
    CHECK(keys.NodeCount() == before + 1);
    REQUIRE(keys.Undo());
    CHECK(keys.NodeCount() == before && !keys.model->CanUndo());
}

// 연결선과 주석 몸통에서도 만든다. 연결선에는 끼우지 않는다.
TEST(GraphView_KeyClickOnWireAndComment) {
    KeyBench keys;
    REQUIRE(keys.ok);
    const TestEnv& env = keys.bench.env;
    const usize before = keys.NodeCount();
    const usize edges = keys.EdgeCount();
    REQUIRE(keys.Hold(input::Key::M));
    REQUIRE(keys.Click(KeyCommentBody));
    CHECK(keys.NodeCount() == before + 1 && keys.ChosenAt(KeyCommentBody));
    REQUIRE(keys.Undo());

    const Optional<Vec2> start =
        keys.Canvas().PinEndpoint(GraphPinRef{SampleParamA, env.pinValue, PinDirection::Output});
    const Optional<Vec2> end =
        keys.Canvas().PinEndpoint(GraphPinRef{SampleAdd, env.pinA, PinDirection::Input});
    REQUIRE(start && end);
    const Vec2 wire = editor::EvaluateWireCurve(editor::ComputeWireCurve(*start, *end), 0.6f);
    REQUIRE(keys.Canvas().HitTestGraph(wire).kind == editor::GraphHitKind::Wire);
    REQUIRE(keys.Repeat(input::Key::M));
    REQUIRE(keys.Click(wire));
    CHECK(keys.NodeCount() == before + 1 && keys.EdgeCount() == edges);
    CHECK(keys.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));
}

// 조합 키가 다르거나, 표에 없는 키이거나, 키를 떼었거나, 초점을 잃었으면 만들지 않는다.
TEST(GraphView_KeyClickNeedsTheHeldChord) {
    KeyBench keys;
    REQUIRE(keys.ok);
    const usize before = keys.NodeCount();
    REQUIRE(keys.Hold(input::Key::LeftShift) && keys.Hold(input::Key::M));
    REQUIRE(keys.Click(KeyEmptyPoint));
    CHECK(keys.NodeCount() == before);
    REQUIRE(keys.Release(input::Key::M) && keys.Release(input::Key::LeftShift));

    REQUIRE(keys.Hold(input::Key::K) && keys.Click(KeyEmptyPoint));
    CHECK(keys.NodeCount() == before);
    REQUIRE(keys.Release(input::Key::K));

    REQUIRE(keys.Hold(input::Key::M) && keys.Release(input::Key::M));
    REQUIRE(keys.Click(KeyEmptyPoint));
    CHECK(keys.NodeCount() == before);

    // 나중에 누른 키가 이기고, 먼저 누른 키를 떼도 남는다.
    REQUIRE(keys.Hold(input::Key::K) && keys.Hold(input::Key::M) && keys.Release(input::Key::K));
    REQUIRE(keys.Click(KeyEmptyPoint));
    CHECK(keys.NodeCount() == before + 1);
    REQUIRE(keys.Undo());

    REQUIRE(keys.Repeat(input::Key::M));
    keys.Canvas().OnFocusLost(0);
    REQUIRE(keys.Click(KeyEmptyPoint));
    CHECK(keys.NodeCount() == before && !keys.model->CanUndo());
}

// 문턱을 넘은 끌기는 marquee이고, 노드 위의 클릭은 고르기다. 읽기 전용이면 만들지 않는다.
TEST(GraphView_KeyClickLeavesOtherGestures) {
    KeyBench keys;
    REQUIRE(keys.ok);
    const usize before = keys.NodeCount();
    REQUIRE(keys.Hold(input::Key::M));
    REQUIRE(keys.Drag(KeyEmptyPoint, KeyEmptyPoint + KeyLongMove));
    CHECK(keys.NodeCount() == before);
    REQUIRE(keys.Click(keys.Grab(SampleAdd)));
    CHECK(keys.NodeCount() == before && keys.SelectionIs({SampleAdd}, {}));

    keys.model->readOnly = true;
    REQUIRE(keys.Repeat(input::Key::M));
    REQUIRE(keys.Click(KeyEmptyPoint));
    CHECK(keys.NodeCount() == before && !keys.model->CanUndo());
}

// 선을 끄는 동안 키를 누르면 만들고 잇는다. 이어진 핀이 커서 아래에 오고, undo는 하나이며,
// 버튼을 떼어도 메뉴가 뜨지 않는다.
TEST(GraphView_KeyOnWirePlacesLinkedNode) {
    KeyBench keys;
    REQUIRE(keys.ok);
    GraphCanvas& canvas = keys.Canvas();
    const TestEnv& env = keys.bench.env;
    const usize nodes = keys.NodeCount();
    const usize edges = keys.EdgeCount();

    REQUIRE(keys.Down(keys.PinPoint(SampleParamB, false)) && keys.MoveTo(KeyEmptyPoint));
    REQUIRE(canvas.ConnectDragOpen());
    // 표에 없는 키와 반복 입력은 끌기를 그대로 둔다.
    REQUIRE(keys.Hold(input::Key::K) && keys.Release(input::Key::K));
    REQUIRE(keys.Repeat(input::Key::M));
    CHECK(canvas.ConnectDragOpen() && keys.NodeCount() == nodes);
    REQUIRE(keys.Release(input::Key::M) && keys.Hold(input::Key::M));
    REQUIRE(keys.bench.Paint());
    CHECK(!canvas.ConnectDragOpen() && keys.NodeCount() == nodes + 1);
    const Guid made = keys.Chosen();
    REQUIRE(made != Guid{});
    CHECK(keys.HasEdge(SampleParamB, env.pinValue, made, env.pinA));
    CHECK(keys.PinNear(made, env.pinA, PinDirection::Input, KeyEmptyPoint));

    REQUIRE(keys.Up(KeyEmptyPoint));
    CHECK(canvas.OpenedActionMenu() == nullptr && keys.NodeCount() == nodes + 1);
    CHECK(!keys.bench.app.HasPointerCapture(ui::PointerSource::Mouse, 0, 0));
    // 누른 키는 썼으므로 이어진 클릭이 또 만들지 않는다.
    REQUIRE(keys.Click(KeyEmptyPoint - Vec2{0, 160}));
    CHECK(keys.NodeCount() == nodes + 1);
    REQUIRE(keys.Undo());
    CHECK(keys.NodeCount() == nodes && keys.EdgeCount() == edges && !keys.model->CanUndo());
}

// 입력 핀에서 끌면 새 노드의 출력과 잇는다. 이을 핀이 없으면 노드만 커서 자리에 만든다.
TEST(GraphView_KeyOnWireFromInputAndUnlinked) {
    KeyBench keys;
    REQUIRE(keys.ok);
    const TestEnv& env = keys.bench.env;
    const Vec2 place{448, 448};
    REQUIRE(keys.Down(keys.PinPoint(SampleAdd, true)) && keys.MoveTo(place));
    REQUIRE(keys.Hold(input::Key::M) && keys.bench.Paint());
    const Guid made = keys.Chosen();
    REQUIRE(made != Guid{});
    CHECK(keys.HasEdge(made, env.pinResult, SampleAdd, env.pinA));
    CHECK(keys.PinNear(made, env.pinResult, PinDirection::Output, place));
    REQUIRE(keys.Up(place) && keys.Release(input::Key::M) && keys.Undo());
    CHECK(keys.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));

    const usize nodes = keys.NodeCount();
    const usize edges = keys.EdgeCount();
    REQUIRE(keys.Down(keys.PinPoint(SampleParamB, false)) && keys.MoveTo(KeyEmptyPoint));
    REQUIRE(keys.Hold(input::Key::Q) && keys.bench.Paint());
    CHECK(keys.NodeCount() == nodes + 1 && keys.EdgeCount() == edges);
    CHECK(keys.ChosenAt(KeyEmptyPoint));
    REQUIRE(keys.Up(KeyEmptyPoint) && keys.Release(input::Key::Q) && keys.Undo());

    // 입력 핀 가까이에서도 왼쪽으로 밀리지 않는다.
    const Vec2 beside{496, 320};
    REQUIRE(keys.Down(keys.PinPoint(SampleAdd, true)) && keys.MoveTo(beside));
    REQUIRE(keys.Hold(input::Key::Q) && keys.bench.Paint());
    CHECK(keys.NodeCount() == nodes + 1 && keys.EdgeCount() == edges && keys.ChosenAt(beside));
    REQUIRE(keys.Up(beside) && keys.Undo());
    CHECK(keys.NodeCount() == nodes && !keys.model->CanUndo());
}

// 연결 옮기기를 확정하는 통지 안에서 모델을 비우면 아무것도 만들지 않는다. 모델이 바뀌면 누르고
// 있던 키도 잊는다.
TEST(GraphView_KeyOnWireModelRemoved) {
    KeyBench keys;
    REQUIRE(keys.ok);
    GraphCanvas& canvas = keys.Canvas();
    const usize nodes = keys.NodeCount();
    REQUIRE(keys.Hold(input::Key::LeftControl));
    REQUIRE(keys.Down(keys.PinPoint(SampleAdd, true)));
    REQUIRE(keys.Release(input::Key::LeftControl) && keys.MoveTo(KeyEmptyPoint));
    keys.model->onCommit =
        Delegate<void()>::CreateLambda([&canvas]() noexcept { CHECK(canvas.SetModel({})); });
    REQUIRE(keys.Hold(input::Key::M));
    keys.model->onCommit = {};
    CHECK(keys.NodeCount() == nodes && keys.model->InteractionOwner() == nullptr);
    REQUIRE(keys.Up(KeyEmptyPoint));

    REQUIRE(keys.Repeat(input::Key::M));
    REQUIRE(canvas.SetModel(SharedPtr<editor::GraphViewModel>(keys.model)));
    canvas.SetView(editor::GraphViewTransform{});
    REQUIRE(keys.bench.Paint() && keys.Repeat(input::Key::M));
    REQUIRE(canvas.SetModel(SharedPtr<editor::GraphViewModel>(keys.model)));
    canvas.SetView(editor::GraphViewTransform{});
    REQUIRE(keys.bench.Paint() && keys.Click(KeyEmptyPoint));
    CHECK(keys.NodeCount() == nodes);
}

// 재경유를 만들면 그 노드에서 끌기를 이어 간다.
TEST(GraphView_KeyOnWireRerouteResumes) {
    KeyBench keys;
    REQUIRE(keys.ok);
    GraphCanvas& canvas = keys.Canvas();
    const TestEnv& env = keys.bench.env;
    const usize nodes = keys.NodeCount();
    const Vec2 place{448, 448};
    REQUIRE(keys.Down(keys.PinPoint(SampleParamB, false)) && keys.MoveTo(place));
    REQUIRE(keys.Hold(input::Key::LeftShift) && keys.Hold(input::Key::R));
    REQUIRE(keys.bench.Paint());
    const Guid made = keys.Chosen();
    REQUIRE(made != Guid{});
    CHECK(keys.HasEdge(SampleParamB, env.pinValue, made, env.pinIn));
    CHECK(canvas.ConnectDragOpen() && canvas.PreviewWireCount() == 1);
    REQUIRE(keys.Release(input::Key::R) && keys.Release(input::Key::LeftShift));

    const Vec2 target = keys.PinPoint(SampleAdd, true);
    REQUIRE(keys.MoveTo(target) && keys.Up(target));
    CHECK(!canvas.ConnectDragOpen());
    CHECK(!keys.bench.app.HasPointerCapture(ui::PointerSource::Mouse, 0, 0));
    CHECK(keys.HasEdge(made, env.pinOut, SampleAdd, env.pinA));
    REQUIRE(keys.Undo() && keys.Undo());
    CHECK(keys.NodeCount() == nodes && !keys.model->CanUndo());
    CHECK(keys.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));
}

// 연결을 옮기는 끌기는 끊기를 확정하고 만든다. 선 여럿을 끄는 중이면 듣지 않는다.
TEST(GraphView_KeyOnWireWhileMoving) {
    KeyBench keys;
    REQUIRE(keys.ok);
    GraphCanvas& canvas = keys.Canvas();
    const TestEnv& env = keys.bench.env;
    const usize nodes = keys.NodeCount();
    REQUIRE(keys.Hold(input::Key::LeftControl));
    REQUIRE(keys.Down(keys.PinPoint(SampleAdd, true)));
    REQUIRE(keys.Release(input::Key::LeftControl));
    REQUIRE(keys.MoveTo(KeyEmptyPoint) && canvas.ConnectDragOpen());
    REQUIRE(keys.Hold(input::Key::M) && keys.bench.Paint());
    const Guid made = keys.Chosen();
    REQUIRE(made != Guid{});
    CHECK(keys.HasEdge(SampleParamA, env.pinValue, made, env.pinA));
    CHECK(!keys.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));
    CHECK(keys.model->InteractionOwner() == nullptr);
    REQUIRE(keys.Up(KeyEmptyPoint) && keys.Release(input::Key::M));
    REQUIRE(keys.Undo() && keys.Undo());
    CHECK(keys.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));
    CHECK(keys.NodeCount() == nodes && !keys.model->CanUndo());

    // ParamA의 출력은 선이 둘이다.
    REQUIRE(keys.Hold(input::Key::LeftControl));
    REQUIRE(keys.Down(keys.PinPoint(SampleParamA, false)));
    REQUIRE(keys.Release(input::Key::LeftControl));
    REQUIRE(keys.MoveTo(KeyEmptyPoint) && canvas.PreviewWireCount() == 2);
    REQUIRE(keys.Hold(input::Key::M));
    CHECK(canvas.ConnectDragOpen() && keys.NodeCount() == nodes);
    CHECK(keys.Key(input::Key::Escape));
    REQUIRE(keys.Up(KeyEmptyPoint));
    CHECK(keys.NodeCount() == nodes && !keys.model->CanUndo());
}

// 모델이 새 노드를 거절하면 그래프는 그대로이고 bracket이 남지 않는다.
TEST(GraphView_KeyOnWireRefused) {
    KeyBench keys;
    REQUIRE(keys.ok);
    const usize nodes = keys.NodeCount();
    keys.model->refuseUpdates = true;
    REQUIRE(keys.Down(keys.PinPoint(SampleParamB, false)) && keys.MoveTo(KeyEmptyPoint));
    REQUIRE(keys.Hold(input::Key::M));
    REQUIRE(keys.Up(KeyEmptyPoint));
    CHECK(keys.NodeCount() == nodes && keys.model->InteractionOwner() == nullptr);
    keys.model->refuseUpdates = false;
    keys.model->refuseCommits = true;
    REQUIRE(keys.Down(keys.PinPoint(SampleParamB, false)) && keys.MoveTo(KeyEmptyPoint));
    REQUIRE(keys.Release(input::Key::M) && keys.Hold(input::Key::M));
    REQUIRE(keys.Up(KeyEmptyPoint));
    CHECK(keys.NodeCount() == nodes && keys.model->InteractionOwner() == nullptr);
    CHECK(!keys.model->CanUndo());
}

} // namespace graph_canvas_key_tests_file
