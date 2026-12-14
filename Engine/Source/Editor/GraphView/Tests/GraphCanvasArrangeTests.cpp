#include "../Private/GraphGestureRules.h"
#include "GraphCanvasTestBench.h"
#include "GraphForwardingModel.h"
#include "GraphViewTestLogs.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <GraphView/GraphEditorCommandIds.h>
#include <GraphView/GraphEditorCommands.h>
#include <GraphView/GraphNodeElement.h>
#include <Localization/Text.h>
#include <Localization/TextContext.h>
#include <NodeGraphTools/GraphAutoLayout.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <UiCore/KeyChord.h>
#include <UiFramework/Menus/MenuHeading.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Text/TextLabel.h>

#include <initializer_list>

// 캔버스 노드 정리 시험이다(Docs/Design/NodeGraph 11.4.9절 NG6a GD-V81–GD-V87): 명령 정의(id·
// 단축키·범주), 정렬 단축키와 undo, 노드 메뉴 Alignment 하위 메뉴(묶음 셋·기준 노드), 분배·쌓기
// 간격, 켜짐(선택 수·읽기 전용·몸짓 중·모델 없음), 곧게 펴기(선택 연결·마우스 아래 핀·재경유 핀
// 제외·핀 메뉴 연결마다), 자동 배치(전체·선택만·하나·변화 없음·측정 전), 상하류 선택(알림 하나·
// 읽기 전용).

using namespace rocks;

namespace graph_canvas_arrange_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::CommandIssue;
using editor::CommandStatus;
using editor::GraphCanvas;
using editor::GraphEditResult;
using editor::GraphNodeElement;
using editor::GraphPinRef;
using editor::GraphViewTransform;
using editor::test::CanvasBench;
using editor::test::GraphForwardingModel;
using editor::test::GraphViewTestLogs;
using ui::PointerEventType;

// 1:1 보기(800 × 600) 안 노드 자리다(서로 겹치지 않는다). 그 밖의 노드는 화면 밖에 늘어놓는다.
constexpr Vec2 ArrangePlaceParamA{64, 96};
constexpr Vec2 ArrangePlaceParamB{64, 224};
constexpr Vec2 ArrangePlaceAdd{384, 64};
constexpr Vec2 ArrangePlaceReroute{240, 400};
constexpr Vec2 ArrangeFarOrigin{3200, 3200};
constexpr float ArrangeFarSpacing = 400;
// 위치 비교 허용 오차다(정렬 계산이 float 합을 거친다).
constexpr float ArrangeTolerance = 0.01f;

constexpr StringView ArrangeMeasureLog =
    "A graph canvas cannot arrange graph node {Node} before it is measured";
constexpr StringView ArrangeReadOnlyLog = "A graph canvas cannot {Action} in a read-only graph";

Vec2 ArrangePlace(Guid node, usize index) noexcept {
    if (node == SampleParamA) {
        return ArrangePlaceParamA;
    }

    if (node == SampleParamB) {
        return ArrangePlaceParamB;
    }

    if (node == SampleAdd) {
        return ArrangePlaceAdd;
    }

    if (node == SampleReroute) {
        return ArrangePlaceReroute;
    }

    return {ArrangeFarOrigin.x + ArrangeFarSpacing * static_cast<float>(index), ArrangeFarOrigin.y};
}

bool ArrangeNear(float a, float b) noexcept {
    return math::Abs(a - b) <= ArrangeTolerance;
}

// 표본 캔버스를 전달 모델(제목·실행 수·읽기 전용)로 연다.
struct ArrangeBench {
    explicit ArrangeBench(bool readOnly = false) noexcept {
        ok = Setup(readOnly);
    }

    bool Setup(bool readOnly) noexcept {
        usize index = 0;
        for (NodeLayout& layout : bench.sample.layout.graphs[0].nodes) {
            layout.position = ArrangePlace(layout.node, index++);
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

    bool Key(input::Key key, bool shift = false, bool alt = false, bool control = false) noexcept {
        const ui::KeyChord chord{.key = key, .shift = shift, .control = control, .alt = alt};
        return bench.canvas->SendKey(0, input::InputEvent::KeyDown(key), chord).IsHandled() &&
               bench.Paint();
    }

    void Select(std::initializer_list<Guid> nodes) noexcept {
        Array<Guid> list(bench.env.allocator);
        for (const Guid& node : nodes) {
            (void)list.TryPushBack(Guid(node));
        }

        bench.canvas->SetSelection(list.View());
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

    Box2<float> Bounds(Guid node) noexcept {
        const Optional<Box2<float>> bounds = bench.canvas->NodeBounds(node);
        return bounds ? *bounds : Box2<float>({-1, -1}, {-1, -1});
    }

    Vec2 Position(Guid node) noexcept {
        return Bounds(node).min;
    }

    // node의 direction 핀 key 연결선 끝점이다(그래프 좌표 — 없으면 (-1, -1)).
    Vec2 Endpoint(Guid node, PinDirection direction, Name key) noexcept {
        const GraphNodeElement* element = bench.canvas->FindNodeElement(node);
        if (element == nullptr) {
            return {-1, -1};
        }

        const bool input = direction == PinDirection::Input;
        const auto& pins = input ? element->Content().inputs : element->Content().outputs;
        const auto& rows = input ? element->Layout().inputs : element->Layout().outputs;
        for (usize index = 0; index < pins.Size() && index < rows.Size(); ++index) {
            if (pins[index].key == key) {
                return element->GraphPosition() + rows[index].endpoint;
            }
        }

        return {-1, -1};
    }

    // node의 direction 핀 key 위젯 가운데 패널 점이다(없으면 (-1, -1)).
    Vec2 PinPoint(Guid node, PinDirection direction, Name key) noexcept {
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

    bool MoveTo(Vec2 at) noexcept {
        return bench.Pointer(PointerEventType::Move, at, input::MouseButton::Left) && bench.Paint();
    }

    static Array<ui::MenuRow*> PanelRows(ui::MenuPanel& panel, Allocator& allocator) noexcept {
        Array<ui::MenuRow*> rows(allocator);
        for (usize index = 0; index < panel.ChildCount(); ++index) {
            ui::Element* child = panel.ChildAt(index);
            if (child != nullptr && child->IsA<ui::MenuRow>()) {
                (void)rows.TryPushBack(&ui::StaticElementCast<ui::MenuRow>(*child));
            }
        }

        return rows;
    }

    ui::MenuRow* Row(StringView label) noexcept {
        ui::MenuPanel* panel = bench.canvas->OpenedContextMenu();
        if (panel == nullptr) {
            return nullptr;
        }

        for (ui::MenuRow* row : PanelRows(*panel, bench.env.allocator)) {
            if (row->LabelText() == label) {
                return row;
            }
        }

        return nullptr;
    }

    // row가 연 하위 메뉴 판이다(없으면 null).
    static ui::MenuPanel* SubPanel(ui::MenuRow& row) noexcept {
        ui::Element* content = row.MenuContent();
        return content != nullptr && content->IsA<ui::MenuPanel>()
                   ? &ui::StaticElementCast<ui::MenuPanel>(*content)
                   : nullptr;
    }

    // row 하위 메뉴를 열고 항목들을 돌려준다.
    Array<ui::MenuRow*> OpenSub(ui::MenuRow& row) noexcept {
        if (!row.OpenSubMenuFocused(0) || !bench.Paint() || SubPanel(row) == nullptr) {
            return Array<ui::MenuRow*>(bench.env.allocator);
        }

        return PanelRows(*SubPanel(row), bench.env.allocator);
    }

    // 하위 메뉴 판의 묶음 제목 수다.
    static usize HeadingCount(ui::MenuPanel& panel) noexcept {
        usize count = 0;
        for (usize index = 0; index < panel.ChildCount(); ++index) {
            ui::Element* child = panel.ChildAt(index);
            count += child != nullptr && child->IsA<ui::MenuHeading>() ? 1 : 0;
        }

        return count;
    }

    // row에 chord 단축키 글자가 보이는지다.
    bool ShortcutIs(ui::MenuRow& row, ui::KeyChord chord) noexcept {
        String expected(bench.env.allocator);
        if (!ui::FormatKeyChord(chord, expected)) {
            return false;
        }

        for (usize index = 0; index < row.ChildCount(); ++index) {
            ui::Element* child = row.ChildAt(index);
            if (child != nullptr && child->IsA<ui::TextLabel>() &&
                ui::StaticElementCast<ui::TextLabel>(*child).GetText() == expected.View()) {
                return true;
            }
        }

        return false;
    }

    // prefix 뒤에 node 제목과 " (핀 이름)"을 붙인 이름이다(노드 내용에서 — 구현과 따로 짓는다).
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

    CanvasBench bench;
    SharedPtr<GraphForwardingModel> model;
    bool ok = false;
};

bool ArrangeSnapped(Vec2 position) noexcept {
    const float x = position.x / editor::GraphSnapGridSize;
    const float y = position.y / editor::GraphSnapGridSize;
    return x == platform::PlatformMath::Floor(x) && y == platform::PlatformMath::Floor(y);
}

bool ArrangeOverlap(const Box2<float>& a, const Box2<float>& b) noexcept {
    return a.min.x < b.max.x && b.min.x < a.max.x && a.min.y < b.max.y && b.min.y < a.max.y;
}

// 모듈 정의: 정리 명령 14개가 id 2–15이고 범주 Graph Editor, 단축키는 UE 그대로(정렬 여섯·
// Straighten·Auto Arrange만), 나머지는 없음이다. 자동 배치 격자는 캔버스 snap 격자와 같다.
TEST(GraphView_ArrangeCommandDefinition) {
    CHECK(nodegraph::AutoLayoutSnap == editor::GraphSnapGridSize);
    SystemAllocator allocator;
    ui::CommandSet set(allocator);
    REQUIRE(editor::DefineGraphEditorCommands(set));
    CHECK(set.Commands().Size() == 15);
    struct Expected {
        Guid id;
        uint64 low;
        StringView label;
        ui::KeyChord chord;
    };

    const Expected expected[] = {
        {editor::GraphAlignTopCommand, 2, "Align Top", {.key = input::Key::W, .shift = true}},
        {editor::GraphAlignMiddleCommand,
         3,
         "Align Middle",
         {.key = input::Key::W, .shift = true, .alt = true}},
        {editor::GraphAlignBottomCommand, 4, "Align Bottom", {.key = input::Key::S, .shift = true}},
        {editor::GraphAlignLeftCommand, 5, "Align Left", {.key = input::Key::A, .shift = true}},
        {editor::GraphAlignCenterCommand,
         6,
         "Align Center",
         {.key = input::Key::S, .shift = true, .alt = true}},
        {editor::GraphAlignRightCommand, 7, "Align Right", {.key = input::Key::D, .shift = true}},
        {editor::GraphStraightenCommand, 8, "Straighten Connection(s)", {.key = input::Key::Q}},
        {editor::GraphDistributeHorizontallyCommand, 9, "Distribute Horizontally", {}},
        {editor::GraphDistributeVerticallyCommand, 10, "Distribute Vertically", {}},
        {editor::GraphStackHorizontallyCommand, 11, "Stack Horizontally", {}},
        {editor::GraphStackVerticallyCommand, 12, "Stack Vertically", {}},
        {editor::GraphSelectDownstreamCommand, 13, "Select Downstream Nodes", {}},
        {editor::GraphSelectUpstreamCommand, 14, "Select Upstream Nodes", {}},
        {editor::GraphAutoArrangeCommand,
         15,
         "Auto Arrange",
         {.key = input::Key::Q, .shift = true}},
    };
    for (const Expected& row : expected) {
        CHECK(row.id.high == editor::GraphDeleteAndReconnectCommand.high);
        CHECK(row.id.low == row.low);
        const ui::CommandInfo* info = set.Find(row.id);
        REQUIRE(info != nullptr);
        CHECK(info->label.SourcePattern() == row.label);
        CHECK(info->category.SourcePattern() == "Graph Editor");
        CHECK(info->defaults.primary == row.chord);
        CHECK(info->defaults.secondary == ui::KeyChord{});
    }

    // 셋에 하나만 있어도 빠진 것만 더한다.
    ui::CommandSet partial(allocator);
    REQUIRE(partial.Add(editor::GraphAutoArrangeCommand, Text::FromValue("Mine"),
                        Text::FromValue("Mine"), {}));
    REQUIRE(editor::DefineGraphEditorCommands(partial));
    CHECK(partial.Commands().Size() == 15);
    CHECK(partial.Find(editor::GraphAutoArrangeCommand)->label.SourcePattern() == "Mine");
}

// 정렬 단축키는 편집 하나(제목 = 명령 이름)이고 Ctrl+Z로 되돌린다. 기준 노드가 없으면 Top은 최솟값,
// Right는 최댓값이다.
TEST(GraphView_ArrangeAlignKeys) {
    ArrangeBench arrange;
    REQUIRE(arrange.ok);
    arrange.Select({SampleParamA, SampleParamB, SampleAdd});
    CHECK(arrange.Key(input::Key::W, true));
    CHECK(arrange.model->executes == 1);
    CHECK(arrange.model->lastTitle.View() == "Align Top");
    CHECK(arrange.Position(SampleParamA).y == ArrangePlaceAdd.y);
    CHECK(arrange.Position(SampleParamB).y == ArrangePlaceAdd.y);
    CHECK(arrange.Position(SampleAdd) == ArrangePlaceAdd);
    CHECK(arrange.Key(input::Key::Z, false, false, true));
    CHECK(arrange.Position(SampleParamA) == ArrangePlaceParamA);
    CHECK(arrange.Position(SampleParamB) == ArrangePlaceParamB);

    const float right = arrange.Bounds(SampleAdd).max.x;
    REQUIRE(right > arrange.Bounds(SampleParamA).max.x);
    CHECK(arrange.Key(input::Key::D, true));
    CHECK(arrange.model->lastTitle.View() == "Align Right");
    CHECK(ArrangeNear(arrange.Bounds(SampleParamA).max.x, right));
    CHECK(ArrangeNear(arrange.Bounds(SampleParamB).max.x, right));
    CHECK(arrange.Position(SampleParamA).y == ArrangePlaceParamA.y);

    // 이미 맞았으면 편집이 없다(undo 항목도 없다).
    const uint32 executes = arrange.model->executes;
    CHECK(arrange.Key(input::Key::D, true));
    CHECK(arrange.model->executes == executes);

    // Shift+Alt+W는 가운데 높이다(평균).
    arrange.Select({SampleParamA, SampleParamB});
    const float middle =
        (arrange.Bounds(SampleParamA).Center().y + arrange.Bounds(SampleParamB).Center().y) * 0.5f;
    CHECK(arrange.Key(input::Key::W, true, true));
    CHECK(arrange.model->lastTitle.View() == "Align Middle");
    CHECK(ArrangeNear(arrange.Bounds(SampleParamA).Center().y, middle));
    CHECK(ArrangeNear(arrange.Bounds(SampleParamB).Center().y, middle));
}

// 노드 메뉴 Alignment 하위 메뉴: Align(여섯 + Straighten)·Distribution·Stack 묶음 셋, 단축키 글자,
// 메뉴를 연 노드가 기준이다(Align Top이 그 노드 높이로 맞춘다). Auto Arrange는 Organization이다.
TEST(GraphView_ArrangeAlignmentMenu) {
    ArrangeBench arrange;
    REQUIRE(arrange.ok);
    GraphCanvas& canvas = arrange.Canvas();
    arrange.Select({SampleParamA, SampleParamB, SampleAdd});
    REQUIRE(canvas.OpenNodeContextMenu(SampleParamB, ArrangePlaceParamB));
    REQUIRE(arrange.bench.Paint());
    CHECK(arrange.SelectionIs({SampleParamA, SampleParamB, SampleAdd}));
    ui::MenuRow* alignment = arrange.Row("Alignment");
    REQUIRE(alignment != nullptr);
    CHECK(alignment->HasSubMenu());
    ui::MenuRow* autoArrange = arrange.Row("Auto Arrange");
    REQUIRE(autoArrange != nullptr);
    CHECK(arrange.ShortcutIs(*autoArrange, {.key = input::Key::Q, .shift = true}));
    const Array<ui::MenuRow*> rows = arrange.OpenSub(*alignment);
    const StringView labels[] = {"Align Top",
                                 "Align Middle",
                                 "Align Bottom",
                                 "Align Left",
                                 "Align Center",
                                 "Align Right",
                                 "Straighten Connection(s)",
                                 "Distribute Horizontally",
                                 "Distribute Vertically",
                                 "Stack Horizontally",
                                 "Stack Vertically"};
    REQUIRE(rows.Size() == sizeof(labels) / sizeof(labels[0]));
    for (usize index = 0; index < rows.Size(); ++index) {
        CHECK(rows[index]->LabelText() == labels[index]);
    }

    REQUIRE(ArrangeBench::SubPanel(*alignment) != nullptr);
    CHECK(ArrangeBench::HeadingCount(*ArrangeBench::SubPanel(*alignment)) == 3);
    CHECK(arrange.ShortcutIs(*rows[0], {.key = input::Key::W, .shift = true}));
    CHECK(arrange.ShortcutIs(*rows[6], {.key = input::Key::Q}));
    // 셋 선택이면 분배·쌓기가 켜지고, 선택 연결(ParamA→Add)이 있어 Straighten도 켜진다.
    CHECK(rows[0]->IsEnabled() && rows[6]->IsEnabled() && rows[7]->IsEnabled() &&
          rows[9]->IsEnabled());

    rows[0]->Invoke();
    REQUIRE(arrange.bench.Paint());
    CHECK(arrange.model->lastTitle.View() == "Align Top");
    CHECK(arrange.Position(SampleParamA).y == ArrangePlaceParamB.y);
    CHECK(arrange.Position(SampleAdd).y == ArrangePlaceParamB.y);
    CHECK(arrange.Position(SampleParamB) == ArrangePlaceParamB);

    // 공개 함수의 기준 노드가 선택에 없으면 기준 없이 맞춘다.
    arrange.Select({SampleParamA, SampleReroute});
    REQUIRE(canvas.AlignSelection(GraphAlignment::Left, SampleAdd).IsSuccess());
    REQUIRE(arrange.bench.Paint());
    CHECK(arrange.Position(SampleReroute).x == ArrangePlaceParamA.x);
}

// 분배는 셋 이상, 가운데 노드를 고른 간격으로 놓는다. 쌓기는 세로 16·가로 32 간격이다.
TEST(GraphView_ArrangeDistributeStack) {
    ArrangeBench arrange;
    REQUIRE(arrange.ok);
    GraphCanvas& canvas = arrange.Canvas();
    arrange.Select({SampleParamA, SampleParamB});
    CHECK(!canvas.CanDistributeSelection());
    CHECK(canvas.DistributeSelection(GraphAxis::Vertical).IsSuccess());
    CHECK(arrange.model->executes == 0);

    arrange.Select({SampleParamA, SampleParamB, SampleReroute});
    REQUIRE(canvas.CanDistributeSelection());
    REQUIRE(canvas.DistributeSelection(GraphAxis::Vertical).IsSuccess());
    REQUIRE(arrange.bench.Paint());
    CHECK(arrange.model->lastTitle.View() == "Distribute Vertically");
    const Box2<float> a = arrange.Bounds(SampleParamA);
    const Box2<float> b = arrange.Bounds(SampleParamB);
    const Box2<float> r = arrange.Bounds(SampleReroute);
    CHECK(ArrangeNear(b.min.y - a.max.y, r.min.y - b.max.y));
    CHECK(a.min == ArrangePlaceParamA && r.min == ArrangePlaceReroute);

    // 그리기 없이 이어 불러도 앞 명령 결과 자리에서 계산한다(모델 배치 위치): Align Bottom으로
    // 높이가 같은 ParamA가 ParamB 자리로 내려오고, 쌓기는 같은 높이를 id 순으로 놓아 ParamA가
    // 그 자리에 남는다(낡은 자리를 보면 ParamA가 원래 높이에 남는다).
    arrange.Select({SampleParamA, SampleParamB});
    REQUIRE(
        ArrangeNear(arrange.Bounds(SampleParamA).Size().y, arrange.Bounds(SampleParamB).Size().y));
    const float bottomY = arrange.Position(SampleParamB).y;
    REQUIRE(bottomY > arrange.Position(SampleParamA).y);
    REQUIRE(canvas.AlignSelection(GraphAlignment::Bottom).IsSuccess());
    REQUIRE(canvas.StackSelection(GraphAxis::Vertical).IsSuccess());
    REQUIRE(arrange.bench.Paint());
    CHECK(ArrangeNear(arrange.Position(SampleParamA).y, bottomY));
    CHECK(arrange.model->lastTitle.View() == "Stack Vertically");
    CHECK(ArrangeNear(arrange.Position(SampleParamB).y,
                      arrange.Bounds(SampleParamA).max.y + editor::GraphSnapGridSize));
    CHECK(arrange.Position(SampleParamB).x == ArrangePlaceParamA.x);

    arrange.Select({SampleParamA, SampleAdd});
    REQUIRE(canvas.StackSelection(GraphAxis::Horizontal).IsSuccess());
    REQUIRE(arrange.bench.Paint());
    CHECK(arrange.model->lastTitle.View() == "Stack Horizontally");
    CHECK(ArrangeNear(arrange.Position(SampleAdd).x,
                      arrange.Bounds(SampleParamA).max.x + editor::GraphSnapGridSize * 2));
    CHECK(arrange.Position(SampleAdd).y == arrange.Position(SampleParamA).y);
}

// 켜짐: 선택 하나면 꺼지고, 읽기 전용·몸짓 중·모델 없음이면 위치 명령이 꺼져 키를 넘긴다(공개
// 함수는 거부). 상하류 선택은 읽기 전용에서도 켜진다.
TEST(GraphView_ArrangeEnableStates) {
    {
        ArrangeBench arrange;
        REQUIRE(arrange.ok);
        GraphCanvas& canvas = arrange.Canvas();
        arrange.Select({SampleParamA});
        CHECK(!canvas.CanAlignSelection() && !canvas.CanStackSelection());
        CHECK(!canvas.CanAutoArrange());
        CHECK(canvas.CanSelectConnectedNodes());
        CHECK(!arrange.Key(input::Key::W, true));
        CHECK(canvas.AutoArrange().IsSuccess());
        CHECK(arrange.model->executes == 0);
        canvas.ClearSelection();
        CHECK(canvas.CanAutoArrange());
        CHECK(!canvas.CanSelectConnectedNodes());

        // 몸짓 중(노드 drag)이면 꺼진다.
        arrange.Select({SampleParamA, SampleParamB});
        const GraphNodeElement* element = canvas.FindNodeElement(SampleParamA);
        REQUIRE(element != nullptr);
        const Vec2 grab =
            canvas.View().GraphToPanel(element->GraphPosition() + element->Layout().title.Center());
        REQUIRE(arrange.bench.Pointer(PointerEventType::Down, grab, input::MouseButton::Left));
        REQUIRE(arrange.bench.Pointer(PointerEventType::Move, grab + Vec2{64, 0},
                                      input::MouseButton::Left));
        REQUIRE(canvas.NodeDragOpen());
        CHECK(!canvas.CanAlignSelection() && !canvas.CanAutoArrange());
        CHECK(!arrange.Key(input::Key::W, true));
        const GraphEditResult busy = canvas.AlignSelection(GraphAlignment::Top);
        CHECK(busy.status == CommandStatus::Rejected && busy.issue == CommandIssue::Busy);
        REQUIRE(arrange.bench.Pointer(PointerEventType::Up, grab + Vec2{64, 0},
                                      input::MouseButton::Left));
        CHECK(canvas.CanAlignSelection());

        // 모델이 없으면 NotReady다.
        REQUIRE(canvas.SetModel({}));
        CHECK(!canvas.CanAlignSelection() && !canvas.CanAutoArrange());
        CHECK(!canvas.CanStraightenConnections() && !canvas.CanSelectConnectedNodes());
        const GraphEditResult none = canvas.AutoArrange();
        CHECK(none.status == CommandStatus::Failed && none.error == ErrorCode::NotReady);
        CHECK(!canvas.SelectUpstreamNodes());
    }

    ArrangeBench arrange(true);
    REQUIRE(arrange.ok);
    GraphCanvas& canvas = arrange.Canvas();
    arrange.Select({SampleParamA, SampleParamB, SampleAdd});
    CHECK(!canvas.CanAlignSelection() && !canvas.CanDistributeSelection());
    CHECK(!canvas.CanStackSelection() && !canvas.CanStraightenConnections());
    CHECK(!canvas.CanAutoArrange());
    CHECK(canvas.CanSelectConnectedNodes());
    CHECK(!arrange.Key(input::Key::W, true));
    CHECK(!arrange.Key(input::Key::Q));
    CHECK(!arrange.Key(input::Key::Q, true));
    GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    const GraphEditResult refused = canvas.AutoArrange();
    CHECK(refused.status == CommandStatus::Rejected && refused.issue == CommandIssue::ReadOnly);
    CHECK(logs.Count(LogLevel::Info, ArrangeReadOnlyLog) == 1);
    CHECK(arrange.model->executes == 0);
    CHECK(canvas.SelectDownstreamNodes());
}

// 선택 사이 연결을 곧게 편다(x는 그대로). 선택 연결이 없으면 마우스 아래 핀의 연결 하나이고 핀
// 주인이 기준이다. 연결이 둘인 핀·재경유 핀은 대체에 쓰지 않는다.
TEST(GraphView_ArrangeStraighten) {
    ArrangeBench arrange;
    REQUIRE(arrange.ok);
    GraphCanvas& canvas = arrange.Canvas();
    TestEnv& env = arrange.Env();
    arrange.Select({SampleParamA, SampleAdd});
    REQUIRE(canvas.CanStraightenConnections());
    CHECK(arrange.Key(input::Key::Q));
    CHECK(arrange.model->executes == 1);
    CHECK(arrange.model->lastTitle.View() == "Straighten Connection(s)");
    CHECK(ArrangeNear(arrange.Endpoint(SampleParamA, PinDirection::Output, env.pinValue).y,
                      arrange.Endpoint(SampleAdd, PinDirection::Input, env.pinA).y));
    CHECK(arrange.Position(SampleParamA).x == ArrangePlaceParamA.x);
    CHECK(arrange.Position(SampleAdd).x == ArrangePlaceAdd.x);
    CHECK(arrange.Key(input::Key::Z, false, false, true));
    CHECK(arrange.Position(SampleParamA) == ArrangePlaceParamA);

    // 선택 연결이 없으면(노드 하나) 마우스 아래 Add.A 연결이다 — Add는 그대로, ParamA가 움직인다.
    arrange.Select({SampleAdd});
    REQUIRE(arrange.MoveTo(arrange.PinPoint(SampleAdd, PinDirection::Input, env.pinA)));
    REQUIRE(canvas.HoveredPin());
    REQUIRE(canvas.CanStraightenConnections());
    CHECK(arrange.Key(input::Key::Q));
    CHECK(arrange.Position(SampleAdd) == ArrangePlaceAdd);
    CHECK(arrange.Position(SampleParamA).x == ArrangePlaceParamA.x);
    CHECK(ArrangeNear(arrange.Endpoint(SampleParamA, PinDirection::Output, env.pinValue).y,
                      arrange.Endpoint(SampleAdd, PinDirection::Input, env.pinA).y));

    // 연결이 둘인 ParamA.Value(Add.A·Dynamic.Item1)는 대체 대상이 아니다.
    canvas.ClearSelection();
    REQUIRE(arrange.MoveTo(arrange.PinPoint(SampleParamA, PinDirection::Output, env.pinValue)));
    REQUIRE(canvas.HoveredPin());
    CHECK(!canvas.CanStraightenConnections());
    CHECK(!arrange.Key(input::Key::Q));

    // 재경유 핀도 대체에 쓰지 않는다.
    REQUIRE(arrange.MoveTo(arrange.PinPoint(SampleReroute, PinDirection::Output, env.pinOut)));
    REQUIRE(canvas.HoveredPin());
    CHECK(!canvas.CanStraightenConnections());
    const uint32 executes = arrange.model->executes;
    CHECK(!arrange.Key(input::Key::Q));
    CHECK(arrange.model->executes == executes);
}

// 핀 메뉴 Straighten Connection... 하위 메뉴: 첫 항목은 그 핀의 모든 연결, 이어서 연결마다 상대
// 이름이다. 고른 연결의 상대만 움직인다. 공개 함수에 핀과 닿지 않는 연결은 InvalidArgument다.
TEST(GraphView_ArrangeStraightenPinMenu) {
    ArrangeBench arrange;
    REQUIRE(arrange.ok);
    GraphCanvas& canvas = arrange.Canvas();
    TestEnv& env = arrange.Env();
    const GraphPinRef value{SampleParamA, env.pinValue, PinDirection::Output};
    REQUIRE(canvas.OpenPinContextMenu(value, {0, 0}));
    REQUIRE(arrange.bench.Paint());
    ui::MenuRow* straighten = arrange.Row("Straighten Connection...");
    REQUIRE(straighten != nullptr);
    const Array<ui::MenuRow*> rows = arrange.OpenSub(*straighten);
    REQUIRE(rows.Size() == 3);
    CHECK(rows[0]->LabelText() == "Straighten All Pin Connections");
    const String toAdd =
        arrange.LinkLabel("Straighten Connection to", SampleAdd, PinDirection::Input, env.pinA);
    REQUIRE(!toAdd.View().IsEmpty());
    ui::MenuRow* chosen = nullptr;
    for (ui::MenuRow* row : rows) {
        chosen = row->LabelText() == toAdd.View() ? row : chosen;
    }

    REQUIRE(chosen != nullptr);
    chosen->Invoke();
    REQUIRE(arrange.bench.Paint());
    CHECK(arrange.model->executes == 1);
    CHECK(arrange.Position(SampleParamA) == ArrangePlaceParamA);
    CHECK(arrange.Position(SampleAdd).x == ArrangePlaceAdd.x);
    CHECK(ArrangeNear(arrange.Endpoint(SampleParamA, PinDirection::Output, env.pinValue).y,
                      arrange.Endpoint(SampleAdd, PinDirection::Input, env.pinA).y));

    // 연결 없는 핀은 하위 메뉴가 없다.
    REQUIRE(canvas.OpenPinContextMenu(GraphPinRef{SampleDefaults, env.pinA, PinDirection::Input},
                                      {0, 0}));
    REQUIRE(arrange.bench.Paint());
    CHECK(arrange.Row("Straighten Connection...") == nullptr);
    canvas.CloseContextMenu();

    GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    const GraphEdge other = MakeEdge(SampleParamB, env.pinValue, SampleReroute, env.pinIn);
    const GraphEditResult wrong = canvas.StraightenPinConnections(value, other);
    CHECK(wrong.status == CommandStatus::Failed && wrong.error == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Warning, "A graph canvas was asked to straighten a link that does "
                                        "not touch the given pin of graph node {Node}") == 1);
}

// 자동 배치: 선택이 없으면 그래프 전체(층 순서·격자·겹침 없음), 다시 하면 변화 없음, undo로
// 되돌림. 둘 이상 선택이면 그 노드만 움직인다.
TEST(GraphView_ArrangeAutoArrange) {
    ArrangeBench arrange;
    REQUIRE(arrange.ok);
    GraphCanvas& canvas = arrange.Canvas();
    canvas.ClearSelection();
    REQUIRE(canvas.CanAutoArrange());
    CHECK(arrange.Key(input::Key::Q, true));
    CHECK(arrange.model->executes == 1);
    CHECK(arrange.model->lastTitle.View() == "Auto Arrange");
    const Graph* main = arrange.Main();
    REQUIRE(main != nullptr);
    for (const GraphNode& node : main->nodes) {
        CHECK(ArrangeSnapped(arrange.Position(node.id)));
        for (const GraphNode& other : main->nodes) {
            CHECK(node.id == other.id ||
                  !ArrangeOverlap(arrange.Bounds(node.id), arrange.Bounds(other.id)));
        }
    }

    CHECK(arrange.Position(SampleParamA).x < arrange.Position(SampleAdd).x);
    CHECK(arrange.Position(SampleParamB).x < arrange.Position(SampleReroute).x);
    CHECK(arrange.Position(SampleReroute).x < arrange.Position(SampleAdd).x);
    CHECK(arrange.Position(SampleAdd).x < arrange.Position(SampleToggle).x);
    CHECK(arrange.Position(SampleSequence).x < arrange.Position(SampleStepA).x);

    // 다시 하면 바뀐 자리가 없어 편집이 없다.
    CHECK(canvas.AutoArrange().IsSuccess());
    CHECK(arrange.model->executes == 1);
    CHECK(arrange.Key(input::Key::Z, false, false, true));
    CHECK(arrange.Position(SampleParamA) == ArrangePlaceParamA);

    // 선택만: Sequence·StepA·StepB만 움직인다.
    const Vec2 add = arrange.Position(SampleAdd);
    const Vec2 toggle = arrange.Position(SampleToggle);
    arrange.Select({SampleSequence, SampleStepA, SampleStepB});
    CHECK(arrange.Key(input::Key::Q, true));
    CHECK(arrange.Position(SampleSequence).x < arrange.Position(SampleStepA).x);
    CHECK(arrange.Position(SampleStepA).x == arrange.Position(SampleStepB).x);
    CHECK(!ArrangeOverlap(arrange.Bounds(SampleStepA), arrange.Bounds(SampleStepB)));
    CHECK(arrange.Position(SampleAdd) == add && arrange.Position(SampleToggle) == toggle);
    CHECK(arrange.Position(SampleParamA) == ArrangePlaceParamA);
}

// 측정 전(모델을 바꾼 뒤 첫 배치 전) 노드가 있으면 짐작한 크기로 놓지 않는다(NotReady·Warning).
TEST(GraphView_ArrangeBeforeMeasure) {
    ArrangeBench arrange;
    REQUIRE(arrange.ok);
    GraphCanvas& canvas = arrange.Canvas();
    auto fresh = SharedPtr<GraphForwardingModel>::TryMake(
        arrange.bench.env.allocator, arrange.bench.env.allocator, arrange.bench.model);
    REQUIRE(fresh && fresh.Value()->Listen());
    REQUIRE(canvas.SetModel(SharedPtr<editor::GraphViewModel>(fresh.Value())));
    GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    const GraphEditResult early = canvas.AutoArrange();
    CHECK(early.status == CommandStatus::Failed && early.error == ErrorCode::NotReady);
    CHECK(logs.Count(LogLevel::Warning, ArrangeMeasureLog) == 1);
    CHECK(fresh.Value()->executes == 0);
    REQUIRE(arrange.bench.Paint());
    CHECK(canvas.AutoArrange().IsSuccess());
    CHECK(fresh.Value()->executes == 1);
}

// 상하류 선택은 전이적으로 더하고 선택 알림은 한 번이다. 더할 것이 없으면 false이고 알림이 없다.
// 노드 메뉴 General 항목도 같고, 읽기 전용에서도 된다.
TEST(GraphView_ArrangeSelectConnected) {
    ArrangeBench arrange;
    REQUIRE(arrange.ok);
    GraphCanvas& canvas = arrange.Canvas();
    uint32 changes = 0;
    canvas.SetOnSelectionChanged(
        GraphCanvas::SelectionChangedHandler::CreateLambda([&changes]() noexcept { ++changes; }));
    arrange.Select({SampleAdd});
    changes = 0;
    CHECK(canvas.SelectUpstreamNodes());
    CHECK(changes == 1);
    CHECK(arrange.SelectionIs({SampleAdd, SampleParamA, SampleParamB, SampleReroute}));
    CHECK(!canvas.SelectUpstreamNodes());
    CHECK(changes == 1);

    arrange.Select({SampleAdd});
    changes = 0;
    CHECK(canvas.SelectDownstreamNodes());
    CHECK(changes == 1);
    CHECK(arrange.SelectionIs({SampleAdd, SampleToggle}));
    CHECK(arrange.model->executes == 0);
    canvas.SetOnSelectionChanged({});

    ArrangeBench readOnly(true);
    REQUIRE(readOnly.ok);
    readOnly.Select({SampleSequence});
    REQUIRE(readOnly.Canvas().OpenNodeContextMenu(SampleSequence, {0, 0}));
    REQUIRE(readOnly.bench.Paint());
    ui::MenuRow* downstream = readOnly.Row("Select Downstream Nodes");
    REQUIRE(downstream != nullptr);
    downstream->Invoke();
    REQUIRE(readOnly.bench.Paint());
    CHECK(readOnly.SelectionIs({SampleSequence, SampleStepA, SampleStepB}));
}

} // namespace graph_canvas_arrange_tests_file
