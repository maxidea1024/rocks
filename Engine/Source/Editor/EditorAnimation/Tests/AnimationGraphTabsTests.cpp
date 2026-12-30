#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphMachineTestBench.h"

#include <AnimationGraph/AnimationNodeKeys.h>
#include <EditorAnimation/AnimationGraphEditorIds.h>
#include <EditorBackend/GraphEditing/GraphNodeEditing.h>
#include <GraphView/GraphDetails.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphTab.h>
#include <GraphView/GraphTabs.h>
#include <GraphView/GraphTitleBar.h>
#include <TestSupport/Test.h>
#include <ToolElements/Controls/Breadcrumb.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Text/TextLabel.h>

// 애니메이션 그래프 창의 그래프 탭 시험이다(Docs/Design/NodeGraph 11.4.23절 GD-V177): 창의 나머지가
// 활성 탭을 따르는지, 새 탭의 진단과 놓기, 창 닫기. 탭 자체의 규칙은 GraphTabsTests.cpp에 있다.

namespace rocks::editor {

namespace animation_graph_tabs_tests_file {

using namespace animation_graph_editor_test_support;

namespace {

constexpr StringView NewTabId = "AnimationGraphEditor.Graph.1";

struct TabsWindowBench : MachineWindowBench {
    GraphTabs& Tabs() noexcept {
        return graphWindow->Tabs();
    }

    // Shift를 누른 채 노드를 두 번 누른다.
    bool ShiftDoubleClick(Guid node) noexcept {
        (void)screen.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift));
        const bool clicked = DoubleClick(node);
        (void)screen.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftShift));
        return clicked && Settle();
    }

    // 상태 기계를 놓고 그 그래프를 새 탭으로 연다. 첫 탭은 주 그래프를 보인다.
    bool OpenMachineTab() noexcept {
        if (!OpenMembers() || !AddFromMenu("State Machine", {-300, 0})) {
            return false;
        }

        main = Canvas().Graph();
        machine = FindNode(AnimationStateMachineNodeKey);
        return ShiftDoubleClick(machine) && Tabs().Count() == 2;
    }

    // Details가 보이는 노드다. 하나가 아니면 빈 id다.
    Guid Detailed() noexcept {
        GraphDetails& details = *graphWindow->NodeDetails();
        details.Flush();
        const GraphNodeEditing& nodes = *details.Nodes();
        if (!details.ShowsNodes() || nodes.Targets().Size() != 1) {
            return {};
        }

        const auto place = nodes.FindPlace(nodes.Targets()[0]);
        return place ? place->node : Guid{};
    }

    Guid main{};
    Guid machine{};
};

} // namespace

// Shift를 누르고 상태 기계를 두 번 누르면 새 탭이다. 새 탭이 활성이고 명령이 그 캔버스로 간다.
TEST(EditorAnimation_GraphTabsOpenFromTheCanvas) {
    TabsWindowBench bench;
    REQUIRE(bench.ready && bench.OpenMachineTab());
    const ui::DockManager& docks = *bench.content.docks;
    CHECK(docks.IsActive(NewTabId) && !docks.IsTabWellHidden(AnimationGraphEditorGraphTab));
    CHECK(bench.Tabs().FirstTab().Canvas()->Graph() == bench.main);
    CHECK(bench.Canvas().Graph() != bench.main);
    CHECK(bench.Tabs().FirstTab().Label()->GetText() == "Moves");
    CHECK(bench.graphWindow->TitleBar()->Trail()->CrumbCount() == 2);

    // Home은 활성 캔버스의 그래프에서 찾는다.
    const Guid entry = bench.FindNode(AnimationStateEntryNodeKey);
    REQUIRE(entry != Guid{});
    REQUIRE(bench.content.commands->Execute(AnimationGraphEditorHomeCommand) && bench.Settle());
    CHECK(bench.Canvas().IsSelected(entry));
    REQUIRE(bench.content.commands->Execute(AnimationGraphEditorLineWiresCommand));
    CHECK(bench.Canvas().WireShape() == GraphWireShape::Line);

    // 새 탭에서도 그냥 두 번 누르면 그 자리에서 옮긴다.
    const Guid state = bench.AddState("Idle", {200, 0});
    REQUIRE(state != Guid{} && bench.DoubleClick(state) && bench.Settle());
    CHECK(bench.Tabs().Count() == 2 && bench.Canvas().Graph() != bench.main);
    CHECK(bench.graphWindow->TitleBar()->Trail()->CrumbCount() == 3);
}

// Details는 활성 탭의 선택을 보인다. 탭을 바꾸면 그 탭의 선택으로 바뀐다.
TEST(EditorAnimation_GraphTabsDetailsFollow) {
    TabsWindowBench bench;
    REQUIRE(bench.ready && bench.OpenMachineTab());
    const Guid state = bench.AddState("Idle", {200, 0});
    REQUIRE(state != Guid{} && bench.Select(state) && bench.Settle());
    CHECK(bench.Detailed() == state);

    REQUIRE(bench.content.docks->OpenTab(AnimationGraphEditorGraphTab) && bench.Settle());
    REQUIRE(bench.Canvas().Graph() == bench.main && bench.Select(bench.machine) && bench.Settle());
    CHECK(bench.Detailed() == bench.machine);

    REQUIRE(bench.content.docks->OpenTab(NewTabId) && bench.Settle());
    CHECK(bench.Detailed() == state);
}

// 새 탭은 열릴 때까지의 진단을 바로 보인다.
TEST(EditorAnimation_GraphTabsShowDiagnostics) {
    TabsWindowBench bench;
    REQUIRE(bench.ready && bench.OpenMembers());
    const Guid main = bench.Canvas().Graph();
    const Guid result = bench.FindNode(AnimationOutputNodeKey);
    REQUIRE(bench.Checker().ErrorCount() == 1);
    REQUIRE(bench.AddFromMenu("State Machine", {-300, 0}) &&
            bench.DoubleClick(bench.FindNode(AnimationStateMachineNodeKey)));
    const uint64 checks = bench.Checker().CheckCount();
    REQUIRE(bench.Tabs().OpenInNewTab(main) && bench.Settle());
    CHECK(bench.Checker().CheckCount() == checks && bench.Canvas().Graph() == main);
    const GraphNodeElement* const element = bench.Canvas().FindNodeElement(result);
    REQUIRE(element != nullptr);
    CHECK(element->Content().marked);
}

// 활성이 아닌 탭에 놓으면 그 탭이 활성이 되고 놓은 노드가 골라진다.
TEST(EditorAnimation_GraphTabsDropActivates) {
    TabsWindowBench bench;
    REQUIRE(bench.ready && bench.OpenMembers() && bench.AddParameter("Speed") != 0);
    const uint64 speed = bench.KeyOfParameter("Speed");
    REQUIRE(bench.AddFromMenu("State Machine", {-300, 0}));
    const Guid main = bench.Canvas().Graph();
    REQUIRE(bench.ShiftDoubleClick(bench.FindNode(AnimationStateMachineNodeKey)));
    REQUIRE(
        bench.content.docks->Dock(NewTabId, AnimationGraphEditorGraphTab, ui::DockSide::Bottom) &&
        bench.Settle());
    GraphTab& first = bench.Tabs().FirstTab();
    REQUIRE(&bench.Tabs().ActiveTab() != &first);

    const auto drag = bench.Drag(speed, bench.graphAsset);
    REQUIRE(drag);
    GraphCanvas& target = *first.Canvas();
    const ui::DragEvent event{
        .pointer = {ui::PointerEventType::Move,
                    target.GetGeometry().render.Apply(target.View().GraphToPanel(EmptySpot))},
        .modifiers = {},
        .operation = drag};
    REQUIRE(target.OnDragOver(event) == ui::DragOverReply::Accept && target.OnDrop(event) &&
            bench.Settle());
    CHECK(&bench.Tabs().ActiveTab() == &first && bench.Canvas().Graph() == main);
    CHECK(bench.Canvas().Selection().Count() == 1 && bench.ReaderCount("Speed") == 1);
}

// 찾기 결과와 Members는 그 그래프를 보이는 탭으로 간다.
TEST(EditorAnimation_GraphTabsReveal) {
    TabsWindowBench bench;
    REQUIRE(bench.ready && bench.OpenMachineTab());
    const Guid inner = bench.Canvas().Graph();
    REQUIRE(bench.content.docks->OpenTab(AnimationGraphEditorGraphTab) && bench.Settle());
    REQUIRE(bench.Canvas().Graph() == bench.main);
    uint64 key = NoAnimationGraphMemberKey;
    for (const AnimationGraphMember& member : bench.Model().Members()) {
        if (member.kind == AnimationGraphMemberKind::Graph && member.graph == inner) {
            key = member.key;
        }
    }

    REQUIRE(key != NoAnimationGraphMemberKey);
    bench.Members().Activate(key, 0);
    REQUIRE(bench.Settle());
    CHECK(bench.Canvas().Graph() == inner && bench.content.docks->IsActive(NewTabId));
    CHECK(bench.Tabs().Count() == 2);
    CHECK(bench.Tabs().FirstTab().Canvas()->Graph() == bench.main);

    // Shift를 누르고 있으면 새 탭이다.
    REQUIRE(bench.graphWindow->Navigator().GoToParent() && bench.Settle());
    (void)bench.screen.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift));
    bench.Members().Activate(key, 0);
    (void)bench.screen.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftShift));
    REQUIRE(bench.Settle());
    CHECK(bench.Tabs().Count() == 3 && bench.Canvas().Graph() == inner);
}

// 기계를 지우면 그 탭이 닫힌다. 탭이 여럿인 창도 닫을 수 있고, 다시 열면 첫 탭만 있다.
TEST(EditorAnimation_GraphTabsCloseWithTheWindow) {
    TabsWindowBench bench;
    REQUIRE(bench.ready && bench.OpenMachineTab());
    nodegraph::GraphCommandList list(bench.screen.allocator);
    REQUIRE(list.RemoveNodes(bench.main, Span<const Guid>(&bench.machine, 1)));
    REQUIRE(bench.Execute(list) && bench.Settle());
    CHECK(bench.Tabs().Count() == 1 && bench.Canvas().Graph() == bench.main);
    CHECK(bench.content.docks->IsTabWellHidden(AnimationGraphEditorGraphTab));
    CHECK(!bench.content.docks->FindTabInfo(NewTabId));

    REQUIRE(bench.Undo() && bench.ShiftDoubleClick(bench.machine) && bench.Tabs().Count() == 2);
    REQUIRE(bench.Save());
    const SharedPtr<GraphCanvas> left = bench.Tabs().At(1).Canvas();
    bench.CloseContent();
    CHECK(!left->Model());
    REQUIRE(bench.Open() && bench.Attach());
    CHECK(bench.Tabs().Count() == 1 && bench.Canvas().Graph() == bench.main);
}

} // namespace animation_graph_tabs_tests_file

} // namespace rocks::editor

#endif
