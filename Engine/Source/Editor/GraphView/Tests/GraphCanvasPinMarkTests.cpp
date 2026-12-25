#include "GraphWireEditTestBench.h"

#include <GraphView/GraphWireLook.h>
#include <TestSupport/Test.h>

// 핀 표시 시험이다(Docs/Design/NodeGraph 11.4.15절 GD-V129): Shift+클릭 두 번으로 잇기, 지우기,
// 이을 수 없는 핀, 연결선의 가까운 끝, 사라진 핀, 읽기 전용, 강조와 핀 바탕.

using namespace rocks;

namespace graph_canvas_pin_mark_tests_file {

using namespace rocks::editor::test::wire_edit;
using editor::GraphCanvas;
using editor::GraphNodeElement;
using editor::GraphPinRef;
using editor::GraphWireLook;

namespace {

struct MarkBench : WireEditBench {
    GraphPinRef Out(Guid node, Name pin) const noexcept {
        return {node, pin, PinDirection::Output};
    }

    GraphPinRef In(Guid node, Name pin) const noexcept {
        return {node, pin, PinDirection::Input};
    }

    // 점을 Shift+클릭한다.
    bool ShiftClickAt(Vec2 at) noexcept {
        return Key(input::Key::LeftShift, true) && Click(at) && Key(input::Key::LeftShift, false);
    }

    bool ShiftClick(const GraphPinRef& pin) noexcept {
        return ShiftClickAt(Pin(pin));
    }

    bool Marked(const GraphPinRef& pin) noexcept {
        const GraphNodeElement* element = Canvas().FindNodeElement(pin.node);
        return Canvas().MarkedPin() == Optional<GraphPinRef>(pin) && element != nullptr &&
               element->MarkedPinCue() == Optional<GraphPinRef>(pin);
    }

    bool Unmarked(Guid node) noexcept {
        const GraphNodeElement* element = Canvas().FindNodeElement(node);
        return !Canvas().MarkedPin() && (element == nullptr || !element->MarkedPinCue());
    }

    float Thickness(const GraphEdge& edge) noexcept {
        return Canvas().PaintedWireLook(edge).ValueOr(GraphWireLook{}).thickness;
    }
};

} // namespace

// 표시하고 다른 핀을 Shift+클릭하면 잇는다. 방향은 어느 쪽이 먼저든 된다. undo 하나이고 표시는
// 지워진다. 연결이 있는 핀도 끌지 않고 떼면 표시다.
TEST(GraphView_PinMarkConnects) {
    MarkBench mark;
    REQUIRE(mark.ok);
    const TestEnv& env = mark.bench.env;
    const GraphPinRef source = mark.Out(SampleParamA, env.pinValue);
    const GraphPinRef target = mark.In(SampleDefaults, env.pinB);
    const GraphEdge made = MakeEdge(SampleParamA, env.pinValue, SampleDefaults, env.pinB);
    mark.Canvas().SetPinToolTipSource(GraphCanvas::PinToolTipSource::CreateLambda(
        [](const GraphPinRef&) noexcept { return Text::FromValue("Pin"); }));
    REQUIRE(mark.ShiftClick(source));
    CHECK(mark.Marked(source));
    CHECK(!mark.model->CanUndo());
    REQUIRE(mark.ShiftClick(target));
    CHECK(mark.HasEdge(made) && mark.EdgeCount() == 5);
    CHECK(mark.model->lastTitle.View() == "Create Pin Link");
    CHECK(mark.Unmarked(SampleParamA));
    // 판정 상자가 사라졌으니 핀 툴팁이 돌아온다.
    CHECK(mark.Canvas().ConnectFeedbackCount() == 0);
    CHECK(mark.Canvas().HasToolTip());
    CHECK(mark.UndoesToStart());

    REQUIRE(mark.ShiftClick(target));
    CHECK(mark.Marked(target));
    REQUIRE(mark.ShiftClick(source));
    CHECK(mark.HasEdge(made));
    CHECK(mark.Unmarked(SampleDefaults));
}

// 찬 입력 핀에 이으면 원래 연결을 바꾼다(끌어서 이을 때와 같다).
TEST(GraphView_PinMarkReplaces) {
    MarkBench mark;
    REQUIRE(mark.ok);
    const TestEnv& env = mark.bench.env;
    REQUIRE(mark.ShiftClick(mark.In(SampleAdd, env.pinA)));
    REQUIRE(mark.ShiftClick(mark.Out(SampleParamB, env.pinValue)));
    CHECK(mark.EdgeCount() == 4 && !mark.HasEdge(mark.AToAdd()));
    CHECK(mark.HasEdge(MakeEdge(SampleParamB, env.pinValue, SampleAdd, env.pinA)));
    CHECK(mark.UndoesToStart());
}

// 같은 핀, Escape, 그래프 바꾸기로 지운다.
TEST(GraphView_PinMarkClears) {
    MarkBench mark;
    REQUIRE(mark.ok);
    const GraphPinRef pin = mark.Out(SampleParamA, mark.bench.env.pinValue);
    REQUIRE(mark.ShiftClick(pin));
    REQUIRE(mark.ShiftClick(pin));
    CHECK(mark.Unmarked(SampleParamA));

    REQUIRE(mark.ShiftClick(pin));
    REQUIRE(mark.Marked(pin));
    CHECK(mark.Escape());
    CHECK(mark.Unmarked(SampleParamA));

    REQUIRE(mark.ShiftClick(pin));
    REQUIRE(mark.Marked(pin));
    REQUIRE(mark.Canvas().SetGraph(SampleCollapsed));
    REQUIRE(mark.bench.Paint());
    CHECK(!mark.Canvas().MarkedPin());
    CHECK(!mark.model->CanUndo());
}

// 이을 수 없는 핀이면 표시를 그대로 두고 이유를 보인다. 핀을 벗어나면 상자가 사라진다. Shift 없이
// 핀 위에 있기만 해도 판정을 보인다.
TEST(GraphView_PinMarkRefuses) {
    MarkBench mark;
    REQUIRE(mark.ok);
    GraphCanvas& canvas = mark.Canvas();
    const TestEnv& env = mark.bench.env;
    const GraphPinRef pin = mark.Out(SampleParamA, env.pinValue);
    const GraphPinRef flow = mark.In(SampleSequence, env.pinIn);
    REQUIRE(mark.ShiftClick(pin));
    CHECK(canvas.ConnectFeedbackCount() == 0);
    REQUIRE(mark.ShiftClick(flow));
    CHECK(mark.Marked(pin));
    CHECK(canvas.ConnectFeedbackCount() > 0);
    CHECK(mark.EdgeCount() == 4 && !mark.model->CanUndo());
    REQUIRE(mark.MoveTo(WireEmptyPoint));
    CHECK(canvas.ConnectFeedbackCount() == 0);

    REQUIRE(mark.MoveTo(mark.Pin(mark.In(SampleDefaults, env.pinB))));
    CHECK(canvas.ConnectFeedbackCount() > 0);
    // 표시한 핀 자신 위에서는 보일 것이 없다.
    REQUIRE(mark.MoveTo(mark.Pin(pin)));
    CHECK(canvas.ConnectFeedbackCount() == 0);
    REQUIRE(mark.Escape());
    REQUIRE(mark.MoveTo(mark.Pin(flow)));
    CHECK(canvas.ConnectFeedbackCount() == 0);
}

// 연결선을 Shift+클릭하면 가까운 끝 핀을 표시한다. 선택은 그대로다.
TEST(GraphView_PinMarkFromWire) {
    MarkBench mark;
    REQUIRE(mark.ok);
    const TestEnv& env = mark.bench.env;
    const Guid chosen[] = {SampleStepA};
    mark.Canvas().SetSelection(chosen);
    REQUIRE(mark.ShiftClickAt(mark.WirePoint(mark.AToAdd(), 0.3f)));
    CHECK(mark.Marked(mark.Out(SampleParamA, env.pinValue)));
    REQUIRE(mark.Escape());
    REQUIRE(mark.ShiftClickAt(mark.WirePoint(mark.AToAdd(), 0.7f)));
    CHECK(mark.Marked(mark.In(SampleAdd, env.pinA)));
    CHECK(mark.OnlySelected() == SampleStepA);
    CHECK(mark.EdgeCount() == 4);
}

// 표시한 핀의 노드가 지워지면 표시도 지워진다. 다시 살아나도 돌아오지 않는다.
TEST(GraphView_PinMarkVanishes) {
    MarkBench mark;
    REQUIRE(mark.ok);
    const GraphPinRef pin = mark.Out(SampleParamA, mark.bench.env.pinValue);
    REQUIRE(mark.ShiftClick(pin));
    REQUIRE(mark.Marked(pin));
    const Guid doomed[] = {SampleParamA};
    mark.Canvas().SetSelection(doomed);
    REQUIRE(mark.Canvas().DeleteSelection().IsSuccess());
    REQUIRE(mark.bench.Paint());
    CHECK(!mark.Canvas().MarkedPin());
    REQUIRE(mark.UndoesToStart());
    CHECK(mark.Unmarked(SampleParamA));
}

// 읽기 전용이면 듣지 않고, 표시한 뒤 읽기 전용이 되면 지운다.
TEST(GraphView_PinMarkReadOnly) {
    MarkBench mark;
    REQUIRE(mark.ok);
    const GraphPinRef pin = mark.Out(SampleParamA, mark.bench.env.pinValue);
    mark.model->readOnly = true;
    REQUIRE(mark.ShiftClick(pin));
    CHECK(!mark.Canvas().MarkedPin());
    REQUIRE(mark.ShiftClickAt(mark.WirePoint(mark.AToAdd(), 0.3f)));
    CHECK(!mark.Canvas().MarkedPin());

    mark.model->readOnly = false;
    REQUIRE(mark.ShiftClick(pin));
    REQUIRE(mark.Marked(pin));
    mark.model->readOnly = true;
    REQUIRE(mark.ShiftClick(mark.In(SampleDefaults, mark.bench.env.pinB)));
    CHECK(mark.EdgeCount() == 4);
    // 읽기 전용이 된 것을 호스트가 알리면 다음 배치에서 표시를 지운다.
    mark.Canvas().SyncReadOnly();
    REQUIRE(mark.bench.Paint());
    CHECK(mark.Unmarked(SampleParamA));
}

// 표시한 핀에 닿은 연결선은 기다림 없이 강조된다. 마우스가 빈 곳에 있어도 남는다. 마우스를 올린
// 핀은 바탕이 생기고 벗어나면 지워진다.
TEST(GraphView_PinMarkLook) {
    MarkBench mark;
    REQUIRE(mark.ok);
    const TestEnv& env = mark.bench.env;
    REQUIRE(mark.MoveTo(WireEmptyPoint));
    const float plain = mark.Thickness(mark.AToAdd());
    const float other = mark.Thickness(mark.BToDefaults());
    REQUIRE(plain > 0.0f);
    REQUIRE(mark.ShiftClick(mark.Out(SampleParamA, env.pinValue)));
    REQUIRE(mark.MoveTo(WireEmptyPoint));
    // 지연(0.75초)보다 짧은 fade 시간만 흘러도 강조가 다 찬다.
    mark.bench.clock.Advance(editor::GraphWireHoverFadePeriod);
    REQUIRE(mark.bench.Paint());
    CHECK(mark.Thickness(mark.AToAdd()) > plain);
    CHECK(mark.Thickness(mark.BToDefaults()) <= other);
    REQUIRE(mark.Escape());
    CHECK(mark.Thickness(mark.AToAdd()) <= plain);

    const GraphPinRef hovered = mark.In(SampleDefaults, env.pinB);
    const GraphNodeElement* node = mark.Canvas().FindNodeElement(SampleDefaults);
    REQUIRE(node != nullptr);
    REQUIRE(mark.MoveTo(mark.Pin(hovered)));
    CHECK(node->HoveredPinCue() == Optional<GraphPinRef>(hovered));
    REQUIRE(mark.MoveTo(WireEmptyPoint));
    CHECK(!node->HoveredPinCue());
}

} // namespace graph_canvas_pin_mark_tests_file
