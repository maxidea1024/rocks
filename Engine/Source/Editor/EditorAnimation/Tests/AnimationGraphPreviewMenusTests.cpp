#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Preview/AnimationPreviewMenus.h"
#include "AnimationGraphPreviewTestBench.h"
#include "InspectorRowsTestSupport.h"

#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/AssetEditorMenuContext.h>
#include <Localization/Loc.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarBlock.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Text/PlainLabel.h>

// 그래프 창의 미리 보기 메뉴다(Docs/Design/AnimationGraph 23.6절): 툴바의 메시 콤보, viewport의
// LOD 콤보, 재생 줄의 빠르기 콤보, Show 메뉴의 Animation.
namespace animation_graph_preview_menus_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;

namespace {

using namespace rocks::editor::inspector_rows_test_support;
using Command = AnimationPreviewCommand;

// 메뉴의 host와 메뉴를 채우는 화면이 있는 창이다.
struct MenusBench : GraphPreviewBench {
    // 셸처럼 두 툴바의 메뉴를 등록한다. 편집기의 항목은 먼저 더해져 있다.
    bool RegisterHost() noexcept {
        auto made = menus.CreateOwner("Test.Host", {});
        if (!made) {
            return false;
        }

        host_ = Move(made.Value());
        return menus.RegisterMenu(host_, AnimationGraphEditorToolBarName,
                                  {.kind = MenuKind::ToolBar}) &&
               menus.RegisterMenu(host_, EditorPreviewToolbarMenuName,
                                  {.kind = MenuKind::ToolBar}) &&
               menus.AddEntry(
                   host_, EditorPreviewToolbarMenuName, EditorPreviewToolbarViewSection,
                   {.kind = MenuEntryKind::Action,
                    .name = "Show",
                    .label = Text(Invariant("Show")),
                    .action = {.execute = Delegate<void()>::CreateLambda([]() noexcept {})}});
    }

    template <class Context>
    SharedPtr<ui::ToolBar> MakeBar(StringView menu, Context& context) noexcept {
        MenuFillContext fill;
        ui::ToolBarBuilder builder(screen.allocator, screen.MakeShaper(), {},
                                   ui::ToolBarKind::Slim);
        if (!fill.Add(context) || !menus.FillToolBar(menu, builder, fill)) {
            return {};
        }

        auto made = builder.MakeToolBar();
        return made ? made.Value() : SharedPtr<ui::ToolBar>();
    }

    SharedPtr<ui::ToolBar> WindowBar() noexcept {
        AssetEditorMenuContext context{.docks = content.docks.Get()};
        return MakeBar(AnimationGraphEditorToolBarName, context);
    }

    SharedPtr<ui::ToolBar> ViewportBar(EditorPreviewViewport* viewport) noexcept {
        EditorPreviewViewportContext context{.viewport = viewport};
        return MakeBar(EditorPreviewToolbarMenuName, context);
    }

    // fill이 채운 메뉴다. 만들지 못하면 비었다.
    SharedPtr<ui::Element> MakeMenu(const ui::MenuFill& fill) noexcept {
        auto context = SharedPtr<ui::MenuContext>::TryMake(
            screen.allocator, screen.allocator, screen.app,
            ui::MenuLabelFactory::CreateLambda(
                [memory = &screen.allocator, shaper = screen.MakeShaper()](
                    const Text& text, const ui::FontStyle& style) noexcept {
                    return ui::MakeStyledLabel(*memory, shaper, text, style);
                }));
        if (!context || !fill.IsBound()) {
            return {};
        }

        ui::MenuBuilder builder(context.Value(), nullptr);
        if (!fill.Execute(builder)) {
            return {};
        }

        auto panel = builder.MakePanel();
        return panel ? SharedPtr<ui::Element>(panel.Value()) : SharedPtr<ui::Element>();
    }

private:
    MenuOwnerToken host_;
};

// index번째 콤보 블록이다. 없으면 null이다.
const ui::ToolBarBlock* ComboOf(const ui::ToolBar& bar, usize index) noexcept {
    for (usize at = 0; at < bar.BlockCount(); ++at) {
        const ui::ToolBarBlock* const block = bar.BlockAt(at);
        if (block != nullptr && block->kind == ui::ToolBarBlockKind::ComboButton && block->fill &&
            index-- == 0) {
            return block;
        }
    }

    return nullptr;
}

// 글이 label인 콤보 블록이다. 없으면 null이다.
const ui::ToolBarBlock* ComboNamed(const ui::ToolBar& bar, StringView label) noexcept {
    const ui::ToolBarBlock* block = nullptr;
    for (usize index = 0; (block = ComboOf(bar, index)) != nullptr; ++index) {
        if (ShowsAs(block->label, label)) {
            return block;
        }
    }

    return nullptr;
}

ui::MenuRow* RowOf(const SharedPtr<ui::Element>& menu, StringView label) noexcept {
    return BlendWindowBench::FindRow(menu.Get(), label);
}

} // namespace

TEST(EditorAnimation_GraphPreviewMeshCombo) {
    MenusBench bench;
    REQUIRE(bench.OpenPreview() && bench.RegisterHost());
    SharedPtr<ui::ToolBar> bar = bench.WindowBar();
    REQUIRE(bar);
    const ui::ToolBarBlock* combo = ComboNamed(*bar, "Ant");
    REQUIRE(combo != nullptr && combo->canExecute.IsBound() && combo->canExecute.Execute());

    // 스켈레톤이 같은 메시만 보이고, 고르면 바로 바뀐다.
    const SharedPtr<ui::Element> menu = bench.MakeMenu(*combo->fill);
    REQUIRE(menu && bench.picked.filter.IsBound() && bench.picked.onSelected.IsBound());
    CHECK(bench.picked.filter.Execute(FixedId(BearId)));
    CHECK(!bench.picked.filter.Execute(FixedId(HorseId)));
    CHECK(!bench.picked.filter.Execute(FixedId(MissingMeshId)));
    const AssetId bear = FixedId(BearId);
    bench.picked.onSelected.Execute(Span<const AssetId>(&bear, 1));
    REQUIRE(bench.Settle());
    CHECK(bench.Preview().Panel()->Meshes().Shown() == bear);
    bar = bench.WindowBar();
    CHECK(bar && ComboNamed(*bar, "bear") != nullptr && ComboNamed(*bar, "Ant") == nullptr);

    // 메뉴가 연 채 창을 닫아도 고르기는 무동작이다. 내용을 놓은 창에는 묶음이 없다.
    bench.CloseContent();
    bench.picked.onSelected.Execute(Span<const AssetId>(&bear, 1));
    bar = bench.WindowBar();
    CHECK(bar && ComboNamed(*bar, "bear") == nullptr);
}

// 보일 메시가 없으면 고를 것이 없고 콤보의 글은 하는 일의 이름이다.
TEST(EditorAnimation_GraphPreviewMeshComboWithoutMeshes) {
    MenusBench bench;
    REQUIRE(bench.ready && bench.OpenMembers() && bench.Watch() && bench.RegisterHost());
    const SharedPtr<ui::ToolBar> bar = bench.WindowBar();
    REQUIRE(bar);
    const ui::ToolBarBlock* const combo = ComboNamed(*bar, "Preview Mesh");
    REQUIRE(combo != nullptr && combo->canExecute.IsBound());
    CHECK(!combo->canExecute.Execute());
}

// 실행 상태를 보일 대상이다. 콤보의 글이 지금 고른 것이다.
TEST(EditorAnimation_GraphDebugTargetCombo) {
    MenusBench bench;
    REQUIRE(bench.OpenPreview() && bench.RegisterHost());
    SharedPtr<ui::ToolBar> bar = bench.WindowBar();
    REQUIRE(bar);
    const ui::ToolBarBlock* const combo = ComboNamed(*bar, "Preview");
    REQUIRE(combo != nullptr);
    const SharedPtr<ui::Element> menu = bench.MakeMenu(*combo->fill);
    REQUIRE(menu);
    ui::MenuRow* const preview = RowOf(menu, "Preview");
    ui::MenuRow* const none = RowOf(menu, "No Debug Target");
    REQUIRE(preview != nullptr && none != nullptr);
    CHECK(preview->IsChecked() && !none->IsChecked());
    none->Invoke();
    CHECK(!preview->IsChecked() && none->IsChecked());
    bar = bench.WindowBar();
    CHECK(bar && ComboNamed(*bar, "No Debug Target") != nullptr &&
          ComboNamed(*bar, "Preview") == nullptr);

    // 내용을 놓은 창에는 없다.
    bench.CloseContent();
    bar = bench.WindowBar();
    CHECK(bar && ComboNamed(*bar, "No Debug Target") == nullptr);
}

TEST(EditorAnimation_GraphPreviewLodCombo) {
    MenusBench bench;
    REQUIRE(bench.OpenPreview() && bench.RegisterHost() && bench.LoadMesh());
    SharedPtr<ui::ToolBar> bar = bench.ViewportBar(&bench.Viewport());
    REQUIRE(bar);
    const ui::ToolBarBlock* combo = ComboNamed(*bar, "LOD Auto");
    REQUIRE(combo != nullptr);
    {
        const SharedPtr<ui::Element> menu = bench.MakeMenu(*combo->fill);
        REQUIRE(menu);
        ui::MenuRow* const automatic = RowOf(menu, "LOD Auto");
        ui::MenuRow* const second = RowOf(menu, "LOD 1");
        REQUIRE(automatic != nullptr && second != nullptr);
        // 시험 메시의 LOD는 둘이다.
        CHECK(RowOf(menu, "LOD 0") != nullptr && RowOf(menu, "LOD 2") == nullptr);
        CHECK(automatic->IsChecked() && !second->IsChecked());
        second->Invoke();
        CHECK(bench.Shown().Lod() == 1 && second->IsChecked() && !automatic->IsChecked());
    }

    bar = bench.ViewportBar(&bench.Viewport());
    CHECK(bar && ComboNamed(*bar, "LOD 1") != nullptr);
    // 다른 편집기의 viewport에는 없다.
    bar = bench.ViewportBar(nullptr);
    CHECK(bar && ComboOf(*bar, 0) == nullptr);
}

TEST(EditorAnimation_GraphPreviewSpeedCombo) {
    MenusBench bench;
    REQUIRE(bench.OpenPreview());
    ui::ComboButton* const combo = bench.Preview().Transport()->SpeedCombo();
    REQUIRE(combo != nullptr && combo->IsEnabled() && HasText(combo, "x1.0"));
    REQUIRE(combo->Open() && bench.Frame());
    ui::MenuRow* const half = BlendWindowBench::FindRow(combo->MenuContent(), "x0.5");
    REQUIRE(half != nullptr &&
            BlendWindowBench::FindRow(combo->MenuContent(), "xCustom") != nullptr);
    half->Invoke();
    REQUIRE(bench.Frame());
    CHECK(bench.Preview().Speed().Choice() == AnimationPreviewSpeedChoice::Half);
    CHECK(HasText(combo, "x0.5"));

    // Custom Speed 칸에 넣으면 Custom이 된다.
    if (!combo->IsOpen()) {
        REQUIRE(combo->Open() && bench.Frame());
    }

    ui::SpinBox* const spin = Part<ui::SpinBox>(combo->MenuContent());
    REQUIRE(spin != nullptr &&
            spin->PerformAccessibleAction(ui::AccessibleAction::SetNumber, {.number = 2.5}));
    REQUIRE(bench.Frame());
    CHECK(bench.Preview().Speed().Choice() == AnimationPreviewSpeedChoice::Custom &&
          bench.Preview().Speed().Value() == 2.5);
    CHECK(HasText(combo, "x2.5"));

    // 값이 같아도 Custom은 소수 한 자리다.
    bench.Preview().ChooseSpeed(AnimationPreviewSpeedChoice::Quarter);
    REQUIRE(bench.Frame());
    CHECK(HasText(combo, "x0.25"));
    REQUIRE(bench.Preview().SetCustomSpeed(0.25) && bench.Frame());
    CHECK(!HasText(combo, "x0.25"));

    // 메뉴가 열린 채 창을 닫는다. 콤보는 재생 줄이 쥔다.
    if (!combo->IsOpen()) {
        REQUIRE(combo->Open() && bench.Frame());
    }

    const SharedPtr<ui::Element> transport = bench.Preview().Transport()->Element();
    bench.CloseContent();
    CHECK(!combo->IsOpen());
}

TEST(EditorAnimation_GraphPreviewRootMotionCommands) {
    MenusBench bench;
    REQUIRE(bench.OpenPreview());
    const SharedPtr<ui::Element> menu =
        bench.MakeMenu(ui::MenuFill::CreateLambda([&bench](ui::MenuBuilder& builder) noexcept {
            AddAnimationShowMenu(builder, bench.content.commands, AnimationGraphEditorCommandDomain,
                                 AnimationPreviewKind::Live);
            return Result<void>::Success();
        }));
    CHECK(menu && RowOf(menu, "Animation") != nullptr);

    const ui::CommandList& commands = *bench.content.commands;
    const Guid ignore = GraphPreviewBench::CommandId(Command::RootMotionIgnore);
    const Guid loop = GraphPreviewBench::CommandId(Command::RootMotionLoop);
    REQUIRE(bench.Run(Command::RootMotionIgnore));
    CHECK(commands.IsChecked(ignore) && !commands.IsChecked(loop));
    CHECK(bench.Shown().RootMotion() == AnimationPreviewRootMotion::Ignore);
    REQUIRE(bench.Run(Command::RootMotionLoop));
    CHECK(!commands.IsChecked(ignore) && commands.IsChecked(loop));
    CHECK(bench.Shown().RootMotion() == AnimationPreviewRootMotion::Loop);
}

} // namespace animation_graph_preview_menus_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
