#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/MeshEditorCommands.h"
#include "../Private/Viewport/StaticMeshViewCommands.h"
#include "StaticMeshViewTestSupport.h"

#include <EditorMesh/MeshEditorIds.h>
#include <EditorViewport/EditorViewportToolbar.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarBlock.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Text/PlainLabel.h>

// 정적 메시 viewport의 보기 명령, Show 메뉴와 UV 콤보의 시험이다(Docs/Design/MeshEditor 16.6절
// 1·8).
namespace static_mesh_view_commands_tests_file {

using namespace static_mesh_view_test;

namespace {

struct CommandRow {
    Guid id;
    StringView label;
    // Alt와 함께 누르는 키다.
    input::Key key = input::Key::None;
};

const CommandRow Rows[] = {
    {editor::StaticMeshShowSocketsCommand, "Sockets", input::Key::S},
    {editor::StaticMeshShowVerticesCommand, "Vertices", input::Key::V},
    {editor::StaticMeshShowNormalsCommand, "Normals", input::Key::N},
    {editor::StaticMeshShowTangentsCommand, "Tangents", input::Key::T},
    {editor::StaticMeshShowBinormalsCommand, "Binormals", input::Key::B},
    {editor::StaticMeshShowPivotCommand, "Show Pivot", input::Key::P},
    {editor::StaticMeshShowBoundsCommand, "Bounds"},
    {editor::StaticMeshShowSimpleCollisionCommand, "Simple Collision"},
    {editor::StaticMeshShowComplexCollisionCommand, "Complex Collision"},
};
constexpr usize RowCount = 9;

// 창의 도구가 시험 메시를 읽는 창과 그 명령 목록이다.
struct CommandBench : ViewBench {
    CommandBench() noexcept : shortcuts(scene.allocator) {
        if (!ready) {
            return;
        }

        ready = false;
        tool.Release();
        auto made = SharedPtr<ui::CommandSet>::TryMake(scene.allocator, scene.allocator);
        if (!Own().Start(Args()) || !made ||
            !editor::DefineMeshEditorCommands(MeshEditorKind::Static, *made.Value())) {
            return;
        }

        commands = Move(made.Value());
        auto madeList = editor::MakeMeshEditorCommandList(scene.allocator, MeshEditorKind::Static,
                                                          commands, shortcuts, Window());
        if (madeList) {
            list = Move(madeList.Value());
            ready = true;
        }
    }

    const SharedPtr<MeshEditorWindow>& Window() noexcept {
        return screen->window->window;
    }

    StaticMeshViewTool& Own() noexcept {
        return *Window()->ViewTool();
    }

    ui::BindingManager shortcuts;
    SharedPtr<ui::CommandSet> commands;
    SharedPtr<ui::CommandList> list;
};

// fill로 채운 메뉴 하나다.
struct FilledMenu {
    FilledMenu(CommandBench& bench, const ui::MenuFill& fill) noexcept
        : allocator(bench.scene.allocator) {
        Allocator* labels = &allocator;
        auto context = SharedPtr<ui::MenuContext>::TryMake(
            allocator, allocator, bench.screen->app,
            ui::MenuLabelFactory::CreateLambda(
                [labels, shaper = bench.scene.shaper](const Text& text,
                                                      const ui::FontStyle& style) noexcept {
                    return ui::MakeStyledLabel(*labels, shaper, text, style);
                }));
        if (!context) {
            return;
        }

        ui::MenuBuilder builder(context.Value(), nullptr);
        if (!fill.IsBound() || !fill.Execute(builder)) {
            return;
        }

        if (auto made = builder.MakePanel()) {
            panel = made.Value();
        }
    }

    ui::MenuRow* Row(usize index) const noexcept {
        for (usize at = 0; panel && at < panel->ChildCount(); ++at) {
            auto* row = ui::ElementCast<ui::MenuRow>(panel->ChildAt(at));
            if (row != nullptr && index-- == 0) {
                return row;
            }
        }

        return nullptr;
    }

    Allocator& allocator;
    SharedPtr<ui::MenuPanel> panel;
};

} // namespace

// 단축키는 UE와 같고, 키가 없는 명령은 비어 있다.
TEST(StaticMeshViewCommands_Shortcuts) {
    CommandBench bench;
    REQUIRE(bench.ready);
    for (const CommandRow& row : Rows) {
        const ui::CommandInfo* info = bench.commands->Find(row.id);
        REQUIRE(info != nullptr);
        const ui::KeyChord& chord = info->defaults.primary;
        CHECK(ViewBench::TextIs(info->label, row.label) && !info->description.IsEmpty());
        CHECK(chord.key == row.key && chord.alt == (row.key != input::Key::None) &&
              !chord.control && !chord.shift);
    }
}

// 명령마다 자기 보기만 켜고 끈다. 단순 충돌은 충돌 도구의 값이다.
TEST(StaticMeshViewCommands_Toggle) {
    CommandBench bench;
    REQUIRE(bench.ready);
    for (const CommandRow& row : Rows) {
        const bool before = bench.list->IsChecked(row.id);
        CHECK(before == (row.id == editor::StaticMeshShowSocketsCommand));
        CHECK(bench.list->IsEnabled(row.id) && bench.list->Execute(row.id));
        CHECK(bench.list->IsChecked(row.id) == !before);
        for (const CommandRow& other : Rows) {
            if (other.id != row.id) {
                CHECK(bench.list->IsChecked(other.id) ==
                      (other.id == editor::StaticMeshShowSocketsCommand));
            }
        }

        CHECK(bench.list->Execute(row.id) && bench.list->IsChecked(row.id) == before);
    }

    CHECK(bench.list->Execute(editor::StaticMeshShowSimpleCollisionCommand) &&
          bench.collision.IsShown());

    // 충돌 도구가 없는 창에서는 단순 충돌만 꺼져 있다.
    bench.Own().Release();
    auto args = bench.Args();
    args.collision = nullptr;
    REQUIRE(bench.Own().Start(Move(args)));
    CHECK(!bench.list->IsEnabled(editor::StaticMeshShowSimpleCollisionCommand) &&
          !bench.list->IsChecked(editor::StaticMeshShowSimpleCollisionCommand));
    CHECK(bench.list->IsEnabled(editor::StaticMeshShowComplexCollisionCommand));

    // 내용을 놓은 창에서는 모두 꺼진다.
    bench.Window()->Release();
    for (const CommandRow& row : Rows) {
        CHECK(!bench.list->IsEnabled(row.id) && !bench.list->IsChecked(row.id));
    }
}

// viewport의 Show 메뉴 앞에 붙는 묶음이다. 차례와 켜짐이 맞고, 줄을 누르면 바뀐다.
TEST(StaticMeshViewCommands_ShowMenu) {
    CommandBench bench;
    REQUIRE(bench.ready);
    const ui::MenuFill* fill = bench.Viewport().ToolbarTarget().showMenu;
    REQUIRE(fill != nullptr);
    FilledMenu menu(bench, *fill);
    for (usize index = 0; index < RowCount; ++index) {
        ui::MenuRow* row = menu.Row(index);
        REQUIRE(row != nullptr);
        CHECK(row->LabelText() == Rows[index].label);
        CHECK(row->CheckKind() == ui::MenuCheckKind::Check && row->IsChecked() == (index == 0));
    }

    CHECK(menu.Row(RowCount) == nullptr);
    menu.Row(2)->Invoke();
    CHECK(bench.Own().Views().IsShown(StaticMeshView::Normals) && menu.Row(2)->IsChecked());
}

// UV 콤보는 열 때 그리는 LOD의 채널마다 한 줄이고, 고른 채널에 표시가 있다.
TEST(StaticMeshViewCommands_UvCombo) {
    CommandBench bench;
    REQUIRE(bench.ready);
    ui::ToolBarBuilder builder(bench.scene.allocator, bench.scene.shaper, {},
                               ui::ToolBarKind::Slim);
    editor::AddStaticMeshUvCombo(builder, bench.Window());
    auto bar = builder.MakeToolBar();
    REQUIRE(bar && bar.Value()->BlockCount() == 1u);
    const ui::ToolBarBlock* combo = bar.Value()->BlockAt(0);
    REQUIRE(combo != nullptr && combo->kind == ui::ToolBarBlockKind::ComboButton && combo->fill &&
            combo->fill->IsBound());
    CHECK(ViewBench::TextIs(combo->label, "UV"));
    {
        FilledMenu menu(bench, *combo->fill);
        const StringView labels[] = {"None", "UV Channel 0", "UV Channel 1"};
        for (usize index = 0; index < 3; ++index) {
            ui::MenuRow* row = menu.Row(index);
            REQUIRE(row != nullptr);
            CHECK(row->LabelText() == labels[index] &&
                  row->CheckKind() == ui::MenuCheckKind::Radio && row->IsChecked() == (index == 0));
        }

        CHECK(menu.Row(3) == nullptr);
        menu.Row(2)->Invoke();
        CHECK(bench.Own().Views().UvChannel() == Optional<uint32>(1));
        CHECK(menu.Row(2)->IsChecked() && !menu.Row(0)->IsChecked());
        menu.Row(0)->Invoke();
        CHECK(!bench.Own().Views().UvChannel().HasValue());
    }

    // 그리는 메시가 없으면 None만 있고, 내용을 놓은 창에는 아무것도 없다.
    bench.mesh.info = {};
    {
        FilledMenu menu(bench, *combo->fill);
        CHECK(menu.Row(0) != nullptr && menu.Row(1) == nullptr);
    }

    bench.Window()->Release();
    FilledMenu menu(bench, *combo->fill);
    CHECK(menu.Row(0) == nullptr);
}

} // namespace static_mesh_view_commands_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
