#include "GraphForwardingModel.h"
#include "GraphNavigationTestBench.h"
#include "GraphViewTestLogs.h"

#include <Base/InitializerList.h>
#include <GraphView/GraphDisplayName.h>
#include <TestSupport/Test.h>
#include <UiFramework/Menus/MenuBuilder.h>

// 하위 그래프 이동의 시험이다(Docs/Design/NodeGraph 11.4.20절 GD-V155·GD-V157): 지나온 길, 보기
// 되돌리기, 사라진 그래프, 부모와 자식, 키와 마우스 단추, 모델 바꾸기, 그래프 이름.

using namespace rocks;

namespace graph_navigator_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::GraphCanvas;
using editor::GraphHistoryDirection;
using editor::GraphNavigation;
using editor::GraphNavigator;
using editor::GraphPlace;
using editor::GraphSwitch;
using editor::GraphSwitchCause;
using editor::GraphViewTransform;
using editor::test::CanvasBench;
using editor::test::MenuRowAt;
using editor::test::NavigationBench;

namespace {

constexpr GraphViewTransform FirstView{{300, 200}, 8};
constexpr GraphViewTransform SecondView{{-120, 60}, 10};
constexpr Guid UnownedGraph = Id(9001);
// 표본의 노드가 없는 곳을 보는 자리다.
constexpr GraphViewTransform EmptyView{{90000, 90000}, 12};
constexpr Vec2 EmptySpot{400, 300};

bool NamesAre(const Array<GraphPlace>& places, std::initializer_list<StringView> names) noexcept {
    if (places.Size() != names.size()) {
        return false;
    }

    usize index = 0;
    for (const StringView name : names) {
        if (!(places[index++].name.View() == name)) {
            return false;
        }
    }

    return true;
}

bool DoubleClick(CanvasBench& bench, Vec2 at) noexcept {
    ui::PointerEvent event{ui::PointerEventType::Down, at};
    event.button = input::MouseButton::Left;
    event.clickCount = 2;
    return static_cast<bool>(bench.app.RoutePointer(event)) &&
           bench.Pointer(ui::PointerEventType::Up, at, input::MouseButton::Left) && bench.Paint();
}

} // namespace

// 무엇이 옮겼든 지나온 길에 남고, 돌아가면 그때의 보기다.
TEST(GraphView_NavigatorFollowsTheCanvas) {
    NavigationBench test;
    REQUIRE(test.ok);
    CHECK(!test.navigator.CanGoBack() && !test.navigator.CanGoForward());
    CHECK(!test.navigator.GoBack());
    CHECK(test.navigator.Start(test.bench.canvas).Error() == ErrorCode::AlreadyExists);

    test.Canvas().SetView(FirstView);
    REQUIRE(test.navigator.Enter(MachineHost));
    CHECK(test.IsAt(MachineGraph));
    // 찾기 결과로 간 것이다(캔버스를 바로 불렀다).
    const Guid found[] = {MachineFoldAdd};
    REQUIRE(test.Canvas().ShowNodes(MachineFold, found));
    REQUIRE(test.bench.Paint());
    CHECK(test.navigator.History().Entries().Size() == 3u);

    REQUIRE(test.navigator.GoBack());
    CHECK(test.IsAt(MachineGraph) && test.navigator.CanGoForward());
    REQUIRE(test.navigator.GoBack());
    CHECK(test.IsAt(SampleMain) && test.Canvas().View() == FirstView);
    CHECK(!test.navigator.CanGoBack());
    // 지나온 길을 따라가는 것은 새 항목이 아니다.
    CHECK(test.navigator.History().Entries().Size() == 3u);
    REQUIRE(test.navigator.GoForward());
    CHECK(test.IsAt(MachineGraph));

    REQUIRE(test.navigator.GoTo(2));
    CHECK(test.IsAt(MachineFold));
    CHECK(!test.navigator.GoTo(3));
    CHECK(!test.navigator.Open(Id(9999)) && test.IsAt(MachineFold));
}

// 같은 그래프를 두 번 지나면 자리마다 그때의 보기다. 캔버스는 그래프마다 마지막 것만 안다.
TEST(GraphView_NavigatorKeepsAViewPerPlace) {
    NavigationBench test;
    REQUIRE(test.ok);
    test.Canvas().SetView(FirstView);
    REQUIRE(test.navigator.Open(MachineGraph) && test.bench.Paint());
    REQUIRE(test.navigator.GoToParent());
    test.Canvas().SetView(SecondView);
    REQUIRE(test.navigator.Open(MachineGraph) && test.bench.Paint());
    REQUIRE(test.navigator.History().Entries().Size() == 4u);
    REQUIRE(test.navigator.GoTo(0));
    CHECK(test.Canvas().View() == FirstView);
    REQUIRE(test.navigator.GoTo(2));
    CHECK(test.Canvas().View() == SecondView);

    // 배치 전에 떠난 그래프의 보기는 앞 그래프의 것이라 적지 않는다.
    const Guid found[] = {MachineFoldAdd};
    REQUIRE(test.Canvas().ShowNodes(MachineFold, found));
    CHECK(!test.Canvas().IsViewSettled());
    REQUIRE(test.navigator.Open(MachineGraph));
    const Span<const editor::GraphHistoryEntry> entries = test.navigator.History().Entries();
    REQUIRE(entries.Size() == 5u);
    CHECK(entries[3].graph == MachineFold && !entries[3].view);
    REQUIRE(test.bench.Paint());
    CHECK(test.Canvas().IsViewSettled());
}

// 보던 그래프가 사라지면 지금 자리가 돌아간 그래프가 된다. 실행 취소로 돌아온 그래프에는 다시 간다.
TEST(GraphView_NavigatorSkipsRemovedGraphs) {
    NavigationBench test;
    REQUIRE(test.ok);
    REQUIRE(test.navigator.Open(MachineGraph) && test.navigator.Open(MachineGraphA));
    REQUIRE(test.bench.Paint());
    REQUIRE(test.RemoveNode(SampleMain, MachineHost));
    CHECK(test.IsAt(SampleMain));
    CHECK(test.navigator.History().Entries().Size() == 3u);
    CHECK(!test.navigator.CanGoBack() && !test.navigator.CanGoForward());

    REQUIRE(test.bench.model->Undo().IsSuccess() && test.bench.Paint());
    CHECK(test.navigator.CanGoBack());
    REQUIRE(test.navigator.GoBack());
    CHECK(test.IsAt(MachineGraph));
}

TEST(GraphView_NavigatorEntersAndLeaves) {
    NavigationBench test;
    REQUIRE(test.ok);
    // 하위 그래프가 없는 노드와 다른 그래프의 노드다.
    CHECK(!test.navigator.Enter(SampleAdd) && !test.navigator.Enter(MachineStateA));
    CHECK(!test.navigator.GoToParent() && test.IsAt(SampleMain));

    REQUIRE(test.navigator.Enter(MachineHost));
    REQUIRE(test.navigator.Enter(MachineTransition));
    CHECK(test.IsAt(MachineCondition));
    REQUIRE(test.navigator.GoToParent());
    CHECK(test.IsAt(MachineGraph));
    REQUIRE(test.navigator.Enter(MachineStateA) && test.navigator.Enter(MachineFoldNode));
    CHECK(test.IsAt(MachineFold));
    // 부모로 간 것도 지나온 길이다.
    REQUIRE(test.navigator.GoToParent() && test.navigator.GoBack());
    CHECK(test.IsAt(MachineFold));
}

// 자식 목록은 하나여도 연다. 하위 그래프마다 한 줄이고 이름순이다.
TEST(GraphView_NavigatorChildMenu) {
    NavigationBench test;
    REQUIRE(test.ok && test.navigator.Open(MachineGraph) && test.bench.Paint());
    REQUIRE(test.navigator.OpenChildMenu() && test.bench.Paint());
    REQUIRE(test.Canvas().PopupOpen());
    ui::MenuRow* first = MenuRowAt(test.Canvas().OpenedPopup(), 0);
    ui::MenuRow* last = MenuRowAt(test.Canvas().OpenedPopup(), 2);
    REQUIRE(first != nullptr && last != nullptr);
    CHECK(first->LabelText() == "State");
    CHECK(last->LabelText() == "Test.Transition (Condition)");
    CHECK(MenuRowAt(test.Canvas().OpenedPopup(), 3) == nullptr);
    last->Invoke();
    REQUIRE(test.bench.Paint());
    CHECK(test.IsAt(MachineCondition) && !test.Canvas().PopupOpen());
    // 하위 그래프가 없다.
    CHECK(!test.navigator.OpenChildMenu() && !test.Canvas().PopupOpen());

    REQUIRE(test.navigator.Open(MachineGraphA) && test.bench.Paint());
    REQUIRE(test.navigator.OpenChildMenu());
    CHECK(MenuRowAt(test.Canvas().OpenedPopup(), 0) != nullptr);
    CHECK(MenuRowAt(test.Canvas().OpenedPopup(), 1) == nullptr);
    // 멈추면 이 객체를 가리키는 목록도 닫힌다.
    test.navigator.Stop();
    CHECK(!test.Canvas().PopupOpen());
}

TEST(GraphView_NavigatorKeys) {
    NavigationBench test;
    REQUIRE(test.ok && test.navigator.Open(MachineGraph) && test.navigator.Open(MachineGraphA));
    REQUIRE(test.bench.Paint());
    CHECK(test.Key(input::Key::PageUp) && test.IsAt(MachineGraph));
    CHECK(test.Key(input::Key::PageDown) && test.Canvas().PopupOpen());
    test.Canvas().ClosePopup();

    // 고른 것이 있으면 Backspace는 지우기다. 그 뒤 되풀이된 키는 부모로 가지 않는다.
    const Guid chosen[] = {MachineAlias};
    test.Canvas().SetSelection(chosen);
    CHECK(test.Key(input::Key::Backspace) && test.IsAt(MachineGraph));
    REQUIRE(test.bench.Paint());
    CHECK(test.Canvas().FindNodeElement(MachineAlias) == nullptr);
    CHECK(!test.Key(input::Key::Backspace, true) && test.IsAt(MachineGraph));
    CHECK(test.Key(input::Key::Backspace) && test.IsAt(SampleMain));
    // 주 그래프에는 부모가 없다.
    CHECK(!test.Key(input::Key::Backspace) && test.IsAt(SampleMain));
    // 갈 곳이 없는 명령은 꺼져 키를 위로 넘긴다.
    CHECK(!test.navigator.CanGoToParent() && !test.Key(input::Key::PageUp));
    CHECK(test.navigator.HasChildren());
    REQUIRE(test.navigator.Open(MachineCondition) && test.bench.Paint());
    CHECK(!test.navigator.HasChildren() && !test.Key(input::Key::PageDown));

    // Page Up은 고른 것과 상관없다.
    REQUIRE(test.navigator.Open(MachineGraph) && test.bench.Paint());
    const Guid state[] = {MachineStateA};
    test.Canvas().SetSelection(state);
    CHECK(test.Key(input::Key::PageUp) && test.IsAt(SampleMain));

    test.navigator.Stop();
    CHECK(!test.Canvas().Navigate(GraphNavigation::Parent));
}

TEST(GraphView_NavigatorPointer) {
    NavigationBench test;
    REQUIRE(test.ok && test.navigator.Open(MachineGraph) && test.bench.Paint());
    REQUIRE(test.bench.Pointer(ui::PointerEventType::Down, EmptySpot, input::MouseButton::X1));
    CHECK(test.IsAt(SampleMain));
    REQUIRE(test.bench.Pointer(ui::PointerEventType::Up, EmptySpot, input::MouseButton::X1));
    REQUIRE(test.bench.Pointer(ui::PointerEventType::Down, EmptySpot, input::MouseButton::X2));
    CHECK(test.IsAt(MachineGraph));
    REQUIRE(test.bench.Pointer(ui::PointerEventType::Up, EmptySpot, input::MouseButton::X2));

    test.Canvas().SetView(EmptyView);
    REQUIRE(test.bench.Paint() && DoubleClick(test.bench, EmptySpot));
    CHECK(test.IsAt(SampleMain));
    // 주 그래프에서는 빈 곳을 두 번 눌러도 그대로다.
    test.Canvas().SetView(EmptyView);
    REQUIRE(test.bench.Paint() && DoubleClick(test.bench, EmptySpot));
    CHECK(test.IsAt(SampleMain));
}

// 모델을 바꾸면 앞 문서의 길을 버린다.
TEST(GraphView_NavigatorForgetsTheOldModel) {
    NavigationBench test;
    REQUIRE(test.ok && test.navigator.Open(MachineGraph));
    REQUIRE(test.Canvas().SetModel({}));
    CHECK(test.navigator.History().Entries().IsEmpty() && !test.navigator.CanGoBack());
    Array<GraphPlace> trail(test.bench.env.allocator);
    CHECK(test.navigator.CollectTrail(trail) && trail.IsEmpty());

    REQUIRE(test.Canvas().SetModel(test.bench.model));
    CHECK(test.navigator.History().Entries().Size() == 1u);
    REQUIRE(test.navigator.CollectTrail(trail));
    CHECK(trail.Size() == 1u && trail[0].graph == SampleMain && trail[0].name.IsEmpty());
}

// 닫힌 모델에는 갈 곳이 없다. 읽지 않으므로 경고도 없다.
TEST(GraphView_NavigatorAfterTheModelCloses) {
    editor::test::GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    NavigationBench test;
    REQUIRE(test.ok);
    Allocator& allocator = test.bench.env.allocator;
    auto closing = SharedPtr<editor::test::GraphForwardingModel>::TryMake(allocator, allocator,
                                                                          test.bench.model);
    REQUIRE(closing && closing.Value()->Listen());
    REQUIRE(test.Canvas().SetModel(SharedPtr<editor::GraphViewModel>(closing.Value())));
    REQUIRE(test.navigator.Open(MachineGraph) && test.bench.Paint());
    CHECK(test.navigator.CanGoBack());

    closing.Value()->Close();
    closing.Value()->failReads = true;
    CHECK(!test.navigator.CanGoBack() && !test.navigator.CanGoToParent());
    CHECK(!test.navigator.Open(SampleMain) && !test.navigator.GoBack());
    Array<GraphPlace> trail(allocator);
    CHECK(test.navigator.CollectTrail(trail) && trail.IsEmpty());
    // 닫힌 뒤에 온 진단은 셀 문서가 없다.
    GraphDiagnostic issue(allocator);
    issue.graph = MachineFold;
    issue.node = MachineFoldAdd;
    issue.severity = GraphDiagnosticSeverity::Error;
    REQUIRE(test.Canvas().SetDiagnostics(Span<const GraphDiagnostic>(&issue, 1)));
    REQUIRE(test.bench.Paint() && test.bench.Paint());
    CHECK(logs.Count(LogLevel::Warning,
                     "A graph canvas could not count the problems inside its nodes ({Error})") ==
          0);
    REQUIRE(test.Canvas().SetModel({}));
}

TEST(GraphView_CanvasReportsGraphSwitches) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    Array<GraphSwitch> seen(bench.env.allocator);
    bench.canvas->SetOnGraphSwitched(GraphCanvas::GraphSwitchedHandler::CreateLambda(
        [&seen](const GraphSwitch& change) noexcept { (void)seen.TryPushBack(change); }));
    bench.canvas->SetView(FirstView);
    REQUIRE(bench.canvas->SetGraph(SampleCollapsed));
    // 같은 그래프는 바뀐 것이 아니다.
    REQUIRE(bench.canvas->SetGraph(SampleCollapsed));
    REQUIRE(seen.Size() == 1u);
    CHECK(seen[0].from == SampleMain && seen[0].to == SampleCollapsed);
    CHECK(seen[0].cause == GraphSwitchCause::Opened);
    REQUIRE(seen[0].fromView.HasValue());
    CHECK(*seen[0].fromView == FirstView);

    GraphCommandList commands(bench.env.allocator);
    REQUIRE(commands.RemoveNodes(SampleMain, Span<const Guid>(&SampleCollapsedNode, 1)));
    REQUIRE(bench.model->Execute(commands, Text::FromValue("Remove")).IsSuccess() && bench.Paint());
    REQUIRE(seen.Size() == 2u);
    CHECK(seen[1].to == SampleMain && seen[1].cause == GraphSwitchCause::Removed);
    CHECK(!seen[1].fromView);

    REQUIRE(bench.canvas->SetModel({}));
    REQUIRE(seen.Size() == 3u);
    CHECK(seen[2].to == Guid{} && seen[2].cause == GraphSwitchCause::ModelChanged);
    bench.canvas->SetOnGraphSwitched({});
}

// 사람이 붙인 이름이 먼저다. 노드와 함께 만들 때의 이름이면 주인 노드의 제목이다.
TEST(GraphView_GraphDisplayNames) {
    NavigationBench test;
    REQUIRE(test.ok && test.navigator.Open(MachineFold));
    Array<GraphPlace> trail(test.bench.env.allocator);
    REQUIRE(test.navigator.CollectTrail(trail));
    CHECK(NamesAre(trail, {"", "Machine", "State", "Fold"}));

    REQUIRE(test.navigator.Open(MachineCondition) && test.navigator.CollectTrail(trail));
    CHECK(NamesAre(trail, {"", "Machine", "Test.Transition (Condition)"}));

    const uint64 before = test.navigator.Revision();
    REQUIRE(test.Rename(MachineGraph, "Locomotion"));
    CHECK(test.navigator.Revision() != before);
    REQUIRE(test.navigator.CollectTrail(trail));
    CHECK(NamesAre(trail, {"", "Locomotion", "Test.Transition (Condition)"}));

    Array<GraphPlace> back(test.bench.env.allocator);
    REQUIRE(test.navigator.CollectHistory(GraphHistoryDirection::Back, back));
    CHECK(NamesAre(back, {"Fold", ""}));

    // 핀 처리기가 바뀌면 노드의 제목이 달라질 수 있다.
    const uint64 named = test.navigator.Revision();
    test.Canvas().SetPinPresenter({});
    CHECK(test.navigator.Revision() != named);

    // 주인이 없는 그래프도 자기 이름이 있다. 문서의 이름으로 보이는 것은 주 그래프뿐이다.
    GraphCommandList added(test.bench.env.allocator);
    REQUIRE(added.AddGraph(UnownedGraph, GraphRole::DomainDefined, 1, "Loose") &&
            test.Execute(added));
    REQUIRE(test.navigator.Open(UnownedGraph) && test.navigator.CollectTrail(trail));
    CHECK(NamesAre(trail, {"Loose"}));
}

// 채운 항목이 없으면 메뉴를 열지 않는다.
TEST(GraphView_CanvasOpensHostMenus) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    uint32 closed = 0;
    const auto count = [&closed]() noexcept {
        return Delegate<void()>::CreateLambda([&closed]() noexcept { ++closed; });
    };
    CHECK(bench.canvas->OpenMenu(EmptySpot, {}, {}).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.canvas
              ->OpenMenu(EmptySpot,
                         GraphCanvas::FillMenuHandler::CreateLambda(
                             [](ui::MenuBuilder&) noexcept { return Result<void>::Success(); }),
                         {})
              .Error() == ErrorCode::NotFound);
    CHECK(!bench.canvas->PopupOpen());

    uint32 runs = 0;
    REQUIRE(bench.canvas->OpenMenu(
        EmptySpot,
        GraphCanvas::FillMenuHandler::CreateLambda([&runs](ui::MenuBuilder& menu) noexcept {
            menu.AddEntry(Text::FromValue("Run"), {.execute = Delegate<void()>::CreateLambda(
                                                       [&runs]() noexcept { ++runs; })});
            return Result<void>::Success();
        }),
        count()));
    REQUIRE(bench.Paint());
    ui::MenuRow* row = MenuRowAt(bench.canvas->OpenedPopup(), 0);
    REQUIRE(row != nullptr);
    row->Invoke();
    CHECK(runs == 1 && closed == 1 && !bench.canvas->PopupOpen());
}

} // namespace graph_navigator_tests_file
