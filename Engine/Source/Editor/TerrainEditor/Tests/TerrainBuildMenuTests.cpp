// Build 메뉴의 "Build Grass Maps" 시험이다(Docs/Design/Terrain 6.8.5절, 6.8.7절 4 — 에디터 데이터
// 빌드): 끄는 까닭, 낡은 수의 툴팁, 만들고 레벨을 dirty로 두기, 만들지 못했을 때의 로그.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuOutlineItem.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Text/PlainLabel.h>

#include "../Private/Menus/TerrainBuildMenu.h"
#include "TerrainGrassServiceTestSupport.h"
#include "TerrainPanelTestSupport.h"

namespace rocks::test::terrain_editor::build_menu_tests_file {

using namespace grass_service_support;
using namespace panel_support;
using editor::EditorModeBlock;
using editor::MenuOutlineItem;

namespace {

// 셸의 Build 메뉴 자리에 지형 묶음을 붙인 장면이다.
struct BuildMenuBench {
    BuildMenuBench(AssetEnv& env) noexcept
        : allocator(env.allocator), scene(env), modes(allocator), menus(allocator), app(allocator) {
        auto owner = menus.CreateOwner("Shell");
        auto made = SharedPtr<PanelTestShaper>::TryMake(allocator, allocator);
        if (!scene.ready || !owner || !made ||
            !menus.RegisterMenu(owner.Value(), editor::ShellBuildMenuName)) {
            return;
        }

        shellMenus = Move(owner.Value());
        shaper = made.Value();
        modes.SetBlockQuery(
            Delegate<EditorModeBlock()>::CreateLambda([this]() noexcept { return block; }));
        services.levels = scene.setup.level.levels.Get();
        ready = menu.Register(menus,
                              {.modes = &modes,
                               .service = &scene.setup.service,
                               .notifications = &notifications,
                               .services = Delegate<const editor::PanelServices*()>::CreateLambda(
                                   [this]() noexcept -> const editor::PanelServices* {
                                       return isRunning ? &services : nullptr;
                                   })},
                              ModuleLease{})
                    .IsOk();
    }

    ~BuildMenuBench() {
        menu.Reset();
        scene.setup.service.SetGrassRenderer(nullptr);
    }

    // 지금 채운 Build 메뉴다.
    SharedPtr<ui::MenuPanel> Fill() noexcept {
        auto context = SharedPtr<ui::MenuContext>::TryMake(
            allocator, allocator, app,
            ui::MenuLabelFactory::CreateLambda(
                [this](const Text& text, const ui::FontStyle& style) noexcept {
                    return ui::MakeStyledLabel(allocator, shaper, text, style);
                }));
        if (!context) {
            return {};
        }

        ui::MenuBuilder builder(context.Value(), nullptr);
        if (!menus.Fill(editor::ShellBuildMenuName, builder, editor::MenuFillContext{})) {
            return {};
        }

        auto panel = builder.MakePanel();
        return panel ? panel.Value() : SharedPtr<ui::MenuPanel>();
    }

    // 메뉴를 새로 열었을 때 항목이 켜지는지다.
    bool IsOn() noexcept {
        const SharedPtr<ui::MenuPanel> panel = Fill();
        const ui::MenuRow* row = Part<ui::MenuRow>(panel, 0);
        CHECK(row != nullptr);
        return row != nullptr && row->IsEnabled();
    }

    Allocator& allocator;
    GrassServiceScene scene;
    FakeGrassRenderer renderer;
    editor::PanelServices services;
    EditorModeManager modes;
    editor::MenuRegistry menus;
    editor::MenuOwnerToken shellMenus;
    editor::EditorNotifications notifications;
    ui::Application app;
    SharedPtr<ui::TextShaper> shaper;
    TerrainBuildMenu menu;
    EditorModeBlock block = EditorModeBlock::None;
    bool isRunning = true;
    bool ready = false;
};

} // namespace

TEST(TerrainBuildMenu_BuildsGrassMaps) {
    AssetEnv env;
    REQUIRE(env.Ready());
    BuildMenuBench bench(env);
    REQUIRE(bench.ready);
    ServiceTerrainScene& setup = bench.scene.setup;
    Array<MenuOutlineItem> items(bench.allocator);
    REQUIRE(bench.menus.Outline(editor::ShellBuildMenuName, items));
    REQUIRE(items.Size() == 2);
    CHECK(items[0].kind == editor::MenuOutlineKind::Section);
    CHECK(items[1].kind == editor::MenuOutlineKind::Entry);

    const SharedPtr<ui::MenuPanel> panel = bench.Fill();
    ui::MenuRow* row = Part<ui::MenuRow>(panel, 0);
    REQUIRE(row != nullptr);
    CHECK(row->LabelText() == "Build Grass Maps" && row->HasToolTip());
    CHECK(!bench.IsOn());

    REQUIRE(setup.SpawnTerrain(false));
    REQUIRE(
        bench.scene.assets->UseMaterial(setup.GetWorld(), setup.spawned.owner, GrassMaterialId));
    REQUIRE(setup.level.SaveSettled());
    // 그리는 쪽이 없으면 켜지지 않는다.
    setup.services.Tick();
    CHECK(!bench.IsOn());
    setup.service.SetGrassRenderer(&bench.renderer);
    setup.services.Tick();
    CHECK(bench.IsOn());
    bench.block = EditorModeBlock::Tryout;
    CHECK(!bench.IsOn());
    bench.block = EditorModeBlock::None;
    bench.isRunning = false;
    CHECK(!bench.IsOn());
    // 메뉴를 연 뒤 사정이 바뀌었으면 하지 않는다.
    row->Invoke();
    CHECK(bench.renderer.waits == 0);
    bench.isRunning = true;

    row->Invoke();
    CHECK(bench.renderer.waits == 1 && setup.LevelDirty());
    CHECK(ReadGrass(setup.GetWorld(), setup.spawned.component).map);
    // 다 만들면 꺼진다.
    CHECK(!bench.IsOn());
    CHECK(setup.EditorErrors() == 0 && setup.EditorWarnings() == 0);

    // 만들지 못한 것은 까닭을 로그에 남긴다: component마다 하나와 합계 하나다.
    REQUIRE(setup.level.SaveSettled());
    bench.renderer.isRefusingAll = true;
    REQUIRE(bench.scene.assets->Touch<Material>(GrassMaterialId));
    setup.services.Tick();
    REQUIRE(bench.IsOn());
    row->Invoke();
    CHECK(setup.EditorWarnings() == 2 && !setup.LevelDirty());
    CHECK(bench.IsOn());

    bench.menu.Reset();
    items.Clear();
    REQUIRE(bench.menus.Outline(editor::ShellBuildMenuName, items));
    CHECK(items.IsEmpty());
}

} // namespace rocks::test::terrain_editor::build_menu_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
