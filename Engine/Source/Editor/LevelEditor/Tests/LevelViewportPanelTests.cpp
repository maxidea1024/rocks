#include "../../../Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "../../../Runtime/RenderBase/Tests/RecordingDevice.h"
#include "../../EditorFramework/Private/Tryout/TryoutWorldSource.h"
#include "../../EditorFramework/Tests/TexturePreviewTestBench.h"
#include "../Private/Outliner/OutlinerActions.h"
#include "../Private/Outliner/OutlinerLevelTarget.h"
#include "../Private/Selection/LevelEditorCommands.h"
#include "../Private/Viewport/LevelThumbnail.h"
#include "../Private/Viewport/LevelViewportAssetDrop.h"
#include "../Private/Viewport/LevelViewportGizmo.h"
#include "../Private/Viewport/LevelViewportLegendView.h"
#include "../Private/Viewport/LevelViewportPanel.h"
#include "../Private/Viewport/LevelViewportTryoutBar.h"
#include "../Private/Viewport/LevelViewportToolbar.h"
#include "../Private/Viewport/LevelViewportTracker.h"
#include "LevelEditorModeTestSupport.h"
#include "LevelViewportTestSupport.h"

#include <Base/Compiler.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Math/MathUtility.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Menus/ShellMenuToolBar.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorFramework/Rendering/SceneViewRegistry.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellLightingState.h>
#include <EditorFramework/Shell/ShellLightingViews.h>
#include <EditorFramework/Shell/ShellNavigationState.h>
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <EditorFramework/Shell/TryoutViewports.h>
#include <EditorViewport/EditorViewportCommands.h>
#include <EditorViewport/EditorViewportGizmoGuideView.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <EditorViewport/Modes/EditorModeToken.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <LevelEditor/LevelEditorIds.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <RenderBase/RenderLane.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererSettings.h>
#include <Renderer/SceneLaneRenderer.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>
#include <UiCore/DragEvent.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiRender/LaneUiRenderer.h>
#include <UiRender/UiLaneRenderer.h>
#include <Platform/PlatformMath.h>
#include <World/Actor.generated.h>
#include <World/Primitives/TriggerBox.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/WorldIntegrationSettings.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

// 레벨 viewport 패널 시험이다(Docs/Design/RocksStrata 37.12절 10 — 셸 서비스 없이 시험용 view
// 등록부로): 안내 글(레벨 없음·장면 연결 없음), 지금 viewport 등록, 보기 종류·보기 모드 명령
// 라디오(원근·직교 따로), 키 F(패널 OnKeyEvent) → Frame Selected(선택 없음은 꺼짐, Tryout 중
// Play World 키면 양보), 레벨 열고 닫기에 view 다시 걸기, 패널이 부서지면 등록·지금 viewport가
// 빠짐, 에셋 끌어 놓기(42.10절), 창에 붙은 패널의 첫 배치(툴바를 짓고 바로 잼), 모든 viewport Frame
// Selected(37.15절 3).
#if ROCKS_WITH_EDITOR_DATA

namespace level_viewport_panel_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor_session_test;
using namespace rocks::level_viewport_test;

namespace {

// 배치 위치다(Frame Selected가 이 점으로 카메라를 옮긴다).
constexpr double ViewportPanelActorX = 1500.0;

// 다시 구울 물체 수를 시험이 정하는 조명 상태다.
struct ViewportPanelLighting final : ShellLightingState {
    explicit ViewportPanelLighting(Allocator& allocator) noexcept : changed(allocator) {
    }

    usize UnbuiltCount() const noexcept override {
        return count;
    }

    MulticastDelegate<void()>& OnUnbuiltCountChanged() noexcept override {
        return changed;
    }

    void Set(usize value) noexcept {
        count = value;
        changed.Broadcast();
    }

    usize count = 0;
    MulticastDelegate<void()> changed;
};

// navmesh를 다시 지어야 하는지 시험이 정하는 상태다.
struct ViewportPanelNavigation final : ShellNavigationState {
    explicit ViewportPanelNavigation(Allocator& allocator) noexcept : changed(allocator) {
    }

    bool NeedsRebuild() const noexcept override {
        return needed;
    }

    MulticastDelegate<void()>& OnNeedsRebuildChanged() noexcept override {
        return changed;
    }

    void Set(bool value) noexcept {
        needed = value;
        changed.Broadcast();
    }

    bool needed = false;
    MulticastDelegate<void()> changed;
};

// 패널이 알린 보기 모드를 기억하고, texel 상태가 없는지는 시험이 정하는 셸이다.
struct ViewportPanelLightingViews final : ShellLightingViews {
    explicit ViewportPanelLightingViews(Allocator& allocator) noexcept : changed(allocator) {
    }

    Result<void> SetViewMode(const void* viewport, render::RenderViewMode value) noexcept override {
        user = viewport;
        mode = value;
        ++told;
        return Result<void>::Success();
    }

    void RemoveViewport(const void* viewport) noexcept override {
        if (user == viewport) {
            user = nullptr;
        }
    }

    bool IsMissingTexelStates() const noexcept override {
        return missing;
    }

    MulticastDelegate<void()>& OnTexelStatesChanged() noexcept override {
        return changed;
    }

    void SetMissing(bool value) noexcept {
        missing = value;
        changed.Broadcast();
    }

    const void* user = nullptr;
    render::RenderViewMode mode = render::RenderViewMode::Wireframe;
    int32 told = 0;
    bool missing = false;
    MulticastDelegate<void()> changed;
};

// 키 F 누름을 패널에 보낸다(실제 키 경로 — 패널 OnKeyEvent).
ui::KeyReply PressViewportPanelFrameKey(LevelViewportPanel& panel) noexcept {
    return panel.OnKeyEvent(ui::KeyEvent{.input = input::InputEvent::KeyDown(input::Key::F),
                                         .chord = EditorViewportFrameSelectedChord});
}

// gizmo 시험 자리다(부모·자식 Actor X — 기본 원근 카메라가 원점 쪽을 본다). 부모 틀은 옮기고(Y)
// 돌리고(yaw) 키운다.
constexpr double ViewportPanelGizmoParentX = -200.0;
constexpr double ViewportPanelGizmoParentY = 50.0;
constexpr double ViewportPanelGizmoParentYaw = 90.0;
// Parent 좌표계 시험의 자식 자기 회전(도)이다 — 부모 축과 달라야 Local과 가려진다.
constexpr double ViewportPanelGizmoChildYaw = 30.0;
constexpr double ViewportPanelGizmoParentScale = 2.0;
constexpr double ViewportPanelGizmoChildX = 100.0;
// 회전 고리 반지름(gizmo 단위)과 잡을 고리 점을 카메라 쪽에서 돌린 각(도)이다.
constexpr double ViewportPanelRingUnits = 70.0;
constexpr double ViewportPanelRingTurnDegrees = 30.0;
// 크기 끌기 나눗수(픽셀 — UE AxisOffsetFromCenter 20 + AxisLength 62 × 1.5)다.
constexpr double ViewportPanelScaleDivisor = 20.0 + 62.0 * 1.5;
// 루트의 상대 Transform이다(읽지 못하면 유한하지 않은 값 — 비교가 실패한다).
Transform ViewportPanelRelative(World& world, ObjectHandle root) noexcept {
    auto relative = world.With<SceneComponent>(
        root, [](SceneComponent& scene) noexcept { return scene.RelativeTransform(); });
    if (relative) {
        return relative.Value();
    }

    Transform invalid;
    invalid.translation = Vec3d::Splat(platform::PlatformMath::QuietNaN<double>());
    return invalid;
}

// 안내 글 원문이다(빈 Text면 빈 글자).
StringView ViewportPanelHintSource(const Text& text, TextPersistentView& view) noexcept {
    return text.TryGetPersistentForm(view) ? view.source : StringView();
}

// 늘 열려 있는 게임 World의 문이다.
struct ViewportPanelGate final : EditDocumentGate {
    Result<void> Enter() noexcept override {
        return Result<void>::Success();
    }

    void Leave() noexcept override {
    }
};

// 조종을 놓은 화면이다: 시작한 게임 World를 보는 레벨 viewport 패널을 창에 붙이고 조종을 놓는다.
struct EjectedGameView {
    explicit EjectedGameView(Allocator& memory) noexcept
        : allocator(memory), source(memory, gate), viewports(memory), app(memory) {
    }

    ~EjectedGameView() {
        app.SetRoot({});
        host.Reset();
        panel.Reset();
        source.Follow(nullptr);
    }

    bool Start(AssetEnv& env, ViewportPanelScene& scene, EditorModeManager* modes = nullptr,
               ShellSceneRendering* scenes = nullptr) noexcept {
        WorldDesc desc;
        desc.name = "EjectedGame";
        desc.context = {0x44524147ull, 1};
        desc.kind = WorldKind::Tryout;
        auto world = UniquePtr<World>::TryMake(allocator, allocator, env.types, desc);
        auto shaper = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
        if (!scene.levels->Open(FixedId(ViewportPanelLevelId)) || !world || !shaper ||
            !world.Value()->Initialize() || !world.Value()->BeginPlay()) {
            return false;
        }

        game = Move(world.Value());
        source.Follow(game.Get());
        auto made = SharedPtr<LevelViewportPanel>::TryMake(
            allocator, allocator, *scene.levels, shaper.Value(),
            LevelViewportPanelArgs{.scenes = scenes,
                                   .views = &scene.views,
                                   .commands = &scene.commands,
                                   .tryoutViewports = &viewports,
                                   .tracker = &scene.tracker,
                                   .modes = modes,
                                   .tryoutWorld = &source});
        auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        auto screen = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!made || !overlay || !screen || !made.Value()->Initialize() ||
            !overlay.Value()->TryAddChild(made.Value())) {
            return false;
        }

        panel = made.Value();
        host = overlay.Value();
        app.SetClock(clock.Function());
        app.SetRoot(host);
        if (!DrawFrame()) {
            return false;
        }

        viewports.Show(screen.Value());
        return viewports.Eject(Optional<TryoutViewPoint>()).IsOk() && DrawFrame();
    }

    bool DrawFrame() noexcept {
        clock.Advance(ViewportPanelFrameSeconds);
        app.BeginFrame();
        return app.PrepareLayout(ui::Geometry::Root(ViewportPanelFrameSize, {}), 1).IsOk();
    }

    // 게임 World의 location에 루트만 있는 Actor를 만든다(실패하면 null).
    ObjectHandle SpawnActor(const Vec3d& location, ComponentMobility mobility) noexcept {
        return SpawnActorIn(*game, location, mobility, Guid{});
    }

    // world에 entity를 Entity ID로 갖는 Actor를 만든다(비면 새 ID).
    static ObjectHandle SpawnActorIn(World& world, const Vec3d& location,
                                     ComponentMobility mobility, const Guid& entity) noexcept {
        SpawnParams params;
        params.entityGuid = entity;
        auto actor = world.SpawnActor<Actor>(params);
        auto root = actor ? world.AddComponent<SceneComponent>(actor.Value())
                          : Result<ObjectHandle>::Failure(actor.Error());
        const bool placed =
            root &&
            world
                .With<Actor>(
                    actor.Value(),
                    [&root](Actor& value) noexcept { return value.SetRootComponent(root.Value()); })
                .IsOk() &&
            world
                .With<SceneComponent>(root.Value(),
                                      [&location](SceneComponent& value) noexcept {
                                          return value.SetRelativeLocation(location);
                                      })
                .IsOk() &&
            world
                .With<SceneComponent>(root.Value(),
                                      [mobility](SceneComponent& value) noexcept {
                                          return value.SetMobility(mobility);
                                      })
                .IsOk();
        return placed ? actor.Value() : ObjectHandle();
    }

    bool Select(Span<const ObjectHandle> handles) noexcept {
        CommandHeader header;
        header.document = source.Document()->Id();
        return source.Commands()
            .Select(header, SelectionEdit{.mode = SelectionMode::Replace, .handles = handles})
            .IsSuccess();
    }

    // origin에 놓인 기즈모의 X 이동 손잡이를 누른다. 기즈모를 잡았는지를 준다(못 잡았으면 뗀다).
    bool Press(const Vec3d& origin) noexcept {
        const EditorViewportView& viewport = panel->Viewport();
        auto projection =
            EditorViewportProjection::Make(viewport.Navigation().Camera(), viewport.PixelSize());
        const Result<Box2<float>> bounds = viewport.GetGeometry().WindowBounds();
        if (!projection || !bounds) {
            return false;
        }

        const Optional<Vec2d> handle =
            ViewportPanelGizmoPixel(*projection, origin, Vec3d::UnitX(),
                                    ViewportPanelTranslateHandleUnits, viewport.DpiScale());
        if (!handle) {
            return false;
        }

        pointer =
            bounds.Value().min + Vec2(static_cast<float>(handle->x), static_cast<float>(handle->y));
        if (!Route(ui::PointerEventType::Down, 0.0f)) {
            return false;
        }

        if (panel->Gizmo()->IsDragging()) {
            return true;
        }

        (void)Route(ui::PointerEventType::Up, 0.0f);
        return false;
    }

    bool Route(ui::PointerEventType type, float moved) noexcept {
        pointer.x += moved;
        ui::PointerEvent event{type, pointer};
        event.button = input::MouseButton::Left;
        return app.RoutePointer(event).IsOk();
    }

    Allocator& allocator;
    ViewportPanelGate gate;
    UniquePtr<World> game;
    TryoutWorldSource source;
    TryoutViewports viewports;
    ui::ManualClock clock;
    ui::Application app;
    SharedPtr<ui::Overlay> host;
    SharedPtr<LevelViewportPanel> panel;
    Vec2 pointer{};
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
        // 레벨 viewport의 직교 보기는 Unlit으로 시작한다(UE).
        CHECK(panel.Viewport().ViewMode() == render::RenderViewMode::Unlit);
        CHECK(commands->Execute(EditorViewportWireframeModeCommand));
        CHECK(panel.Viewport().ViewMode() == render::RenderViewMode::Wireframe);
        CHECK(commands->IsChecked(EditorViewportWireframeModeCommand));
        CHECK(commands->Execute(EditorViewportPerspectiveCommand));
        CHECK(panel.Viewport().ViewMode() == render::RenderViewMode::Lit);
        CHECK(commands->IsChecked(EditorViewportLitModeCommand));

        // Navigation은 레벨 목록의 체크 명령이다(37.19절). 설정 문맥이 없어 켜지지 않는다.
        const ui::CommandList* levelCommands = panel.LevelCommands();
        REQUIRE(levelCommands != nullptr);
        CHECK(panel.ToolbarTarget().showCommands == levelCommands);
        REQUIRE(panel.ToolbarTarget().showFlags.Size() == 1);
        CHECK(panel.ToolbarTarget().showFlags[0] == LevelEditorToggleNavigationCommand);
        CHECK(levelCommands->IsMapped(LevelEditorToggleNavigationCommand));
        CHECK(!levelCommands->IsEnabled(LevelEditorToggleNavigationCommand));
        CHECK(!levelCommands->IsChecked(LevelEditorToggleNavigationCommand));
        CHECK(panel.DebugTexts().Layer());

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

        // 노출은 게임 설정으로 시작하고 토글이 고정·해제한다(렌더러 51.4.6절 PP1f5). EV100은 토글에
        // 남고, 범위 밖 값은 거부한다.
        CHECK(commands->IsChecked(EditorViewportToggleGameExposureCommand));
        CHECK(!panel.Viewport().Exposure().fixed);
        CHECK(commands->Execute(EditorViewportToggleGameExposureCommand));
        CHECK(panel.Viewport().Exposure().fixed);
        CHECK(!commands->IsChecked(EditorViewportToggleGameExposureCommand));
        REQUIRE(panel.Viewport().SetExposure({.fixed = true, .ev100 = 6.0f}));
        CHECK(commands->Execute(EditorViewportToggleGameExposureCommand));
        CHECK(panel.Viewport().Exposure() ==
              (EditorViewportExposure{.fixed = false, .ev100 = 6.0f}));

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

        // 닫으면 view를 놓고, 다시 열면 새 World에 다시 건다. 닫은 레벨의 그림은 남기지 않고 새
        // World의 첫 장면 프레임까지 배경만 그린다(STD299).
        CHECK(!panel.Viewport().HasSceneImage());
        const uint64 drawnFrames = panel.Viewport().DrawnSceneFrames();
        panel.Viewport().NotifySceneFrame();
        CHECK(panel.Viewport().HasSceneImage());
        CHECK(panel.Viewport().DrawnSceneFrames() == drawnFrames + 1);
        REQUIRE(scene.levels->Close(true));
        CHECK(!panel.HasSceneView());
        CHECK(!panel.Viewport().HasSceneImage());
        CHECK(scene.views.Size() == 0);
        CHECK(ViewportPanelHintSource(panel.HintText(), hintView) ==
              "Open a level to view it here.");
        REQUIRE(scene.levels->Open(FixedId(ViewportPanelLevelId)));
        CHECK(panel.HasSceneView());
        CHECK(scene.views.Size() == 1);
        CHECK(!panel.Viewport().HasSceneImage());
        panel.Viewport().NotifySceneFrame();
        CHECK(panel.Viewport().HasSceneImage());
    }

    // 패널이 부서지면 view 등록·지금 viewport가 빠진다(배치는 원점으로 돌아간다).
    CHECK(scene.views.Size() == 0);
    CHECK(scene.tracker.Size() == 0);
    CHECK(!scene.tracker.CurrentCamera().HasValue());
    REQUIRE(scene.levels->Close(true));
}

// 레벨 썸네일은 viewport 가운데의 정사각형을 담는다(52.4절 16).
TEST(LevelThumbnail_CropsViewportToSquare) {
    constexpr int32 ImageSize = 256;
    constexpr double Tolerance = 1.0e-9;
    EditorViewportCamera camera;
    camera.fovDegrees = 90.0;
    // 가로가 두 배면 정사각형의 화각은 세로 화각이다.
    EditorViewportCamera cropped = LevelThumbnailCamera(camera, IntVec2(800, 400), ImageSize);
    CHECK(math::Abs(math::Tan(math::DegreesToRadians(cropped.fovDegrees * 0.5)) - 0.5) <=
          Tolerance);
    CHECK(cropped.perspective.location == camera.perspective.location);
    CHECK(LevelThumbnailCamera(camera, IntVec2(400, 800), ImageSize).fovDegrees == 90.0);
    CHECK(LevelThumbnailCamera(camera, IntVec2(), ImageSize).fovDegrees == 90.0);

    // 직교는 짧은 변의 길이가 그림 한 변에 담긴다.
    camera.type = EditorViewportType::Top;
    cropped = LevelThumbnailCamera(camera, IntVec2(800, 400), ImageSize);
    CHECK(math::Abs(cropped.OrthoUnitsPerPixel() * ImageSize -
                    camera.OrthoUnitsPerPixel() * 400.0) <= Tolerance);
}

// 지금 viewport에 열린 레벨만 찍을 수 있다.
TEST(LevelThumbnail_NeedsOpenLevel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ViewportPanelScene scene(env);
    REQUIRE(scene.Start(env));
    const auto errorOf = [&scene, &env](uint64 level) noexcept {
        return MakeLevelThumbnail({.allocator = env.allocator, .asset = FixedId(level), .type = {}},
                                  scene.tracker)
            .Error();
    };
    CHECK(errorOf(ViewportPanelLevelId) == ErrorCode::Unsupported);

    auto shaper =
        SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(env.allocator, env.allocator);
    REQUIRE(shaper);
    const LevelViewportPanelArgs args{
        .views = &scene.views, .commands = &scene.commands, .tracker = &scene.tracker};
    auto panel = SharedPtr<LevelViewportPanel>::TryMake(env.allocator, env.allocator, *scene.levels,
                                                        shaper.Value(), args);
    REQUIRE(panel);
    REQUIRE(panel.Value()->Initialize());
    CHECK(errorOf(ViewportPanelLevelId) == ErrorCode::Unsupported);
    REQUIRE(scene.levels->Open(FixedId(ViewportPanelLevelId)));
    CHECK(errorOf(ViewportPanelLevelId + 1) == ErrorCode::Unsupported);
    // 맞는 레벨이면 장면 렌더 서비스가 있어야 한다.
    CHECK(errorOf(ViewportPanelLevelId) == ErrorCode::NotReady);
    REQUIRE(scene.levels->Close(true));
    CHECK(errorOf(ViewportPanelLevelId) == ErrorCode::Unsupported);
    panel.Value().Reset();
}

// 찍는 중에 레벨이 닫히면 view를 놓고 끝난다. 다 찍기 전에 버려도 남는 것이 없다.
TEST(LevelThumbnail_StopsWhenLevelCloses) {
    constexpr int32 ImageSize = 256;
    AssetEnv env;
    REQUIRE(env.Ready());
    ViewportPanelScene scene(env);
    REQUIRE(scene.Start(env));
    auto shaper =
        SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(env.allocator, env.allocator);
    REQUIRE(shaper);
    const LevelViewportPanelArgs args{
        .views = &scene.views, .commands = &scene.commands, .tracker = &scene.tracker};
    auto panel = SharedPtr<LevelViewportPanel>::TryMake(env.allocator, env.allocator, *scene.levels,
                                                        shaper.Value(), args);
    REQUIRE(panel);
    REQUIRE(panel.Value()->Initialize());
    REQUIRE(scene.levels->Open(FixedId(ViewportPanelLevelId)));

    render::testing::RecordingDevice device(env.allocator);
    render::RenderLane lane(env.allocator, device);
    render::RenderLaneConfig config;
    config.mode = render::RenderLaneMode::Inline;
    config.hangTimeoutMs = 0;
    REQUIRE(lane.Start(config));
    {
        ui::UiLaneRenderer uiLane(env.allocator);
        ui::LaneUiRenderer renderer(env.allocator, lane, uiLane);
        WorkerScheduler scheduler(env.allocator);
        render::SceneLaneRenderer sceneLane(
            env.allocator, render::RendererDesc{&scheduler, render::DefaultFrameSlots},
            render::RendererGpuDesc{});
        ShellSceneRendering scenes(env.allocator, lane, device, sceneLane, renderer);
        const AssetThumbnailArgs thumbnail{.allocator = env.allocator,
                                           .asset = FixedId(ViewportPanelLevelId),
                                           .type = {},
                                           .preview = {.scenes = &scenes},
                                           .maxSize = ImageSize};
        auto target = scenes.CreateRenderTarget(static_cast<uint32>(ImageSize),
                                                static_cast<uint32>(ImageSize));
        REQUIRE(target);

        auto made = MakeLevelThumbnail(thumbnail, scene.tracker);
        REQUIRE(made);
        AssetThumbnailJob& job = *made.Value();
        IntVec2 size;
        auto prepared = job.Prepare(size);
        REQUIRE(prepared);
        CHECK(prepared.Value());
        CHECK(size == IntVec2(ImageSize, ImageSize));
        REQUIRE(job.Draw(target.Value()));
        CHECK(scenes.Views().ViewCount(*scene.levels->GetWorld()) == 1);
        auto drawn = job.IsDrawn();
        REQUIRE(drawn);
        CHECK(!drawn.Value());
        REQUIRE(scene.levels->Close(true));
        CHECK(scenes.Views().Size() == 0);
        CHECK(job.IsDrawn().Error() == ErrorCode::Unsupported);
        CHECK(job.Prepare(size).Error() == ErrorCode::Unsupported);
        // 다시 열어도 앞의 일감은 끝난 것이다.
        REQUIRE(scene.levels->Open(FixedId(ViewportPanelLevelId)));
        CHECK(job.Draw(target.Value()).Error() == ErrorCode::Unsupported);
        made.Value().Reset();

        auto dropped = MakeLevelThumbnail(thumbnail, scene.tracker);
        REQUIRE(dropped);
        REQUIRE(dropped.Value()->Draw(target.Value()));
        dropped.Value().Reset();
        CHECK(scenes.Views().Size() == 0);
        REQUIRE(scene.levels->Close(true));
        scenes.ReleaseRenderTarget(target.Value());
    }

    REQUIRE(lane.Shutdown());
    panel.Value().Reset();
}

// 다시 구울 물체가 있으면 왼쪽 위에 알린다(Docs/Design/Ignis 14.16.7절).
TEST(LevelViewportPanel_ShowsUnbuiltLighting) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ViewportPanelScene scene(env);
    REQUIRE(scene.Start(env));
    auto shaper =
        SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(env.allocator, env.allocator);
    REQUIRE(shaper);
    ViewportPanelLighting lighting(env.allocator);
    lighting.count = 3;
    const LevelViewportPanelArgs args{.views = &scene.views,
                                      .commands = &scene.commands,
                                      .lighting = &lighting,
                                      .tracker = &scene.tracker};
    {
        auto made = SharedPtr<LevelViewportPanel>::TryMake(env.allocator, env.allocator,
                                                           *scene.levels, shaper.Value(), args);
        REQUIRE(made);
        LevelViewportPanel& panel = *made.Value();
        REQUIRE(panel.Initialize());
        CHECK(panel.LightingNoticeText() == "LIGHTING NEEDS TO BE REBUILT (3 unbuilt objects)");
        lighting.Set(12);
        CHECK(panel.LightingNoticeText() == "LIGHTING NEEDS TO BE REBUILT (12 unbuilt objects)");
        lighting.Set(1);
        CHECK(panel.LightingNoticeText() == "LIGHTING NEEDS TO BE REBUILT (1 unbuilt object)");
        lighting.Set(0);
        CHECK(panel.LightingNoticeText().IsEmpty());
    }

    // 패널이 사라진 뒤의 알림은 아무도 받지 않는다.
    lighting.Set(1);
}

// navmesh가 낡았으면 조명 알림의 아랫줄에 알린다(Docs/Design/Navigation 15.7절).
TEST(LevelViewportPanel_ShowsOutdatedNavigation) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ViewportPanelScene scene(env);
    REQUIRE(scene.Start(env));
    auto shaper =
        SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(env.allocator, env.allocator);
    REQUIRE(shaper);
    ViewportPanelLighting lighting(env.allocator);
    ViewportPanelNavigation navigation(env.allocator);
    navigation.needed = true;
    const LevelViewportPanelArgs args{.views = &scene.views,
                                      .commands = &scene.commands,
                                      .lighting = &lighting,
                                      .navigation = &navigation,
                                      .tracker = &scene.tracker};
    {
        auto made = SharedPtr<LevelViewportPanel>::TryMake(env.allocator, env.allocator,
                                                           *scene.levels, shaper.Value(), args);
        REQUIRE(made);
        LevelViewportPanel& panel = *made.Value();
        REQUIRE(panel.Initialize());
        CHECK(panel.NavigationNoticeText() == "NAVMESH NEEDS TO BE REBUILT");
        CHECK(panel.LightingNoticeText().IsEmpty());
        // 두 알림은 서로 상관없이 뜨고 사라진다.
        lighting.Set(2);
        CHECK(panel.NavigationNoticeText() == "NAVMESH NEEDS TO BE REBUILT");
        REQUIRE(panel.Prepass(1.0f));
        REQUIRE(panel.Arrange(ui::Geometry::Root(ViewportPanelFrameSize, {})));
        const Result<Box2<float>> upper = panel.LightingNotice()->GetGeometry().WindowBounds();
        const Result<Box2<float>> lower = panel.NavigationNotice()->GetGeometry().WindowBounds();
        REQUIRE((upper && lower));
        CHECK(lower.Value().min.x == upper.Value().min.x);
        CHECK(lower.Value().min.y > upper.Value().max.y);
        navigation.Set(false);
        CHECK(panel.NavigationNoticeText().IsEmpty());
        CHECK(!panel.LightingNoticeText().IsEmpty());
        navigation.Set(true);
        CHECK(!panel.NavigationNoticeText().IsEmpty());
    }

    // 패널이 사라진 뒤의 알림은 아무도 받지 않는다.
    navigation.Set(false);
}

// 구운 조명을 보는 보기 모드(Docs/Design/Ignis 14.19.7절): 명령이 이어지고, 모드가 바뀔 때마다
// 셸에 알리며, 범례와 안내 글이 모드를 따른다. 볼륨 표본 표시는 체크 명령이다.
TEST(LevelViewportPanel_LightingViews) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ViewportPanelScene scene(env);
    REQUIRE(scene.Start(env));
    auto shaper =
        SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(env.allocator, env.allocator);
    REQUIRE(shaper);
    ViewportPanelLightingViews lighting(env.allocator);
    const LevelViewportPanelArgs args{.views = &scene.views,
                                      .commands = &scene.commands,
                                      .lightingViews = &lighting,
                                      .tracker = &scene.tracker};
    {
        auto made = SharedPtr<LevelViewportPanel>::TryMake(env.allocator, env.allocator,
                                                           *scene.levels, shaper.Value(), args);
        REQUIRE(made);
        LevelViewportPanel& panel = *made.Value();
        REQUIRE(panel.Initialize());
        // 시작할 때의 모드도 알린다.
        CHECK(lighting.user == &panel);
        CHECK(lighting.mode == render::RenderViewMode::Lit);
        const LevelViewportLegendView* legend = panel.Legend();
        REQUIRE(legend != nullptr);
        CHECK(legend->GetVisibility() == ui::Visibility::Collapsed);

        const ui::CommandList* commands = panel.Commands();
        REQUIRE(commands != nullptr);
        CHECK(commands->Execute(EditorViewportLightmapDensityModeCommand));
        CHECK(lighting.mode == render::RenderViewMode::LightmapDensity);
        // 밀도는 격자 색이 뜻을 보이므로 범례가 없다.
        CHECK(legend->RowCount() == 0);
        CHECK(legend->GetVisibility() == ui::Visibility::Collapsed);

        CHECK(commands->Execute(EditorViewportStationaryLightOverlapModeCommand));
        CHECK(lighting.mode == render::RenderViewMode::StationaryLightOverlap);
        REQUIRE(legend->RowCount() == 7);
        CHECK(legend->GetVisibility() == ui::Visibility::HitTestInvisible);
        CHECK(legend->RowText(0) == "0 lights");
        CHECK(legend->RowText(4) == "4 lights");
        CHECK(legend->RowText(6) == "6 lights: 2 without a shadow map channel");
        CHECK(legend->RowColor(3) != legend->RowColor(4));

        // 안내 글은 texel 상태를 볼 때만 뜬다.
        lighting.SetMissing(true);
        CHECK(!legend->IsNoteShown());
        CHECK(commands->Execute(EditorViewportLightmapTexelsModeCommand));
        CHECK(lighting.mode == render::RenderViewMode::LightmapTexels);
        REQUIRE(legend->RowCount() == 7);
        CHECK(legend->RowText(0) == "Valid");
        CHECK(legend->RowText(6) == "No lightmap");
        CHECK(legend->RowColor(0) != legend->RowColor(1));
        CHECK(legend->IsNoteShown());
        lighting.SetMissing(false);
        CHECK(!legend->IsNoteShown());

        // 가상 텍스처의 두 모드는 색마다 한 줄이고 마지막은 읽지 않는 면이다.
        CHECK(commands->Execute(EditorViewportVirtualTextureResidencyModeCommand));
        CHECK(lighting.mode == render::RenderViewMode::VirtualTextureResidency);
        REQUIRE(legend->RowCount() == 5);
        CHECK(legend->RowText(0) == "All detail loaded");
        CHECK(legend->RowText(3) == "3 or more mip levels missing");
        CHECK(legend->RowText(4) == "No virtual texture");
        CHECK(legend->RowColor(0) != legend->RowColor(1));
        CHECK(!legend->IsNoteShown());
        CHECK(commands->Execute(EditorViewportVirtualTexturePagesModeCommand));
        REQUIRE(legend->RowCount() == 7);
        CHECK(legend->RowText(0) == "Mip level 0, 6, 12 or 18");
        CHECK(legend->RowText(5) == "Mip level 5, 11 or 17");
        CHECK(legend->RowText(6) == "No virtual texture");
        CHECK(commands->Execute(EditorViewportLightmapTexelsModeCommand));

        // 가상 텍스처에만 그리는 물체의 표시는 기본이 꺼져 있다.
        CHECK(!commands->IsChecked(EditorViewportToggleVirtualTexturePrimitivesCommand));
        CHECK(commands->Execute(EditorViewportToggleVirtualTexturePrimitivesCommand));
        CHECK(panel.Viewport().IsVirtualTexturePrimitivesVisible());
        CHECK(commands->IsChecked(EditorViewportToggleVirtualTexturePrimitivesCommand));

        // 표본 표시는 보기 모드와 따로 켜고 끈다.
        CHECK(!commands->IsChecked(EditorViewportToggleVolumeLightmapSamplesCommand));
        CHECK(commands->Execute(EditorViewportToggleVolumeLightmapSamplesCommand));
        CHECK(panel.Viewport().IsVolumeLightmapSamplesVisible());
        CHECK(commands->IsChecked(EditorViewportToggleVolumeLightmapSamplesCommand));
        CHECK(panel.Viewport().ViewMode() == render::RenderViewMode::LightmapTexels);

        CHECK(commands->Execute(EditorViewportLitModeCommand));
        CHECK(lighting.mode == render::RenderViewMode::Lit);
        CHECK(legend->GetVisibility() == ui::Visibility::Collapsed);
    }

    // 사라진 viewport는 세지 않고, 그 뒤의 알림은 아무도 받지 않는다.
    CHECK(lighting.user == nullptr);
    lighting.SetMissing(true);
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
    scene.levels->RequestFrameSelection();
    CHECK(first.Value()->Viewport().Navigation().Camera().perspective.location == start);

    REQUIRE(scene.levels->Open(FixedId(ViewportPanelLevelId)));
    const OutlinerEditTarget target = MakeOutlinerLevelTarget(env.allocator, *scene.levels);
    auto placed = OutlinerActions::PlaceActor(target, scene.levels->Document()->Revision(),
                                              ObjectTypeIdOf<Actor>(), "Actor",
                                              Vec3d(ViewportPanelActorX, 0.0, 0.0), false);
    REQUIRE(placed.IsSuccess());
    scene.levels->RequestFrameSelection();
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

// 레벨 세션의 맞추기 요청(Inspector 트리 두 번 누르기)과 Delete 키다(47.6.1절 9·11).
TEST(LevelViewportPanel_FrameRequestAndDeleteKey) {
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
    auto made = SharedPtr<LevelViewportPanel>::TryMake(env.allocator, env.allocator, *scene.levels,
                                                       shaper.Value(), args);
    REQUIRE(made);
    LevelViewportPanel& panel = *made.Value();
    REQUIRE(panel.Initialize());
    const auto pressDelete = [&panel]() noexcept {
        return panel
            .OnKeyEvent(ui::KeyEvent{.input = input::InputEvent::KeyDown(input::Key::Delete),
                                     .chord = {.key = input::Key::Delete}})
            .IsHandled();
    };

    // 레벨이 없으면 둘 다 아무 일도 없다.
    scene.levels->RequestFrameSelection();
    CHECK(!pressDelete());

    REQUIRE(scene.levels->Open(FixedId(ViewportPanelLevelId)));
    CHECK(!pressDelete());
    const OutlinerEditTarget target = MakeOutlinerLevelTarget(env.allocator, *scene.levels);
    auto placed = OutlinerActions::PlaceActor(target, scene.levels->Document()->Revision(),
                                              ObjectTypeIdOf<Actor>(), "Actor",
                                              Vec3d(ViewportPanelActorX, 0.0, 0.0), false);
    REQUIRE(placed.IsSuccess());
    scene.levels->RequestFrameSelection();
    CHECK(panel.Viewport().Navigation().Camera().perspective.lookAt ==
          Vec3d(ViewportPanelActorX, 0.0, 0.0));

    // 선택하지 않은 것에도 맞춘다(잠긴 Inspector 탭의 두 번 누르기). 선택은 그대로다.
    auto elsewhere = OutlinerActions::PlaceActor(target, scene.levels->Document()->Revision(),
                                                 ObjectTypeIdOf<Actor>(), "Actor", Vec3d(), false);
    REQUIRE(elsewhere.IsSuccess());
    scene.levels->RequestFrameSelection();
    CHECK(panel.Viewport().Navigation().Camera().perspective.lookAt == Vec3d());
    const ObjectHandle asked[] = {placed.created};
    scene.levels->RequestFrame(asked);
    CHECK(panel.Viewport().Navigation().Camera().perspective.lookAt ==
          Vec3d(ViewportPanelActorX, 0.0, 0.0));
    CHECK(scene.levels->Document()->Selection().Elements()[0] == elsewhere.created);

    // Tryout 중에는 지우지 않는다.
    tryout.inProgress = true;
    CHECK(!pressDelete());
    tryout.inProgress = false;
    CHECK(pressDelete());
    World* world = scene.levels->GetWorld();
    CHECK(world->GetOwningActor(elsewhere.created).IsNull() ||
          world->IsPendingDestroy(elsewhere.created));
    CHECK(!world->GetOwningActor(placed.created).IsNull());
    CHECK(!pressDelete());

    made.Value().Reset();
    REQUIRE(scene.levels->Close(true));
}

// Move Object to Camera와 Move Camera to Object다(42.13절).
TEST(LevelViewportPanel_MovesObjectToCameraAndBack) {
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
    auto made = SharedPtr<LevelViewportPanel>::TryMake(env.allocator, env.allocator, *scene.levels,
                                                       shaper.Value(), args);
    REQUIRE(made);
    LevelViewportPanel& panel = *made.Value();
    REQUIRE(panel.Initialize());
    REQUIRE(scene.levels->Open(FixedId(ViewportPanelLevelId)));
    const ui::CommandList* const commands = panel.LevelCommands();
    REQUIRE(commands != nullptr);
    // 고른 것이 없으면 옮길 것이 없고, 메뉴를 연 적이 없으면 갈 자리가 없다.
    CHECK(!commands->IsEnabled(LevelEditorMoveObjectToCameraCommand));
    CHECK(!commands->IsEnabled(LevelEditorMoveCameraToObjectCommand));
    CHECK(!commands->IsEnabled(LevelEditorGoHereCommand));

    const OutlinerEditTarget target = MakeOutlinerLevelTarget(env.allocator, *scene.levels);
    const CommandResult placed = OutlinerActions::PlaceActor(
        target, scene.levels->Document()->Revision(), ObjectTypeIdOf<Actor>(), "Actor",
        Vec3d(ViewportPanelActorX, 0.0, 0.0), false);
    REQUIRE(placed.IsSuccess());
    World& world = *scene.levels->GetWorld();
    const ObjectHandle root = ViewportPanelRoot(world, placed.created);
    const auto locationOf = [&world, root]() noexcept {
        const auto at = world.With<SceneComponent>(
            root, [](SceneComponent& value) noexcept { return value.WorldLocation(); });
        return at ? at.Value() : Vec3d();
    };

    EditorViewportCamera camera = panel.Viewport().Navigation().Camera();
    camera.perspective.location = Vec3d(100.0, 200.0, 300.0);
    camera.perspective.rotation = Rotator<double>(-20.0, 45.0, 0.0);
    REQUIRE(panel.Viewport().SetCamera(camera));
    const usize records = scene.levels->Document()->History().UndoCount();
    CHECK(commands->Execute(LevelEditorMoveObjectToCameraCommand));
    CHECK((locationOf() - camera.perspective.location).Length() < 1.0e-6);
    // 자리와 회전이 기록 하나다.
    CHECK(scene.levels->Document()->History().UndoCount() == records + 1);
    CHECK(scene.levels->Document()->History().NextUndoTitle() == StringView("Snap Object to View"));

    camera.perspective.location = Vec3d();
    camera.perspective.rotation = Rotator<double>();
    REQUIRE(panel.Viewport().SetCamera(camera));
    CHECK(commands->Execute(LevelEditorMoveCameraToObjectCommand));
    const EditorViewportCamera& moved = panel.Viewport().Navigation().Camera();
    CHECK((moved.perspective.location - Vec3d(100.0, 200.0, 300.0)).Length() < 1.0e-6);
    CHECK(math::Abs(moved.perspective.rotation.pitch + 20.0) < 1.0e-6);
    CHECK(math::Abs(moved.perspective.rotation.yaw - 45.0) < 1.0e-6);

    CommandHeader header;
    header.document = scene.levels->Document()->Id();
    REQUIRE(scene.levels->Commands().Undo(header).IsSuccess());
    CHECK((locationOf() - Vec3d(ViewportPanelActorX, 0.0, 0.0)).Length() < 1.0e-6);

    made.Value().Reset();
    REQUIRE(scene.levels->Close(true));
}

// viewport가 받는 선택·보이기 단축키다(44.4.2절 5): Ctrl+A·Escape·H·Ctrl+H.
TEST(LevelViewportPanel_SelectionAndVisibilityKeys) {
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
    auto made = SharedPtr<LevelViewportPanel>::TryMake(env.allocator, env.allocator, *scene.levels,
                                                       shaper.Value(), args);
    REQUIRE(made);
    LevelViewportPanel& panel = *made.Value();
    REQUIRE(panel.Initialize());
    const auto press = [&panel](ui::KeyChord chord) noexcept {
        return panel
            .OnKeyEvent(
                ui::KeyEvent{.input = input::InputEvent::KeyDown(chord.key), .chord = chord})
            .IsHandled();
    };
    constexpr ui::KeyChord All{.key = input::Key::A, .control = true};
    constexpr ui::KeyChord Hide{.key = input::Key::H};
    constexpr ui::KeyChord ShowAll{.key = input::Key::H, .control = true};
    constexpr ui::KeyChord None{.key = input::Key::Escape};
    CHECK(!press(All) && !press(Hide) && !press(ShowAll) && !press(None));

    REQUIRE(scene.levels->Open(FixedId(ViewportPanelLevelId)));
    const OutlinerEditTarget target = MakeOutlinerLevelTarget(env.allocator, *scene.levels);
    const CommandResult first =
        OutlinerActions::PlaceActor(target, scene.levels->Document()->Revision(),
                                    ObjectTypeIdOf<Actor>(), "Actor", Vec3d(), false);
    const CommandResult second =
        OutlinerActions::PlaceActor(target, scene.levels->Document()->Revision(),
                                    ObjectTypeIdOf<Actor>(), "Actor", Vec3d(), false);
    REQUIRE(first.IsSuccess() && second.IsSuccess());
    const SelectionSet& selection = scene.levels->Document()->Selection();
    World* world = scene.levels->GetWorld();
    CHECK(press(None) && selection.Count() == 0);
    // 고른 것이 없으면 숨길 것이 없다.
    CHECK(!press(Hide));
    CHECK(press(All) && selection.Count() == 2);
    CHECK(press(Hide));
    CHECK(world->IsActorTemporarilyHiddenInEditor(first.created) &&
          world->IsActorTemporarilyHiddenInEditor(second.created));
    CHECK(press(ShowAll));
    CHECK(!world->IsActorTemporarilyHiddenInEditor(first.created) &&
          !world->IsActorTemporarilyHiddenInEditor(second.created));

    made.Value().Reset();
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
    // View Modes 콤보에 다른 모듈이 항목을 더하는 메뉴다(51장 — 지형 보기).
    CHECK(menus.IsRegistered(LevelViewportViewModesMenuName));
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

// Tryout 게임 화면의 자리다(Docs/Design/RocksStrata 53.3절): 게임 화면이 편집 화면 자리를 채우고
// 그동안 편집 화면은 숨고 view와 명령이 없다. 끝나면 카메라가 그대로인 편집 화면이 돌아오고 한 번
// 다시 그린다. 패널이 닫히면 화면을 다른 패널로 보낸다.
TEST(LevelViewportPanel_HostsTheTryoutView) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ViewportPanelScene scene(env);
    REQUIRE(scene.Start(env));
    auto shaper =
        SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(env.allocator, env.allocator);
    REQUIRE(shaper);
    TryoutViewports viewports(env.allocator);
    const LevelViewportPanelArgs args{.views = &scene.views,
                                      .commands = &scene.commands,
                                      .tryoutViewports = &viewports,
                                      .tracker = &scene.tracker};
    auto first = SharedPtr<LevelViewportPanel>::TryMake(env.allocator, env.allocator, *scene.levels,
                                                        shaper.Value(), args);
    auto second = SharedPtr<LevelViewportPanel>::TryMake(env.allocator, env.allocator,
                                                         *scene.levels, shaper.Value(), args);
    REQUIRE(first && second);
    REQUIRE(first.Value()->Initialize());
    REQUIRE(second.Value()->Initialize());
    CHECK(viewports.Count() == 2);
    LevelViewportPanel& panel = *first.Value();
    const EditorViewportCamera camera = panel.Viewport().Navigation().Camera();

    auto game = SharedPtr<ui::Overlay>::TryMake(env.allocator, env.allocator);
    REQUIRE(game);
    viewports.Show(game.Value());
    CHECK(panel.IsTryoutViewShown() && !second.Value()->IsTryoutViewShown());
    CHECK(game.Value()->Parent() == &panel);
    CHECK(panel.Viewport().GetVisibility() == ui::Visibility::Collapsed);
    REQUIRE(panel.Prepass(1.0f));
    REQUIRE(panel.Arrange(ui::Geometry::Root(ViewportPanelFrameSize, {})));
    CHECK(game.Value()->GetGeometry().size.x == ViewportPanelFrameSize.x);
    CHECK(game.Value()->GetGeometry().size.y > 0.0f);

    // 숨은 편집 화면의 명령은 듣지 않는다.
    const auto pressRotate = [&panel]() noexcept {
        return panel
            .OnKeyEvent(ui::KeyEvent{.input = input::InputEvent::KeyDown(input::Key::E),
                                     .chord = ui::KeyChord{.key = input::Key::E}})
            .IsHandled();
    };
    CHECK(!pressRotate());
    CHECK(!panel.ProcessForwardedKey(EditorViewportFrameSelectedChord, false));
    CHECK(panel.Gizmo()->Mode() == EditorViewportGizmoMode::Translate);

    // 보이던 패널이 닫히면 남은 패널로 옮긴다.
    viewports.Hide();
    CHECK(!panel.IsTryoutViewShown() && !game.Value()->Parent());
    CHECK(panel.Viewport().GetVisibility() == ui::Visibility::Visible);
    CHECK(panel.Viewport().NeedsRedraw());
    // 돌아온 편집 화면은 같은 키를 다시 듣는다.
    CHECK(pressRotate() && panel.Gizmo()->Mode() == EditorViewportGizmoMode::Rotate);
    CHECK(panel.Viewport().Navigation().Camera().perspective.location ==
          camera.perspective.location);
    viewports.Show(game.Value());
    REQUIRE(panel.IsTryoutViewShown());

    // 툴바의 보기 모드와 표시 항목은 게임 화면에만 닿고, 끝난 세션의 값은 남지 않는다.
    render::ViewDesc view;
    viewports.AdjustView(view);
    CHECK(view.viewMode == render::RenderViewMode::Lit);
    LevelViewportTryoutBar* bar = panel.TryoutBar();
    REQUIRE(bar != nullptr && bar->Commands() != nullptr);
    CHECK(bar->GetVisibility() == ui::Visibility::Visible);
    CHECK(bar->Commands()->Execute(EditorViewportWireframeModeCommand));
    EditorViewportShowFlags flags = bar->Display().ShowFlags();
    flags.Set(EditorViewportShowFlag::Vignette, false);
    bar->Display().SetShowFlags(flags);
    viewports.AdjustView(view);
    CHECK(view.viewMode == render::RenderViewMode::Wireframe);
    CHECK(!view.vignette);
    CHECK(panel.Viewport().ViewMode() == render::RenderViewMode::Lit);
    CHECK(panel.Viewport().ShowFlags().IsShown(EditorViewportShowFlag::Vignette));
    viewports.Hide();
    CHECK(bar->GetVisibility() == ui::Visibility::Collapsed);
    viewports.Show(game.Value());
    CHECK(bar->Display().ViewMode() == render::RenderViewMode::Lit);
    CHECK(bar->Display().ShowFlags().IsShown(EditorViewportShowFlag::Vignette));
    first.Value().Reset();
    CHECK(viewports.Count() == 1 && second.Value()->IsTryoutViewShown());
    CHECK(game.Value()->Parent() == second.Value().Get());
    viewports.Hide();
}

// 조종을 놓은 화면이다(Docs/Design/RocksStrata 54.5절): 편집 화면이 플레이어가 보던 자리에서 게임
// World를 보이고 Realtime이 켜진다. 다시 잡거나 끝나면 편집 World와 카메라, 고른 Realtime으로
// 돌아온다.
TEST(LevelViewportPanel_EjectShowsTheGameWorld) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ViewportPanelScene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.levels->Open(FixedId(ViewportPanelLevelId)));
    WorldDesc desc;
    desc.name = "EjectedGame";
    desc.context = {0x454A454354ull, 1};
    desc.kind = WorldKind::Tryout;
    auto game = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
    REQUIRE(game && game.Value()->Initialize() && game.Value()->BeginPlay());
    ViewportPanelGate gate;
    TryoutWorldSource source(env.allocator, gate);
    auto shaper =
        SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(env.allocator, env.allocator);
    REQUIRE(shaper);
    TryoutViewports viewports(env.allocator);
    auto made = SharedPtr<LevelViewportPanel>::TryMake(
        env.allocator, env.allocator, *scene.levels, shaper.Value(),
        LevelViewportPanelArgs{.views = &scene.views,
                               .commands = &scene.commands,
                               .tryoutViewports = &viewports,
                               .tracker = &scene.tracker,
                               .tryoutWorld = &source});
    REQUIRE(made);
    LevelViewportPanel& panel = *made.Value();
    REQUIRE(panel.Initialize());
    EditorViewportView& viewport = panel.Viewport();
    viewport.SetRealtime(false);
    World& edit = *scene.levels->GetWorld();
    CHECK(scene.views.ViewCount(edit) == 1);

    auto screen = SharedPtr<ui::Overlay>::TryMake(env.allocator, env.allocator);
    REQUIRE(screen);
    viewports.Show(screen.Value());
    // 게임 World가 아직 열리지 않았으면 놓을 수 없다.
    CHECK(!viewports.CanEject());
    source.Follow(game.Value().Get());
    // 게임 화면을 보이는 동안 편집 화면은 편집 World에 남아 있다.
    REQUIRE(viewports.CanEject());
    CHECK(scene.views.ViewCount(edit) == 1 && scene.views.ViewCount(*game.Value()) == 0);

    const EditorViewportCamera before = viewport.Navigation().Camera();
    const TryoutViewPoint point{.location = Vec3d(100.0, 200.0, 300.0),
                                .rotation = Rotator<double>(-10.0, 45.0, 30.0)};
    REQUIRE(viewports.Eject(point));
    CHECK(panel.IsEjected() && !panel.IsTryoutViewShown() && !screen.Value()->Parent());
    CHECK(viewport.GetVisibility() == ui::Visibility::Visible);
    CHECK(panel.TryoutBar()->GetVisibility() == ui::Visibility::Collapsed);
    CHECK(scene.views.ViewCount(edit) == 0 && scene.views.ViewCount(*game.Value()) == 1);
    CHECK(viewport.IsRealtime() && !viewport.ChosenRealtime());
    const EditorViewportCamera ejected = viewport.Navigation().Camera();
    CHECK(ejected.perspective.location == point.location);
    CHECK(math::Abs(ejected.perspective.rotation.yaw - 45.0) < 1.0e-6);
    CHECK(ejected.perspective.rotation.roll == 0.0);
    REQUIRE(viewports.EjectedViewPoint().HasValue());
    CHECK(viewports.EjectedViewPoint()->location == point.location);
    CHECK(viewports.EjectedViewPoint()->rotation.yaw == ejected.perspective.rotation.yaw);
    // 아직 배치하지 않아 크기가 없으면 월드 위젯을 그릴 시점도 없다.
    CHECK(!viewports.EjectedView().HasValue());
    REQUIRE(viewport.Arrange(ui::Geometry::Root(Vec2(200.0f, 100.0f), {})));
    const Optional<TryoutEjectedView> shown = viewports.EjectedView();
    REQUIRE(shown.HasValue());
    CHECK(shown->element == &viewport && shown->location == point.location);
    CHECK(shown->size == viewport.PixelSize());
    // 카메라 앞의 점은 화면 가운데에 온다.
    const Vec3d ahead = point.location + ejected.perspective.rotation.Vector() * 100.0;
    const Vec4d clip = shown->viewProjection.TransformVector4({ahead.x, ahead.y, ahead.z, 1.0});
    CHECK(clip.w > 0.0 && math::Abs(clip.x) < 1.0e-3 && math::Abs(clip.y) < 1.0e-3);
    // 레벨 섬네일은 편집 카메라로 찍는다.
    CHECK(panel.EditCamera().perspective.location == before.perspective.location);

    // 게임이 맵을 옮기면 놓은 화면도 새 World를 따라간다.
    source.Release(*game.Value());
    source.Follow(nullptr);
    // 새 World를 기다리는 동안 편집 World가 비치지 않는다.
    CHECK(panel.IsEjected() && scene.views.ViewCount(edit) == 0);
    desc.context.high += 1;
    auto next = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
    REQUIRE(next && next.Value()->Initialize() && next.Value()->BeginPlay());
    source.Follow(next.Value().Get());
    CHECK(panel.IsEjected() && scene.views.ViewCount(*next.Value()) == 1);
    CHECK(viewport.Navigation().Camera().perspective.location == point.location);

    viewports.Possess();
    CHECK(!panel.IsEjected() && panel.IsTryoutViewShown());
    CHECK(viewport.GetVisibility() == ui::Visibility::Collapsed && !viewport.IsRealtime());
    CHECK(scene.views.ViewCount(edit) == 1 && scene.views.ViewCount(*next.Value()) == 0);
    CHECK(viewport.Navigation().Camera().perspective.location == before.perspective.location);

    // 직교 보기에서는 자리만 옮긴다. 놓은 채 끝나도 편집 카메라가 돌아온다.
    viewport.SetViewportType(EditorViewportType::Top);
    const EditorViewportCamera top = viewport.Navigation().Camera();
    REQUIRE(viewports.Eject(point));
    CHECK(viewport.ViewportType() == EditorViewportType::Top);
    CHECK(viewport.Navigation().Camera().ortho.location == point.location);
    REQUIRE(viewports.EjectedViewPoint().HasValue());
    CHECK(viewports.EjectedViewPoint()->location == point.location &&
          viewports.EjectedViewPoint()->rotation.pitch == 0.0);
    CHECK(viewport.Navigation().Camera().perspective.location == before.perspective.location);
    // 놓은 동안 바꾼 보기 종류도 돌아온다.
    viewport.SetViewportType(EditorViewportType::Left);
    viewports.Hide();
    CHECK(!panel.IsEjected() && viewport.GetVisibility() == ui::Visibility::Visible);
    CHECK(viewport.ViewportType() == EditorViewportType::Top && !viewport.IsRealtime());
    CHECK(viewport.Navigation().Camera().ortho.location == top.ortho.location);
    CHECK(scene.views.ViewCount(edit) == 1);

    made.Value().Reset();
    source.Follow(nullptr);
    REQUIRE(scene.levels->Close(true));
}

// 조종을 놓은 화면에서 게임 Actor를 고르고 옮긴다(54.5절 — ST10d3): 클릭 결과가 게임 World의
// 선택을 바꾸고, 끌기 하나가 게임 World의 undo 하나다. Movable이 아닌 것은 끌 수 없다.
// 조종을 놓은 화면은 게임 World의 효과에 자기 시점을 알린다. 같은 World를 보는 viewport가 여럿이면
// 지금 viewport의 시점이다(37.21절 STD414).
TEST(LevelViewportPanel_SharesViewWithEffects) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ViewportPanelScene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.levels->Open(FixedId(ViewportPanelLevelId)));
    const WorldSubsystemType subsystems[] = {PlumeWorldSubsystem::Type()};
    WorldDesc desc;
    desc.name = "EffectsGame";
    desc.context = {0x454646454354ull, 1};
    desc.kind = WorldKind::Tryout;
    desc.subsystems = Span<const WorldSubsystemType>(subsystems);
    auto game = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
    REQUIRE(game && game.Value()->Initialize() && game.Value()->BeginPlay());
    const auto* plume = game.Value()->GetSubsystem<PlumeWorldSubsystem>();
    REQUIRE(plume != nullptr);
    ViewportPanelGate gate;
    TryoutWorldSource source(env.allocator, gate);
    source.Follow(game.Value().Get());
    auto shaper =
        SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(env.allocator, env.allocator);
    REQUIRE(shaper);
    TryoutViewports firstViewports(env.allocator);
    TryoutViewports secondViewports(env.allocator);
    LevelViewportPanelArgs args{.views = &scene.views,
                                .commands = &scene.commands,
                                .tryoutViewports = &firstViewports,
                                .tracker = &scene.tracker,
                                .tryoutWorld = &source};
    auto first = SharedPtr<LevelViewportPanel>::TryMake(env.allocator, env.allocator, *scene.levels,
                                                        shaper.Value(), args);
    args.tryoutViewports = &secondViewports;
    auto second = SharedPtr<LevelViewportPanel>::TryMake(env.allocator, env.allocator,
                                                         *scene.levels, shaper.Value(), args);
    REQUIRE(first && second && first.Value()->Initialize() && second.Value()->Initialize());
    auto firstScreen = SharedPtr<ui::Overlay>::TryMake(env.allocator, env.allocator);
    auto secondScreen = SharedPtr<ui::Overlay>::TryMake(env.allocator, env.allocator);
    REQUIRE(firstScreen && secondScreen);

    // 조종하는 동안에는 player 카메라가 있으므로 알리지 않는다.
    firstViewports.Show(firstScreen.Value());
    secondViewports.Show(secondScreen.Value());
    scene.views.NotifyWorldFrame();
    CHECK(plume->EditorView() == nullptr);

    // 지금 viewport(첫 패널)가 다른 World를 보면 둘째 패널이 알린다.
    const Vec3d firstLocation(100.0, 200.0, 300.0);
    const Vec3d secondLocation(-100.0, -200.0, 50.0);
    REQUIRE(scene.tracker.Current() == first.Value().Get());
    REQUIRE(secondViewports.Eject(
        TryoutViewPoint{.location = secondLocation, .rotation = Rotator<double>()}));
    scene.views.NotifyWorldFrame();
    REQUIRE(plume->EditorView() != nullptr);
    CHECK(plume->EditorView()->location == secondLocation);

    REQUIRE(firstViewports.Eject(
        TryoutViewPoint{.location = firstLocation, .rotation = Rotator<double>()}));
    scene.views.NotifyWorldFrame();
    REQUIRE(plume->EditorView() != nullptr);
    CHECK(plume->EditorView()->location == firstLocation);
    scene.tracker.SetCurrent(*second.Value());
    scene.views.NotifyWorldFrame();
    REQUIRE(plume->EditorView() != nullptr);
    CHECK(plume->EditorView()->location == secondLocation);

    // 떠난 World에는 남기지 않는다. 남은 viewport는 다음 프레임에 다시 알린다.
    secondViewports.Possess();
    CHECK(plume->EditorView() == nullptr);
    scene.views.NotifyWorldFrame();
    REQUIRE(plume->EditorView() != nullptr);
    CHECK(plume->EditorView()->location == firstLocation);
    first.Value().Reset();
    CHECK(plume->EditorView() == nullptr);

    second.Value().Reset();
    source.Follow(nullptr);
    REQUIRE(scene.levels->Close(true));
}

TEST(LevelViewportPanel_MovesActorsOfTheEjectedGame) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ViewportPanelScene scene(env);
    REQUIRE(scene.Start(env));
    {
        EjectedGameView view(env.allocator);
        REQUIRE(view.Start(env, scene));
        World& world = *view.game;
        LevelViewportPanel& panel = *view.panel;
        const ObjectHandle moving = view.SpawnActor(Vec3d(), ComponentMobility::Movable);
        const ObjectHandle fixed =
            view.SpawnActor(Vec3d(0.0, 200.0, 0.0), ComponentMobility::Static);
        REQUIRE(!moving.IsNull() && !fixed.IsNull());

        // 클릭: 칸의 인스턴스 → 컴포넌트 → 게임 World의 Actor.
        const ObjectHandle movingRoot = ViewportPanelRoot(world, moving);
        LevelViewportPicking& picking = panel.Picking();
        picking.SetResolver(LevelViewportComponentResolver::CreateLambda(
            [movingRoot](render::RenderInstanceId, render::EditorPickInstanceSlot) noexcept {
                return Optional<editor::EditorPickedItem>(editor::EditorPickedItem{movingRoot});
            }));
        REQUIRE(picking.RequestClick(EditorViewportClick{}, panel.Viewport().PixelSize()));
        Array<render::EditorPickRequest> requests(env.allocator);
        REQUIRE(picking.Collect(requests));
        REQUIRE(requests.Size() == 1);
        picking.NoteDrawn();
        render::EditorPickResult result(env.allocator);
        result.request = requests[0].request;
        result.kind = render::EditorPickKind::Point;
        result.size = IntVec2(1, 1);
        REQUIRE(result.instances.TryPushBack(render::RenderInstanceId{SlotHandle{1, 1}}));
        picking.ApplyResult(result);
        const SelectionSet& selection = view.source.Document()->Selection();
        CHECK(selection.Count() == 1 && selection.Contains(moving));
        CHECK(scene.levels->Document()->Selection().Count() == 0);

        // Movable이 아닌 것만 고르면 기즈모가 없다. 함께 골라도 그것은 남는다.
        const Vec3d fixedAt = ViewportPanelWorldLocation(world, ViewportPanelRoot(world, fixed));
        const ObjectHandle onlyFixed[] = {fixed};
        REQUIRE(view.Select(onlyFixed));
        CHECK(!view.Press(fixedAt));
        const ObjectHandle both[] = {moving, fixed};
        REQUIRE(view.Select(both));
        CHECK(!view.Press(fixedAt));

        TransactionHistory& history = view.source.Document()->History();
        const usize before = history.UndoCount();
        REQUIRE(view.Press(Vec3d()));
        CHECK(panel.Gizmo()->IsDragging() && history.IsOpen());
        REQUIRE(view.Route(ui::PointerEventType::Move, 20.0f));
        REQUIRE(view.Route(ui::PointerEventType::Up, 0.0f));
        CHECK(!panel.Gizmo()->IsDragging() && history.UndoCount() == before + 1);
        CHECK(ViewportPanelWorldLocation(world, movingRoot).x > 1.0);
        CHECK(ViewportPanelNear(ViewportPanelWorldLocation(world, ViewportPanelRoot(world, fixed)),
                                fixedAt));
        CommandHeader header;
        header.document = view.source.Document()->Id();
        CHECK(view.source.Commands().Undo(header).IsSuccess());
        CHECK(ViewportPanelNear(ViewportPanelWorldLocation(world, movingRoot), Vec3d()));
        CHECK(scene.levels->Document()->History().UndoCount() == 0);

        // 게임이 고른 것을 다른 고른 것에 붙이면 부모만 끈다. 문서는 바뀌지 않는다.
        const ObjectHandle child =
            view.SpawnActor(Vec3d(0.0, 0.0, 50.0), ComponentMobility::Movable);
        const ObjectHandle childRoot = ViewportPanelRoot(world, child);
        const ObjectHandle pair[] = {child, moving};
        REQUIRE(view.Select(pair));
        REQUIRE(view.Press(Vec3d()));
        REQUIRE(view.Route(ui::PointerEventType::Up, 0.0f));
        REQUIRE(world.With<SceneComponent>(childRoot, [movingRoot](SceneComponent& value) noexcept {
            return value.AttachTo(movingRoot);
        }));
        const Vec3d relative = ViewportPanelRelative(world, childRoot).translation;
        view.source.Follow(&world);
        REQUIRE(view.Press(Vec3d()));
        REQUIRE(view.Route(ui::PointerEventType::Move, 20.0f));
        REQUIRE(view.Route(ui::PointerEventType::Up, 0.0f));
        CHECK(ViewportPanelWorldLocation(world, movingRoot).x > 1.0);
        CHECK(ViewportPanelNear(ViewportPanelRelative(world, childRoot).translation, relative));

        // 끄는 동안 게임이 하나를 지우고 하나를 고정하면 남은 것만 계속 끌린다.
        const Vec3d far(0.0, 0.0, 100.0);
        const ObjectHandle doomed = view.SpawnActor(far, ComponentMobility::Movable);
        const ObjectHandle frozen = view.SpawnActor(far, ComponentMobility::Movable);
        const ObjectHandle kept = view.SpawnActor(Vec3d(), ComponentMobility::Movable);
        const ObjectHandle frozenRoot = ViewportPanelRoot(world, frozen);
        const ObjectHandle keptRoot = ViewportPanelRoot(world, kept);
        const ObjectHandle three[] = {doomed, frozen, kept};
        REQUIRE(view.Select(three));
        const usize records = history.UndoCount();
        REQUIRE(view.Press(Vec3d()));
        REQUIRE(world.DestroyActor(doomed));
        REQUIRE(world.With<SceneComponent>(frozenRoot, [](SceneComponent& value) noexcept {
            value.SetMobility(ComponentMobility::Static);
        }));
        REQUIRE(view.Route(ui::PointerEventType::Move, 20.0f));
        REQUIRE(view.Route(ui::PointerEventType::Up, 0.0f));
        CHECK(history.UndoCount() == records + 1);
        CHECK(ViewportPanelWorldLocation(world, keptRoot).x > 1.0);
        CHECK(ViewportPanelNear(ViewportPanelWorldLocation(world, frozenRoot), far));

        // 화면의 Undo는 이 화면이 보이는 World의 기록을 되돌린다.
        const ui::CommandList* const generic = panel.GenericCommands();
        REQUIRE(generic != nullptr);
        CHECK(generic->IsEnabled(GenericUndoCommand) && generic->Execute(GenericUndoCommand));
        CHECK(ViewportPanelNear(ViewportPanelWorldLocation(world, keptRoot), Vec3d()));
        CHECK(generic->IsEnabled(GenericRedoCommand) && generic->Execute(GenericRedoCommand));
        CHECK(ViewportPanelWorldLocation(world, keptRoot).x > 1.0);
    }

    REQUIRE(scene.levels->Close(true));
}

// 놓은 화면의 K가 고른 Actor의 값을 편집 레벨의 같은 Actor에 남긴다(54.7절 — ST10d4). 기록은 편집
// 레벨의 것 하나다. 편집 World에 없는 Actor만 골랐거나 다른 값이 없으면 꺼진다.
TEST(LevelViewportPanel_KeepsTheChangesOfTheGame) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ViewportPanelScene scene(env);
    REQUIRE(scene.Start(env));
    {
        EjectedGameView view(env.allocator);
        REQUIRE(view.Start(env, scene));
        World& game = *view.game;
        World& edit = *scene.levels->GetWorld();
        constexpr Guid entity{0x4B454550ull, 1};
        const ObjectHandle placed =
            EjectedGameView::SpawnActorIn(edit, Vec3d(), ComponentMobility::Movable, entity);
        const ObjectHandle playing =
            EjectedGameView::SpawnActorIn(game, Vec3d(), ComponentMobility::Movable, entity);
        const ObjectHandle spawned = view.SpawnActor(Vec3d(), ComponentMobility::Movable);
        REQUIRE(!placed.IsNull() && !playing.IsNull() && !spawned.IsNull());
        const ObjectHandle placedRoot = ViewportPanelRoot(edit, placed);
        const ui::CommandList* const commands = view.panel->LevelCommands();
        REQUIRE(commands != nullptr);
        CHECK(commands->IsMapped(LevelEditorKeepSimulationChangesCommand));
        CHECK(!commands->IsEnabled(LevelEditorKeepSimulationChangesCommand));

        const ObjectHandle onlyPlaying[] = {playing};
        REQUIRE(view.Select(onlyPlaying));
        CHECK(!commands->IsEnabled(LevelEditorKeepSimulationChangesCommand));
        const auto move = [&game](ObjectHandle actor, const Vec3d& to) noexcept {
            return game
                .With<SceneComponent>(
                    ViewportPanelRoot(game, actor),
                    [&to](SceneComponent& value) noexcept { return value.SetRelativeLocation(to); })
                .IsOk();
        };
        const Vec3d moved(30.0, 40.0, 50.0);
        REQUIRE(move(playing, moved) && move(spawned, moved));
        CHECK(commands->IsEnabled(LevelEditorKeepSimulationChangesCommand));
        const ObjectHandle onlySpawned[] = {spawned};
        REQUIRE(view.Select(onlySpawned));
        CHECK(!commands->IsEnabled(LevelEditorKeepSimulationChangesCommand));

        const ObjectHandle both[] = {spawned, playing};
        REQUIRE(view.Select(both));
        TransactionHistory& history = scene.levels->Document()->History();
        const usize gameRecords = view.source.Document()->History().UndoCount();
        const usize records = history.UndoCount();
        CHECK(view.panel
                  ->OnKeyEvent(ui::KeyEvent{.input = input::InputEvent::KeyDown(input::Key::K),
                                            .chord = {.key = input::Key::K}})
                  .IsHandled());
        CHECK(ViewportPanelNear(ViewportPanelRelative(edit, placedRoot).translation, moved));
        CHECK(history.UndoCount() == records + 1);
        CHECK(view.source.Document()->History().UndoCount() == gameRecords);
        CHECK(!commands->IsEnabled(LevelEditorKeepSimulationChangesCommand));

        CommandHeader header;
        header.document = scene.levels->Document()->Id();
        CHECK(scene.levels->Commands().Undo(header).IsSuccess());
        CHECK(ViewportPanelNear(ViewportPanelRelative(edit, placedRoot).translation, Vec3d()));

        // 편집 World를 보이면 가져올 것이 없다.
        view.viewports.Possess();
        CHECK(!commands->IsEnabled(LevelEditorKeepSimulationChangesCommand));
    }

    REQUIRE(scene.levels->Close(true));
}

// 기즈모를 끄는 도중 조종을 다시 잡으면 끌기가 게임 World의 기록에서 끝난다.
TEST(LevelViewportPanel_PossessEndsTheGameDrag) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ViewportPanelScene scene(env);
    REQUIRE(scene.Start(env));
    {
        EjectedGameView view(env.allocator);
        REQUIRE(view.Start(env, scene));
        const ObjectHandle actor = view.SpawnActor(Vec3d(), ComponentMobility::Movable);
        const ObjectHandle handles[] = {actor};
        REQUIRE(!actor.IsNull() && view.Select(handles));
        TransactionHistory& history = view.source.Document()->History();
        const usize records = history.UndoCount();
        REQUIRE(view.Press(Vec3d()));
        LevelViewportPanel& panel = *view.panel;
        REQUIRE(panel.Gizmo()->IsDragging());
        CHECK(history.IsOpen());
        REQUIRE(view.Route(ui::PointerEventType::Move, 20.0f));

        view.viewports.Possess();
        CHECK(!panel.Gizmo()->IsDragging() && !history.IsOpen());
        CHECK(history.UndoCount() == records + 1);
        CHECK(!view.app.HasMouseCapture(panel.Viewport(), 0, 0));
        CHECK(!scene.levels->Document()->History().IsOpen());
    }

    REQUIRE(scene.levels->Close(true));
}

// 편집 모드를 켠 채 조종을 놓으면 게임 World의 화면은 모드를 건너뛴다(54장 STD396). 다시 잡으면
// 모드가 돌아온다.
TEST(LevelViewportPanel_EjectSkipsTheEditorMode) {
    // view를 채울 때 렌더러와 후처리 기본값 CVar를 읽는다.
    rocks::test::config::ConfigFixture settings(rocks::test::config::DevelopmentRules());
    REQUIRE(render::RegisterRendererSettings(settings.Context()) &&
            RegisterWorldIntegrationSettings(settings.Context()));
    REQUIRE(settings.Context().Sync() && settings.Context().CompleteStartup());
    AssetEnv env;
    REQUIRE(env.Ready());
    ViewportPanelScene scene(env);
    REQUIRE(scene.Start(env));
    texture_preview_test::TexturePreviewTestBench rendering;
    REQUIRE(rendering.Start());
    ModeScript script(env.allocator);
    EditorModeManager modes(env.allocator);
    ProvideModeServices(modes);
    auto token = RegisterScriptedMode(modes, script, "A", 1);
    REQUIRE(token);
    script.takesPress = true;
    script.takesKey = true;
    script.usesTransformGizmo = false;
    REQUIRE(modes.Activate("A"));
    {
        EjectedGameView view(env.allocator);
        REQUIRE(view.Start(env, scene, &modes, rendering.scenes.Get()));
        LevelViewportPanel& panel = *view.panel;
        const auto draw = [&scene, &env](World& world) noexcept {
            render::ViewDesc views[1];
            SceneViewElements elements(env.allocator);
            const bool drawn = scene.views.FillViews(world, views) == 1 &&
                               scene.views.DrawViewElements(views[0], elements).IsOk();
            scene.views.NotifyDrawn();
            return drawn;
        };
        REQUIRE(panel.IsEjected());
        script.events.Clear();
        script.drawn = 0;

        // 모드가 받을 누름과 숨길 기즈모가 게임 Actor를 옮긴다.
        const ObjectHandle actor = view.SpawnActor(Vec3d(), ComponentMobility::Movable);
        const ObjectHandle handles[] = {actor};
        REQUIRE(!actor.IsNull() && view.Select(handles));
        const TransactionHistory& history = view.source.Document()->History();
        const usize records = history.UndoCount();
        REQUIRE(view.DrawFrame());
        REQUIRE(draw(*view.game));
        REQUIRE(view.Press(Vec3d()));
        REQUIRE(view.Route(ui::PointerEventType::Move, 20.0f));
        // 끄는 도중의 알림도 끌기를 놓지 않는다.
        modes.RequestUpdate();
        CHECK(panel.Gizmo()->IsDragging());
        REQUIRE(view.Route(ui::PointerEventType::Up, 0.0f));
        CHECK(history.UndoCount() == records + 1);
        CHECK(script.Take("") && script.drawn == 0);

        // 모드가 시작한 일은 놓은 동안에도 Tick에서 끝난다.
        script.needsTick = true;
        modes.RequestUpdate();
        CHECK(panel.IsTickingMode());
        REQUIRE(view.DrawFrame());
        CHECK(script.Take("T"));
        script.needsTick = false;

        // 놓은 동안 켠 모드도 편집 화면이 돌아온 뒤에 나타난다.
        REQUIRE(modes.Activate(SelectionModeId));
        REQUIRE(modes.Activate("A"));
        CHECK(script.Take("XE"));

        // 다시 잡으면 편집 화면이 숨으므로 모드에 hover가 가지 않는다.
        view.viewports.Possess();
        CHECK(!panel.IsEjected() && script.Take(""));
        view.viewports.Hide();
        REQUIRE(view.DrawFrame());
        REQUIRE(draw(*scene.levels->GetWorld()));
        CHECK(script.drawn == 1);
    }

    {
        // 놓은 채 끝나면 화면이 그대로이므로 모드가 지금 포인터 자리부터 받는다.
        EjectedGameView view(env.allocator);
        REQUIRE(view.Start(env, scene, &modes, rendering.scenes.Get()));
        script.events.Clear();
        REQUIRE(view.Route(ui::PointerEventType::Move, ViewportPanelFrameSize.x * 0.5f));
        CHECK(script.Take(""));
        view.viewports.Hide();
        CHECK(!view.panel->IsEjected() && script.Take("H"));

        // 게임 화면이 덮으면 hover가 끝난다.
        auto screen = SharedPtr<ui::Overlay>::TryMake(env.allocator, env.allocator);
        REQUIRE(screen);
        view.viewports.Show(screen.Value());
        CHECK(script.Take("h"));
        view.viewports.Hide();
        CHECK(script.Take(""));
    }

    REQUIRE(modes.Activate(SelectionModeId));
    token.Value().Reset();
    REQUIRE(scene.levels->Close(true));
}

// 레벨 gizmo다(Docs/Design/RocksStrata 42.8절 4·5·7 — STD245): hover, 제자리 놓기는 기록 없음,
// 끌기 하나 = undo 하나("Move Actors"·"Scale Actors"), undo로 되돌림, Alt 누름은 받지 않음, 옮기고
// 돌리고 키운 부모 아래 actor는 world 축으로만 움직임(상대 값은 부모 틀), 절대 위치 actor는 상대
// 값이 곧 world, 혼자 키운 pivot actor는 위치를 쓰지 않음, 크기는 UE FromStart·Directional, 조상이
// 함께 선택된 actor는 따로 옮기지 않음, W·E·R·Space·Ctrl+` 명령.
TEST(LevelViewportPanel_GizmoDragIsOneUndo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ViewportPanelScene scene(env);
    REQUIRE(scene.Start(env));
    auto shaper =
        SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(env.allocator, env.allocator);
    REQUIRE(shaper);
    const LevelViewportPanelArgs args{
        .views = &scene.views, .commands = &scene.commands, .tracker = &scene.tracker};
    auto made = SharedPtr<LevelViewportPanel>::TryMake(env.allocator, env.allocator, *scene.levels,
                                                       shaper.Value(), args);
    REQUIRE(made);
    LevelViewportPanel& panel = *made.Value();
    REQUIRE(panel.Initialize());
    LevelViewportGizmo* gizmo = panel.Gizmo();
    REQUIRE(gizmo != nullptr);

    // 창에 붙여 배치해야 viewport 물리 크기가 생긴다(gizmo 투영).
    ui::ManualClock clock;
    ui::Application app(env.allocator);
    app.SetClock(clock.Function());
    auto host = SharedPtr<ui::Overlay>::TryMake(env.allocator, env.allocator);
    REQUIRE(host);
    REQUIRE(host.Value()->TryAddChild(made.Value()));
    app.SetRoot(host.Value());
    clock.Advance(ViewportPanelFrameSeconds);
    app.BeginFrame();
    REQUIRE(app.PrepareLayout(ui::Geometry::Root(ViewportPanelFrameSize, {}), 1));

    // 명령: 모드 라디오·차례 바꿈·좌표계 차례(42.8절 5).
    const ui::CommandList* commands = panel.Commands();
    REQUIRE(commands != nullptr);
    CHECK(gizmo->Mode() == EditorViewportGizmoMode::Translate);
    CHECK(commands->IsChecked(EditorViewportTranslateModeCommand));
    CHECK(commands->Execute(EditorViewportRotateModeCommand));
    CHECK(gizmo->Mode() == EditorViewportGizmoMode::Rotate);
    CHECK(commands->IsChecked(EditorViewportRotateModeCommand));
    CHECK(!commands->IsChecked(EditorViewportTranslateModeCommand));
    CHECK(commands->Execute(EditorViewportCycleGizmoModeCommand));
    CHECK(gizmo->Mode() == EditorViewportGizmoMode::Scale);
    CHECK(commands->Execute(EditorViewportCycleGizmoModeCommand));
    CHECK(gizmo->Mode() == EditorViewportGizmoMode::Translate);
    CHECK(gizmo->Space() == EditorViewportGizmoSpace::World);
    CHECK(commands->Execute(EditorViewportCycleCoordinateSystemCommand));
    CHECK(gizmo->Space() == EditorViewportGizmoSpace::Local);
    CHECK(commands->Execute(EditorViewportCycleCoordinateSystemCommand));
    CHECK(gizmo->Space() == EditorViewportGizmoSpace::Parent);
    CHECK(commands->Execute(EditorViewportCycleCoordinateSystemCommand));
    CHECK(gizmo->Space() == EditorViewportGizmoSpace::World);
    // 고르기 명령은 라디오다(42.8절 9).
    for (const EditorViewportGizmoSpaceCommand& command : EditorViewportGizmoSpaceCommands) {
        CHECK(commands->Execute(command.id));
        CHECK(gizmo->Space() == command.space);
        for (const EditorViewportGizmoSpaceCommand& other : EditorViewportGizmoSpaceCommands) {
            CHECK(commands->IsChecked(other.id) == (other.id == command.id));
        }
    }

    CHECK(commands->Execute(EditorViewportWorldSpaceCommand));
    // 키 E는 패널 명령 목록으로 Rotate Mode다(UE 단축키).
    CHECK(panel
              .OnKeyEvent(ui::KeyEvent{.input = input::InputEvent::KeyDown(input::Key::E),
                                       .chord = ui::KeyChord{.key = input::Key::E}})
              .IsHandled());
    CHECK(gizmo->Mode() == EditorViewportGizmoMode::Rotate);
    CHECK(commands->Execute(EditorViewportTranslateModeCommand));

    // 넘겨 받는 키(37.17절 STD276 — Outliner가 받지 않은 키): R은 Scale Mode, tracker는 지금
    // viewport에 보낸다. viewport 자체를 바꾸는 Ctrl+R(Realtime)은 받지 않는다. F는 레벨이 없어
    // 꺼졌으니 받지 않는다(키는 위로 간다). 패널이 없는 tracker는 거짓이다.
    CHECK(panel.ProcessForwardedKey(ui::KeyChord{.key = input::Key::R}, false));
    CHECK(gizmo->Mode() == EditorViewportGizmoMode::Scale);
    CHECK(scene.tracker.ProcessForwardedKey(ui::KeyChord{.key = input::Key::W}, false));
    CHECK(gizmo->Mode() == EditorViewportGizmoMode::Translate);
    const bool realtime = panel.Viewport().IsRealtime();
    CHECK(!panel.ProcessForwardedKey(EditorViewportRealtimeChord, false));
    CHECK(panel.Viewport().IsRealtime() == realtime);
    CHECK(!panel.ProcessForwardedKey(EditorViewportFrameSelectedChord, false));
    {
        LevelViewportTracker empty(env.allocator);
        CHECK(!empty.ProcessForwardedKey(ui::KeyChord{.key = input::Key::E}, false));
    }

    // Select 모드(42.8절 5 개정 9 — UE SelectMode Q): 라디오가 Select로 가고, Space 순환은
    // 그대로이며(UE OnCycleWidgetMode), 넘겨 받는 Q도 같다. W로 돌아온다.
    CHECK(panel
              .OnKeyEvent(ui::KeyEvent{.input = input::InputEvent::KeyDown(input::Key::Q),
                                       .chord = ui::KeyChord{.key = input::Key::Q}})
              .IsHandled());
    CHECK(gizmo->Mode() == EditorViewportGizmoMode::Select);
    CHECK(commands->IsChecked(EditorViewportSelectModeCommand));
    CHECK(!commands->IsChecked(EditorViewportTranslateModeCommand));
    CHECK(commands->Execute(EditorViewportCycleGizmoModeCommand));
    CHECK(gizmo->Mode() == EditorViewportGizmoMode::Select);
    CHECK(commands->Execute(EditorViewportTranslateModeCommand));
    CHECK(gizmo->Mode() == EditorViewportGizmoMode::Translate);
    CHECK(panel.ProcessForwardedKey(ui::KeyChord{.key = input::Key::Q}, false));
    CHECK(gizmo->Mode() == EditorViewportGizmoMode::Select);
    CHECK(commands->Execute(EditorViewportTranslateModeCommand));

    // 레벨이 없으면 잡을 것이 없다.
    EditorViewportPointer pointer;
    pointer.dpiScale = panel.Viewport().DpiScale();
    pointer.pixel = Vec2d(10.0, 10.0);
    CHECK(!gizmo->OnPress(pointer));

    REQUIRE(scene.levels->Open(FixedId(ViewportPanelLevelId)));
    World* world = scene.levels->GetWorld();
    REQUIRE(world != nullptr);
    const OutlinerEditTarget target = MakeOutlinerLevelTarget(env.allocator, *scene.levels);
    const CommandResult parent = OutlinerActions::PlaceActor(
        target, scene.levels->Document()->Revision(), ObjectTypeIdOf<Actor>(), "Actor",
        Vec3d(ViewportPanelGizmoParentX, 0.0, 0.0), false);
    REQUIRE(parent.IsSuccess());
    const CommandResult child = OutlinerActions::PlaceActor(
        target, scene.levels->Document()->Revision(), ObjectTypeIdOf<Actor>(), "Actor",
        Vec3d(ViewportPanelGizmoChildX, 0.0, 0.0), false);
    REQUIRE(child.IsSuccess());
    // 부모 틀은 옮기고 돌리고 키운 것이다 — 단위 틀이면 world·상대 혼동을 못 잡는다.
    const ObjectHandle parentRoot = ViewportPanelRoot(*world, parent.created);
    const ObjectHandle childRoot = ViewportPanelRoot(*world, child.created);
    REQUIRE(!parentRoot.IsNull());
    REQUIRE(!childRoot.IsNull());
    Transform parentFrame;
    parentFrame.translation = Vec3d(ViewportPanelGizmoParentX, ViewportPanelGizmoParentY, 0.0);
    parentFrame.rotation = Quatd::FromUnitAxisAngle(
        Vec3d::UnitZ(), math::DegreesToRadians(ViewportPanelGizmoParentYaw));
    parentFrame.scale = Vec3d::Splat(ViewportPanelGizmoParentScale);
    auto framed =
        world->With<SceneComponent>(parentRoot, [&parentFrame](SceneComponent& scene) noexcept {
            return scene.SetRelativeTransform(parentFrame).IsOk();
        });
    REQUIRE(framed);
    REQUIRE(framed.Value());
    world->FlushDeferredEditEffects();
    const ObjectHandle dragged[] = {child.created};
    REQUIRE(OutlinerActions::Attach(target, scene.levels->Document()->Revision(), dragged,
                                    parent.created)
                .IsSuccess());
    world->FlushDeferredEditEffects();
    // 붙인 뒤에도 자식 world 위치는 그대로다(상대 값은 부모 틀 기준).
    const Vec3d childWorld(ViewportPanelGizmoChildX, 0.0, 0.0);
    CHECK(ViewportPanelNear(ViewportPanelWorldLocation(*world, childRoot), childWorld));
    const Transform childStart = ViewportPanelRelative(*world, childRoot);
    CHECK(!ViewportPanelNear(childStart.translation, childWorld));
    REQUIRE(OutlinerActions::Select(target, dragged).IsSuccess());

    // 이동 X 손잡이(자식 자리) 픽셀이다.
    auto projection = EditorViewportProjection::Make(panel.Viewport().Navigation().Camera(),
                                                     panel.Viewport().PixelSize());
    REQUIRE(projection);
    const Optional<Vec2d> handle =
        ViewportPanelGizmoPixel(*projection, childWorld, Vec3d::UnitX(),
                                ViewportPanelTranslateHandleUnits, pointer.dpiScale);
    REQUIRE(handle);
    pointer.pixel = *handle;
    gizmo->OnHover(Optional<EditorViewportPointer>(pointer));
    CHECK(gizmo->Hovered() == EditorViewportGizmoPart::TranslateX);
    gizmo->OnHover(Optional<EditorViewportPointer>());
    CHECK(gizmo->Hovered() == EditorViewportGizmoPart::None);

    // 손잡이를 쥔 동안 편집 키(H·Escape·Delete)는 받지 않는다 — 받으면 gizmo 기록에 들어가 놓을 때
    // 되돌려진다.
    {
        const auto press = [&panel](input::Key key) noexcept {
            return panel
                .OnKeyEvent(ui::KeyEvent{.input = input::InputEvent::KeyDown(key),
                                         .chord = ui::KeyChord{.key = key}})
                .IsHandled();
        };
        CHECK(gizmo->OnPress(pointer));
        CHECK(gizmo->IsDragging());
        CHECK(!press(input::Key::H) && !press(input::Key::Escape) && !press(input::Key::Delete));
        gizmo->OnRelease(pointer);
        CHECK(!world->IsActorTemporarilyHiddenInEditor(child.created));
        CHECK(scene.levels->Document()->Selection().Contains(child.created));
    }

    // Ctrl+Alt 누름은 받지 않는다(사각형 선택). Alt만 누르면 복제 끌기다
    // (LevelViewportGizmoDuplicateTests).
    TransactionHistory& history = scene.levels->Document()->History();
    const usize undoStart = history.UndoCount();
    pointer.modifiers.alt = true;
    pointer.modifiers.control = true;
    CHECK(!gizmo->OnPress(pointer));
    pointer.modifiers = {};

    // Select 모드는 손잡이 자리도 잡지 않고 hover도 없다(42.8절 5 개정 9 — 누름은 클릭 선택으로
    // 간다).
    gizmo->SetMode(EditorViewportGizmoMode::Select);
    gizmo->OnHover(Optional<EditorViewportPointer>(pointer));
    CHECK(gizmo->Hovered() == EditorViewportGizmoPart::None);
    CHECK(!gizmo->OnPress(pointer));
    CHECK(!gizmo->IsDragging());
    CHECK(history.UndoCount() == undoStart);
    gizmo->SetMode(EditorViewportGizmoMode::Translate);

    // 제자리 놓기는 기록이 없다.
    REQUIRE(gizmo->OnPress(pointer));
    CHECK(gizmo->IsDragging());
    gizmo->OnRelease(pointer);
    CHECK(!gizmo->IsDragging());
    CHECK(history.UndoCount() == undoStart);

    // 끌기 하나(걸음 셋)는 undo 하나다. 자식은 world X로만 움직인다(상대 값은 부모 틀로 바뀐다).
    // 끄는 동안만 가이드가 보인다(42.8절 8).
    const EditorViewportGizmoGuideView* guide = panel.GizmoGuide();
    REQUIRE(guide != nullptr);
    CHECK(!guide->Guide());
    REQUIRE(gizmo->OnPress(pointer));
    REQUIRE(guide->Guide());
    CHECK(guide->LabelText() == "0.0 cm");
    CHECK(guide->Guide()->lineCount == 0);
    for (uint32 step = 0; step < 3; ++step) {
        pointer.pixel.x += 15.0;
        gizmo->OnDrag(pointer);
        // 에디터처럼 걸음 사이에 편집 World가 새 자리를 반영한다(점선은 지금 자리까지다).
        world->FlushDeferredEditEffects();
    }

    REQUIRE(guide->Guide());
    CHECK(guide->Guide()->lineCount == 1);
    CHECK(guide->LabelText() != "0.0 cm");
    // 값 글 상자까지 배치된다(그리기는 셸 self-check가 본다).
    clock.Advance(ViewportPanelFrameSeconds);
    app.BeginFrame();
    REQUIRE(app.PrepareLayout(ui::Geometry::Root(ViewportPanelFrameSize, {}), 1));
    CHECK(!guide->LabelText().IsEmpty());
    gizmo->OnRelease(pointer);
    CHECK(!guide->Guide());
    CHECK(guide->LabelText().IsEmpty());
    world->FlushDeferredEditEffects();
    CHECK(history.UndoCount() == undoStart + 1);
    CHECK(history.NextUndoTitle() == "Move Actors");
    const Vec3d moved = ViewportPanelWorldLocation(*world, childRoot);
    CHECK(moved.x > ViewportPanelGizmoChildX);
    CHECK(math::Abs(moved.y) <= ViewportPanelGizmoTolerance);
    CHECK(math::Abs(moved.z) <= ViewportPanelGizmoTolerance);
    CHECK(ViewportPanelRelative(*world, parentRoot).translation == parentFrame.translation);

    // undo는 끌기 전 값으로 되돌린다.
    CommandHeader header;
    header.document = scene.levels->Document()->Id();
    REQUIRE(scene.levels->Commands().Undo(header).IsSuccess());
    world->FlushDeferredEditEffects();
    CHECK(ViewportPanelRelative(*world, childRoot).translation == childStart.translation);

    // 부모와 자식을 함께 고르면 자식은 따로 옮기지 않는다(부모가 옮기면 따라온다). 틀은 마지막으로
    // 고른 끌 수 있는 actor(부모)다.
    const ObjectHandle both[] = {parent.created, child.created};
    REQUIRE(OutlinerActions::Select(target, both).IsSuccess());
    const Optional<Vec2d> parentHandle =
        ViewportPanelGizmoPixel(*projection, parentFrame.translation, Vec3d::UnitX(),
                                ViewportPanelTranslateHandleUnits, pointer.dpiScale);
    REQUIRE(parentHandle);
    pointer.pixel = *parentHandle;
    REQUIRE(gizmo->OnPress(pointer));
    pointer.pixel.x += 30.0;
    gizmo->OnDrag(pointer);
    gizmo->OnRelease(pointer);
    world->FlushDeferredEditEffects();
    CHECK(ViewportPanelRelative(*world, parentRoot).translation.x > ViewportPanelGizmoParentX);
    CHECK(ViewportPanelRelative(*world, childRoot).translation == childStart.translation);
    REQUIRE(scene.levels->Commands().Undo(header).IsSuccess());
    world->FlushDeferredEditEffects();

    // 컴포넌트를 고르면 그 컴포넌트만 옮긴다(47장 STD295) — Actor 루트는 그대로다.
    const CommandResult part = scene.levels->StructureCommands().AddComponent(
        header, child.created, ObjectTypeIdOf<SceneComponent>());
    REQUIRE(part.IsSuccess());
    world->FlushDeferredEditEffects();
    const Vec3d partWorld = ViewportPanelWorldLocation(*world, part.created);
    const Transform partStart = ViewportPanelRelative(*world, part.created);
    const ObjectHandle withPart[] = {child.created, part.created};
    REQUIRE(OutlinerActions::Select(target, withPart).IsSuccess());
    const Optional<Vec2d> partHandle =
        ViewportPanelGizmoPixel(*projection, partWorld, Vec3d::UnitX(),
                                ViewportPanelTranslateHandleUnits, pointer.dpiScale);
    REQUIRE(partHandle);
    pointer.pixel = *partHandle;
    REQUIRE(gizmo->OnPress(pointer));
    pointer.pixel.x += 30.0;
    gizmo->OnDrag(pointer);
    gizmo->OnRelease(pointer);
    world->FlushDeferredEditEffects();
    CHECK(ViewportPanelWorldLocation(*world, part.created).x > partWorld.x);
    CHECK(ViewportPanelRelative(*world, childRoot).translation == childStart.translation);
    REQUIRE(scene.levels->Commands().Undo(header).IsSuccess());
    world->FlushDeferredEditEffects();
    CHECK(ViewportPanelRelative(*world, part.created).translation == partStart.translation);

    // 균일 크기: 화면 오른쪽 위로 나눗수만큼 끌면 상대 크기가 두 배다("Scale Actors" — UE
    // FromStart·Directional). 혼자 키운 pivot actor는 위치를 쓰지 않는다(상대 위치 그대로).
    REQUIRE(OutlinerActions::Select(target, dragged).IsSuccess());
    CHECK(commands->Execute(EditorViewportScaleModeCommand));
    const Optional<Vec2d> originPixel = projection->WorldToPixel(childWorld);
    REQUIRE(originPixel);
    const Vec2d upRight = Vec2d(1.0, -1.0) / math::Sqrt(2.0);
    pointer.pixel = *originPixel + Vec2d(4.0, 3.0);
    REQUIRE(gizmo->OnPress(pointer));
    pointer.pixel += upRight * ViewportPanelScaleDivisor;
    gizmo->OnDrag(pointer);
    gizmo->OnRelease(pointer);
    world->FlushDeferredEditEffects();
    CHECK(history.NextUndoTitle() == "Scale Actors");
    const Transform scaled = ViewportPanelRelative(*world, childRoot);
    CHECK(math::Abs(scaled.scale.x - childStart.scale.x * 2.0) <= ViewportPanelGizmoTolerance);
    CHECK(math::Abs(scaled.scale.y - childStart.scale.y * 2.0) <= ViewportPanelGizmoTolerance);
    CHECK(math::Abs(scaled.scale.z - childStart.scale.z * 2.0) <= ViewportPanelGizmoTolerance);
    CHECK(scaled.translation == childStart.translation);
    CHECK(scaled.rotation == childStart.rotation);
    REQUIRE(scene.levels->Commands().Undo(header).IsSuccess());
    world->FlushDeferredEditEffects();

    // 회전(부모 틀 아래, 혼자 — pivot): Z 고리를 잡고 끌면 world 회전이 Z 둘레로만 바뀌고 위치는
    // 쓰지 않는다("Rotate Actors"). 고리 점은 카메라 쪽에서 30° 돌린 자리다(다른 고리와 만나는
    // 축 위 점을 피한다).
    CHECK(commands->Execute(EditorViewportRotateModeCommand));
    const Vec3d eye = panel.Viewport().Navigation().Camera().perspective.location;
    const Vec3d toEye = eye - childWorld;
    const double planar = math::Sqrt(toEye.x * toEye.x + toEye.y * toEye.y);
    REQUIRE(planar > 0.0);
    const double ringTurn = math::DegreesToRadians(ViewportPanelRingTurnDegrees);
    const Vec3d front(toEye.x / planar, toEye.y / planar, 0.0);
    const Vec3d ringPoint(front.x * math::Cos(ringTurn) - front.y * math::Sin(ringTurn),
                          front.x * math::Sin(ringTurn) + front.y * math::Cos(ringTurn), 0.0);
    const Optional<Vec2d> ring = ViewportPanelGizmoPixel(*projection, childWorld, ringPoint,
                                                         ViewportPanelRingUnits, pointer.dpiScale);
    REQUIRE(ring);
    pointer.pixel = *ring;
    gizmo->OnHover(Optional<EditorViewportPointer>(pointer));
    REQUIRE(gizmo->Hovered() == EditorViewportGizmoPart::RotateZ);
    REQUIRE(gizmo->OnPress(pointer));
    pointer.pixel.x += 20.0;
    gizmo->OnDrag(pointer);
    gizmo->OnRelease(pointer);
    world->FlushDeferredEditEffects();
    CHECK(history.NextUndoTitle() == "Rotate Actors");
    auto turned = world->With<SceneComponent>(
        childRoot, [](SceneComponent& scene) noexcept { return scene.WorldQuaternion(); });
    REQUIRE(turned);
    CHECK(math::Abs(turned.Value().x) <= ViewportPanelGizmoTolerance);
    CHECK(math::Abs(turned.Value().y) <= ViewportPanelGizmoTolerance);
    CHECK(math::Abs(turned.Value().z) > ViewportPanelGizmoTolerance);
    CHECK(ViewportPanelRelative(*world, childRoot).translation == childStart.translation);
    CHECK(ViewportPanelNear(ViewportPanelWorldLocation(*world, childRoot), childWorld));
    REQUIRE(scene.levels->Commands().Undo(header).IsSuccess());
    world->FlushDeferredEditEffects();
    CHECK(ViewportPanelRelative(*world, childRoot).rotation == childStart.rotation);

    // 시작 크기 0인 축이 있으면 UE처럼 더하는 Offset 방식이다: 나눗수만큼 끌면 각 성분에 1을
    // 더한다(곱하면 0 축은 끝내 0이다).
    auto zeroed = world->With<SceneComponent>(childRoot, [](SceneComponent& scene) noexcept {
        Transform value = scene.RelativeTransform();
        value.scale.x = 0.0;
        return scene.SetRelativeTransform(value).IsOk();
    });
    REQUIRE(zeroed);
    REQUIRE(zeroed.Value());
    world->FlushDeferredEditEffects();
    CHECK(commands->Execute(EditorViewportScaleModeCommand));
    pointer.pixel = *originPixel + Vec2d(4.0, 3.0);
    REQUIRE(gizmo->OnPress(pointer));
    pointer.pixel += upRight * ViewportPanelScaleDivisor;
    gizmo->OnDrag(pointer);
    gizmo->OnRelease(pointer);
    world->FlushDeferredEditEffects();
    const Transform offset = ViewportPanelRelative(*world, childRoot);
    CHECK(math::Abs(offset.scale.x - 1.0) <= ViewportPanelGizmoTolerance);
    CHECK(math::Abs(offset.scale.y - (childStart.scale.y + 1.0)) <= ViewportPanelGizmoTolerance);
    CHECK(math::Abs(offset.scale.z - (childStart.scale.z + 1.0)) <= ViewportPanelGizmoTolerance);
    REQUIRE(scene.levels->Commands().Undo(header).IsSuccess());
    auto restored =
        world->With<SceneComponent>(childRoot, [&childStart](SceneComponent& scene) noexcept {
            return scene.SetRelativeTransform(childStart).IsOk();
        });
    REQUIRE(restored);
    REQUIRE(restored.Value());
    world->FlushDeferredEditEffects();

    // Parent 좌표계(42.8절 9): 자식이 따로 돌아 있어도 X 손잡이는 부모의 X 축이다. 그 축으로 끌면
    // 상대 위치가 X만 바뀐다.
    auto spun =
        world->With<SceneComponent>(childRoot, [&childStart](SceneComponent& scene) noexcept {
            Transform value = childStart;
            value.rotation = Quatd::FromUnitAxisAngle(
                Vec3d::UnitZ(), math::DegreesToRadians(ViewportPanelGizmoChildYaw));
            return scene.SetRelativeTransform(value).IsOk();
        });
    REQUIRE(spun);
    REQUIRE(spun.Value());
    world->FlushDeferredEditEffects();
    CHECK(commands->Execute(EditorViewportTranslateModeCommand));
    CHECK(commands->Execute(EditorViewportParentSpaceCommand));
    const Vec3d parentX = parentFrame.rotation.GetAxisX();
    const Optional<Vec2d> parentAxis = ViewportPanelGizmoPixel(
        *projection, childWorld, parentX, ViewportPanelTranslateHandleUnits, pointer.dpiScale);
    REQUIRE(parentAxis);
    pointer.pixel = *parentAxis;
    gizmo->OnHover(Optional<EditorViewportPointer>(pointer));
    REQUIRE(gizmo->Hovered() == EditorViewportGizmoPart::TranslateX);
    REQUIRE(gizmo->OnPress(pointer));
    pointer.pixel += (*parentAxis - *originPixel);
    gizmo->OnDrag(pointer);
    gizmo->OnRelease(pointer);
    world->FlushDeferredEditEffects();
    const Vec3d alongParent = ViewportPanelRelative(*world, childRoot).translation;
    CHECK(alongParent.x > childStart.translation.x + ViewportPanelGizmoTolerance);
    CHECK(math::Abs(alongParent.y - childStart.translation.y) <= ViewportPanelGizmoTolerance);
    CHECK(math::Abs(alongParent.z - childStart.translation.z) <= ViewportPanelGizmoTolerance);
    REQUIRE(scene.levels->Commands().Undo(header).IsSuccess());
    world->FlushDeferredEditEffects();

    // 크기 모드는 Local이지만 고른 좌표계는 남는다.
    CHECK(commands->Execute(EditorViewportScaleModeCommand));
    CHECK(gizmo->Space() == EditorViewportGizmoSpace::Parent);
    CHECK(commands->Execute(EditorViewportTranslateModeCommand));

    // 부모가 없는 actor는 Parent에서 자기 회전과 무관하게 World 축이다.
    const ObjectHandle rootOnly[] = {parent.created};
    REQUIRE(OutlinerActions::Select(target, rootOnly).IsSuccess());
    const Optional<Vec2d> rootHandle =
        ViewportPanelGizmoPixel(*projection, parentFrame.translation, Vec3d::UnitX(),
                                ViewportPanelTranslateHandleUnits, pointer.dpiScale);
    REQUIRE(rootHandle);
    pointer.pixel = *rootHandle;
    gizmo->OnHover(Optional<EditorViewportPointer>(pointer));
    CHECK(gizmo->Hovered() == EditorViewportGizmoPart::TranslateX);
    gizmo->OnHover(Optional<EditorViewportPointer>());
    CHECK(commands->Execute(EditorViewportWorldSpaceCommand));
    REQUIRE(OutlinerActions::Select(target, dragged).IsSuccess());
    auto unspun =
        world->With<SceneComponent>(childRoot, [&childStart](SceneComponent& scene) noexcept {
            return scene.SetRelativeTransform(childStart).IsOk();
        });
    REQUIRE(unspun);
    REQUIRE(unspun.Value());
    world->FlushDeferredEditEffects();

    // 절대 위치 자식: 상대 위치가 곧 world 위치다 — 부모 틀을 거치지 않고 X만 바뀐다.
    auto absolute =
        world->With<SceneComponent>(childRoot, [&childWorld](SceneComponent& scene) noexcept {
            if (!scene.SetAbsolute(true, false, false).IsOk()) {
                return false;
            }

            Transform value = scene.RelativeTransform();
            value.translation = childWorld;
            return scene.SetRelativeTransform(value).IsOk();
        });
    REQUIRE(absolute);
    REQUIRE(absolute.Value());
    world->FlushDeferredEditEffects();
    CHECK(ViewportPanelNear(ViewportPanelWorldLocation(*world, childRoot), childWorld));
    CHECK(commands->Execute(EditorViewportTranslateModeCommand));
    pointer.pixel = *handle;
    REQUIRE(gizmo->OnPress(pointer));
    pointer.pixel.x += 30.0;
    gizmo->OnDrag(pointer);
    gizmo->OnRelease(pointer);
    world->FlushDeferredEditEffects();
    const Vec3d absoluteMoved = ViewportPanelRelative(*world, childRoot).translation;
    CHECK(absoluteMoved.x > ViewportPanelGizmoChildX);
    CHECK(math::Abs(absoluteMoved.y) <= ViewportPanelGizmoTolerance);
    CHECK(math::Abs(absoluteMoved.z) <= ViewportPanelGizmoTolerance);
    CHECK(ViewportPanelNear(ViewportPanelWorldLocation(*world, childRoot), absoluteMoved));

    app.SetRoot({});
    made.Value().Reset();
    REQUIRE(scene.levels->Close(true));
}

// 끌기 사건이 viewport 칸 안에서만 받아지고, 놓으면 이 패널이 지금 viewport가 되어 초점을 받으며,
// picking 결과가 온 뒤 Actor가 생긴다. 레벨을 닫으면 기다리던 놓기는 버린다(42.10절).
TEST(LevelViewportPanel_TakesDroppedAssets) {
    // view를 채울 때 렌더러와 후처리 기본값 CVar를 읽는다.
    rocks::test::config::ConfigFixture settings(rocks::test::config::DevelopmentRules());
    REQUIRE(render::RegisterRendererSettings(settings.Context()) &&
            RegisterWorldIntegrationSettings(settings.Context()));
    REQUIRE(settings.Context().Sync() && settings.Context().CompleteStartup());
    AssetEnv env;
    REQUIRE(env.Ready());
    ViewportPanelScene scene(env);
    REQUIRE(scene.Start(env, true));
    auto shaper =
        SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(env.allocator, env.allocator);
    REQUIRE(shaper);
    // 에셋 형식 자리에는 아무 타입이나 쓴다(판정은 id만 본다).
    const TypeId dropped = ObjectTypeIdOf<TriggerBox>();
    AssetKindRegistry kinds(env.allocator, nullptr);
    auto kind = kinds.Register(
        {.type = dropped,
         .displayName = Text::FromValue("Mesh"),
         .placement = {.actor = ObjectTypeIdOf<StaticMeshActor>(), .rootField = "staticMesh"}});
    REQUIRE(kind);
    ViewportPanelTryout tryout;
    // 렌더 타깃이 있어야 view를 채운다. 장면 프레임은 보내지 않는다.
    texture_preview_test::TexturePreviewTestBench rendering;
    REQUIRE(rendering.Start());
    const LevelViewportPanelArgs args{.scenes = rendering.scenes.Get(),
                                      .views = &scene.views,
                                      .commands = &scene.commands,
                                      .tryout = &tryout,
                                      .tracker = &scene.tracker,
                                      .kinds = &kinds};
    auto made = SharedPtr<LevelViewportPanel>::TryMake(env.allocator, env.allocator, *scene.levels,
                                                       shaper.Value(), args);
    REQUIRE(made);
    LevelViewportPanel& panel = *made.Value();
    REQUIRE(panel.Initialize());
    // 나중에 만든 패널이 지금 viewport다.
    auto otherMade = SharedPtr<LevelViewportPanel>::TryMake(env.allocator, env.allocator,
                                                            *scene.levels, shaper.Value(), args);
    REQUIRE(otherMade);
    REQUIRE(otherMade.Value()->Initialize());
    scene.tracker.SetCurrent(*otherMade.Value());

    ui::ManualClock clock;
    ui::Application app(env.allocator);
    app.SetClock(clock.Function());
    auto host = SharedPtr<ui::Overlay>::TryMake(env.allocator, env.allocator);
    REQUIRE(host);
    REQUIRE(host.Value()->TryAddChild(made.Value()));
    app.SetRoot(host.Value());
    clock.Advance(ViewportPanelFrameSeconds);
    app.BeginFrame();
    REQUIRE(app.PrepareLayout(ui::Geometry::Root(ViewportPanelFrameSize, {}), 1));
    REQUIRE(scene.levels->Open(FixedId(ViewportPanelLevelId)));

    auto drag = SharedPtr<AssetDragOperation>::TryMake(env.allocator, env.allocator,
                                                       SharedPtr<ui::TextShaper>());
    REQUIRE(drag);
    const AssetDragItem items[] = {
        {.path = "/Game/Meshes/Cube", .asset = AssetId{FixedId(1)}, .type = dropped}};
    REQUIRE(drag.Value()->Initialize(items, Text::FromValue("Cube")));
    const Result<Box2<float>> bounds = panel.Viewport().GetGeometry().WindowBounds();
    REQUIRE(bounds);
    const IntVec2 size = panel.Viewport().PixelSize();
    REQUIRE(size.x > 0 && size.y > 0);
    const Vec2 center = (bounds.Value().min + bounds.Value().max) * 0.5f;
    ui::DragEvent event;
    event.pointer.type = ui::PointerEventType::Move;
    event.pointer.position = center;

    // 에셋 끌기가 아니면 모른다.
    CHECK(panel.OnDragOver(event) == ui::DragOverReply::Unhandled);
    event.operation = drag.Value();
    CHECK(panel.OnDragOver(event) == ui::DragOverReply::Accept);
    CHECK(drag.Value()->Verdict() == ui::DragOverReply::Accept);
    // viewport 칸 밖에서는 앞 판정을 지우고 받지 않는다.
    event.pointer.position = bounds.Value().max + Vec2(1.0f, 1.0f);
    CHECK(panel.OnDragOver(event) == ui::DragOverReply::Unhandled);
    CHECK(drag.Value()->Verdict() == ui::DragOverReply::Unhandled);
    CHECK(!panel.OnDrop(event));
    CHECK(!panel.AssetDrop().HasPending());
    CHECK(scene.tracker.Current() == otherMade.Value().Get());

    event.pointer.position = center;
    CHECK(panel.OnDragOver(event) == ui::DragOverReply::Accept);
    panel.OnDragLeave(event);
    CHECK(drag.Value()->Verdict() == ui::DragOverReply::Unhandled);

    REQUIRE(panel.OnDrop(event));
    CHECK(panel.AssetDrop().HasPending());
    CHECK(scene.tracker.Current() == &panel);
    CHECK(app.IsFocusWithin(panel.Viewport()));
    const SelectionSet& selection = scene.levels->Document()->Selection();
    CHECK(selection.Count() == 0);

    // 셸이 쓰는 view 등록부로 프레임을 돌린다: 채우기 → 요청 싣기 → 그려짐 → 결과. 클릭 하나도
    // 함께 실어 두 대기열이 저마다의 결과만 받는지 본다.
    Array<render::EditorPickRequest> requests(env.allocator);
    const auto draw = [&]() noexcept {
        render::ViewDesc views[2];
        requests.Clear();
        const uint32 filled = scene.views.FillViews(*scene.levels->GetWorld(), views);
        bool collected = filled > 0;
        for (uint32 index = 0; index < filled; ++index) {
            collected = scene.views.CollectPicks(views[index], requests).IsOk() && collected;
        }

        scene.views.NotifyDrawn();
        return collected;
    };
    const auto deliver = [&](const render::EditorPickRequest& request) noexcept {
        render::EditorPickResult result(env.allocator);
        result.request = request.request;
        result.view = request.view;
        result.status = render::EditorPickStatus::Ok;
        scene.views.DeliverPickResult(result);
    };
    EditorViewportClick click;
    click.pointer.pixel = Vec2d(1.0, 1.0);
    REQUIRE(panel.Picking().RequestClick(click, size));
    REQUIRE(draw());
    REQUIRE(requests.Size() == 2);
    const usize dropAt = requests[0].request >= LevelViewportAssetDrop::FirstRequest ? 0 : 1;
    CHECK(requests[dropAt].request >= LevelViewportAssetDrop::FirstRequest);
    CHECK(requests[dropAt].point == IntVec2(size.x / 2, size.y / 2));
    CHECK(requests[1 - dropAt].request < LevelViewportAssetDrop::FirstRequest);
    const uint64 lost = requests[dropAt].request;
    // 실은 것은 다시 싣지 않는다.
    REQUIRE(draw());
    CHECK(requests.IsEmpty());
    // 결과를 잃으면 클릭은 버리고 놓기는 새 번호로 다시 묻는다.
    scene.views.NotifyPickResultLost();
    CHECK(!panel.Picking().HasPending() && panel.AssetDrop().HasPending());
    REQUIRE(draw());
    REQUIRE(requests.Size() == 1);
    CHECK(requests[0].request != lost);
    const uint64 applied = panel.Picking().AppliedResults();
    deliver(requests[0]);
    CHECK(!panel.AssetDrop().HasPending());
    CHECK(panel.Picking().AppliedResults() == applied);
    CHECK(selection.Count() == 1);

    // 끄는 동안의 미리보기: 답이 오면 보이고, 놓으면 놓기가 끝날 때까지 남고, 놓지 않고 나가면
    // 사라진다.
    LevelViewportDropPreview& preview = panel.DropPreview();
    const auto show = [&]() noexcept {
        const bool asked = panel.OnDragOver(event) == ui::DragOverReply::Accept && draw() &&
                           requests.Size() == 1 &&
                           requests[0].request >= LevelViewportDropPreview::FirstRequest &&
                           requests[0].request < LevelViewportAssetDrop::FirstRequest;
        if (asked) {
            deliver(requests[0]);
        }

        return asked && preview.Entities().Size() == 1;
    };
    REQUIRE(show());
    panel.OnDragLeave(event);
    CHECK(preview.Entities().IsEmpty());
    REQUIRE(show());
    event.pointer.position = bounds.Value().max + Vec2(1.0f, 1.0f);
    CHECK(panel.OnDragOver(event) == ui::DragOverReply::Unhandled);
    CHECK(preview.Entities().IsEmpty());
    event.pointer.position = center;
    // viewport 안에서 판정이 거부로 바뀌어도 사라진다.
    REQUIRE(show());
    tryout.inProgress = true;
    CHECK(panel.OnDragOver(event) == ui::DragOverReply::Reject);
    CHECK(preview.Entities().IsEmpty());
    tryout.inProgress = false;
    REQUIRE(show());
    const uint64 finished = panel.AssetDrop().FinishedDrops();
    REQUIRE(panel.OnDrop(event));
    panel.OnDragLeave(event);
    CHECK(preview.IsHeld() && preview.Entities().Size() == 1);
    REQUIRE(draw());
    REQUIRE(requests.Size() == 1);
    CHECK(requests[0].request >= LevelViewportAssetDrop::FirstRequest);
    deliver(requests[0]);
    CHECK(panel.AssetDrop().FinishedDrops() == finished + 1);
    CHECK(!preview.IsHeld() && preview.Entities().IsEmpty());
    CHECK(selection.Count() == 1);

    // 레벨이 닫히면 기다리던 놓기와 세워 둔 미리보기도 사라진다.
    REQUIRE(show());
    REQUIRE(panel.OnDrop(event));
    CHECK(panel.AssetDrop().HasPending());
    REQUIRE(scene.levels->Close(true));
    CHECK(!panel.AssetDrop().HasPending());
    CHECK(!preview.IsHeld() && preview.Entities().IsEmpty());
    CHECK(panel.OnDragOver(event) == ui::DragOverReply::Reject);
    CHECK(!panel.OnDrop(event));

    // 보이는 채로 패널이 사라지면 Actor도 지운다.
    REQUIRE(scene.levels->Open(FixedId(ViewportPanelLevelId)));
    REQUIRE(show());
    World& world = *scene.levels->GetWorld();
    const ObjectHandle left = world.FindActorByEntityId(preview.Entities()[0]);
    REQUIRE(world.IsEditorPreviewActor(left));
    app.SetRoot({});
    host.Value().Reset();
    made.Value().Reset();
    CHECK(!world.HasActor(left) || world.IsPendingDestroy(left));
    otherMade.Value().Reset();
    REQUIRE(scene.levels->Close(true));
}

} // namespace level_viewport_panel_tests_file

#endif
