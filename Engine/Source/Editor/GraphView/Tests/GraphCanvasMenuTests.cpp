#include "GraphCanvasTestBench.h"
#include "GraphForwardingModel.h"
#include "GraphViewTestLogs.h"

#include <GraphView/GraphActionMenu.h>
#include <GraphView/GraphNodeElement.h>
#include <TestSupport/Test.h>

// 캔버스 노드 생성 메뉴 시험이다(Docs/Design/NodeGraph 11.4.7절 GD-V48·GD-V49): 빈 곳 오른쪽 클릭 →
// 그 점에 메뉴, 고르면 노드가 맞춘 자리에 생기고 선택되고 undo 하나 "Add Node", 연결 drop → 자동
// 잇기, Ctrl 옮기기 drop → 끊기 commit 뒤 메뉴, 읽기 전용이면 안 열림, 처리기가 있으면 처리기, 열린
// 동안 남의 변경이면 닫힘, Execute 실패 Warning.

using namespace rocks;

namespace graph_canvas_menu_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::GraphActionMenu;
using editor::GraphCanvas;
using editor::GraphContextMenuContext;
using editor::GraphHitKind;
using editor::GraphNodeElement;
using editor::GraphPinRef;
using editor::GraphViewTransform;
using editor::test::CanvasBench;
using editor::test::GraphForwardingModel;
using editor::test::GraphViewTestLogs;
using ui::PointerEventType;

// 1:1 보기의 노드 자리다(800 × 600 안 — 서로 겹치지 않는다). 그 밖의 노드는 화면 밖이다.
constexpr Vec2 MenuPlaceParamA{64, 64};
constexpr Vec2 MenuPlaceParamB{64, 224};
constexpr Vec2 MenuPlaceAdd{384, 64};
constexpr Vec2 MenuFarOrigin{3200, 3200};
constexpr float MenuFarSpacing = 400;
// 노드가 없는 패널 점과 그 격자 맞춤 자리다(1:1 보기 — 16 격자, 반올림).
constexpr Vec2 MenuEmptyPoint{700, 560};
constexpr Vec2 MenuEmptySnapped{704, 560};

Vec2 MenuPlace(Guid node, usize index) noexcept {
    if (node == SampleParamA) {
        return MenuPlaceParamA;
    }

    if (node == SampleParamB) {
        return MenuPlaceParamB;
    }

    if (node == SampleAdd) {
        return MenuPlaceAdd;
    }

    return {MenuFarOrigin.x + MenuFarSpacing * static_cast<float>(index), MenuFarOrigin.y};
}

// 캔버스를 감싼 모델(제목·거부·읽기 전용 시험)로 연다. 문맥 메뉴 처리기는 떼어 내장 메뉴가 열린다.
struct MenuCanvasBench {
    MenuCanvasBench() noexcept {
        ok = Setup();
    }

    bool Setup() noexcept {
        usize index = 0;
        for (NodeLayout& layout : bench.sample.layout.graphs[0].nodes) {
            layout.position = MenuPlace(layout.node, index++);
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

    bool RightClick(Vec2 at) noexcept {
        return bench.Pointer(PointerEventType::Down, at, input::MouseButton::Right) &&
               bench.Pointer(PointerEventType::Up, at, input::MouseButton::Right) && bench.Paint();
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

    bool Key(input::Key key, bool down) noexcept {
        return static_cast<bool>(bench.app.RouteKey(0, down ? input::InputEvent::KeyDown(key)
                                                            : input::InputEvent::KeyUp(key)));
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

    // 열린 메뉴에서 이름이 name인 항목을 실행한다.
    bool Choose(StringView name) noexcept {
        GraphActionMenu* menu = bench.canvas->OpenedActionMenu();
        if (menu == nullptr) {
            return false;
        }

        for (usize index = 0; index < menu->EntryCount(); ++index) {
            if (menu->EntryAt(index).displayName == name) {
                return menu->ChooseEntry(index) && bench.Paint();
            }
        }

        return false;
    }

    Array<Guid> NodeIds() noexcept {
        Array<Guid> ids(bench.env.allocator);
        auto read = bench.model->Read();
        if (read) {
            for (const GraphNode& node : read.Value().Document().graphs[0].nodes) {
                (void)ids.TryPushBack(node.id);
            }
        }

        return ids;
    }

    Optional<Vec2> NodePosition(Guid node) noexcept {
        auto read = bench.model->Read();
        if (!read) {
            return {};
        }

        for (const NodeLayout& layout : read.Value().Layout().graphs[0].nodes) {
            if (layout.node == node) {
                return layout.position;
            }
        }

        return {};
    }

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

    CanvasBench bench;
    SharedPtr<GraphForwardingModel> model;
    bool ok = false;
};

// before에 없는 첫 노드 id다(없으면 0 Guid).
Guid AddedNode(MenuCanvasBench& menu, Span<const Guid> before) noexcept {
    const Array<Guid> after = menu.NodeIds();
    for (const Guid& id : after) {
        bool known = false;
        for (const Guid& old : before) {
            known = known || old == id;
        }

        if (!known) {
            return id;
        }
    }

    return Guid{};
}

TEST(GraphView_CanvasMenuRightClick) {
    MenuCanvasBench menu;
    REQUIRE(menu.ok);
    GraphCanvas& canvas = menu.Canvas();
    const TestEnv& env = menu.bench.env;
    const Array<Guid> before = menu.NodeIds();

    // 빈 곳 오른쪽 클릭은 그 점에 메뉴를 연다(초점은 검색 상자).
    REQUIRE(menu.RightClick(MenuEmptyPoint));
    REQUIRE(canvas.ActionMenuOpen());
    GraphActionMenu* opened = canvas.OpenedActionMenu();
    REQUIRE(opened != nullptr);
    CHECK(opened->ShownEntryCount() >= 1);

    // 검색 → Enter와 같은 길로 고른다: 노드는 격자에 맞춘 자리에 생기고 선택되고 undo 하나다.
    REQUIRE(opened->SetSearch("add"));
    REQUIRE(opened->SelectedEntry());
    CHECK(opened->EntryAt(*opened->SelectedEntry()).displayName == "Add");
    REQUIRE(opened->Confirm());
    REQUIRE(menu.bench.Paint());
    CHECK(!canvas.ActionMenuOpen());
    CHECK(menu.model->executes == 1);
    CHECK(menu.model->lastTitle.View() == "Add Node");
    const Guid added = AddedNode(menu, before.View());
    REQUIRE(!(added == Guid{}));
    const Optional<Vec2> place = menu.NodePosition(added);
    REQUIRE(place);
    CHECK(*place == MenuEmptySnapped);
    REQUIRE(canvas.Selection().Count() == 1);
    CHECK(canvas.Selection().Contains(added));
    {
        auto read = menu.bench.model->Read();
        REQUIRE(read);
        bool typed = false;
        for (const GraphNode& node : read.Value().Document().graphs[0].nodes) {
            typed = typed || (node.id == added && node.type == env.typeAdd);
        }

        CHECK(typed);
    }

    REQUIRE(menu.model->Undo().IsSuccess());
    CHECK(!menu.model->CanUndo());
    REQUIRE(menu.bench.Paint());
    CHECK(AddedNode(menu, before.View()) == Guid{});

    // 노드 위 오른쪽 클릭은 노드 생성 메뉴가 아니다(노드 문맥 메뉴는 NG5e2).
    const GraphNodeElement* add = canvas.FindNodeElement(SampleAdd);
    REQUIRE(add != nullptr);
    REQUIRE(menu.RightClick(canvas.View().GraphToPanel(add->GraphPosition() + Vec2(12, 6))));
    CHECK(!canvas.ActionMenuOpen());
}

TEST(GraphView_CanvasMenuConnectionDrop) {
    MenuCanvasBench menu;
    REQUIRE(menu.ok);
    GraphCanvas& canvas = menu.Canvas();
    const TestEnv& env = menu.bench.env;
    const Array<Guid> before = menu.NodeIds();
    const Vec2 from = menu.Pin(SampleParamB, PinDirection::Output, env.pinValue);

    // 내장 메뉴가 있으면 빈 곳 위 피드백은 "새 노드"다.
    REQUIRE(menu.Down(from));
    REQUIRE(menu.Move(MenuEmptyPoint));
    REQUIRE(canvas.ConnectFeedbackCount() == 1);
    CHECK(canvas.ConnectFeedbackText(0).SourcePattern() == "Place a new node.");
    REQUIRE(menu.Up(MenuEmptyPoint));
    REQUIRE(canvas.ActionMenuOpen());

    // 고르면 새 노드의 첫 Make 핀과 잇는다(UE AutowireNewNode) — undo 하나다.
    REQUIRE(menu.Choose("Add"));
    CHECK(!canvas.ActionMenuOpen());
    const Guid added = AddedNode(menu, before.View());
    REQUIRE(!(added == Guid{}));
    CHECK(menu.HasEdge(SampleParamB, env.pinValue, added, env.pinA));
    const Optional<Vec2> place = menu.NodePosition(added);
    REQUIRE(place);
    CHECK(*place == MenuEmptySnapped);
    CHECK(canvas.Selection().Contains(added));
    REQUIRE(menu.model->Undo().IsSuccess());
    CHECK(!menu.model->CanUndo());
}

TEST(GraphView_CanvasMenuMoveDrop) {
    MenuCanvasBench menu;
    REQUIRE(menu.ok);
    GraphCanvas& canvas = menu.Canvas();
    const TestEnv& env = menu.bench.env;
    const Array<Guid> before = menu.NodeIds();
    REQUIRE(menu.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));

    // Ctrl 옮기기를 핀 밖에 놓으면 끊기를 commit한 뒤 건너편 핀(Add.A)으로 메뉴를 연다(GD-V41).
    REQUIRE(menu.Key(input::Key::LeftControl, true));
    REQUIRE(menu.Down(menu.Pin(SampleParamA, PinDirection::Output, env.pinValue)));
    REQUIRE(menu.Key(input::Key::LeftControl, false));
    REQUIRE(menu.Move(MenuEmptyPoint));
    REQUIRE(menu.Up(MenuEmptyPoint));
    CHECK(!menu.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));
    REQUIRE(canvas.ActionMenuOpen());
    REQUIRE(menu.Choose("Add"));
    const Guid added = AddedNode(menu, before.View());
    REQUIRE(!(added == Guid{}));
    CHECK(menu.HasEdge(added, env.pinResult, SampleAdd, env.pinA));
    // 끊기와 더하기는 undo 둘이다.
    REQUIRE(menu.model->Undo().IsSuccess());
    REQUIRE(menu.model->Undo().IsSuccess());
    CHECK(menu.HasEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA));
}

TEST(GraphView_CanvasMenuReadOnlyAndHandlers) {
    MenuCanvasBench menu;
    REQUIRE(menu.ok);
    GraphCanvas& canvas = menu.Canvas();
    const TestEnv& env = menu.bench.env;

    // 읽기 전용이면 열지 않고 "새 노드" 피드백도 없다.
    menu.model->readOnly = true;
    REQUIRE(menu.RightClick(MenuEmptyPoint));
    CHECK(!canvas.ActionMenuOpen());
    CHECK(!canvas.OpenActionMenu(Vec2(0, 0), {}));
    menu.model->readOnly = false;

    // 처리기가 있으면 메뉴 대신 처리기다(호스트 대체).
    uint32 contexts = 0;
    uint32 drops = 0;
    canvas.SetOnContextMenu(GraphCanvas::ContextMenuHandler::CreateLambda(
        [&contexts](const GraphContextMenuContext& context) noexcept {
            (void)context;
            ++contexts;
        }));
    canvas.SetOnConnectionDrop(GraphCanvas::ConnectionDropHandler::CreateLambda(
        [&drops](Vec2 graphPoint, Span<const GraphPinRef> pins) noexcept {
            (void)graphPoint;
            (void)pins;
            ++drops;
        }));
    REQUIRE(menu.RightClick(MenuEmptyPoint));
    CHECK(contexts == 1);
    CHECK(!canvas.ActionMenuOpen());
    REQUIRE(menu.Down(menu.Pin(SampleParamB, PinDirection::Output, env.pinValue)));
    REQUIRE(menu.Move(MenuEmptyPoint));
    REQUIRE(menu.Up(MenuEmptyPoint));
    CHECK(drops == 1);
    CHECK(!canvas.ActionMenuOpen());
}

TEST(GraphView_CanvasMenuClosesAndFails) {
    MenuCanvasBench menu;
    REQUIRE(menu.ok);
    GraphCanvas& canvas = menu.Canvas();
    const TestEnv& env = menu.bench.env;

    // 열린 동안 남의 변경이 오면 닫는다 — 등록표 변경(항목 문자열이 빌린 서술이 바뀔 수 있다)은
    // 모델 호출이 낸 묶음이 아니다.
    REQUIRE(canvas.OpenActionMenu(Vec2(704, 560), {}));
    REQUIRE(menu.bench.Paint());
    REQUIRE(canvas.ActionMenuOpen());
    NodeTypeDescriptor late;
    late.type = menu.bench.env.Intern("Test.MenuLate");
    late.menu.displayName = "Late";
    REQUIRE(menu.bench.env.registry.RegisterNodeType(env.domain, late, ModuleLease()));
    REQUIRE(menu.bench.Paint());
    CHECK(!canvas.ActionMenuOpen());

    // 같은 모델을 거친 자기 변경(캔버스 옮기기 — 호스트 Undo와 같은 길)도 닫는다.
    REQUIRE(canvas.OpenActionMenu(Vec2(704, 560), {}));
    REQUIRE(menu.bench.Paint());
    REQUIRE(canvas.ActionMenuOpen());
    const Guid nudged[] = {SampleAdd};
    canvas.SetSelection(nudged);
    REQUIRE(canvas.NudgeSelection(Vec2(16, 0)).IsSuccess());
    CHECK(!canvas.ActionMenuOpen());
    canvas.ClearSelection();

    // Execute 실패는 원인과 Warning이고 문서는 그대로다.
    GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    const Array<Guid> before = menu.NodeIds();
    menu.model->refuseExecutes = true;
    REQUIRE(menu.RightClick(MenuEmptyPoint));
    REQUIRE(canvas.ActionMenuOpen());
    REQUIRE(menu.Choose("Add"));
    CHECK(!canvas.ActionMenuOpen());
    CHECK(AddedNode(menu, before.View()) == Guid{});
    CHECK(logs.Count(LogLevel::Warning,
                     "A graph canvas could not run node menu entry '{Name}' ({Issue}, reason "
                     "{Reason} at command {Command}, {Error}); the graph is unchanged") == 1);
    CHECK(canvas.Selection().Count() == 0);
}

TEST(GraphView_CanvasMenuWireAndEnterKey) {
    MenuCanvasBench menu;
    REQUIRE(menu.ok);
    GraphCanvas& canvas = menu.Canvas();
    const TestEnv& env = menu.bench.env;
    const Array<Guid> before = menu.NodeIds();

    // 연결선 위 오른쪽 클릭도 메뉴를 연다(빈 곳과 같다 — 노드·핀 위는 NG5e2 문맥 메뉴 자리). 대칭
    // 곡선이라 두 끝 가운데가 선 위다.
    const Optional<Vec2> from =
        canvas.PinEndpoint(GraphPinRef{SampleParamA, env.pinValue, PinDirection::Output});
    const Optional<Vec2> to =
        canvas.PinEndpoint(GraphPinRef{SampleAdd, env.pinA, PinDirection::Input});
    REQUIRE(from);
    REQUIRE(to);
    const Vec2 middle = (*from + *to) * 0.5f;
    REQUIRE(canvas.HitTestGraph(middle).kind == GraphHitKind::Wire);
    REQUIRE(menu.RightClick(middle));
    REQUIRE(canvas.ActionMenuOpen());

    // 실제 키 길: 초점은 검색 상자이고 Enter가 검색 상자 commit → 메뉴 실행 → 메뉴 닫기다(검색 상자
    // 키 처리 안에서 메뉴가 닫힌다).
    GraphActionMenu* opened = canvas.OpenedActionMenu();
    REQUIRE(opened != nullptr);
    REQUIRE(opened->SetSearch("add"));
    REQUIRE(menu.bench.Paint());
    REQUIRE(menu.Key(input::Key::Enter, true));
    (void)menu.Key(input::Key::Enter, false);
    REQUIRE(menu.bench.Paint());
    CHECK(!canvas.ActionMenuOpen());
    CHECK(menu.model->executes == 1);
    const Guid added = AddedNode(menu, before.View());
    REQUIRE(!(added == Guid{}));
    CHECK(canvas.Selection().Contains(added));
}

TEST(GraphView_CanvasConnectDomainReason) {
    MenuCanvasBench menu;
    REQUIRE(menu.ok);
    GraphCanvas& canvas = menu.Canvas();
    TestEnv& env = menu.bench.env;

    // schema가 사유와 함께 거부하면 피드백 줄은 그 문구다(GD-V50 — 캔버스 줄 문구 표).
    env.schema.connect = TestConnect::DenyWithReason;
    REQUIRE(menu.Down(menu.Pin(SampleParamB, PinDirection::Output, env.pinValue)));
    REQUIRE(menu.Move(menu.Pin(SampleAdd, PinDirection::Input, env.pinB)));
    REQUIRE(canvas.ConnectFeedbackCount() == 1);
    CHECK(canvas.ConnectFeedbackText(0).SourcePattern() == TestDenyReasonMessage);
    REQUIRE(menu.Up(menu.Pin(SampleAdd, PinDirection::Input, env.pinB)));
    CHECK(!menu.HasEdge(SampleParamB, env.pinValue, SampleAdd, env.pinB));
    env.schema.connect = TestConnect::Default;
}

} // namespace graph_canvas_menu_tests_file
