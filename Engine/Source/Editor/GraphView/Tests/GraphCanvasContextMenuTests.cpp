#include "../Private/GraphLinkLabels.h"
#include "GraphCanvasTestBench.h"
#include "GraphForwardingModel.h"
#include "GraphViewTestLogs.h"
#include "GraphViewTestShaper.h"

#include <GraphView/GraphNodeElement.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <Localization/TextContext.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphPinValue.h>
#include <TestSupport/Test.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>

#include <Base/InitializerList.h>

// 노드·핀 문맥 메뉴 시험이다(Docs/Design/NodeGraph 11.4.7절 NG5e2b GD-V58–GD-V60): 오른쪽 클릭
// 선택 규칙, 노드 항목과 켜짐(간선 없음·AllowDisable·섞인 활성·읽기 전용), Break Node Link(s)·
// Enable/Disable·Delete 결과와 제목, 핀 항목 보임(연결 0·1·2, 입력·출력, 저장 값, 고아), 하위 메뉴
// 이름 번호와 이름 없는 핀, 하위 메뉴 실행(Break Link To 항목·Jump 항목), Jump와 배치 전 Jump,
// Select All Input/Output Nodes 전이적, Reset, Delete Orphaned Pin, 확장 묶음 순서, 처리기
// 대체(kind 넷과 문맥 값), 통지에 닫힘, 낡은 끊기 Warning, 없는 대상(선택 그대로), 읽기 전용
// 메뉴·명령 Info.

using namespace rocks;

namespace graph_canvas_context_menu_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::GraphCanvas;
using editor::GraphContextMenuContext;
using editor::GraphContextMenuKind;
using editor::GraphContextMenuSections;
using editor::GraphLinkName;
using editor::GraphNodeElement;
using editor::GraphPinRef;
using editor::GraphViewTransform;
using editor::test::CanvasBench;
using editor::test::GraphForwardingModel;
using editor::test::GraphViewTestLogs;
using ui::PointerEventType;

// 1:1 보기의 노드 자리다(800 × 600 안 — 서로 겹치지 않는다). 그 밖의 노드는 화면 밖이다.
constexpr Vec2 ContextPlaceParamA{64, 64};
constexpr Vec2 ContextPlaceParamB{64, 224};
constexpr Vec2 ContextPlaceAdd{384, 64};
constexpr Vec2 ContextFarOrigin{3200, 3200};
constexpr float ContextFarSpacing = 400;
constexpr Vec2 ContextEmptyPoint{700, 560};
// 둘째 Toggle(켜짐)이다(섞인 활성 시험).
constexpr Guid ContextSecondToggle = Id(80);

Vec2 ContextPlace(Guid node, usize index) noexcept {
    if (node == SampleParamA) {
        return ContextPlaceParamA;
    }

    if (node == SampleParamB) {
        return ContextPlaceParamB;
    }

    if (node == SampleAdd) {
        return ContextPlaceAdd;
    }

    return {ContextFarOrigin.x + ContextFarSpacing * static_cast<float>(index), ContextFarOrigin.y};
}

struct ContextBench {
    ContextBench() noexcept {
        ok = Setup();
    }

    bool Setup() noexcept {
        usize index = 0;
        for (NodeLayout& layout : bench.sample.layout.graphs[0].nodes) {
            layout.position = ContextPlace(layout.node, index++);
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
        bench.canvas->SetOnContextMenu({});
        if (!bench.canvas->SetModel(SharedPtr<editor::GraphViewModel>(model))) {
            return false;
        }

        bench.canvas->SetView(GraphViewTransform{});
        return bench.Paint();
    }

    GraphCanvas& Canvas() noexcept {
        return *bench.canvas;
    }

    TestEnv& Env() noexcept {
        return bench.env;
    }

    bool RightClick(Vec2 at) noexcept {
        return bench.Pointer(PointerEventType::Down, at, input::MouseButton::Right) &&
               bench.Pointer(PointerEventType::Up, at, input::MouseButton::Right) && bench.Paint();
    }

    // node 가운데 패널 점이다(없으면 (-1, -1)).
    Vec2 NodeCenter(Guid node) noexcept {
        const Optional<Box2<float>> bounds = bench.canvas->NodeBounds(node);
        return bounds ? bench.canvas->View().GraphToPanel(bounds->Center()) : Vec2{-1, -1};
    }

    // node 제목 칸 가운데 패널 점이다(핀 줄이 아닌 노드 몸통 — 없으면 (-1, -1)).
    Vec2 TitleCenter(Guid node) noexcept {
        const GraphNodeElement* element = bench.canvas->FindNodeElement(node);
        return element != nullptr ? bench.canvas->View().GraphToPanel(
                                        element->GraphPosition() + element->Layout().title.Center())
                                  : Vec2{-1, -1};
    }

    // node의 direction 핀 key 위젯 가운데 패널 점이다(없으면 (-1, -1)).
    Vec2 Pin(Guid node, PinDirection direction, Name key) noexcept {
        const GraphNodeElement* element = bench.canvas->FindNodeElement(node);
        if (element == nullptr) {
            return {-1, -1};
        }

        const bool input = direction == PinDirection::Input;
        const auto& pins = input ? element->Content().inputs : element->Content().outputs;
        const auto& rows = input ? element->Layout().inputs : element->Layout().outputs;
        for (usize index = 0; index < pins.Size() && index < rows.Size(); ++index) {
            if (pins[index].key == key) {
                return bench.canvas->View().GraphToPanel(element->GraphPosition() +
                                                         rows[index].widget.Center());
            }
        }

        return {-1, -1};
    }

    // 열린 문맥 메뉴의 항목(MenuRow)들이다(제목·구분선 제외).
    Array<ui::MenuRow*> Rows() noexcept {
        Array<ui::MenuRow*> rows(bench.env.allocator);
        ui::MenuPanel* panel = bench.canvas->OpenedContextMenu();
        if (panel == nullptr) {
            return rows;
        }

        for (usize index = 0; index < panel->ChildCount(); ++index) {
            ui::Element* child = panel->ChildAt(index);
            if (child != nullptr && child->IsA<ui::MenuRow>()) {
                (void)rows.TryPushBack(&ui::StaticElementCast<ui::MenuRow>(*child));
            }
        }

        return rows;
    }

    // 열린 메뉴 항목 이름이 labels와 같은 순서로 같은지다.
    bool RowsAre(std::initializer_list<StringView> labels) noexcept {
        const Array<ui::MenuRow*> rows = Rows();
        if (rows.Size() != labels.size()) {
            return false;
        }

        usize index = 0;
        for (StringView label : labels) {
            if (rows[index++]->LabelText() != label) {
                return false;
            }
        }

        return true;
    }

    // 열린 하위 메뉴(row가 연 판)의 항목들이다.
    Array<ui::MenuRow*> SubRows(ui::MenuRow& row) noexcept {
        Array<ui::MenuRow*> rows(bench.env.allocator);
        ui::Element* content = row.MenuContent();
        if (content == nullptr || !content->IsA<ui::MenuPanel>()) {
            return rows;
        }

        ui::MenuPanel& panel = ui::StaticElementCast<ui::MenuPanel>(*content);
        for (usize index = 0; index < panel.ChildCount(); ++index) {
            ui::Element* child = panel.ChildAt(index);
            if (child != nullptr && child->IsA<ui::MenuRow>()) {
                (void)rows.TryPushBack(&ui::StaticElementCast<ui::MenuRow>(*child));
            }
        }

        return rows;
    }

    // prefix 뒤에 node 제목과(핀 이름이 있으면) " (핀 이름)"을 붙인 이름이다(노드 내용에서 —
    // 구현과 따로 짓는다).
    String LinkLabel(StringView prefix, Guid node, PinDirection direction, Name key) noexcept {
        String label(bench.env.allocator);
        const GraphNodeElement* element = bench.canvas->FindNodeElement(node);
        if (element == nullptr) {
            return label;
        }

        SourceTextContextProvider source;
        auto title = ResolveText(element->Content().title, source.Acquire());
        const auto& pins = direction == PinDirection::Input ? element->Content().inputs
                                                            : element->Content().outputs;
        String pinName(bench.env.allocator);
        for (const auto& candidate : pins) {
            if (candidate.key == key) {
                auto shown = ResolveText(candidate.name, source.Acquire());
                if (shown) {
                    (void)pinName.TryAppend(shown.Value().value.View());
                }
            }
        }

        if (!title || !label.TryAppend(prefix) || !label.TryAppend(" ") ||
            !label.TryAppend(title.Value().value.View())) {
            return String(bench.env.allocator);
        }

        if (!pinName.View().IsEmpty()) {
            (void)label.TryAppend(" (");
            (void)label.TryAppend(pinName.View());
            (void)label.TryAppend(")");
        }

        return label;
    }

    ui::MenuRow* Row(StringView label) noexcept {
        for (ui::MenuRow* row : Rows()) {
            if (row->LabelText() == label) {
                return row;
            }
        }

        return nullptr;
    }

    // 항목을 고르고(메뉴가 닫힌다) 다시 그린다.
    bool Choose(StringView label) noexcept {
        ui::MenuRow* row = Row(label);
        if (row == nullptr) {
            return false;
        }

        row->Invoke();
        return bench.Paint();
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

    usize EdgeCount() noexcept {
        const Graph* graph = Main();
        return graph != nullptr ? graph->edges.Size() : 0;
    }

    const GraphNode* Node(Guid id) noexcept {
        const Graph* graph = Main();
        if (graph == nullptr) {
            return nullptr;
        }

        for (const GraphNode& node : graph->nodes) {
            if (node.id == id) {
                return &node;
            }
        }

        return nullptr;
    }

    bool SelectionIs(std::initializer_list<Guid> nodes) noexcept {
        if (bench.canvas->Selection().Count() != nodes.size()) {
            return false;
        }

        for (const Guid& node : nodes) {
            if (!bench.canvas->IsSelected(node)) {
                return false;
            }
        }

        return true;
    }

    CanvasBench bench;
    SharedPtr<GraphForwardingModel> model;
    bool ok = false;
};

GraphPinRef InputRef(Guid node, Name pin) noexcept {
    return GraphPinRef{node, pin, PinDirection::Input};
}

GraphPinRef OutputRef(Guid node, Name pin) noexcept {
    return GraphPinRef{node, pin, PinDirection::Output};
}

// 노드 메뉴: 선택에 없으면 그 노드 하나, 있으면 선택 유지. Add(AllowDisable 없음)는 Break Node
// Link(s)· Delete다. 고르면 Execute 하나와 제목.
TEST(GraphView_ContextNodeMenu) {
    ContextBench context;
    REQUIRE(context.ok);
    GraphCanvas& canvas = context.Canvas();
    const Guid paramA[] = {SampleParamA};
    canvas.SetSelection(paramA);
    REQUIRE(canvas.OpenNodeContextMenu(SampleAdd, {0, 0}));
    REQUIRE(context.bench.Paint());
    CHECK(context.SelectionIs({SampleAdd}));
    CHECK(canvas.ContextMenuOpen());
    CHECK(
        context.RowsAre({"Break Node Link(s)", "Delete", "Select Downstream Nodes",
                         "Select Upstream Nodes", "Collapse Nodes", "Alignment", "Auto Arrange"}));
    CHECK(context.Row("Break Node Link(s)")->IsEnabled());

    const Guid pair[] = {SampleAdd, SampleParamA};
    canvas.SetSelection(pair);
    REQUIRE(canvas.OpenNodeContextMenu(SampleAdd, {0, 0}));
    REQUIRE(context.bench.Paint());
    CHECK(context.SelectionIs({SampleAdd, SampleParamA}));
    // 선택 노드 사이 간선(ParamA → Add.A)은 한 번: ParamA → Add.A·Dynamic.Item_1, Reroute → Add.B,
    // Add → Toggle.
    const usize before = context.EdgeCount();
    REQUIRE(context.Choose("Break Node Link(s)"));
    CHECK(!canvas.ContextMenuOpen());
    CHECK(context.EdgeCount() == before - 4);
    CHECK(context.model->executes == 1);
    CHECK(context.model->lastTitle.View() == "Break Node Links");

    // 간선이 없으면 끈다. Delete는 선택을 지운다.
    REQUIRE(canvas.OpenNodeContextMenu(SampleAdd, {0, 0}));
    REQUIRE(context.bench.Paint());
    CHECK(!context.Row("Break Node Link(s)")->IsEnabled());
    REQUIRE(context.Choose("Delete"));
    CHECK(context.Node(SampleAdd) == nullptr && context.Node(SampleParamA) == nullptr);
    CHECK(context.model->lastTitle.View() == "Delete Nodes");
}

// Enable/Disable은 AllowDisable 종류가 선택에 있을 때만, 섞인 선택은 둘 다 켜고 체크 없음. 명령은
// AllowDisable 노드만 바꾼다.
TEST(GraphView_ContextNodeEnableState) {
    ContextBench context;
    REQUIRE(context.ok);
    GraphCanvas& canvas = context.Canvas();
    REQUIRE(canvas.OpenNodeContextMenu(SampleToggle, {0, 0}));
    REQUIRE(context.bench.Paint());
    CHECK(context.RowsAre({"Break Node Link(s)", "Enable Nodes", "Disable Nodes", "Delete",
                           "Select Downstream Nodes", "Select Upstream Nodes", "Collapse Nodes",
                           "Alignment", "Auto Arrange"}));
    CHECK(context.Row("Enable Nodes")->IsEnabled() && !context.Row("Enable Nodes")->IsChecked());
    CHECK(!context.Row("Disable Nodes")->IsEnabled() && context.Row("Disable Nodes")->IsChecked());

    // 켜진 둘째 Toggle을 더해 섞는다(Add는 AllowDisable이 없어 그대로).
    GraphCommandList add(context.Env().allocator);
    REQUIRE(add.AddNode(SampleMain,
                        MakeNode(context.Env(), ContextSecondToggle, context.Env().typeToggle),
                        MakeLayout(context.Env(), ContextSecondToggle, 0, 900)));
    REQUIRE(context.model->Execute(add, Text::FromValue("Add")).IsSuccess());
    REQUIRE(context.bench.Paint());
    const Guid mixed[] = {SampleToggle, ContextSecondToggle, SampleAdd};
    canvas.SetSelection(mixed);
    REQUIRE(canvas.OpenNodeContextMenu(SampleToggle, {0, 0}));
    REQUIRE(context.bench.Paint());
    CHECK(context.Row("Enable Nodes")->IsEnabled() && !context.Row("Enable Nodes")->IsChecked());
    CHECK(context.Row("Disable Nodes")->IsEnabled() && !context.Row("Disable Nodes")->IsChecked());
    REQUIRE(context.Choose("Disable Nodes"));
    CHECK(context.model->lastTitle.View() == "Set Node Enabled State");
    CHECK(context.Node(ContextSecondToggle)->enableState == NodeEnableState::Disabled);
    CHECK(context.Node(SampleToggle)->enableState == NodeEnableState::Disabled);
    CHECK(context.Node(SampleAdd)->enableState == NodeEnableState::Enabled);
    // 이미 그 상태면 할 것이 없다.
    const uint32 executes = context.model->executes;
    CHECK(!canvas.SetSelectionEnabled(false));
    CHECK(context.model->executes == executes);
    CHECK(canvas.SetSelectionEnabled(true));
    CHECK(context.Node(SampleToggle)->enableState == NodeEnableState::Enabled);
}

// 핀 항목 보임: 입력 연결 하나, 출력 연결 둘, 저장 값만, 고아, 아무것도 없음(열지 않음).
TEST(GraphView_ContextPinMenuItems) {
    GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    ContextBench context;
    REQUIRE(context.ok);
    GraphCanvas& canvas = context.Canvas();
    TestEnv& env = context.Env();
    REQUIRE(canvas.OpenPinContextMenu(InputRef(SampleAdd, env.pinA), {0, 0}));
    REQUIRE(context.bench.Paint());
    CHECK(context.SelectionIs({SampleAdd}));
    CHECK(context.RowsAre({"Select All Input Nodes", "Break This Link", "Jump to Connection...",
                           "Straighten Connection..."}));
    CHECK(context.Row("Jump to Connection...")->HasSubMenu());

    REQUIRE(canvas.OpenPinContextMenu(OutputRef(SampleParamA, env.pinValue), {0, 0}));
    REQUIRE(context.bench.Paint());
    CHECK(context.RowsAre({"Select All Output Nodes", "Break All Pin Links", "Break Link To...",
                           "Jump to Connection...", "Straighten Connection..."}));
    CHECK(context.Row("Break Link To...")->HasSubMenu());

    REQUIRE(canvas.OpenPinContextMenu(InputRef(SampleDefaults, env.pinA), {0, 0}));
    REQUIRE(context.bench.Paint());
    CHECK(context.RowsAre({"Reset Pin to Default Value"}));

    REQUIRE(canvas.OpenPinContextMenu(InputRef(SampleAdd, env.pinGone), {0, 0}));
    REQUIRE(context.bench.Paint());
    CHECK(context.RowsAre({"Delete Orphaned Pin"}));

    CHECK(canvas.OpenPinContextMenu(InputRef(SampleDynamic, env.pinItem0), {0, 0}).Error() ==
          ErrorCode::NotFound);
    CHECK(!canvas.ContextMenuOpen());
    CHECK(logs.Count(LogLevel::Info, "Graph node {Node} context menu has nothing to show") == 1);
}

// 핀 명령: Break This Link·Break All Pin Links·Reset·Delete Orphaned Pin의 결과와 제목.
TEST(GraphView_ContextPinCommands) {
    ContextBench context;
    REQUIRE(context.ok);
    GraphCanvas& canvas = context.Canvas();
    TestEnv& env = context.Env();
    const usize edges = context.EdgeCount();
    REQUIRE(canvas.OpenPinContextMenu(InputRef(SampleAdd, env.pinA), {0, 0}));
    REQUIRE(context.bench.Paint());
    REQUIRE(context.Choose("Break This Link"));
    CHECK(context.EdgeCount() == edges - 1);
    CHECK(context.model->lastTitle.View() == "Break Pin Links");

    REQUIRE(canvas.OpenPinContextMenu(OutputRef(SampleSequence, env.pinThen), {0, 0}));
    REQUIRE(context.bench.Paint());
    REQUIRE(context.Choose("Break All Pin Links"));
    CHECK(context.EdgeCount() == edges - 3);

    REQUIRE(canvas.OpenPinContextMenu(InputRef(SampleDefaults, env.pinA), {0, 0}));
    REQUIRE(context.bench.Paint());
    REQUIRE(context.Choose("Reset Pin to Default Value"));
    CHECK(context.model->lastTitle.View() == "Reset Pin Value");
    CHECK(FindInputDefault(*context.Node(SampleDefaults), env.pinA) == nullptr);

    REQUIRE(canvas.OpenPinContextMenu(InputRef(SampleAdd, env.pinGone), {0, 0}));
    REQUIRE(context.bench.Paint());
    REQUIRE(context.Choose("Delete Orphaned Pin"));
    CHECK(context.model->lastTitle.View() == "Delete Orphaned Pin");
    CHECK(context.Node(SampleAdd)->retainedPins.IsEmpty());
    // 할 것이 없으면 false다.
    CHECK(!canvas.ResetPinValue(InputRef(SampleDefaults, env.pinA)));
    CHECK(!canvas.DeleteOrphanedPin(InputRef(SampleAdd, env.pinGone)));
}

// 낡은 끊기는 Warning과 false, 끝이 핀이 아닌 간선도 Warning이다.
TEST(GraphView_ContextStaleBreak) {
    GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    ContextBench context;
    REQUIRE(context.ok);
    GraphCanvas& canvas = context.Canvas();
    TestEnv& env = context.Env();
    const GraphPinRef pin = OutputRef(SampleParamA, env.pinValue);
    const GraphEdge edge = MakeEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA);
    CHECK(canvas.BreakPinLink(pin, edge));
    CHECK(context.model->lastTitle.View() == "Break Pin Link");
    CHECK(!canvas.BreakPinLink(pin, edge));
    CHECK(logs.Count(LogLevel::Warning, "Graph node {Node} pin link to break is already gone") ==
          1);
    CHECK(!canvas.BreakPinLink(InputRef(SampleAdd, env.pinB), edge));
    CHECK(logs.Count(LogLevel::Warning,
                     "Graph node {Node} pin link to break does not end at the pin") == 1);
}

// Select All Input/Output Nodes는 끝까지(전이적) 선택에 더한다.
TEST(GraphView_ContextSelectLinked) {
    ContextBench context;
    REQUIRE(context.ok);
    GraphCanvas& canvas = context.Canvas();
    TestEnv& env = context.Env();
    REQUIRE(canvas.OpenPinContextMenu(InputRef(SampleToggle, env.pinIn), {0, 0}));
    REQUIRE(context.bench.Paint());
    REQUIRE(context.Choose("Select All Input Nodes"));
    CHECK(
        context.SelectionIs({SampleToggle, SampleAdd, SampleParamA, SampleReroute, SampleParamB}));
    CHECK(context.model->executes == 0);

    canvas.ClearSelection();
    CHECK(canvas.SelectLinkedNodes(OutputRef(SampleParamA, env.pinValue)));
    CHECK(context.SelectionIs({SampleAdd, SampleDynamic, SampleToggle}));
    CHECK(!canvas.SelectLinkedNodes(OutputRef(SampleParamA, env.pinValue)));
}

// Jump는 그 노드 하나를 선택하고 확대를 유지한 채 가운데로 옮긴다.
TEST(GraphView_ContextJump) {
    ContextBench context;
    REQUIRE(context.ok);
    GraphCanvas& canvas = context.Canvas();
    GraphViewTransform view = canvas.View();
    view.zoomLevel = 10;
    canvas.SetView(view);
    REQUIRE(context.bench.Paint());
    CHECK(canvas.JumpToNode(SampleAdd));
    REQUIRE(context.bench.Paint());
    CHECK(context.SelectionIs({SampleAdd}));
    CHECK(canvas.View().zoomLevel == 10);
    const Vec2 center = context.NodeCenter(SampleAdd);
    CHECK(math::Abs(center.x - editor::test::CanvasViewport.x * 0.5f) < 1.0f);
    CHECK(math::Abs(center.y - editor::test::CanvasViewport.y * 0.5f) < 1.0f);
    CHECK(context.model->executes == 0);
}

// 하위 메뉴 이름: 같은 (노드, 핀) 이름의 둘째부터 " (1)", " (2)".
TEST(GraphView_ContextLinkLabels) {
    SystemAllocator allocator;
    const Text sequence = Text::FromValue("Sequence");
    const Text add = Text::FromValue("Add");
    const Text in = Text::FromValue("In");
    const Text unnamed;
    const GraphLinkName names[] = {{&sequence, &in}, {&add, &in},           {&sequence, &in},
                                   {&sequence, &in}, {&sequence, &unnamed}, {&sequence, &unnamed}};
    Array<Text> labels(allocator);
    REQUIRE(editor::MakeGraphLinkLabels(names, Text::FromValue("Jump to {NodeTitle} ({PinName})"),
                                        Text::FromValue("Jump to {NodeTitle}"), labels));
    REQUIRE(labels.Size() == 6);
    SourceTextContextProvider source;
    // 핀 이름이 비면 "()"를 붙이지 않는다(UE GetMenuEntryForPin).
    const StringView expected[] = {"Jump to Sequence (In)",     "Jump to Add (In)",
                                   "Jump to Sequence (In) (1)", "Jump to Sequence (In) (2)",
                                   "Jump to Sequence",          "Jump to Sequence (1)"};
    for (usize index = 0; index < 6; ++index) {
        auto shown = ResolveText(labels[index], source.Acquire());
        REQUIRE(shown);
        CHECK(shown.Value().value.View() == expected[index]);
    }

    const GraphLinkName broken[] = {{nullptr, &in}};
    CHECK(editor::MakeGraphLinkLabels(broken, Text::FromValue("x"), Text::FromValue("y"), labels)
              .Error() == ErrorCode::InvalidArgument);
}

// 확장: 묶음마다 그 묶음 끝, 마지막에 빈 section. 더한 항목은 그 묶음 안에 든다.
TEST(GraphView_ContextExtension) {
    ContextBench context;
    REQUIRE(context.ok);
    GraphCanvas& canvas = context.Canvas();
    TestEnv& env = context.Env();
    Array<String> sections(env.allocator);
    uint32 chosen = 0;
    canvas.SetOnExtendContextMenu(GraphCanvas::ExtendContextMenuHandler::CreateLambda(
        [&](const GraphContextMenuContext& menuContext, ui::MenuBuilder& menu) noexcept {
            String name(env.allocator);
            (void)name.TryAppend(menuContext.section);
            (void)sections.TryPushBack(Move(name));
            if (menuContext.section == GraphContextMenuSections::NodeActionsStart) {
                menu.AddEntry(Text::FromValue("First Command"), {});
            } else if (menuContext.section == GraphContextMenuSections::NodeActions) {
                menu.AddEntry(Text::FromValue("Host Command"),
                              {.execute = Delegate<void()>::CreateLambda(
                                   [&chosen]() noexcept { ++chosen; })});
            }
        }));
    REQUIRE(canvas.OpenNodeContextMenu(SampleAdd, {0, 0}));
    REQUIRE(context.bench.Paint());
    REQUIRE(sections.Size() == 5);
    CHECK(sections[0].View() == GraphContextMenuSections::NodeActionsStart);
    CHECK(sections[1].View() == GraphContextMenuSections::NodeActions);
    CHECK(sections[2].View() == GraphContextMenuSections::General);
    CHECK(sections[3].View() == GraphContextMenuSections::Organization);
    CHECK(sections[4].View().IsEmpty());
    CHECK(context.RowsAre({"First Command", "Break Node Link(s)", "Host Command", "Delete",
                           "Select Downstream Nodes", "Select Upstream Nodes", "Collapse Nodes",
                           "Alignment", "Auto Arrange"}));
    REQUIRE(context.Choose("Host Command"));
    CHECK(chosen == 1);

    sections.Clear();
    REQUIRE(canvas.OpenPinContextMenu(InputRef(SampleAdd, env.pinA), {0, 0}));
    REQUIRE(context.bench.Paint());
    REQUIRE(sections.Size() == 3);
    CHECK(sections[0].View() == GraphContextMenuSections::PinValues);
    CHECK(sections[1].View() == GraphContextMenuSections::PinActions);
    CHECK(sections[2].View().IsEmpty());
}

// 처리기가 있으면 모든 오른쪽 클릭이 처리기다(kind 넷). 처리기가 없으면 핀·노드 메뉴가 열린다.
TEST(GraphView_ContextRightClick) {
    ContextBench context;
    REQUIRE(context.ok);
    GraphCanvas& canvas = context.Canvas();
    TestEnv& env = context.Env();
    const Vec2 pinA = context.Pin(SampleAdd, PinDirection::Input, env.pinA);
    const Vec2 node = context.TitleCenter(SampleParamB);
    const Vec2 wire = (context.Pin(SampleParamA, PinDirection::Output, env.pinValue) + pinA) * 0.5f;
    REQUIRE(context.RightClick(pinA));
    CHECK(canvas.ContextMenuOpen() && context.Row("Break This Link") != nullptr);
    CHECK(context.SelectionIs({SampleAdd}));
    // 열린 메뉴 바깥 누름은 아래 캔버스에 간 뒤 메뉴를 닫는다 — 다른 노드 위 오른쪽 클릭은 한 번에
    // 그 메뉴를 연다(UE FMenuStack::OnMenuContentLostFocus, UiToolkit 20.15절).
    REQUIRE(context.RightClick(node));
    CHECK(canvas.ContextMenuOpen() && context.Row("Delete") != nullptr);
    CHECK(context.SelectionIs({SampleParamB}));
    REQUIRE(context.RightClick(ContextEmptyPoint));
    CHECK(!canvas.ContextMenuOpen() && canvas.ActionMenuOpen());
    canvas.CloseActionMenu();

    // 처리기 문맥은 kind마다 node·pin·wire·graphPoint·selection을 채운다(selection은 부르는
    // 동안만 유효해 수만 남긴다).
    struct Seen {
        GraphContextMenuKind kind;
        Guid graph;
        Guid node;
        GraphPinRef pin;
        GraphEdge wire;
        Vec2 graphPoint;
        usize selected;
        bool selectsNode;
    };
    Array<Seen> seen(env.allocator);
    canvas.SetOnContextMenu(GraphCanvas::ContextMenuHandler::CreateLambda(
        [&seen](const GraphContextMenuContext& menuContext) noexcept {
            bool selectsNode = false;
            for (const Guid& id : menuContext.selection) {
                selectsNode = selectsNode || id == menuContext.node;
            }

            (void)seen.TryPushBack(Seen{menuContext.kind, menuContext.graph, menuContext.node,
                                        menuContext.pin, menuContext.wire, menuContext.graphPoint,
                                        menuContext.selection.Size(), selectsNode});
        }));
    REQUIRE(context.RightClick(pinA));
    REQUIRE(context.RightClick(node));
    REQUIRE(context.RightClick(wire));
    REQUIRE(context.RightClick(ContextEmptyPoint));
    REQUIRE(seen.Size() == 4);
    CHECK(seen[0].kind == GraphContextMenuKind::Pin);
    CHECK(seen[0].graph == SampleMain);
    CHECK(seen[0].node == SampleAdd && seen[0].pin == InputRef(SampleAdd, env.pinA));
    CHECK(seen[0].selected == 1 && seen[0].selectsNode);
    const Vec2 pinPoint = canvas.View().PanelToGraph(pinA);
    CHECK(math::Abs(seen[0].graphPoint.x - pinPoint.x) < 0.5f &&
          math::Abs(seen[0].graphPoint.y - pinPoint.y) < 0.5f);
    CHECK(seen[1].kind == GraphContextMenuKind::Node);
    CHECK(seen[1].node == SampleParamB && seen[1].pin.pin == Name());
    CHECK(seen[1].selected == 1 && seen[1].selectsNode);
    CHECK(seen[2].kind == GraphContextMenuKind::Wire && seen[2].node == Guid{});
    CHECK(editor::SameGraphEdgeEnds(seen[2].wire,
                                    MakeEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA)));
    CHECK(seen[3].kind == GraphContextMenuKind::Empty && seen[3].node == Guid{});
    CHECK(seen[3].wire.fromNode == Guid{});
    CHECK(!canvas.ContextMenuOpen() && !canvas.ActionMenuOpen());
}

// 모델 통지에 닫히고, 읽기 전용이면 편집 항목을 숨긴다(노드 메뉴에는 상하류 선택만 남는다).
TEST(GraphView_ContextCloseAndReadOnly) {
    GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    ContextBench context;
    REQUIRE(context.ok);
    GraphCanvas& canvas = context.Canvas();
    TestEnv& env = context.Env();
    REQUIRE(canvas.OpenNodeContextMenu(SampleAdd, {0, 0}));
    REQUIRE(context.bench.Paint());
    REQUIRE(canvas.ContextMenuOpen());
    CHECK(canvas.BreakPinLinks(InputRef(SampleAdd, env.pinA)));
    REQUIRE(context.bench.Paint());
    CHECK(!canvas.ContextMenuOpen());

    context.model->readOnly = true;
    REQUIRE(canvas.OpenNodeContextMenu(SampleAdd, {0, 0}));
    REQUIRE(context.bench.Paint());
    CHECK(context.RowsAre({"Select Downstream Nodes", "Select Upstream Nodes"}));
    REQUIRE(canvas.OpenPinContextMenu(InputRef(SampleAdd, env.pinB), {0, 0}));
    REQUIRE(context.bench.Paint());
    CHECK(context.RowsAre({"Select All Input Nodes", "Jump to Connection..."}));
    CHECK(logs.Count(LogLevel::Info, "Graph node {Node} context menu has nothing to show") == 0);
    const uint32 executes = context.model->executes;
    CHECK(!canvas.BreakPinLinks(InputRef(SampleAdd, env.pinB)));
    CHECK(!canvas.ResetPinValue(InputRef(SampleDefaults, env.pinA)));
    CHECK(logs.Count(LogLevel::Info,
                     "A graph canvas edit was not run; the graph is closed or read-only") == 2);
    CHECK(context.model->executes == executes);
}

// 하위 메뉴: Break Link To의 항목 하나는 그 간선만 끊고(제목 "Break Pin Link"), Jump 항목은 그
// 노드로 간다. 이름은 노드 내용의 제목·핀 이름이고, 같은 이름의 둘째는 " (1)"이다.
TEST(GraphView_ContextSubMenus) {
    ContextBench context;
    REQUIRE(context.ok);
    GraphCanvas& canvas = context.Canvas();
    TestEnv& env = context.Env();
    const usize edges = context.EdgeCount();
    // Sequence.Then → StepA.In, StepB.In(같은 종류라 이름이 같다).
    REQUIRE(canvas.OpenPinContextMenu(OutputRef(SampleSequence, env.pinThen), {0, 0}));
    REQUIRE(context.bench.Paint());
    ui::MenuRow* breakTo = context.Row("Break Link To...");
    REQUIRE(breakTo != nullptr);
    REQUIRE(breakTo->OpenSubMenuFocused(0));
    REQUIRE(context.bench.Paint());
    Array<ui::MenuRow*> rows = context.SubRows(*breakTo);
    REQUIRE(rows.Size() == 2);
    const String first =
        context.LinkLabel("Break Link to", SampleStepA, PinDirection::Input, env.pinIn);
    REQUIRE(!first.View().IsEmpty());
    String second(env.allocator);
    REQUIRE(second.TryAppend(first.View()) && second.TryAppend(" (1)"));
    CHECK(rows[0]->LabelText() == first.View());
    CHECK(rows[1]->LabelText() == second.View());
    rows[1]->Invoke();
    REQUIRE(context.bench.Paint());
    CHECK(!canvas.ContextMenuOpen());
    CHECK(context.EdgeCount() == edges - 1);
    CHECK(context.model->lastTitle.View() == "Break Pin Link");
    bool toA = false;
    bool toB = false;
    for (const GraphEdge& edge : context.Main()->edges) {
        toA = toA || (edge.fromNode == SampleSequence && edge.toNode == SampleStepA);
        toB = toB || (edge.fromNode == SampleSequence && edge.toNode == SampleStepB);
    }

    CHECK(toA && !toB);

    // 남은 연결 하나의 Jump 항목은 그 노드 하나를 선택하고 모델을 바꾸지 않는다.
    const uint32 executes = context.model->executes;
    REQUIRE(canvas.OpenPinContextMenu(OutputRef(SampleSequence, env.pinThen), {0, 0}));
    REQUIRE(context.bench.Paint());
    ui::MenuRow* jump = context.Row("Jump to Connection...");
    REQUIRE(jump != nullptr);
    REQUIRE(jump->OpenSubMenuFocused(0));
    REQUIRE(context.bench.Paint());
    rows = context.SubRows(*jump);
    REQUIRE(rows.Size() == 1);
    const String jumpLabel =
        context.LinkLabel("Jump to", SampleStepA, PinDirection::Input, env.pinIn);
    CHECK(rows[0]->LabelText() == jumpLabel.View());
    rows[0]->Invoke();
    REQUIRE(context.bench.Paint());
    CHECK(context.SelectionIs({SampleStepA}));
    CHECK(context.model->executes == executes);
}

// 대상이 없으면 열지 않고(Warning, NotFound) 선택을 바꾸지 않는다.
TEST(GraphView_ContextMissingTarget) {
    GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    ContextBench context;
    REQUIRE(context.ok);
    GraphCanvas& canvas = context.Canvas();
    TestEnv& env = context.Env();
    const Guid selected[] = {SampleParamA};
    canvas.SetSelection(selected);
    uint32 changes = 0;
    canvas.SetOnSelectionChanged(
        GraphCanvas::SelectionChangedHandler::CreateLambda([&changes]() noexcept { ++changes; }));
    CHECK(canvas.OpenNodeContextMenu(Id(0xDEAD), {0, 0}).Error() == ErrorCode::NotFound);
    CHECK(canvas.OpenPinContextMenu(InputRef(SampleAdd, env.pinValue), {0, 0}).Error() ==
          ErrorCode::NotFound);
    CHECK(canvas.OpenPinContextMenu(OutputRef(SampleAdd, env.pinA), {0, 0}).Error() ==
          ErrorCode::NotFound);
    CHECK(!canvas.ContextMenuOpen());
    CHECK(context.SelectionIs({SampleParamA}));
    CHECK(changes == 0);
    CHECK(logs.Count(LogLevel::Warning,
                     "Graph node {Node} for a context menu is not in the current graph") == 1);
    CHECK(logs.Count(LogLevel::Warning,
                     "Graph node {Node} has no such {Direction} pin for a context menu") == 2);
}

// 배치 전에 부른 Jump는 다음 배치에서 그 노드 측정 상자 가운데로 옮긴다(첫 전체 보기 대신).
TEST(GraphView_ContextJumpBeforeArrange) {
    ContextBench context;
    REQUIRE(context.ok);
    TestEnv& env = context.Env();
    // 아직 배치하지 않은 둘째 캔버스(크기 0, 측정 상자 없음)를 같은 모델로 붙인다.
    auto shaper =
        SharedPtr<editor::test::GraphViewTestShaper>::TryMake(env.allocator, env.allocator);
    REQUIRE(shaper);
    auto made = SharedPtr<GraphCanvas>::TryMake(env.allocator, env.allocator,
                                                SharedPtr<ui::TextShaper>(shaper.Value()));
    REQUIRE(made);
    GraphCanvas& late = *made.Value();
    REQUIRE(late.SetModel(SharedPtr<editor::GraphViewModel>(context.model)));
    REQUIRE(context.bench.root->TryAddChild(made.Value()));
    CHECK(!late.NodeBounds(SampleAdd));
    CHECK(late.JumpToNode(SampleAdd));
    CHECK(late.IsSelected(SampleAdd) && late.Selection().Count() == 1);
    REQUIRE(context.bench.Paint());
    const Optional<Box2<float>> bounds = late.NodeBounds(SampleAdd);
    REQUIRE(bounds);
    const Vec2 center = late.View().GraphToPanel(bounds->Center());
    CHECK(math::Abs(center.x - editor::test::CanvasViewport.x * 0.5f) < 1.0f);
    CHECK(math::Abs(center.y - editor::test::CanvasViewport.y * 0.5f) < 1.0f);
    // 없는 노드는 Warning과 false다(선택 그대로).
    CHECK(!late.JumpToNode(Id(0xDEAD)));
    CHECK(late.IsSelected(SampleAdd) && late.Selection().Count() == 1);
}

} // namespace graph_canvas_context_menu_tests_file
