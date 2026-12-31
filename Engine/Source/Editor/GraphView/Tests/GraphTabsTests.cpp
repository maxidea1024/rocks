#include "GraphNavigationTestBench.h"
#include "GraphViewTestLogs.h"

#include <GraphView/GraphActiveCanvas.h>
#include <GraphView/GraphEditorCommandIds.h>
#include <GraphView/GraphTab.h>
#include <GraphView/GraphTabs.h>
#include <GraphView/GraphTitleBar.h>
#include <TestSupport/Test.h>
#include <ToolElements/Controls/Breadcrumb.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Text/TextLabel.h>

// 그래프 탭의 시험이다(Docs/Design/NodeGraph 11.4.23절 GD-V177): 새 탭과 이미 열린 탭, Shift로 여는
// 길, 활성 캔버스, 닫기, 사라진 그래프, 이름, 명령 목록, 배치 저장, 실패.

using namespace rocks;

namespace graph_tabs_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::GraphCanvas;
using editor::GraphTab;
using editor::GraphTabs;
using editor::test::MenuRowAt;
using editor::test::NavigationBench;

namespace {

constexpr StringView FirstTabId = "Graph";
constexpr StringView SecondTabId = "Graph.1";
constexpr StringView ThirdTabId = "Graph.2";
constexpr StringView SideTabId = "Details";
constexpr StringView DocumentName = "ABP_Hero";
constexpr uint32 TabsLayoutVersion = 1;

// 그래프 탭(탭 줄은 숨김)과 초점을 받는 단추가 든 Details가 나란한 창이다. 표본의 그래프는
// NodeGraphMachineTestSupport.h에 있다.
struct TabsBench {
    TabsBench() noexcept : tabs(test.bench.env.allocator) {
        ok = Setup();
    }

    ~TabsBench() noexcept {
        tabs.Stop();
        test.bench.app.SetRoot({});
    }

    TabsBench(const TabsBench&) = delete;
    TabsBench& operator=(const TabsBench&) = delete;

    bool Setup() noexcept {
        Allocator& allocator = test.bench.env.allocator;
        auto area = SharedPtr<ui::DockManager>::TryMake(allocator, allocator);
        auto made = SharedPtr<ui::Button>::TryMake(allocator, allocator);
        if (!test.ok || !area || !made || !test.bench.root->RemoveChild(*test.bench.canvas) ||
            !test.bench.root->TryAddChild(area.Value())) {
            return false;
        }

        docks = area.Value();
        side = made.Value();
        docks->SetTextShaper(SharedPtr<ui::TextShaper>(test.bench.shaper));
        return StartTabs() && tabs.Register(docks) && RegisterSide() &&
               docks->OpenTab(FirstTabId) && docks->SetHideTabWell(FirstTabId, true) &&
               docks->Dock(SideTabId, FirstTabId, ui::DockSide::Right, 0.25f) && Frame();
    }

    bool StartTabs() noexcept {
        tabs.SetDocumentName(Text::FromValue(DocumentName));
        return static_cast<bool>(tabs.Start(
            {.shaper = SharedPtr<ui::TextShaper>(test.bench.shaper),
             .model = SharedPtr<editor::GraphViewModel>(test.bench.model),
             .firstTab = FirstTabId,
             .title = Text::FromValue("Graph"),
             .graphEditor = &test.bench.commands.graphEditor,
             .bindings = &test.bench.commands.bindings,
             .equip =
                 Delegate<Result<void>(GraphTab&)>::CreateLambda([this](GraphTab& tab) noexcept {
                     ++equipped;
                     return refuses ? Result<void>::Failure(ErrorCode::OutOfMemory)
                                    : tab.Canvas()->SetCommands(&test.bench.commands.generic,
                                                                &test.bench.commands.graphEditor,
                                                                &test.bench.commands.bindings);
                 }),
             .strip = Delegate<void(GraphTab&)>::CreateLambda(
                 [this](GraphTab&) noexcept { ++stripped; }),
             .activeChanged = Delegate<void()>::CreateLambda([this]() noexcept { ++switched; }),
             .selectionChanged =
                 Delegate<void()>::CreateLambda([this]() noexcept { ++selections; })}));
    }

    bool RegisterSide() noexcept {
        return static_cast<bool>(docks->RegisterSpawner(
            SideTabId, Text::FromValue(SideTabId), {}, ui::DockRole::Panel, true, true,
            ui::DockTabSpawner::CreateLambda(
                [this](Allocator& allocator) noexcept -> Result<ui::DockTabViews> {
                    auto header = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
                    if (!header) {
                        return Result<ui::DockTabViews>::Failure(header.Error());
                    }

                    return Result<ui::DockTabViews>::Success(
                        {.header = header.Value(), .content = SharedPtr<ui::Element>(side)});
                })));
    }

    // 창의 한 프레임이다.
    bool Frame() noexcept {
        tabs.Update();
        return test.bench.Paint();
    }

    // 다시 옮긴 초점과 닫은 탭까지 자리 잡게 두 프레임을 돈다.
    bool Settle() noexcept {
        return Frame() && Frame();
    }

    void Shift(bool down) noexcept {
        constexpr input::Key Held = input::Key::LeftShift;
        (void)test.bench.app.RouteKey(0, down ? input::InputEvent::KeyDown(Held)
                                              : input::InputEvent::KeyUp(Held));
    }

    bool HasFocus(const GraphTab& tab) const noexcept {
        return test.bench.app.IsFocusWithin(*tab.Canvas());
    }

    bool FocusSide() noexcept {
        return test.bench.app.SetFocus(0, *side) && Frame();
    }

    bool FocusCanvas(const GraphTab& tab) noexcept {
        return test.bench.app.SetFocus(0, *tab.Canvas()) && Frame();
    }

    bool IsActive(const GraphTab& tab) const noexcept {
        return &tabs.ActiveTab() == &tab && tabs.Active()->canvas.Lock() == tab.Canvas();
    }

    static StringView Title(const GraphTab& tab) noexcept {
        return tab.Label()->GetText();
    }

    static Guid Shown(const GraphTab& tab) noexcept {
        return tab.Canvas()->Graph();
    }

    bool SaveLayout(Array<uint8>& out) noexcept {
        return static_cast<bool>(docks->SaveLayout(TabsLayoutVersion, out));
    }

    NavigationBench test;
    SharedPtr<ui::DockManager> docks;
    SharedPtr<ui::Button> side;
    GraphTabs tabs;
    // equip이 실패하게 한다.
    bool refuses = false;
    uint32 equipped = 0;
    uint32 stripped = 0;
    uint32 switched = 0;
    uint32 selections = 0;
    bool ok = false;
};

} // namespace

TEST(GraphView_TabsStart) {
    TabsBench bench;
    REQUIRE(bench.ok);
    CHECK(bench.tabs.HasTabs() && bench.tabs.Count() == 1u && bench.equipped == 1);
    const GraphTab& first = bench.tabs.FirstTab();
    CHECK(bench.IsActive(first) && first.DockId() == FirstTabId);
    CHECK(TabsBench::Shown(first) == SampleMain && TabsBench::Title(first) == DocumentName);
    CHECK(bench.docks->IsTabWellHidden(FirstTabId) && !bench.tabs.NeedsUpdate());
    // 첫 탭은 닫을 수 없다.
    CHECK(!bench.docks->CloseTab(FirstTabId) && bench.docks->IsOpen(FirstTabId));
    CHECK(bench.tabs.Register(bench.docks).Error() == ErrorCode::AlreadyExists);
    CHECK(bench.tabs.Start({}).Error() == ErrorCode::AlreadyExists);

    GraphTabs empty(bench.test.bench.env.allocator);
    CHECK(empty.Start({}).Error() == ErrorCode::InvalidArgument && !empty.HasTabs());
    CHECK(empty.Register(bench.docks).Error() == ErrorCode::NotReady);
    CHECK(!empty.OpenInNewTab(MachineGraph) && !empty.Open(MachineGraph, false));
    CHECK(!empty.Reveal(MachineGraph));
    empty.Update();
    empty.Stop();
}

// 새 탭은 활성이 되고 초점을 받는다. 그 그래프를 보이는 탭이 있으면 그 탭으로 간다.
TEST(GraphView_TabsOpenAndReuse) {
    TabsBench bench;
    REQUIRE(bench.ok && bench.tabs.OpenInNewTab(MachineGraph) && bench.Settle());
    REQUIRE(bench.tabs.Count() == 2u);
    const GraphTab& first = bench.tabs.At(0);
    const GraphTab& second = bench.tabs.At(1);
    CHECK(second.DockId() == SecondTabId && bench.docks->IsActive(SecondTabId));
    CHECK(!bench.docks->IsTabWellHidden(FirstTabId));
    CHECK(bench.IsActive(second) && bench.HasFocus(second) && bench.switched == 1);
    CHECK(TabsBench::Shown(first) == SampleMain && TabsBench::Shown(second) == MachineGraph);
    CHECK(TabsBench::Title(first) == DocumentName && TabsBench::Title(second) == "Machine");
    CHECK(second.TitleBar()->Trail()->CrumbCount() == 2u);

    REQUIRE(bench.tabs.OpenInNewTab(MachineGraph) && bench.Settle());
    CHECK(bench.tabs.Count() == 2u && bench.switched == 1);
    REQUIRE(bench.tabs.OpenInNewTab(SampleMain) && bench.Settle());
    CHECK(bench.tabs.Count() == 2u && bench.docks->IsActive(FirstTabId));
    CHECK(bench.IsActive(first) && bench.HasFocus(first));

    // 닫은 탭의 id는 다시 쓰지 않는다.
    REQUIRE(bench.docks->CloseTab(SecondTabId));
    CHECK(bench.tabs.NeedsUpdate());
    REQUIRE(bench.Settle() && bench.tabs.OpenInNewTab(MachineGraph) && bench.Settle());
    REQUIRE(bench.tabs.Count() == 2u);
    CHECK(bench.tabs.At(1).DockId() == ThirdTabId);
    CHECK(!bench.docks->FindTabInfo(SecondTabId));
}

// Shift를 누른 두 번 누르기, 하위 그래프 목록, 경로가 새 탭으로 연다. Shift가 없으면 그 자리에서
// 옮긴다.
TEST(GraphView_TabsShiftOpensNewTabs) {
    TabsBench bench;
    REQUIRE(bench.ok);
    GraphTab& first = bench.tabs.FirstTab();
    REQUIRE(bench.FocusCanvas(first));
    REQUIRE(first.Navigator().Enter(MachineHost) && bench.Settle());
    CHECK(bench.tabs.Count() == 1u && TabsBench::Shown(first) == MachineGraph);

    bench.Shift(true);
    REQUIRE(first.Navigator().Enter(MachineStateA) && bench.Settle());
    REQUIRE(bench.tabs.Count() == 2u);
    CHECK(TabsBench::Shown(first) == MachineGraph);
    CHECK(TabsBench::Shown(bench.tabs.At(1)) == MachineGraphA);

    // 경로의 첫 조각이다. 주 그래프를 보이는 탭이 없으므로 또 연다. 초점은 새 캔버스에 있다.
    bench.tabs.At(1).TitleBar()->Trail()->ClickCrumb(0);
    REQUIRE(bench.Settle() && bench.tabs.Count() == 3u);
    CHECK(TabsBench::Shown(bench.tabs.At(1)) == MachineGraphA);
    CHECK(TabsBench::Shown(bench.tabs.At(2)) == SampleMain);
    CHECK(bench.HasFocus(bench.tabs.At(2)));
    bench.Shift(false);

    // 목록은 줄을 고를 때의 Shift를 본다.
    REQUIRE(bench.tabs.OpenInNewTab(MachineGraph) && bench.Settle());
    REQUIRE(bench.IsActive(first) && first.Navigator().OpenChildMenu() && bench.Frame());
    ui::MenuRow* const row = MenuRowAt(first.Canvas()->OpenedPopup(), 2);
    REQUIRE(row != nullptr);
    bench.Shift(true);
    row->Invoke();
    bench.Shift(false);
    REQUIRE(bench.Settle() && bench.tabs.Count() == 4u);
    CHECK(TabsBench::Shown(first) == MachineGraph);
    CHECK(TabsBench::Shown(bench.tabs.At(3)) == MachineCondition);
}

// 탭 안에서 옮기는 것은 다른 탭을 보지 않는다. 두 탭이 같은 그래프를 보일 수 있다.
TEST(GraphView_TabsMoveInPlace) {
    TabsBench bench;
    REQUIRE(bench.ok && bench.tabs.OpenInNewTab(MachineGraph) && bench.Settle());
    GraphTab& first = bench.tabs.At(0);
    GraphTab& second = bench.tabs.At(1);
    REQUIRE(second.Navigator().GoToParent() && bench.Settle());
    CHECK(TabsBench::Shown(first) == SampleMain && TabsBench::Shown(second) == SampleMain);
    CHECK(TabsBench::Title(second) == DocumentName && bench.IsActive(second));
    // 지나온 길은 탭마다 따로다.
    CHECK(second.Navigator().CanGoBack() && !first.Navigator().CanGoBack());

    // 둘 다 보이면 활성 탭이다.
    CHECK(bench.tabs.Reveal(SampleMain) == second.Canvas());

    // 한쪽의 편집이 다른 쪽에 보인다.
    REQUIRE(bench.test.RemoveNode(SampleMain, MachineHost) && bench.Settle());
    CHECK(!second.Canvas()->NodeBounds(MachineHost));
    REQUIRE(bench.docks->OpenTab(FirstTabId) && bench.Settle());
    CHECK(!first.Canvas()->NodeBounds(MachineHost));
}

// 활성은 마지막에 초점이 있던 캔버스다. 앞에 나온 탭이 활성 캔버스를 가리면 그 탭이 받는다.
TEST(GraphView_TabsFollowTheFocus) {
    TabsBench bench;
    REQUIRE(bench.ok && bench.tabs.OpenInNewTab(MachineGraph) && bench.Settle());
    GraphTab& first = bench.tabs.At(0);
    GraphTab& second = bench.tabs.At(1);
    REQUIRE(bench.IsActive(second) && bench.FocusSide());
    CHECK(bench.IsActive(second));

    // 탭 머리로 앞에 냈다. 다른 칸의 초점은 뺏지 않는다.
    REQUIRE(bench.docks->OpenTab(FirstTabId) && bench.Settle());
    CHECK(bench.IsActive(first) && !bench.HasFocus(first));
    REQUIRE(bench.FocusCanvas(first) && bench.docks->OpenTab(SecondTabId) && bench.Settle());
    CHECK(bench.IsActive(second) && bench.HasFocus(second));

    // 나란히 두면 초점이 간 쪽이다.
    REQUIRE(bench.docks->Dock(SecondTabId, FirstTabId, ui::DockSide::Bottom) && bench.Settle());
    REQUIRE(bench.docks->IsActive(FirstTabId) && bench.docks->IsActive(SecondTabId));
    REQUIRE(bench.FocusCanvas(first));
    CHECK(bench.IsActive(first));
    REQUIRE(bench.FocusSide());
    CHECK(bench.IsActive(first));

    // 활성이 아닌 캔버스의 선택은 알리지 않는다.
    const uint32 before = bench.selections;
    const Guid state[] = {MachineStateA};
    second.Canvas()->SetSelection(state);
    REQUIRE(bench.Frame());
    CHECK(bench.selections == before);
    const Guid host[] = {MachineHost};
    first.Canvas()->SetSelection(host);
    REQUIRE(bench.Frame());
    CHECK(bench.selections > before);
}

// 활성 탭을 닫으면 그 앞의 활성 탭이 받는다.
TEST(GraphView_TabsCloseTheActive) {
    TabsBench bench;
    REQUIRE(bench.ok && bench.tabs.OpenInNewTab(MachineGraph) && bench.Settle());
    REQUIRE(bench.tabs.OpenInNewTab(MachineGraphA) && bench.Settle());
    REQUIRE(bench.tabs.OpenInNewTab(SampleMain) && bench.Settle());
    REQUIRE(bench.tabs.OpenInNewTab(MachineGraphA) && bench.Settle());
    WeakPtr<GraphCanvas> closed(bench.tabs.At(2).Canvas());
    REQUIRE(bench.docks->CloseTab(ThirdTabId) && bench.Settle());
    REQUIRE(bench.tabs.Count() == 2u);
    CHECK(closed.IsExpired() && bench.stripped == 1);
    CHECK(bench.IsActive(bench.tabs.At(0)) && bench.docks->IsActive(FirstTabId));
    CHECK(bench.HasFocus(bench.tabs.At(0)));

    // 활성이 아닌 탭을 닫으면 활성은 그대로다. 하나가 남으면 탭 줄이 다시 숨는다.
    const uint32 before = bench.switched;
    REQUIRE(bench.docks->CloseTab(SecondTabId) && bench.Settle());
    CHECK(bench.tabs.Count() == 1u && bench.switched == before);
    CHECK(bench.docks->IsTabWellHidden(FirstTabId));
}

// 보던 그래프가 사라진 탭은 보이든 가려졌든 닫는다. 실행 취소가 다시 열지는 않는다.
TEST(GraphView_TabsCloseWithTheirGraphs) {
    TabsBench bench;
    REQUIRE(bench.ok && bench.tabs.OpenInNewTab(MachineGraphB) && bench.Settle());
    REQUIRE(bench.tabs.OpenInNewTab(MachineGraphA) && bench.Settle());
    REQUIRE(bench.tabs.Count() == 3u && bench.IsActive(bench.tabs.At(2)));

    // 가려진 탭의 그래프다.
    REQUIRE(bench.test.RemoveNode(MachineGraph, MachineStateB));
    CHECK(bench.tabs.NeedsUpdate());
    REQUIRE(bench.Settle());
    CHECK(bench.tabs.Count() == 2u && !bench.docks->FindTabInfo(SecondTabId));
    CHECK(bench.IsActive(bench.tabs.At(1)));

    // 보이는 탭의 그래프다.
    REQUIRE(bench.test.RemoveNode(SampleMain, MachineHost) && bench.Settle());
    CHECK(bench.tabs.Count() == 1u && bench.IsActive(bench.tabs.FirstTab()));
    CHECK(bench.docks->IsActive(FirstTabId));
    REQUIRE(bench.test.bench.model->Undo().IsSuccess() && bench.Settle());
    CHECK(bench.tabs.Count() == 1u);
}

// 첫 탭은 닫지 않는다. 가려져 있어도 남은 부모로 옮긴다.
TEST(GraphView_TabsFirstFallsBackToTheParent) {
    TabsBench bench;
    REQUIRE(bench.ok);
    GraphTab& first = bench.tabs.FirstTab();
    REQUIRE(first.Navigator().Open(MachineGraphA) && bench.Settle());
    REQUIRE(bench.tabs.OpenInNewTab(SampleMain) && bench.Settle());
    REQUIRE(bench.test.RemoveNode(MachineGraph, MachineStateA) && bench.Settle());
    CHECK(bench.tabs.Count() == 2u && TabsBench::Shown(first) == MachineGraph);
    CHECK(TabsBench::Title(first) == "Machine");

    // 갱신 전에 실행 취소로 돌아온 그래프의 탭은 닫지 않는다.
    REQUIRE(bench.tabs.OpenInNewTab(MachineGraphB) && bench.Settle());
    REQUIRE(bench.tabs.Count() == 3u);
    REQUIRE(bench.test.RemoveNode(MachineGraph, MachineStateB) &&
            bench.test.bench.model->Undo().IsSuccess() && bench.Settle());
    CHECK(bench.tabs.Count() == 3u);
}

TEST(GraphView_TabsNames) {
    TabsBench bench;
    REQUIRE(bench.ok && bench.tabs.OpenInNewTab(MachineGraph) && bench.Settle());
    GraphTab& first = bench.tabs.At(0);
    GraphTab& second = bench.tabs.At(1);
    REQUIRE(bench.test.Rename(MachineGraph, "Locomotion") && bench.Settle());
    CHECK(TabsBench::Title(second) == "Locomotion");
    CHECK(TabsBench::Title(first) == DocumentName);

    bench.tabs.SetDocumentName(Text::FromValue("ABP_Villain"));
    REQUIRE(bench.Settle());
    CHECK(TabsBench::Title(first) == "ABP_Villain");
    CHECK(second.TitleBar()->Trail()->CrumbText(0) == "ABP_Villain");
    CHECK(TabsBench::Title(second) == "Locomotion");
    bench.tabs.SetDocumentName({});
    REQUIRE(bench.Settle());
    CHECK(TabsBench::Title(first) == "Graph");
}

// 찾기 결과와 목록에서 갈 탭이다.
TEST(GraphView_TabsReveal) {
    TabsBench bench;
    REQUIRE(bench.ok && bench.tabs.OpenInNewTab(MachineGraph) && bench.Settle());
    GraphTab& first = bench.tabs.At(0);
    GraphTab& second = bench.tabs.At(1);
    CHECK(bench.tabs.Reveal(SampleMain) == first.Canvas());
    REQUIRE(bench.Settle());
    CHECK(bench.IsActive(first) && bench.docks->IsActive(FirstTabId));

    // 보이는 탭이 없으면 활성 탭이고, 그래프는 부르는 쪽이 바꾼다.
    CHECK(bench.tabs.Reveal(MachineFold) == first.Canvas());
    CHECK(TabsBench::Shown(first) == SampleMain);
    REQUIRE(bench.tabs.Open(MachineFold, false) && bench.Settle());
    CHECK(TabsBench::Shown(first) == MachineFold && bench.tabs.Count() == 2u);
    REQUIRE(bench.tabs.Open(MachineGraph, false) && bench.Settle());
    CHECK(bench.IsActive(second) && TabsBench::Shown(first) == MachineFold);

    REQUIRE(bench.tabs.Open(MachineGraphB, true));
    REQUIRE(bench.Settle() && bench.tabs.Count() == 3u);
    CHECK(TabsBench::Shown(second) == MachineGraph);
}

// 툴바가 한 번 받은 목록이 활성 캔버스의 명령을 부른다.
TEST(GraphView_TabsForwardCommands) {
    TabsBench bench;
    REQUIRE(bench.ok && bench.tabs.ElementCommands());
    const SharedPtr<ui::CommandList> commands = bench.tabs.ElementCommands();
    REQUIRE(bench.tabs.OpenInNewTab(MachineGraph) && bench.Settle());
    GraphTab& first = bench.tabs.At(0);
    GraphTab& second = bench.tabs.At(1);
    const Guid parent = editor::GraphGoToParentCommand;
    REQUIRE(commands->IsMapped(parent));
    CHECK(commands->IsEnabled(parent));
    REQUIRE(commands->Execute(parent) && bench.Settle());
    CHECK(TabsBench::Shown(second) == SampleMain && !commands->IsEnabled(parent));

    REQUIRE(first.Navigator().Open(MachineGraphA) && bench.tabs.Reveal(MachineGraphA) &&
            bench.Settle());
    CHECK(commands->IsEnabled(parent));
    REQUIRE(commands->Execute(parent));
    CHECK(TabsBench::Shown(first) == MachineGraph && TabsBench::Shown(second) == SampleMain);
}

// 새 탭은 배치에 저장하지 않는다.
TEST(GraphView_TabsAreNotSaved) {
    TabsBench bench;
    Allocator& allocator = bench.test.bench.env.allocator;
    Array<uint8> before(allocator);
    Array<uint8> after(allocator);
    REQUIRE(bench.ok && bench.SaveLayout(before));
    REQUIRE(bench.tabs.OpenInNewTab(MachineGraph) && bench.Settle() && bench.SaveLayout(after));
    REQUIRE(before.Size() == after.Size());
    bool same = true;
    for (usize index = 0; index < before.Size(); ++index) {
        same = same && before[index] == after[index];
    }

    CHECK(same);
}

TEST(GraphView_TabsFailures) {
    editor::test::GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    TabsBench bench;
    REQUIRE(bench.ok);
    constexpr StringView Failed = "Graph {Graph} could not be opened in a new tab ({Error})";
    CHECK(!bench.tabs.OpenInNewTab({}) && logs.Count(LogLevel::Warning, Failed) == 0);

    bench.refuses = true;
    CHECK(!bench.tabs.OpenInNewTab(MachineGraph));
    CHECK(logs.Count(LogLevel::Warning, Failed) == 1 && bench.stripped == 1);
    // 문서에 없는 그래프다.
    bench.refuses = false;
    CHECK(!bench.tabs.OpenInNewTab(Id(9001)));
    CHECK(logs.Count(LogLevel::Warning, Failed) == 2 && bench.stripped == 2);
    CHECK(bench.tabs.Count() == 1u && bench.IsActive(bench.tabs.FirstTab()));
    CHECK(bench.docks->RegisteredCount() == 2 && bench.docks->IsTabWellHidden(FirstTabId));

    REQUIRE(bench.tabs.OpenInNewTab(MachineGraph) && bench.Settle());
    CHECK(bench.tabs.Count() == 2u);
}

// 멈추면 모든 캔버스가 비지만 화면에 남은 탭은 그대로 그린다.
TEST(GraphView_TabsStop) {
    TabsBench bench;
    REQUIRE(bench.ok && bench.tabs.OpenInNewTab(MachineGraph) && bench.Settle());
    const GraphTab& second = bench.tabs.At(1);
    bench.tabs.Stop();
    CHECK(bench.stripped == 2 && bench.tabs.Count() == 2u && bench.tabs.HasTabs());
    CHECK(!bench.tabs.FirstTab().Canvas()->Model() && !second.Canvas()->Model());
    CHECK(!bench.tabs.ActiveTab().Navigator().IsStarted());
    CHECK(!bench.tabs.OpenInNewTab(MachineGraphA) && !bench.tabs.NeedsUpdate());
    REQUIRE(bench.Settle() && bench.docks->OpenTab(FirstTabId) && bench.Settle());
    CHECK(bench.IsActive(second));
    bench.tabs.Stop();
    CHECK(bench.stripped == 2);
}

} // namespace graph_tabs_tests_file
