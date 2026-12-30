// 지형 보기 메뉴와 모드 전용 보기의 기억 시험이다(Docs/Design/Terrain 7.9.7절, 7.9.8절 — 에디터
// 데이터 빌드).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Config/ConfigContext.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuOutlineItem.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorViewport/Modes/EditorMode.h>
#include <EditorViewport/Modes/EditorModeDesc.h>
#include <EditorViewport/Modes/EditorModeIds.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <LevelEditor/LevelEditorIds.h>
#include <Localization/Loc.h>
#include <Terrain/Render/TerrainConsoleSettings.h>
#include <Terrain/Render/TerrainViewMode.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainTools/Display/TerrainWorldDisplay.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Text/PlainLabel.h>

#include "../../../Runtime/Terrain/Tests/TerrainRenderSendTestSupport.h"
#include "../Private/Mode/TerrainEditMode.h"
#include "../Private/Mode/TerrainViewMemory.h"
#include "../Private/Mode/TerrainViewMenu.h"
#include "TerrainEditModeTestSupport.h"
#include "TerrainPanelTestSupport.h"

namespace rocks::test::terrain_editor::view_menu_tests_file {

using namespace edit_mode_support;
using namespace panel_support;
using editor::MenuOutlineItem;
using editor::MenuOutlineKind;
using editor::MenuRegistry;

namespace {

constexpr TextLiteral ViewTestModeName = Loc("TerrainViewMenuTests.Name", "Test");
constexpr uint64 ViewTestCommandDomain = 0x5456494557544553ull;

// 지형 콘솔 변수를 등록한 설정 문맥이다.
struct ViewSettings {
    ViewSettings() noexcept : fixture(test::config::DevelopmentRules()) {
        ready = terrain::RegisterTerrainConsoleSettings(Context()).IsOk() &&
                Context().Sync().IsOk() && Context().CompleteStartup().IsOk();
    }

    config::ConfigContext& Context() noexcept {
        return fixture.Context();
    }

    bool Apply(TerrainViewMode mode) noexcept {
        return terrain::SetConsoleViewMode(mode).IsOk() && Context().Sync().IsOk();
    }

    // 큐에 든 쓰기를 적용한 뒤의 보기다.
    TerrainViewMode Synced() noexcept {
        CHECK(Context().Sync());
        return terrain::ConsoleViewMode();
    }

    test::config::ConfigFixture fixture;
    bool ready = false;
};

class IdleMode final : public editor::EditorMode {
public:
    Result<void> Enter(const editor::PanelServices&) noexcept override {
        return Result<void>::Success();
    }

    void Exit() noexcept override {
    }
};

// 지형 모드와 같은 이름의 빈 모드를 둔 메뉴 등록부다.
struct MenuBench {
    explicit MenuBench(Allocator& memory) noexcept
        : allocator(memory), modes(memory), menus(memory), app(memory) {
    }

    ~MenuBench() {
        view.Reset();
        modeToken.Reset();
    }

    bool Start() noexcept {
        modes.SetServices(Delegate<const editor::PanelServices*()>::CreateLambda(
            [this]() noexcept -> const editor::PanelServices* { return &services; }));
        auto token = modes.Register(
            {.id = TerrainEditMode::Id,
             .displayName = Text(ViewTestModeName),
             .command = Guid{ViewTestCommandDomain, 1},
             .make = Delegate<Result<UniquePtr<editor::EditorMode>>(Allocator&)>::CreateLambda(
                 [](Allocator& memory) noexcept -> Result<UniquePtr<editor::EditorMode>> {
                     using Made = Result<UniquePtr<editor::EditorMode>>;
                     auto made = UniquePtr<IdleMode>::TryMake(memory);
                     return made ? Made::Success(Move(made.Value())) : Made::Failure(made.Error());
                 })});
        auto owner = menus.CreateOwner("LevelEditor");
        auto made = SharedPtr<PanelTestShaper>::TryMake(allocator, allocator);
        if (!token || !owner || !made ||
            !menus.RegisterMenu(owner.Value(), editor::LevelViewportViewModesMenuName)) {
            return false;
        }

        modeToken = Move(token.Value());
        levelMenus = Move(owner.Value());
        shaper = made.Value();
        return view.Register(menus, modes, ModuleLease{}).IsOk();
    }

    // 지금 채운 메뉴다.
    SharedPtr<ui::MenuPanel> Fill(StringView menu = TerrainViewMenu::MenuName) noexcept {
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
        if (!menus.Fill(menu, builder, editor::MenuFillContext{})) {
            return {};
        }

        auto panel = builder.MakePanel();
        return panel ? panel.Value() : SharedPtr<ui::MenuPanel>();
    }

    Allocator& allocator;
    editor::PanelServices services;
    EditorModeManager modes;
    MenuRegistry menus;
    editor::MenuOwnerToken levelMenus;
    ui::Application app;
    SharedPtr<ui::TextShaper> shaper;
    EditorModeToken modeToken;
    TerrainViewMenu view;
};

// 메뉴의 줄 글이 expected와 같은 차례인지다.
bool HasRows(const SharedPtr<ui::MenuPanel>& menu, Span<const StringView> expected) noexcept {
    usize count = 0;
    while (ui::MenuRow* row = Part<ui::MenuRow>(menu, count)) {
        if (count >= expected.Size() || row->LabelText() != expected[count] ||
            row->CheckKind() != ui::MenuCheckKind::Radio) {
            return false;
        }

        ++count;
    }

    return count == expected.Size();
}

} // namespace

TEST(TerrainViewMenu_EntriesFollowMode) {
    ViewSettings settings;
    REQUIRE(settings.ready);
    SystemAllocator allocator;
    MenuBench bench(allocator);
    REQUIRE(bench.Start());

    // View Modes 메뉴에 하위 메뉴 하나가 붙는다.
    Array<MenuOutlineItem> items(allocator);
    REQUIRE(bench.menus.Outline(editor::LevelViewportViewModesMenuName, items));
    REQUIRE(items.Size() == 2);
    CHECK(items[0].kind == MenuOutlineKind::Section);
    CHECK(items[1].kind == MenuOutlineKind::Entry);
    CHECK(items[1].entry == editor::MenuEntryKind::SubMenu);
    CHECK(items[1].subMenu == TerrainViewMenu::MenuName);

    // 하위 메뉴의 줄은 아이콘과 툴팁을 보인다.
    const SharedPtr<ui::MenuPanel> views = bench.Fill(editor::LevelViewportViewModesMenuName);
    const ui::MenuRow* visualizers = Part<ui::MenuRow>(views, 0);
    REQUIRE(visualizers != nullptr);
    CHECK(visualizers->HasSubMenu());
    CHECK(!visualizers->Icon().IsNull());
    CHECK(visualizers->HasToolTip());

    // 편집 모드 전용 보기는 지형 모드에서만 나온다.
    const StringView common[] = {"Normal", "LOD", "Layer Density", "Layer Usage",
                                 "Wireframe on Top"};
    const StringView editing[] = {"Normal",          "LOD",         "Layer Density",
                                  "Layer Usage",     "Layer Debug", "Layer Contribution",
                                  "Wireframe on Top"};
    CHECK(HasRows(bench.Fill(), common));
    REQUIRE(bench.modes.Activate(TerrainEditMode::Id));
    CHECK(HasRows(bench.Fill(), editing));
    REQUIRE(bench.modes.Activate(editor::SelectionModeId));
    CHECK(HasRows(bench.Fill(), common));

    // 놓으면 두 메뉴에서 모두 빠진다.
    bench.view.Reset();
    CHECK(!bench.menus.IsRegistered(TerrainViewMenu::MenuName));
    items.Clear();
    REQUIRE(bench.menus.Outline(editor::LevelViewportViewModesMenuName, items));
    CHECK(items.IsEmpty());
}

// 메뉴와 콘솔은 같은 자리에 쓴다. 나중 것이 이긴다.
TEST(TerrainViewMenu_SharesConsoleValue) {
    ViewSettings settings;
    REQUIRE(settings.ready);
    SystemAllocator allocator;
    MenuBench bench(allocator);
    REQUIRE(bench.Start());

    SharedPtr<ui::MenuPanel> menu = bench.Fill();
    REQUIRE(menu);
    ui::MenuRow* normal = Part<ui::MenuRow>(menu, 0);
    ui::MenuRow* lod = Part<ui::MenuRow>(menu, 1);
    REQUIRE(normal != nullptr);
    REQUIRE(lod != nullptr);
    CHECK(normal->IsChecked());
    CHECK(!lod->IsChecked());
    lod->Invoke();
    CHECK(settings.Synced() == TerrainViewMode::Lod);
    CHECK(lod->IsChecked());
    CHECK(!normal->IsChecked());

    REQUIRE(settings.Context().ExecuteConsoleLine("terrain.debug_view_mode LayerUsage", nullptr));
    CHECK(settings.Synced() == TerrainViewMode::LayerUsage);
    lod->Invoke();
    CHECK(settings.Synced() == TerrainViewMode::Lod);
    normal->Invoke();
    CHECK(settings.Synced() == TerrainViewMode::Normal);
}

TEST(TerrainViewMenu_MemoryKeepsExclusiveView) {
    ViewSettings settings;
    REQUIRE(settings.ready);
    TerrainViewMemory memory;

    // 전용 보기는 모드가 끝나면 Normal이 되고 다시 켜면 돌아온다.
    memory.Enter();
    REQUIRE(settings.Apply(TerrainViewMode::LayerContribution));
    memory.Exit();
    CHECK(settings.Synced() == TerrainViewMode::Normal);
    memory.Enter();
    CHECK(settings.Synced() == TerrainViewMode::LayerContribution);

    // 다른 보기는 그대로 둔다. 다시 켜도 전용 보기로 바꾸지 않는다.
    REQUIRE(settings.Apply(TerrainViewMode::Lod));
    memory.Exit();
    CHECK(settings.Synced() == TerrainViewMode::Lod);
    memory.Enter();
    CHECK(settings.Synced() == TerrainViewMode::Lod);

    // 되살린 값이 적용되기 전에 모드가 끝나면 전용 보기가 남지 않는다.
    REQUIRE(settings.Apply(TerrainViewMode::LayerDebug));
    memory.Exit();
    CHECK(settings.Synced() == TerrainViewMode::Normal);
    memory.Enter();
    memory.Exit();
    CHECK(settings.Synced() == TerrainViewMode::Normal);
    // 기억은 남아 다음에 켤 때 돌아온다. 그 뒤 Normal을 고르면 잊는다.
    memory.Enter();
    CHECK(settings.Synced() == TerrainViewMode::LayerDebug);
    REQUIRE(settings.Apply(TerrainViewMode::Normal));
    memory.Exit();
    memory.Enter();
    CHECK(settings.Synced() == TerrainViewMode::Normal);
}

// 모드와 서비스를 거친 길이다. 바뀐 보기는 서비스가 알린다.
TEST(TerrainViewMenu_ModeRestoresView) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ViewSettings settings;
    REQUIRE(settings.ready);
    terrain_render_send::SendFakeScene render;
    terrain_render_send::SendFakeMaterials materials(render);
    materials.expectedMissing = RuntimeMaterialMissing::Report;
    ModeScene scene(env);
    REQUIRE(scene.Start(env, true, &settings.Context()));
    World& world = scene.tools.setup.GetWorld();
    CHECK(!TerrainEditorWorldService::FollowsViewMode(world));
    REQUIRE(world.SetRenderTerrainScene(&render));
    REQUIRE(world.SetRenderMaterialScene(&materials));
    render.Connect();
    CHECK(TerrainEditorWorldService::FollowsViewMode(world));

    int32 notices = 0;
    scene.tools.setup.service.SetOnViewModeChanged(
        Delegate<void()>::CreateLambda([&notices]() noexcept { ++notices; }));
    const auto tick = [&scene]() noexcept { scene.tools.setup.services.Tick(); };
    tick();
    CHECK(notices == 0);
    REQUIRE(settings.Apply(TerrainViewMode::LayerContribution));
    tick();
    tick();
    CHECK(notices == 1);
    CHECK(scene.tools.setup.service.FindDisplay(world)->ViewMode() ==
          TerrainViewMode::LayerContribution);

    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    CHECK(settings.Synced() == TerrainViewMode::Normal);
    tick();
    CHECK(notices == 2);
    REQUIRE(scene.modes.Activate(TerrainEditMode::Id));
    CHECK(settings.Synced() == TerrainViewMode::LayerContribution);
    tick();
    CHECK(notices == 3);
    REQUIRE(settings.Apply(TerrainViewMode::Normal));
    tick();
}

} // namespace rocks::test::terrain_editor::view_menu_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
