#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Composition/AnimationCompositionRegistration.h"
#include "../Private/Composition/AnimationCompositionWindow.h"
#include "../Private/Composition/Preview/AnimationCompositionPreview.h"
#include "../Private/Preview/AnimationPreviewCommands.h"
#include "AnimationCompositionChildTestBench.h"
#include "AnimationCompositionEditorTestBench.h"

#include <EditorAnimation/AnimationCompositionEditorIds.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Shell/AssetCategory.h>
#include <EditorFramework/Shell/AssetContextMenuContext.h>
#include <EditorFramework/Shell/AssetEditorMenuContext.h>
#include <Localization/Loc.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>

// 컴포지션 편집기의 셸 등록 시험이다(Docs/Design/AnimationComposition 13.2, 13.14절).
namespace animation_composition_registration_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_composition_editor_test_support;

namespace {

constexpr StringView ClipMenu = "AssetBrowser.AssetContextMenu.AnimationClip";
constexpr StringView CompositionMenu = "AssetBrowser.AssetContextMenu.AnimationComposition";

AnimationCompositionRegistration::Shell ShellOf(CompositionEditorBench& bench) noexcept {
    return {.extensions = bench.extensions,
            .kinds = bench.kinds,
            .commands = bench.shell.commands,
            .menus = bench.menus,
            .notifications = bench.notifications,
            .preferences = bench.preferences,
            .skeletons = bench.skeletons,
            .platform = BlendWindowBench::Clipboard()};
}

bool HasNothing(const CompositionEditorBench& bench) noexcept {
    const TypeId type = ObjectTypeIdOf<AnimationComposition>();
    return bench.kinds.FindExact(type) == nullptr && bench.kinds.Creations().IsEmpty() &&
           bench.extensions.AssetEditorName(type).IsEmpty() &&
           bench.shell.commands.FindSet(AnimationCompositionEditorCommandSetName) == nullptr;
}

} // namespace

TEST(EditorAnimation_CompositionRegistrationRegistersTheKindAndEditor) {
    CompositionEditorBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionRegistration registration(bench.screen.allocator);
    REQUIRE(registration.Register(ShellOf(bench), {}));
    const TypeId type = ObjectTypeIdOf<AnimationComposition>();
    const AssetKindDesc* const kind = bench.kinds.FindExact(type);
    REQUIRE(kind != nullptr);
    CHECK(kind->displayName.SourcePattern() == "Animation Composition");
    CHECK(kind->categories == AssetCategoryBit(AssetCategory::Animation));
    CHECK(!kind->create.IsBound() && !bench.kinds.CanCreate(type));
    REQUIRE(bench.kinds.Creations().Size() == 1);
    CHECK(bench.kinds.Creations()[0].desc.begin.IsBound());
    CHECK(bench.kinds.Creations()[0].desc.defaultName == "NewAnimationComposition");
    CHECK(bench.extensions.AssetEditorName(type) == AnimationCompositionEditorName);
    const ui::CommandSet* const commands =
        bench.shell.commands.FindSet(AnimationCompositionEditorCommandSetName);
    REQUIRE(commands != nullptr);
    const auto fit = bench.shell.commands.Bindings().FindByChord({.key = input::Key::F}, *commands);
    CHECK(fit && fit->command == AnimationCompositionZoomToFitCommand);
    const auto play =
        bench.shell.commands.Bindings().FindByChord({.key = input::Key::Space}, *commands);
    CHECK(play &&
          play->command == AnimationPreviewCommandId(AnimationCompositionEditorCommandDomain,
                                                     AnimationPreviewCommand::PlayPause));

    CHECK(registration.Register(ShellOf(bench), {}).Error() == ErrorCode::AlreadyExists);
    AnimationCompositionRegistration other(bench.screen.allocator);
    CHECK(other.Register(ShellOf(bench), {}).Error() == ErrorCode::AlreadyExists);
    CHECK(bench.kinds.Creations().Size() == 1);
    registration.Release();
    CHECK(HasNothing(bench));
    REQUIRE(other.Register(ShellOf(bench), {}));
    other.Release();
    CHECK(HasNothing(bench));
}

TEST(EditorAnimation_CompositionRegistrationMakesWindows) {
    CompositionEditorBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionRegistration registration(bench.screen.allocator);
    REQUIRE(registration.Register(ShellOf(bench), {}));
    const TypeId type = ObjectTypeIdOf<AnimationComposition>();
    auto made = bench.extensions.MakeAssetEditor(type, bench.EditorArgs());
    REQUIRE(made);
    AssetEditorContent content = Move(made.Value());
    REQUIRE(content.docks && content.release.IsBound() && content.confirmSave.IsBound());
    CHECK(content.element.Get() == content.docks.Get());
    REQUIRE(bench.root->TryAddChild(content.element));
    REQUIRE(bench.screen.Paint());
    const SharedPtr<AnimationCompositionWindow> window =
        registration.FindWindow(content.docks.Get());
    REQUIRE(window);
    CHECK(content.commands && content.commands == window->WindowCommands());
    const AnimationPreviewWindow shown = registration.FindPreviewWindow(content.docks.Get());
    CHECK(shown.panel && shown.commands == content.commands);
    CHECK(!registration.FindPreviewWindow(bench.root.Get()).panel);
    const SharedPtr<ui::Element> viewport = window->Preview()->Viewport();
    REQUIRE(viewport);
    CHECK(registration.FindPreview(viewport.Get()));
    CHECK(!registration.FindPreview(bench.root.Get()) && !registration.FindPreview(nullptr));
    CHECK(!registration.FindWindow(bench.root.Get()) && !registration.FindWindow(nullptr));

    // 상태는 그 창의 툴바에만 나온다.
    auto host = bench.menus.CreateOwner("Test.Host", {});
    REQUIRE(host && bench.menus.RegisterMenu(host.Value(), AnimationCompositionEditorToolBarName,
                                             {.kind = MenuKind::ToolBar}));
    const auto blocks = [&](bool hasEditor) noexcept -> usize {
        AssetEditorMenuContext editor;
        editor.docks = content.docks.Get();
        MenuFillContext context;
        CHECK(!hasEditor || context.Add(editor));
        ui::ToolBarBuilder bar(bench.screen.allocator, bench.screen.MakeShaper(), {},
                               ui::ToolBarKind::Slim);
        CHECK(bench.menus.FillToolBar(AnimationCompositionEditorToolBarName, bar, context));
        auto toolBar = bar.MakeToolBar();
        if (!toolBar || toolBar.Value()->BlockCount() == 0) {
            return 0;
        }

        // 이름이 있는 묶음만 센다. 메시 콤보가 처음이고 상태가 끝이다.
        const usize count = toolBar.Value()->BlockCount();
        CHECK(ShowsAs(toolBar.Value()->BlockAt(0)->label, "Preview Mesh"));
        // 둘째 줄이 짧아 알릴 것이 있다.
        CHECK(ShowsAs(toolBar.Value()->BlockAt(count - 1)->label, "Notice"));
        usize named = 0;
        for (usize index = 0; index < count; ++index) {
            named += toolBar.Value()->BlockAt(index)->label.IsEmpty() ? 0 : 1;
        }

        return named;
    };
    // Preview Mesh, Apply to Asset, 상태다.
    CHECK(blocks(true) == 3 && blocks(false) == 0);

    content.release.Execute();
    CHECK(bench.detailsMade == 2 && bench.detailsReleased == 2);
    content.release = {};
    content.confirmSave = {};
    CHECK(!registration.FindWindow(content.docks.Get()) && blocks(true) == 0);
    CHECK(!registration.FindPreview(viewport.Get()));
    CHECK(bench.screen.Paint());

    AssetEditorArgs broken = bench.EditorArgs();
    broken.details.document = nullptr;
    CHECK(bench.extensions.MakeAssetEditor(type, broken).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.root->RemoveChild(*content.docks));
}

// 클립의 문맥 메뉴에서 고른 클립으로 만든다. 고른 목록은 메뉴를 연 동안만 산다.
TEST(EditorAnimation_CompositionRegistrationAddsTheClipMenu) {
    CompositionEditorBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionRegistration registration(bench.screen.allocator);
    REQUIRE(registration.Register(ShellOf(bench), {}));
    auto host = bench.menus.CreateOwner("Test.Host", {});
    REQUIRE(host && bench.menus.RegisterMenu(host.Value(), ClipMenu, {}));

    auto anchor = ui::MenuAnchor::MakeContextAnchor(bench.screen.allocator);
    REQUIRE(anchor && bench.root->TryAddChild(anchor.Value()) && bench.screen.Paint());
    anchor.Value()->SetMenuFactory(ui::MenuAnchor::MenuFactory::CreateLambda([&]() noexcept {
        using Made = Result<SharedPtr<ui::Element>>;
        const AssetId clips[] = {FixedId(WalkId)};
        AssetContextMenuContext selected{.assets = clips, .browsing = &bench.browsing};
        MenuFillContext context;
        auto menuContext = ui::MenuContext::ForElement(bench.screen.allocator, *anchor.Value(),
                                                       bench.screen.MakeShaper(), *anchor.Value());
        if (!menuContext || !context.Add(selected)) {
            return Made::Failure(ErrorCode::InvalidArgument);
        }

        ui::MenuBuilder menu(menuContext.Value(), anchor.Value().Get());
        if (auto filled = bench.menus.Fill(ClipMenu, menu, context); !filled) {
            return Made::Failure(filled.Error());
        }

        auto panel = menu.MakePanel();
        return panel ? Made::Success(SharedPtr<ui::Element>(panel.Value()))
                     : Made::Failure(panel.Error());
    }));
    REQUIRE(anchor.Value()->OpenAt({}, 0, ui::FocusCause::Pointer) && bench.screen.Paint());
    ui::MenuRow* const row =
        BlendWindowBench::FindRow(anchor.Value()->MenuContent(), "Create Animation Composition");
    REQUIRE(row != nullptr);
    row->Invoke();
    CHECK(bench.browser.begun == 1 && bench.browser.name.View() == "Walk_Composition");
    anchor.Value()->DisconnectMenu();
    registration.Release();
    // 놓은 뒤에 지은 이름으로는 만들지 않는다.
    const auto late = bench.browser.create.Execute({.path = "/Game/Late"});
    CHECK(late.Error() == ErrorCode::Cancelled);
    CHECK(bench.assets.assets.Entry("/Game/Late") == nullptr);
}

// 컴포지션의 문맥 메뉴에서 자식을 만든다. 고른 것에 자식이 있으면 항목이 없다.
TEST(EditorAnimation_CompositionRegistrationAddsTheChildMenu) {
    CompositionEditorBench bench;
    REQUIRE(bench.ready && MakeChild(bench.assets));
    AnimationCompositionRegistration registration(bench.screen.allocator);
    REQUIRE(registration.Register(ShellOf(bench), {}));
    auto host = bench.menus.CreateOwner("Test.Host", {});
    REQUIRE(host && bench.menus.RegisterMenu(host.Value(), CompositionMenu, {}));
    auto anchor = ui::MenuAnchor::MakeContextAnchor(bench.screen.allocator);
    REQUIRE(anchor && bench.root->TryAddChild(anchor.Value()) && bench.screen.Paint());
    const AssetId assets[] = {FixedId(BaseId), FixedId(CompositionId)};
    usize count = 1;
    anchor.Value()->SetMenuFactory(ui::MenuAnchor::MenuFactory::CreateLambda([&]() noexcept {
        using Made = Result<SharedPtr<ui::Element>>;
        AssetContextMenuContext selected{.assets = Span<const AssetId>(assets, count),
                                         .browsing = &bench.browsing};
        MenuFillContext context;
        auto menuContext = ui::MenuContext::ForElement(bench.screen.allocator, *anchor.Value(),
                                                       bench.screen.MakeShaper(), *anchor.Value());
        if (!menuContext || !context.Add(selected)) {
            return Made::Failure(ErrorCode::InvalidArgument);
        }

        ui::MenuBuilder menu(menuContext.Value(), anchor.Value().Get());
        if (auto filled = bench.menus.Fill(CompositionMenu, menu, context); !filled) {
            return Made::Failure(filled.Error());
        }

        auto panel = menu.MakePanel();
        return panel ? Made::Success(SharedPtr<ui::Element>(panel.Value()))
                     : Made::Failure(panel.Error());
    }));
    REQUIRE(anchor.Value()->OpenAt({}, 0, ui::FocusCause::Pointer) && bench.screen.Paint());
    ui::MenuRow* const row =
        BlendWindowBench::FindRow(anchor.Value()->MenuContent(), "Create Child Composition");
    REQUIRE(row != nullptr);
    row->Invoke();
    CHECK(bench.browser.begun == 1 && bench.browser.name.View() == "Base_Child");

    anchor.Value()->Close();
    count = 2;
    REQUIRE(bench.screen.Paint() && anchor.Value()->OpenAt({}, 0, ui::FocusCause::Pointer) &&
            bench.screen.Paint());
    CHECK(BlendWindowBench::FindRow(anchor.Value()->MenuContent(), "Create Child Composition") ==
          nullptr);
    anchor.Value()->DisconnectMenu();
}

} // namespace animation_composition_registration_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
