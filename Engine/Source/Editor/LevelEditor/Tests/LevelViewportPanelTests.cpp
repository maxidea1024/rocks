#include "../../../Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Outliner/OutlinerActions.h"
#include "../Private/Outliner/OutlinerLevelTarget.h"
#include "../Private/Viewport/LevelViewportPanel.h"
#include "../Private/Viewport/LevelViewportToolbar.h"
#include "../Private/Viewport/LevelViewportTracker.h"

#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Menus/ShellMenuToolBar.h>
#include <EditorFramework/Rendering/SceneViewRegistry.h>
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <EditorViewport/EditorViewportCommands.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/Overlay.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// 레벨 viewport 패널 시험이다(Docs/Design/RocksStrata 37.12절 10 — 셸 서비스 없이 시험용 view
// 등록부로): 안내 글(레벨 없음·장면 연결 없음), 지금 viewport 등록, 보기 종류·보기 모드 명령
// 라디오(원근·직교 따로), 키 F(패널 OnKeyEvent) → Frame Selected(선택 없음은 꺼짐, Tryout 중
// Play World 키면 양보), 레벨 열고 닫기에 view 다시 걸기, 패널이 부서지면 등록·지금 viewport가
// 빠짐, 창에 붙은 패널의 첫 배치(툴바를 짓고 바로 잼), 모든 viewport Frame Selected(37.15절 3).
#if ROCKS_WITH_EDITOR_DATA

namespace level_viewport_panel_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor_session_test;

namespace {

constexpr uint64 ViewportPanelLevelId = 3390;
constexpr StringView ViewportPanelLevelPath = "/Game/Maps/ViewportPanel";
// 배치 위치다(Frame Selected가 이 점으로 카메라를 옮긴다).
constexpr double ViewportPanelActorX = 1500.0;
// 창 배치 시험의 창 크기·프레임 간격이다.
constexpr Vec2 ViewportPanelFrameSize{640.0f, 480.0f};
constexpr double ViewportPanelFrameSeconds = 1.0 / 60.0;

// 시험용 Tryout 상태다(시험이 inProgress를 바꾼다).
struct ViewportPanelTryout final : ShellTryoutState {
    bool IsTryoutInProgress() const noexcept override {
        return inProgress;
    }

    bool inProgress = false;
};

// 키 F 누름을 패널에 보낸다(실제 키 경로 — 패널 OnKeyEvent).
ui::KeyReply PressViewportPanelFrameKey(LevelViewportPanel& panel) noexcept {
    return panel.OnKeyEvent(ui::KeyEvent{.input = input::InputEvent::KeyDown(input::Key::F),
                                         .chord = EditorViewportFrameSelectedChord});
}

// 안내 글 원문이다(빈 Text면 빈 글자).
StringView ViewportPanelHintSource(const Text& text, TextPersistentView& view) noexcept {
    return text.TryGetPersistentForm(view) ? view.source : StringView();
}

// 에셋 세션(레벨 하나)과 레벨 세션, 명령 등록부(셋 "EditorViewport"와 F를 묶은 시험용 Play World
// 셋 — Tryout 양보 확인용)다. 소멸: 명령 토큰 → 레벨 세션 → 에셋 세션.
struct ViewportPanelScene {
    explicit ViewportPanelScene(AssetEnv& env) noexcept
        : allocator(env.allocator), base(env, "viewport-panel-project", "viewport-panel-engine"),
          commands(env.allocator), set(env.allocator), play(env.allocator), views(env.allocator),
          tracker(env.allocator) {
    }

    ~ViewportPanelScene() {
        playToken.Reset();
        token.Reset();
        levels.Reset();
    }

    bool Start(AssetEnv& env) noexcept {
        if (!RegisterWorldTypes(env.modules) || !RegisterLevelAssetsTypes(env.modules) ||
            !base.Prepare(env, nullptr) || !RegisterLevelAssetHooks(base.hooks) ||
            !base.Open(env) || !MakeLevel(env)) {
            return false;
        }

        EditorLevelSessionConfig config;
        config.assets = &base.session;
        config.types = &env.types;
        auto made = UniquePtr<EditorLevelSession>::TryMake(allocator, allocator, config);
        if (!made || !DefineEditorViewportCommands(set)) {
            return false;
        }

        levels = Move(made.Value());
        auto registered = commands.RegisterSet(EditorViewportCommandSetName, set);
        if (!registered) {
            return false;
        }

        token = Move(registered.Value());
        if (!play.Add(PlayWorldStopCommand, Invariant("Stop"), Invariant("Stops the test play"),
                      {.primary = EditorViewportFrameSelectedChord, .secondary = {}},
                      Invariant("Test"))) {
            return false;
        }

        auto playRegistered = commands.RegisterSet(PlayWorldCommandSetName, play);
        if (!playRegistered) {
            return false;
        }

        playToken = Move(playRegistered.Value());
        return true;
    }

    bool MakeLevel(AssetEnv& env) noexcept {
        auto path = ParseLogicalPath(allocator, ViewportPanelLevelPath);
        auto scope = base.session.BeginWrite();
        return path && scope &&
               NewLevelAsset(allocator, base.session.Packages(), env.types, path.Value(),
                             FixedId(ViewportPanelLevelId)) &&
               base.session.Packages().Save(FixedId(ViewportPanelLevelId), scope.Value().Lock(),
                                            EditorSaveOptions{}) &&
               base.session.Packages().Close(FixedId(ViewportPanelLevelId));
    }

    Allocator& allocator;
    SessionScene base;
    EditorCommands commands;
    ui::CommandSet set;
    ui::CommandSet play;
    CommandSetToken token;
    CommandSetToken playToken;
    SceneViewRegistry views;
    LevelViewportTracker tracker;
    UniquePtr<EditorLevelSession> levels;
};

} // namespace

TEST(LevelViewportPanel_CommandsHintsAndViews) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ViewportPanelScene scene(env);
    REQUIRE(scene.Start(env));
    auto shaper =
        SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(env.allocator, env.allocator);
    REQUIRE(shaper);
    ViewportPanelTryout tryout;
    const LevelViewportPanelArgs args{.views = &scene.views,
                                      .commands = &scene.commands,
                                      .tryout = &tryout,
                                      .tracker = &scene.tracker};

    {
        auto made = SharedPtr<LevelViewportPanel>::TryMake(env.allocator, env.allocator,
                                                           *scene.levels, shaper.Value(), args);
        REQUIRE(made);
        LevelViewportPanel& panel = *made.Value();
        REQUIRE(panel.Initialize());
        CHECK(panel.Initialize().Error() == ErrorCode::AlreadyExists);
        CHECK(scene.tracker.Size() == 1);
        CHECK(scene.tracker.Current() == &panel);
        CHECK(scene.tracker.CurrentCamera().HasValue());

        // 레벨이 없으면 레벨 안내 글이고 view가 없다.
        TextPersistentView hintView;
        CHECK(ViewportPanelHintSource(panel.HintText(), hintView) ==
              "Open a level to view it here.");
        CHECK(!panel.HasSceneView());
        CHECK(scene.views.Size() == 0);

        // 보기 종류는 라디오다. 보기 모드는 원근·직교가 따로 기억한다.
        const ui::CommandList* commands = panel.Commands();
        REQUIRE(commands != nullptr);
        CHECK(commands->IsChecked(EditorViewportPerspectiveCommand));
        CHECK(commands->Execute(EditorViewportTopCommand));
        CHECK(panel.Viewport().ViewportType() == EditorViewportType::Top);
        CHECK(commands->IsChecked(EditorViewportTopCommand));
        CHECK(!commands->IsChecked(EditorViewportPerspectiveCommand));
        CHECK(commands->Execute(EditorViewportWireframeModeCommand));
        CHECK(panel.Viewport().ViewMode() == render::RenderViewMode::Wireframe);
        CHECK(commands->IsChecked(EditorViewportWireframeModeCommand));
        CHECK(commands->Execute(EditorViewportPerspectiveCommand));
        CHECK(panel.Viewport().ViewMode() == render::RenderViewMode::Lit);
        CHECK(commands->IsChecked(EditorViewportLitModeCommand));

        // Realtime은 체크 명령이다(저장 없음 — preferences가 없다).
        const bool realtime = panel.Viewport().IsRealtime();
        CHECK(commands->Execute(EditorViewportToggleRealtimeCommand));
        CHECK(panel.Viewport().IsRealtime() != realtime);
        CHECK(commands->IsChecked(EditorViewportToggleRealtimeCommand) != realtime);

        // Grid는 기본 켬인 체크 명령이다(37.14절 5 — 저장 없음).
        CHECK(panel.Viewport().IsGridVisible());
        CHECK(commands->IsChecked(EditorViewportToggleGridCommand));
        CHECK(commands->Execute(EditorViewportToggleGridCommand));
        CHECK(!panel.Viewport().IsGridVisible());
        CHECK(!commands->IsChecked(EditorViewportToggleGridCommand));
        CHECK(commands->Execute(EditorViewportToggleGridCommand));
        CHECK(panel.Viewport().IsGridVisible());

        // 레벨이 없으면 F가 켜지지 않는다.
        CHECK(!panel.CanFrameSelection());
        CHECK(!PressViewportPanelFrameKey(panel).IsHandled());

        // 레벨을 열면 그 World에 view를 건다(장면 연결이 없어 장면 안내 글이다).
        REQUIRE(scene.levels->Open(FixedId(ViewportPanelLevelId)));
        World* world = scene.levels->GetWorld();
        REQUIRE(world != nullptr);
        CHECK(panel.HasSceneView());
        CHECK(scene.views.ViewCount(*world) == 1);
        CHECK(ViewportPanelHintSource(panel.HintText(), hintView) ==
              "Scene rendering needs the editor asset source");

        // 놓은 Actor가 고른 채라 F가 그 자리로 카메라를 옮긴다.
        const OutlinerEditTarget target = MakeOutlinerLevelTarget(env.allocator, *scene.levels);
        auto placed = OutlinerActions::PlaceActor(target, scene.levels->Document()->Revision(),
                                                  ObjectTypeIdOf<Actor>(), "Actor",
                                                  Vec3d(ViewportPanelActorX, 0.0, 0.0), false);
        REQUIRE(placed.IsSuccess());
        CHECK(panel.CanFrameSelection());
        const Vec3d before = panel.Viewport().Navigation().Camera().perspective.location;

        // Tryout 중 Play World에 묶인 키는 창 목록에 양보한다(카메라가 그대로다).
        tryout.inProgress = true;
        CHECK(!PressViewportPanelFrameKey(panel).IsHandled());
        CHECK(panel.Viewport().Navigation().Camera().perspective.location == before);
        tryout.inProgress = false;

        CHECK(PressViewportPanelFrameKey(panel).IsHandled());
        const Vec3d after = panel.Viewport().Navigation().Camera().perspective.location;
        CHECK(after != before);
        CHECK(panel.Viewport().Navigation().Camera().perspective.lookAt ==
              Vec3d(ViewportPanelActorX, 0.0, 0.0));

        // 닫으면 view를 놓고, 다시 열면 새 World에 다시 건다.
        REQUIRE(scene.levels->Close(true));
        CHECK(!panel.HasSceneView());
        CHECK(scene.views.Size() == 0);
        CHECK(ViewportPanelHintSource(panel.HintText(), hintView) ==
              "Open a level to view it here.");
        REQUIRE(scene.levels->Open(FixedId(ViewportPanelLevelId)));
        CHECK(panel.HasSceneView());
        CHECK(scene.views.Size() == 1);
    }

    // 패널이 부서지면 view 등록·지금 viewport가 빠진다(배치는 원점으로 돌아간다).
    CHECK(scene.views.Size() == 0);
    CHECK(scene.tracker.Size() == 0);
    CHECK(!scene.tracker.CurrentCamera().HasValue());
    REQUIRE(scene.levels->Close(true));
}

// Outliner Actor 줄 더블클릭의 길이다(37.15절 3 — UE MoveViewportCamerasToActor, 모든 viewport):
// 고른 Actor에 모든 레벨 viewport가 맞추고, 선택이 없으면 카메라가 그대로다.
TEST(LevelViewportPanel_FrameSelectionInAllViewports) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ViewportPanelScene scene(env);
    REQUIRE(scene.Start(env));
    auto shaper =
        SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(env.allocator, env.allocator);
    REQUIRE(shaper);
    const LevelViewportPanelArgs args{
        .views = &scene.views, .commands = &scene.commands, .tracker = &scene.tracker};
    auto first = SharedPtr<LevelViewportPanel>::TryMake(env.allocator, env.allocator, *scene.levels,
                                                        shaper.Value(), args);
    auto second = SharedPtr<LevelViewportPanel>::TryMake(env.allocator, env.allocator,
                                                         *scene.levels, shaper.Value(), args);
    REQUIRE(first);
    REQUIRE(second);
    REQUIRE(first.Value()->Initialize());
    REQUIRE(second.Value()->Initialize());
    REQUIRE(scene.tracker.Size() == 2);

    // 레벨이 없으면 아무 일도 없다.
    const Vec3d start = first.Value()->Viewport().Navigation().Camera().perspective.location;
    scene.tracker.FrameSelectionInAll();
    CHECK(first.Value()->Viewport().Navigation().Camera().perspective.location == start);

    REQUIRE(scene.levels->Open(FixedId(ViewportPanelLevelId)));
    const OutlinerEditTarget target = MakeOutlinerLevelTarget(env.allocator, *scene.levels);
    auto placed = OutlinerActions::PlaceActor(target, scene.levels->Document()->Revision(),
                                              ObjectTypeIdOf<Actor>(), "Actor",
                                              Vec3d(ViewportPanelActorX, 0.0, 0.0), false);
    REQUIRE(placed.IsSuccess());
    scene.tracker.FrameSelectionInAll();
    const LevelViewportPanel* panels[] = {first.Value().Get(), second.Value().Get()};
    for (const LevelViewportPanel* panel : panels) {
        CHECK(panel->Viewport().Navigation().Camera().perspective.lookAt ==
              Vec3d(ViewportPanelActorX, 0.0, 0.0));
    }

    first.Value().Reset();
    second.Value().Reset();
    CHECK(scene.tracker.Size() == 0);
    REQUIRE(scene.levels->Close(true));
}

// 창에 붙은 패널이 첫 배치에서 툴바를 짓고 바로 잰다(37.12절 6). 툴바는 측정이 끝난 뒤 Arrange에서
// 붙는다 — 재지 않고 배치하면 툴바가 배율 0으로 숨은 항목을 재다 InvalidArgument로 셸 첫 프레임을
// 멈췄다. 두 번째 프레임도 같은 툴바다.
TEST(LevelViewportPanel_ToolBarArrangesOnFirstFrame) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ViewportPanelScene scene(env);
    REQUIRE(scene.Start(env));
    auto shaper =
        SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(env.allocator, env.allocator);
    REQUIRE(shaper);
    MenuRegistry menus(env.allocator);
    auto owner = menus.CreateOwner("LevelEditor");
    REQUIRE(owner);
    LevelViewportToolbar toolbar(env.allocator);
    REQUIRE(toolbar.Register(menus, owner.Value()));
    ViewportPanelTryout tryout;
    const LevelViewportPanelArgs args{.views = &scene.views,
                                      .commands = &scene.commands,
                                      .menus = &menus,
                                      .tryout = &tryout,
                                      .tracker = &scene.tracker};
    auto made = SharedPtr<LevelViewportPanel>::TryMake(env.allocator, env.allocator, *scene.levels,
                                                       shaper.Value(), args);
    REQUIRE(made);
    REQUIRE(made.Value()->Initialize());

    ui::ManualClock clock;
    ui::Application app(env.allocator);
    app.SetClock(clock.Function());
    auto host = SharedPtr<ui::Overlay>::TryMake(env.allocator, env.allocator);
    REQUIRE(host);
    REQUIRE(host.Value()->TryAddChild(made.Value()));
    app.SetRoot(host.Value());
    const auto frame = [&app, &clock]() noexcept {
        clock.Advance(ViewportPanelFrameSeconds);
        app.BeginFrame();
        return app.PrepareLayout(ui::Geometry::Root(ViewportPanelFrameSize, {}), 1);
    };

    auto first = frame();
    CHECK(first.IsOk());
    const ShellMenuToolBar* built = made.Value()->ToolBar();
    CHECK(built != nullptr);
    CHECK(frame().IsOk());
    CHECK(made.Value()->ToolBar() == built);

    app.SetRoot({});
}

} // namespace level_viewport_panel_tests_file

#endif
