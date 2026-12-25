#include "GraphCanvasTestBench.h"
#include "GraphForwardingModel.h"
#include "GraphViewTestLogs.h"

#include <Core/Memory/SystemAllocator.h>
#include <GraphView/GraphEditorCommands.h>
#include <GraphView/GraphNodeElement.h>
#include <TestSupport/Test.h>
#include <UiCore/KeyChord.h>

#include <Base/InitializerList.h>

// 캔버스 Delete and Reconnect 시험이다(Docs/Design/NodeGraph 11.4.8절 NG5f2 GD-V71–GD-V75):
// Shift+Delete·Shift+BackSpace가 지우고 다시 잇는 편집 하나(제목·undo), 그냥 Delete는 잇지 않음,
// 통과 핀 없는 선택도 지움, 잇지 못한 쌍은 Info, GraphEditor 셋이 없거나 명령이 빠지면 키를
// 넘김(Info·Warning), 읽기 전용·노드 drag 중이면 꺼짐(공개 함수는 Info로 거부), 모듈
// 정의(id·단축키·범주·부모 겹침 범위), 공개 함수.

using namespace rocks;

namespace graph_canvas_reconnect_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::CommandIssue;
using editor::CommandStatus;
using editor::GraphCanvas;
using editor::GraphDeleteAndReconnectCommand;
using editor::GraphEditResult;
using editor::test::CanvasBench;
using editor::test::GraphForwardingModel;
using editor::test::GraphViewTestLogs;

constexpr StringView ReconnectTitle = "Delete and Reconnect";
constexpr StringView ReconnectSkippedLog =
    "A graph canvas did not reconnect a link into graph node {Node} (code {Code}): {Message}";
constexpr StringView ReconnectNoSetLog =
    "A graph canvas has no graph editor command set; Delete and Reconnect keys are unavailable";
constexpr StringView ReconnectMissingLog =
    "A graph canvas found no graph editor command {Command} to map";

// 1:1 보기의 ParamA 자리(800 × 600 안)와 화면 밖 노드 자리다.
constexpr Vec2 ReconnectPlaceParamA{64, 64};
constexpr Vec2 ReconnectFarOrigin{3200, 3200};
constexpr float ReconnectFarSpacing = 400;

// 표본 캔버스를 전달 모델(제목·실행 수)로 연다.
struct ReconnectBench {
    explicit ReconnectBench(bool readOnly = false) noexcept {
        ok = Setup(readOnly);
    }

    bool Setup(bool readOnly) noexcept {
        // ParamA만 1:1 보기 안(몸짓 시험이 제목을 잡는다)에 두고 나머지는 화면 밖에 늘어놓는다.
        usize index = 0;
        for (NodeLayout& layout : bench.sample.layout.graphs[0].nodes) {
            layout.position =
                layout.node == SampleParamA
                    ? ReconnectPlaceParamA
                    : Vec2{ReconnectFarOrigin.x + ReconnectFarSpacing * static_cast<float>(index),
                           ReconnectFarOrigin.y};
            ++index;
        }

        if (!bench.Make()) {
            return false;
        }

        auto wrapped = SharedPtr<GraphForwardingModel>::TryMake(bench.env.allocator,
                                                                bench.env.allocator, bench.model);
        if (!wrapped || !wrapped.Value()->Listen()) {
            return false;
        }

        model = wrapped.Value();
        model->readOnly = readOnly;
        return bench.canvas->SetModel(SharedPtr<editor::GraphViewModel>(model)) && bench.Paint();
    }

    GraphCanvas& Canvas() noexcept {
        return *bench.canvas;
    }

    bool Key(input::Key key, bool shift = false) noexcept {
        ui::KeyChord chord;
        chord.key = key;
        chord.shift = shift;
        return bench.canvas->SendKey(0, input::InputEvent::KeyDown(key), chord).IsHandled() &&
               bench.Paint();
    }

    void Select(Guid node) noexcept {
        const Guid list[] = {node};
        bench.canvas->SetSelection(list);
    }

    const Graph* Main() noexcept {
        auto read = model->Read();
        if (!read) {
            return nullptr;
        }

        for (const Graph& graph : read.Value().Document().graphs) {
            if (graph.id == SampleMain) {
                return &graph;
            }
        }

        return nullptr;
    }

    bool HasNode(Guid id) noexcept {
        const Graph* graph = Main();
        if (graph == nullptr) {
            return false;
        }

        for (const GraphNode& node : graph->nodes) {
            if (node.id == id) {
                return true;
            }
        }

        return false;
    }

    bool HasEdge(Guid from, Name fromPin, Guid to, Name toPin) noexcept {
        const Graph* graph = Main();
        if (graph == nullptr) {
            return false;
        }

        for (const GraphEdge& edge : graph->edges) {
            if (edge.fromNode == from && edge.fromPin == fromPin && edge.toNode == to &&
                edge.toPin == toPin) {
                return true;
            }
        }

        return false;
    }

    // ParamB → Reroute → Add.B 사슬이 그대로인가.
    bool RerouteIntact() noexcept {
        const TestEnv& env = bench.env;
        return HasNode(SampleReroute) &&
               HasEdge(SampleParamB, env.pinValue, SampleReroute, env.pinIn) &&
               HasEdge(SampleReroute, env.pinOut, SampleAdd, env.pinB) &&
               !HasEdge(SampleParamB, env.pinValue, SampleAdd, env.pinB);
    }

    // Reroute가 지워지고 ParamB → Add.B로 다시 이어졌는가.
    bool RerouteJoined() noexcept {
        const TestEnv& env = bench.env;
        return !HasNode(SampleReroute) && HasEdge(SampleParamB, env.pinValue, SampleAdd, env.pinB);
    }

    CanvasBench bench;
    SharedPtr<GraphForwardingModel> model;
    bool ok = false;
};

// Shift+Delete·Shift+BackSpace가 재경유를 지우고 양쪽을 잇는다(편집 하나 — 제목, undo 한 번).
TEST(GraphView_ReconnectKeys) {
    ReconnectBench edit;
    REQUIRE(edit.ok);
    GraphCanvas& canvas = edit.Canvas();
    CHECK(canvas.GraphEditorCommands() != nullptr);
    REQUIRE(edit.RerouteIntact());

    for (input::Key key : {input::Key::Delete, input::Key::Backspace}) {
        edit.Select(SampleReroute);
        const uint32 executes = edit.model->executes;
        CHECK(edit.Key(key, true));
        CHECK(edit.RerouteJoined());
        CHECK(edit.model->executes == executes + 1);
        CHECK(edit.model->lastTitle.View() == ReconnectTitle);
        CHECK(canvas.UndoEdit());
        CHECK(edit.RerouteIntact());
    }
}

// 그냥 Delete는 잇지 않고, 통과 핀 없는 선택도 Shift+Delete로 지운다. 지울 것이 없으면 키를
// 넘긴다.
TEST(GraphView_ReconnectPlainDeleteAndNoPassThrough) {
    ReconnectBench edit;
    REQUIRE(edit.ok);
    edit.Select(SampleReroute);
    CHECK(edit.Key(input::Key::Delete));
    CHECK(!edit.HasNode(SampleReroute));
    CHECK(!edit.HasEdge(SampleParamB, edit.bench.env.pinValue, SampleAdd, edit.bench.env.pinB));
    CHECK(edit.Canvas().UndoEdit());

    edit.Select(SampleParamA);
    CHECK(edit.Key(input::Key::Delete, true));
    CHECK(!edit.HasNode(SampleParamA));
    CHECK(edit.model->lastTitle.View() == ReconnectTitle);

    edit.bench.canvas->SetSelection(Span<const Guid>());
    CHECK(!edit.Key(input::Key::Delete, true));
}

// 잇지 못한 쌍은 Info 하나이고 지우기는 된다.
TEST(GraphView_ReconnectSkippedPairLogs) {
    ReconnectBench edit;
    REQUIRE(edit.ok);
    GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    edit.bench.env.schema.connect = TestConnect::Deny;
    edit.Select(SampleReroute);
    CHECK(edit.Key(input::Key::Delete, true));
    CHECK(!edit.HasNode(SampleReroute));
    CHECK(!edit.HasEdge(SampleParamB, edit.bench.env.pinValue, SampleAdd, edit.bench.env.pinB));
    CHECK(logs.Count(LogLevel::Info, ReconnectSkippedLog) == 1);
    edit.bench.env.schema.connect = TestConnect::Default;
}

// 노드 drag 중이면 Shift+Delete는 꺼져 넘어가고 Generic Delete로 대신 가지 않는다.
TEST(GraphView_ReconnectDuringGesture) {
    ReconnectBench edit;
    REQUIRE(edit.ok);
    GraphCanvas& canvas = edit.Canvas();
    canvas.SetView(editor::GraphViewTransform{});
    REQUIRE(edit.bench.Paint());
    edit.Select(SampleParamA);
    const editor::GraphNodeElement* element = canvas.FindNodeElement(SampleParamA);
    REQUIRE(element != nullptr);
    const Vec2 grab =
        canvas.View().GraphToPanel(element->GraphPosition() + element->Layout().title.Center());
    REQUIRE(edit.bench.Pointer(ui::PointerEventType::Down, grab, input::MouseButton::Left));
    REQUIRE(edit.bench.Pointer(ui::PointerEventType::Move, grab + Vec2{64, 0},
                               input::MouseButton::Left));
    REQUIRE(canvas.NodeDragOpen());
    CHECK(!edit.Key(input::Key::Delete, true));
    CHECK(!edit.Key(input::Key::Backspace, true));
    CHECK(edit.HasNode(SampleParamA));
    CHECK(edit.model->executes == 0);
    REQUIRE(
        edit.bench.Pointer(ui::PointerEventType::Up, grab + Vec2{64, 0}, input::MouseButton::Left));
    CHECK(edit.HasNode(SampleParamA));
}

// 읽기 전용이면 꺼져 키를 넘기고 문서는 그대로다.
TEST(GraphView_ReconnectReadOnly) {
    ReconnectBench edit(true);
    REQUIRE(edit.ok);
    edit.Select(SampleReroute);
    CHECK(!edit.Key(input::Key::Delete, true));
    CHECK(!edit.Key(input::Key::Backspace, true));
    // 공개 함수는 사본 계산 전에 Info로 거부한다.
    GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    const GraphEditResult refused = edit.Canvas().DeleteSelectionAndReconnect();
    CHECK(refused.status == CommandStatus::Rejected && refused.issue == CommandIssue::ReadOnly);
    CHECK(logs.Count(LogLevel::Info, "A graph canvas cannot {Action} in a read-only graph") == 1);
    CHECK(edit.RerouteIntact());
    CHECK(edit.model->executes == 0);
}

// 모듈이 셸에 올리는 정의(DefineGraphEditorCommands)다: id 영역 "STRAGRED", 기본 단축키
// Shift+Delete·Shift+BackSpace, 범주 Graph Editor, 다시 불러도 늘지 않는다. 부모
// Generic과 겹침 검사 범위가 이어져 Delete(Generic)와 Shift+Delete(GraphEditor)가 따로 찾아진다.
TEST(GraphView_ReconnectCommandDefinition) {
    CHECK(GraphDeleteAndReconnectCommand.high == 0x5354524147524544ull);
    CHECK(GraphDeleteAndReconnectCommand.low == 1);
    SystemAllocator allocator;
    ui::CommandSet set(allocator);
    REQUIRE(editor::DefineGraphEditorCommands(set));
    REQUIRE(editor::DefineGraphEditorCommands(set));
    CHECK(set.Commands().Size() == editor::test::GraphEditorCommandCount);
    const ui::CommandInfo* info = set.Find(GraphDeleteAndReconnectCommand);
    REQUIRE(info != nullptr);
    const ui::KeyChord shiftDelete{.key = input::Key::Delete, .shift = true};
    const ui::KeyChord shiftBackspace{.key = input::Key::Backspace, .shift = true};
    CHECK(info->defaults.primary == shiftDelete);
    CHECK(info->defaults.secondary == shiftBackspace);
    CHECK(info->label.SourcePattern() == ReconnectTitle);
    CHECK(info->category.SourcePattern() == "Graph Editor");

    ReconnectBench edit;
    REQUIRE(edit.ok);
    editor::test::GraphViewTestCommands& commands = edit.bench.commands;
    CHECK(commands.graphEditor.Parent() == &commands.generic);
    const Optional<ui::CommandChordMatch> reconnect =
        commands.bindings.FindByChord(shiftDelete, commands.generic);
    REQUIRE(reconnect.HasValue());
    CHECK(reconnect->set == &commands.graphEditor);
    CHECK(reconnect->command == GraphDeleteAndReconnectCommand);
    const Optional<ui::CommandChordMatch> plain = commands.bindings.FindByChord(
        ui::KeyChord{.key = input::Key::Delete}, commands.graphEditor);
    REQUIRE(plain.HasValue());
    CHECK(plain->set == &commands.generic);
    CHECK(plain->command == editor::GenericDeleteCommand);
}

// GraphEditor 셋이 없으면 Info이고 키를 넘긴다(Generic 명령은 된다). 셋에 명령이 없으면
// Warning이고 키를 넘긴다. 공개 함수는 셋과 상관없이 된다.
TEST(GraphView_ReconnectCommandSets) {
    ReconnectBench edit;
    REQUIRE(edit.ok);
    GraphCanvas& canvas = edit.Canvas();
    editor::test::GraphViewTestCommands& commands = edit.bench.commands;
    {
        GraphViewTestLogs logs;
        LogInstallScope installed(logs.logs);
        REQUIRE(canvas.SetCommands(&commands.generic, nullptr, &commands.bindings));
        CHECK(logs.Count(LogLevel::Info, ReconnectNoSetLog) == 1);
        CHECK(canvas.Commands() != nullptr && canvas.GraphEditorCommands() == nullptr);
        edit.Select(SampleReroute);
        CHECK(!edit.Key(input::Key::Delete, true));
        CHECK(edit.RerouteIntact());
    }

    {
        GraphViewTestLogs logs;
        LogInstallScope installed(logs.logs);
        ui::CommandSet empty(edit.bench.env.allocator);
        REQUIRE(empty.SetParent(&commands.generic));
        REQUIRE(commands.bindings.Register(empty));
        REQUIRE(canvas.SetCommands(&commands.generic, &empty, &commands.bindings));
        // 빈 셋이면 명령마다 Warning이다. 보기 북마크 명령은 묶어서 한 번이다.
        CHECK(logs.Count(LogLevel::Warning, ReconnectMissingLog) ==
              editor::test::GraphEditorCommandCount - editor::GraphQuickJumpCount * 3);
        CHECK(canvas.GraphEditorCommands() != nullptr);
        CHECK(!edit.Key(input::Key::Delete, true));
        CHECK(edit.RerouteIntact());
        REQUIRE(canvas.SetCommands(nullptr, nullptr, nullptr));
        CHECK(canvas.Commands() == nullptr && canvas.GraphEditorCommands() == nullptr);
        commands.bindings.Unregister(empty);
    }

    const GraphEditResult deleted = canvas.DeleteSelectionAndReconnect();
    CHECK(deleted.IsSuccess());
    CHECK(edit.RerouteJoined());
}

} // namespace graph_canvas_reconnect_tests_file
