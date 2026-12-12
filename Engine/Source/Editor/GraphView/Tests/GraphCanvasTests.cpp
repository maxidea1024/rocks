#include "../../../Runtime/NodeGraph/Tests/NodeGraphMutatorTestSupport.h"

#include <Core/Math/MathUtility.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphMutatorModel.h>
#include <Localization/Text.h>
#include <TestSupport/Test.h>
#include <UiCore/CursorService.h>
#include <UiCore/InputMetrics.h>
#include <UiFramework/Application/Application.h>

// 그래프 캔버스 시험이다(Docs/Design/NodeGraph 11.4절 NG5a): 창 없는 Application으로 첫 배치의 전체
// 보기, 휠 확대(커서 점 고정·1:1 멈춤·Ctrl로 넘기 — RouteKey), 오른쪽 끌기 pan(capture·놓을 때
// 커서 자리), 문턱 아래 오른쪽 클릭은 pan이 아니고 문맥 메뉴 요청, 그래프 전환과 보기 상태 왕복,
// 지금 그래프가 사라지면(undo) 주 그래프로 돌아감.

using namespace rocks;

namespace graph_canvas_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::GraphCanvas;
using editor::GraphDefaultZoomLevel;
using editor::GraphMutatorModel;
using editor::GraphViewTransform;
using ui::Application;
using ui::Geometry;
using ui::PointerEvent;
using ui::PointerEventType;

namespace {

constexpr Vec2 CanvasViewport{800, 600};
constexpr Guid ExtraGraph = Id(91);
constexpr float Tolerance = 1e-3f;

bool Near(Vec2 a, Vec2 b, float tolerance = Tolerance) noexcept {
    return math::Abs(a.x - b.x) <= tolerance && math::Abs(a.y - b.y) <= tolerance;
}

// 잠금·풀기 호출을 적는 가짜 커서 서비스다.
class CursorProbe final : public ui::CursorService {
public:
    Result<void> LockPointer(Vec2 at) noexcept override {
        (void)at;
        ++locks;
        return Result<void>::Success();
    }

    void UnlockPointer(Vec2 releaseAt) noexcept override {
        ++unlocks;
        releasedAt = releaseAt;
    }

    int locks = 0;
    int unlocks = 0;
    Vec2 releasedAt{};
};

struct CanvasBench {
    CanvasBench() noexcept : sample(env), ids(TestIdSeed, Id(0xCA7A5)), app(env.allocator) {
    }

    bool Make() noexcept {
        if (!env.ready || !sample.ok) {
            return false;
        }

        auto made = GraphMutatorModel::TryMake(env.allocator, sample.document, sample.layout,
                                               env.registry, ids);
        auto element = SharedPtr<GraphCanvas>::TryMake(env.allocator, env.allocator);
        if (!made || !element) {
            return false;
        }

        model = made.Value();
        canvas = element.Value();
        if (!canvas->SetModel(model)) {
            return false;
        }

        canvas->SetOnViewChanged(GraphCanvas::ViewChangedHandler::CreateLambda(
            [this](const GraphViewTransform& view) noexcept {
                (void)view;
                ++viewChanges;
            }));
        canvas->SetOnContextMenu(
            GraphCanvas::ContextMenuHandler::CreateLambda([this](Vec2 graphPoint) noexcept {
                ++menus;
                menuPoint = graphPoint;
            }));
        app.SetRoot(canvas);
        return Paint();
    }

    bool Paint() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root(CanvasViewport, {}), 1));
    }

    bool Pointer(PointerEventType type, Vec2 at, input::MouseButton button,
                 float wheel = 0) noexcept {
        PointerEvent event{type, at};
        event.button = button;
        event.wheel = wheel;
        return static_cast<bool>(app.RoutePointer(event));
    }

    bool Wheel(Vec2 at, float wheel) noexcept {
        return Pointer(PointerEventType::Wheel, at, input::MouseButton::Left, wheel);
    }

    TestEnv env;
    Sample sample;
    SeededGraphIdSource ids;
    SharedPtr<GraphMutatorModel> model;
    SharedPtr<GraphCanvas> canvas;
    Application app;
    uint32 viewChanges = 0;
    uint32 menus = 0;
    Vec2 menuPoint{};
};

} // namespace

// 첫 배치에서 주 그래프 전체 보기: 표본 주 그래프 노드(x 100–210, y −20)와 주석 상자(0, 0 — 400 ×
// 200)의 합은 여백을 더해 450 × 270이라 1:1에 들어가고 가운데(200, 90)가 패널 가운데다. 격자선이
// 있다.
TEST(GraphView_CanvasFitsOnFirstArrange) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    CHECK(canvas.Graph() == SampleMain);
    CHECK(canvas.View().zoomLevel == GraphDefaultZoomLevel);
    CHECK(Near(canvas.View().Center(CanvasViewport), {200, 90}));
    CHECK(!canvas.GridLines().IsEmpty());
    CHECK(bench.viewChanges == 1);
}

// 휠: 커서 아래 그래프 점이 제자리이고, 1:1에서 Ctrl 없이 오르지 않으며 Ctrl을 누르면 넘는다.
TEST(GraphView_CanvasWheelZoom) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    const Vec2 cursor{200, 150};
    const Vec2 grabbed = canvas.View().PanelToGraph(cursor);

    REQUIRE(bench.Wheel(cursor, -1));
    CHECK(canvas.View().zoomLevel == GraphDefaultZoomLevel - 1);
    CHECK(Near(canvas.View().PanelToGraph(cursor), grabbed));
    REQUIRE(bench.Wheel(cursor, 0.2f));
    CHECK(canvas.View().zoomLevel == GraphDefaultZoomLevel);
    REQUIRE(bench.Wheel(cursor, 1));
    CHECK(canvas.View().zoomLevel == GraphDefaultZoomLevel);

    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl)));
    REQUIRE(bench.Wheel(cursor, 1));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl)));
    CHECK(canvas.View().zoomLevel == GraphDefaultZoomLevel + 1);
    CHECK(Near(canvas.View().PanelToGraph(cursor), grabbed));
    // 1:1 위에서는 Ctrl 없이 자유롭다.
    REQUIRE(bench.Wheel(cursor, 2));
    CHECK(canvas.View().zoomLevel == GraphDefaultZoomLevel + 3);
    REQUIRE(bench.Paint());
}

// 오른쪽 끌기: 그래프가 커서를 따라가고(1:1에서 30, 10 px), 놓으면 capture를 풀며 커서를 누른
// 그래프 점의 지금 자리에 둔다. 문맥 메뉴는 없다.
TEST(GraphView_CanvasRightDragPans) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    const GraphViewTransform before = canvas.View();
    const Vec2 press{100, 100};
    const Vec2 grabbed = before.PanelToGraph(press);

    REQUIRE(bench.Pointer(PointerEventType::Down, press, input::MouseButton::Right));
    CHECK(canvas.Panning());
    REQUIRE(bench.Pointer(PointerEventType::Move, {115, 104}, input::MouseButton::Right));
    REQUIRE(bench.Pointer(PointerEventType::Move, {130, 110}, input::MouseButton::Right));
    CHECK(Near(canvas.View().GraphToPanel(grabbed), {130, 110}));
    REQUIRE(bench.Pointer(PointerEventType::Up, {130, 110}, input::MouseButton::Right));
    CHECK(!canvas.Panning());
    CHECK(bench.menus == 0);
    REQUIRE(bench.Paint());
}

// 문턱 아래 오른쪽 클릭은 pan이 아니고 문맥 메뉴 요청이다(누른 그래프 점).
TEST(GraphView_CanvasRightClickRequestsMenu) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    const GraphViewTransform before = canvas.View();
    const Vec2 press{300, 200};

    REQUIRE(bench.Pointer(PointerEventType::Down, press, input::MouseButton::Right));
    REQUIRE(bench.Pointer(PointerEventType::Up, press, input::MouseButton::Right));
    CHECK(bench.menus == 1);
    CHECK(Near(bench.menuPoint, before.PanelToGraph(press)));
    CHECK(canvas.View() == before);

    // 문턱보다 크게 움직이면 메뉴가 아니다.
    REQUIRE(bench.Pointer(PointerEventType::Down, press, input::MouseButton::Right));
    REQUIRE(bench.Pointer(PointerEventType::Move, {press.x + ui::PointerDragThreshold + 2, press.y},
                          input::MouseButton::Right));
    REQUIRE(bench.Pointer(PointerEventType::Up, {press.x + ui::PointerDragThreshold + 2, press.y},
                          input::MouseButton::Right));
    CHECK(bench.menus == 1);
    CHECK(!(canvas.View() == before));
}

// 그래프 전환: 처음 보는 하위 그래프는 전체 보기, 돌아오면 보던 자리. 없는 그래프는 NotFound.
TEST(GraphView_CanvasSwitchGraphKeepsViews) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    REQUIRE(bench.Wheel({50, 60}, -3));
    const GraphViewTransform mainView = canvas.View();

    REQUIRE(canvas.SetGraph(SampleCollapsed));
    REQUIRE(bench.Paint());
    CHECK(canvas.Graph() == SampleCollapsed);
    CHECK(canvas.View().zoomLevel == GraphDefaultZoomLevel);
    // 하위 그래프 노드(x 300–320)의 가운데다.
    CHECK(Near(canvas.View().Center(CanvasViewport), {310, -20}));

    REQUIRE(canvas.SetGraph(SampleMain));
    CHECK(canvas.View() == mainView);
    auto missing = canvas.SetGraph(Id(4242));
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
    CHECK(canvas.Graph() == SampleMain);
}

// 맞추기 전의 보기: 배치 전에 정한 보기(SetView)가 대기 중인 전체 보기보다 앞서고, 배치 전에 떠난
// 그래프는 보기를 저장하지 않아 다시 오면 전체 보기다.
TEST(GraphView_CanvasPendingFitYields) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    GraphViewTransform chosen;
    chosen.viewOffset = {-40, -70};
    chosen.zoomLevel = GraphDefaultZoomLevel - 2;

    REQUIRE(canvas.SetGraph(SampleCollapsed));
    canvas.SetView(chosen);
    REQUIRE(bench.Paint());
    CHECK(canvas.View() == chosen);

    // 맞추기 전에 떠났다가 돌아온다.
    REQUIRE(canvas.SetGraph(SampleMain));
    REQUIRE(bench.Paint());
    GraphCommandList list(bench.env.allocator);
    REQUIRE(list.AddGraph(ExtraGraph, GraphRole::DomainDefined, 1, "Sub"));
    REQUIRE(list.AddNode(ExtraGraph, MakeNode(bench.env, Id(92), bench.env.typeAdd),
                         MakeLayout(bench.env, Id(92), 1000, 500)));
    REQUIRE(bench.model->Execute(list, Text::FromValue("Add Graph")).IsSuccess());
    REQUIRE(canvas.SetGraph(ExtraGraph));
    REQUIRE(canvas.SetGraph(SampleMain));
    REQUIRE(canvas.SetGraph(ExtraGraph));
    REQUIRE(bench.Paint());
    CHECK(canvas.View().zoomLevel == GraphDefaultZoomLevel);
    CHECK(Near(canvas.View().Center(CanvasViewport), {1000, 500}));
}

// 끈 뒤 놓으면 커서 서비스가 누른 그래프 점의 지금 패널 자리(창 좌표)로 커서를 돌린다.
TEST(GraphView_CanvasPanReleasesCursorAtGrabbedPoint) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    auto cursor = SharedPtr<CursorProbe>::TryMake(bench.env.allocator);
    REQUIRE(cursor && bench.app.SetCursorService(cursor.Value()));
    GraphCanvas& canvas = *bench.canvas;
    const Vec2 press{100, 100};
    const Vec2 grabbed = canvas.View().PanelToGraph(press);

    REQUIRE(bench.Pointer(PointerEventType::Down, press, input::MouseButton::Right));
    CHECK(cursor.Value()->locks == 1);
    PointerEvent relative{.type = PointerEventType::Move, .position = press};
    relative.hasDelta = true;
    relative.delta = {30, 10};
    REQUIRE(bench.app.RoutePointer(relative));
    REQUIRE(bench.Pointer(PointerEventType::Up, press, input::MouseButton::Right));
    CHECK(Near(canvas.View().GraphToPanel(grabbed), {130, 110}));
    CHECK(cursor.Value()->unlocks == 1 && Near(cursor.Value()->releasedAt, {130, 110}));

    // 패널 밖으로 밀린 점은 패널 가장자리로 자른다.
    REQUIRE(bench.Pointer(PointerEventType::Down, press, input::MouseButton::Right));
    relative.delta = {-400, 0};
    REQUIRE(bench.app.RoutePointer(relative));
    REQUIRE(bench.Pointer(PointerEventType::Up, press, input::MouseButton::Right));
    CHECK(cursor.Value()->unlocks == 2 && Near(cursor.Value()->releasedAt, {0, 100}));
    bench.app.Shutdown();
}

// 보던 그래프가 문서에서 사라지면(더한 그래프의 undo) 다음 배치에서 주 그래프로 돌아간다.
TEST(GraphView_CanvasReturnsWhenGraphRemoved) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    GraphCommandList list(bench.env.allocator);
    REQUIRE(list.AddGraph(ExtraGraph, GraphRole::DomainDefined, 1, "Sub"));
    REQUIRE(bench.model->Execute(list, Text::FromValue("Add Graph")).IsSuccess());
    REQUIRE(canvas.SetGraph(ExtraGraph));
    REQUIRE(bench.Paint());
    CHECK(canvas.Graph() == ExtraGraph);

    REQUIRE(bench.model->Undo().IsSuccess());
    REQUIRE(bench.Paint());
    CHECK(canvas.Graph() == SampleMain);
}

} // namespace graph_canvas_tests_file
