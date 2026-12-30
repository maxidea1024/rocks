#include "GraphCanvasTestBench.h"
#include "GraphForwardingModel.h"

#include <Core/Memory/SystemAllocator.h>
#include <GraphView/GraphEditorCommandIds.h>
#include <GraphView/GraphEditorCommands.h>
#include <Input/InputTypes.h>
#include <TestSupport/Test.h>
#include <UiCore/KeyChord.h>
#include <UiFramework/Application/Commands.h>

#include <Base/InitializerList.h>

// 보기 북마크 시험이다(Docs/Design/NodeGraph 11.4.14절 GD-V120): 명령 정의(이름·기본 키), 적기와
// 가기, 덮어쓰기와 같은 보기, 지우기와 undo, 읽기 전용, 없는 번호, 문서의 단계 밖 배율, 배치 전.
namespace graph_canvas_quick_jump_tests_file {

using namespace rocks;
using editor::GraphCanvas;
using editor::GraphQuickJumpCount;
using editor::GraphViewTransform;
using editor::test::CanvasBench;
using editor::test::GraphForwardingModel;

namespace {

constexpr input::Key QuickJumpTestKeys[] = {
    input::Key::Digit0, input::Key::Digit1, input::Key::Digit2, input::Key::Digit3,
    input::Key::Digit4, input::Key::Digit5, input::Key::Digit6, input::Key::Digit7,
    input::Key::Digit8, input::Key::Digit9};
constexpr float QuickJumpTolerance = 0.01f;

struct QuickJumpBench {
    explicit QuickJumpBench(bool readOnly = false) noexcept {
        if (!bench.Make()) {
            return;
        }

        auto wrapped = SharedPtr<GraphForwardingModel>::TryMake(bench.env.allocator,
                                                                bench.env.allocator, bench.model);
        if (!wrapped || !wrapped.Value()->Listen()) {
            return;
        }

        model = wrapped.Value();
        model->readOnly = readOnly;
        ok = bench.canvas->SetModel(SharedPtr<editor::GraphViewModel>(model)).IsOk() &&
             Show({100, 50}, editor::GraphDefaultZoomLevel);
    }

    // center가 가운데인 보기로 바꾼다.
    bool Show(Vec2 center, int32 level) noexcept {
        GraphViewTransform view;
        view.zoomLevel = level;
        view.SetCenter(center, editor::test::CanvasViewport);
        bench.canvas->SetView(view);
        return bench.Paint();
    }

    bool ShowsCenter(Vec2 center) noexcept {
        return (bench.canvas->View().Center(editor::test::CanvasViewport) - center).Length() <
               QuickJumpTolerance;
    }

    bool Key(input::Key key, bool shift, bool control) noexcept {
        const ui::KeyChord chord{.key = key, .shift = shift, .control = control};
        return bench.canvas->SendKey(0, input::InputEvent::KeyDown(key), chord).IsHandled() &&
               bench.Paint();
    }

    bool Run(Guid command) noexcept {
        const SharedPtr<ui::CommandList> list = bench.canvas->GraphEditorCommandList();
        return list && list->Execute(command) && bench.Paint();
    }

    CanvasBench bench;
    SharedPtr<GraphForwardingModel> model;
    bool ok = false;
};

} // namespace

// 이름과 기본 키는 UE와 같다(적기 Ctrl+숫자, 가기 Shift+숫자, 지우기는 키가 없다).
TEST(GraphView_QuickJumpDefinition) {
    SystemAllocator allocator;
    ui::CommandSet set(allocator);
    REQUIRE(editor::DefineGraphEditorCommands(set));
    for (uint32 number = 0; number < GraphQuickJumpCount; ++number) {
        const input::Key key = QuickJumpTestKeys[number];
        const ui::CommandInfo* jump = set.Find(editor::GraphQuickJumpCommand(number));
        const ui::CommandInfo* save = set.Find(editor::GraphSetQuickJumpCommand(number));
        const ui::CommandInfo* clear = set.Find(editor::GraphClearQuickJumpCommand(number));
        REQUIRE(jump != nullptr && save != nullptr && clear != nullptr);
        CHECK((jump->defaults.primary == ui::KeyChord{.key = key, .shift = true}));
        CHECK((save->defaults.primary == ui::KeyChord{.key = key, .control = true}));
        CHECK(clear->defaults.primary == ui::KeyChord{});
        CHECK(jump->label.SourcePattern() == "Quick Jump {Number}");
        CHECK(save->label.SourcePattern() == "Set Quick Jump {Number}");
        CHECK(clear->label.SourcePattern() == "Clear Quick Jump {Number}");
    }

    const ui::CommandInfo* all = set.Find(editor::GraphClearAllQuickJumpsCommand);
    REQUIRE(all != nullptr);
    CHECK(all->label.SourcePattern() == "Clear All Quick Jumps");
}

// 적은 보기로 돌아온다. 다시 적으면 덮어쓰고, 적기와 지우기는 undo 하나씩이다.
TEST(GraphView_QuickJumpSaveAndGo) {
    QuickJumpBench jump;
    REQUIRE(jump.ok);
    GraphCanvas& canvas = *jump.bench.canvas;
    constexpr int32 Level = editor::GraphDefaultZoomLevel - 2;
    REQUIRE(jump.Show({300, -120}, Level));
    CHECK(jump.Key(input::Key::Digit3, false, true));
    CHECK(jump.model->executes == 1 && jump.model->lastTitle.View() == "Set Quick Jump");
    // 같은 보기를 다시 적으면 편집이 없다.
    CHECK(jump.Key(input::Key::Digit3, false, true));
    CHECK(jump.model->executes == 1);

    REQUIRE(jump.Show({-900, 700}, editor::GraphDefaultZoomLevel));
    CHECK(jump.Key(input::Key::Digit3, true, false));
    CHECK(jump.ShowsCenter({300, -120}) && canvas.View().zoomLevel == Level);
    CHECK(jump.model->executes == 1);

    // 적지 않은 번호로 가면 그대로다.
    CHECK(!canvas.GoToQuickJump(4));
    CHECK(jump.ShowsCenter({300, -120}));

    REQUIRE(jump.Show({-900, 700}, editor::GraphDefaultZoomLevel));
    CHECK(jump.Key(input::Key::Digit3, false, true));
    REQUIRE(jump.Show({0, 0}, editor::GraphDefaultZoomLevel));
    CHECK(canvas.GoToQuickJump(3) && jump.ShowsCenter({-900, 700}));
    REQUIRE(canvas.UndoEdit());
    CHECK(canvas.GoToQuickJump(3) && jump.ShowsCenter({300, -120}));
    REQUIRE(canvas.UndoEdit());
    // 보기 문서가 처음부터 적어 둔 3번으로 돌아온다.
    CHECK(canvas.GoToQuickJump(3) && canvas.View().zoomLevel < Level);
}

// 하나만, 또는 모두 지운다. 지울 것이 없으면 편집이 없다.
TEST(GraphView_QuickJumpClear) {
    QuickJumpBench jump;
    REQUIRE(jump.ok);
    GraphCanvas& canvas = *jump.bench.canvas;
    REQUIRE(canvas.SetQuickJump(0) && canvas.SetQuickJump(5) && canvas.SetQuickJump(9));
    CHECK(!canvas.SetQuickJump(GraphQuickJumpCount));
    const uint32 executes = jump.model->executes;
    CHECK(jump.Run(editor::GraphClearQuickJumpCommand(5)));
    CHECK(!canvas.QuickJump(5).HasValue() && canvas.QuickJump(0).HasValue());
    CHECK(!canvas.ClearQuickJump(5));
    CHECK(jump.Run(editor::GraphClearAllQuickJumpsCommand));
    CHECK(!canvas.QuickJump(0).HasValue() && !canvas.QuickJump(9).HasValue());
    CHECK(jump.model->executes == executes + 2);
    CHECK(!canvas.ClearAllQuickJumps());
    REQUIRE(canvas.UndoEdit());
    CHECK(canvas.QuickJump(0).HasValue() && canvas.QuickJump(9).HasValue());
}

// 읽기 전용 그래프에서도 적힌 곳으로 가지만 적거나 지울 수는 없다. 배율이 단계에 없으면 맞는 단계로
// 간다.
TEST(GraphView_QuickJumpReadOnly) {
    QuickJumpBench jump(true);
    REQUIRE(jump.ok);
    GraphCanvas& canvas = *jump.bench.canvas;
    nodegraph::GraphCommandList list(jump.bench.env.allocator);
    REQUIRE(
        list.SetBookmark(canvas.Graph(), {.number = 2, .viewCenter = Vec2(40, 60), .zoom = 0.99f}));
    REQUIRE(jump.bench.model->Execute(list, Text()).IsSuccess());
    CHECK(canvas.GoToQuickJump(2) && jump.ShowsCenter({40, 60}));
    CHECK(canvas.View().Zoom() == 1.0f);

    const SharedPtr<ui::CommandList> commands = canvas.GraphEditorCommandList();
    REQUIRE(commands);
    CHECK(commands->IsEnabled(editor::GraphQuickJumpCommand(2)));
    CHECK(!commands->IsEnabled(editor::GraphSetQuickJumpCommand(2)));
    CHECK(!commands->IsEnabled(editor::GraphClearQuickJumpCommand(2)));
    CHECK(!commands->IsEnabled(editor::GraphClearAllQuickJumpsCommand));
    CHECK(!canvas.SetQuickJump(1) && !canvas.ClearQuickJump(2) && !canvas.ClearAllQuickJumps());
    CHECK(canvas.QuickJump(2).HasValue());

    REQUIRE(canvas.SetModel({}));
    CHECK(!commands->IsEnabled(editor::GraphQuickJumpCommand(2)) && !canvas.GoToQuickJump(2));
}

} // namespace graph_canvas_quick_jump_tests_file
