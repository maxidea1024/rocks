#include <Base/Compiler.h>

// World Settings 패널 시험이다(Docs/Design/RocksStrata 41.3절 5 — 창 없이): 레벨이 없으면 빈
// 안내, 레벨을 열면 유효 WorldSettings 하나(이름 줄 없음·값 열 0.5), 레벨을 바꾸면 새 레벨의 것,
// 닫으면 다시 빈 안내다. 행을 바꾸면 Transaction 하나이고 undo가 되돌린다. 읽기 전용 레벨은
// 행이 쓰기 불가다. 유효 WorldSettings가 바뀌면(listener) 새 handle을 보인다(화면 트리 밖이라
// 바로 — 프레임 미룸은 self-test 몫).
#if ROCKS_WITH_EDITOR_DATA

#include "../../EditorBackend/Tests/EditorLevelSessionTestSupport.h"
#include "../../EditorBackend/Tests/SkippedLevelTestSupport.h"
#include "../Private/InspectorActorLayout.h"
#include "../Private/WorldSettingsPanel.h"
#include "InspectorTestFixture.h"

#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Gameplay/LocalPlayer.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <TestSupport/Test.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/PropertyGrid/PropertyGridColumns.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <World/Actor.generated.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

using namespace rocks;

namespace world_settings_panel_tests_file {

using asset_test::AssetEnv;
using asset_test::FixedId;
using editor::CommandHeader;
using editor::CommandStatus;
using editor::FieldHandle;
using editor::InspectorClassLayouts;
using editor::InspectorPreferences;
using editor::InspectorValueEditors;
using editor::InspectorViewState;
using editor::WorldSettingsPanel;
using editor_level_session_test::ForeignLevelId;
using editor_level_session_test::LevelScene;
using editor_level_session_test::MainLevelId;
using editor_level_session_test::MakeLevelWithFixtures;
using editor_level_session_test::OtherLevelId;
using inspector_test_fixture::InspectorTestShaper;

namespace {

constexpr StringView PanelDirectorRow = "WorldSettings/Director/directorOverride";
constexpr StringView PanelDirectorEditTitle = "Edit Director Override";
// 숨긴 Actor 범주 행이다(WorldSettings HideCategories = "Actor;Activation;Actor
// Streaming").
constexpr StringView PanelLabelRow = "WorldSettings/Actor/label";
constexpr StringView PanelEnabledRow = "WorldSettings/Activation/enabled";
constexpr StringView PanelSpatialRow = "WorldSettings/Actor Streaming/spatiallyLoaded";
// WorldSettings 배치가 숨기는 Actor 행이다(UE FWorldSettingsDetails — Actor Hidden In Game).
constexpr StringView PanelHiddenRow = "WorldSettings/Rendering/hidden";
// 프레임 시험 화면 크기(논리 픽셀)와 프레임 간격(초)이다.
constexpr Vec2 PanelFrameViewport{320.0f, 480.0f};
constexpr double PanelFrameSeconds = 1.0 / 60.0;

// 패널과 그 등록부·기억이다(레벨 장면보다 늦게 만들고 먼저 없앤다).
struct PanelScene {
    explicit PanelScene(Allocator& allocator) noexcept
        : editors(allocator), layouts(allocator), state(allocator) {
    }

    bool Make(Allocator& allocator, editor::EditorLevelSession& session) noexcept {
        auto shaper = SharedPtr<InspectorTestShaper>::TryMake(allocator, allocator);
        if (!shaper || !editor::RegisterDefaultValueEditors(editors) ||
            !editor::RegisterDefaultClassLayouts(layouts)) {
            return false;
        }

        auto made = SharedPtr<WorldSettingsPanel>::TryMake(
            allocator, allocator, session, shaper.Value(), ui::Platform{}, editors, layouts,
            editor::InspectorAssetContext{}, state, preferences);
        if (!made) {
            return false;
        }

        panel = made.Value();
        return true;
    }

    InspectorValueEditors editors;
    InspectorClassLayouts layouts;
    InspectorViewState state;
    InspectorPreferences preferences;
    SharedPtr<WorldSettingsPanel> panel;
};

// 대상 WorldSettings의 Director Override 값이다(못 읽으면 실패 표지 — 없는 type id).
TypeId PanelDirectorOf(World& world, ObjectHandle settings) noexcept {
    auto read = world.With<WorldSettings>(
        settings, [](WorldSettings& value) noexcept { return value.directorOverride.Id(); });
    return read ? read.Value() : ObjectTypeIdOf<WorldSettings>();
}

bool PanelShowsLevelSettings(WorldSettingsPanel& panel, World& world) noexcept {
    const ObjectHandle settings = world.WorldSettingsActor();
    return !settings.IsNull() && panel.Target() == settings && panel.View()->TargetCount() == 1 &&
           panel.View()->IsShowingGrid();
}

// 레벨 장면에 Gameplay 형(GameDirector)을 더한다.
bool RegisterPanelGameplayTypes(ModuleRegistration& modules) noexcept {
    return RegisterGameplayTypes(modules).IsOk();
}

bool PanelShowsEmptyText(WorldSettingsPanel& panel) noexcept {
    return panel.Target().IsNull() && panel.View()->TargetCount() == 0 &&
           !panel.View()->IsShowingGrid();
}

} // namespace

// 레벨 따라가기(41.3절 1): 레벨 없음 안내 → 열면 그 레벨의 유효 WorldSettings(이름 줄 없음·값 열
// 0.5) → 다른 레벨이면 그 레벨의 것 → 닫으면 안내. 두 번째 Initialize는 AlreadyExists다.
TEST(WorldSettingsPanel_FollowsLevel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LevelScene scene(env);
    REQUIRE(scene.Start(env));
    PanelScene setup(env.allocator);
    REQUIRE(setup.Make(env.allocator, *scene.levels));
    WorldSettingsPanel& panel = *setup.panel;
    REQUIRE(panel.Initialize());
    CHECK(panel.Initialize().Error() == ErrorCode::AlreadyExists);
    REQUIRE(panel.View() != nullptr);
    CHECK(panel.View()->NameArea() == nullptr);
    REQUIRE(panel.View()->Grid() != nullptr);
    CHECK(panel.View()->Grid()->Columns().ValueRatio() == editor::WorldSettingsValueColumnRatio);
    CHECK(PanelShowsEmptyText(panel));

    REQUIRE(scene.levels->Open(FixedId(MainLevelId)));
    REQUIRE(scene.levels->GetWorld() != nullptr);
    CHECK(PanelShowsLevelSettings(panel, *scene.levels->GetWorld()));
    const ObjectHandle mainSettings = panel.Target();
    // Actor 일반 범주는 숨는다(WorldSettings HideCategories — UE hidecategories).
    CHECK(panel.View()->FindField(PanelDirectorRow).IsValid());
    CHECK(!panel.View()->FindField(PanelLabelRow).IsValid());
    CHECK(!panel.View()->FindField(PanelEnabledRow).IsValid());
    CHECK(!panel.View()->FindField(PanelSpatialRow).IsValid());
    CHECK(!panel.View()->FindField(PanelHiddenRow).IsValid());

    REQUIRE(scene.levels->Open(FixedId(OtherLevelId)));
    REQUIRE(scene.levels->GetWorld() != nullptr);
    CHECK(PanelShowsLevelSettings(panel, *scene.levels->GetWorld()));
    CHECK(panel.Target() != mainSettings);

    REQUIRE(scene.levels->Close(true));
    CHECK(PanelShowsEmptyText(panel));
}

// 편집과 undo(41.3절 1): 행을 바꾸면 WorldSettings 값과 Transaction 하나(제목 "Edit Director
// Override")·dirty, undo가 값을 되돌리고 행이 다시 읽는다.
TEST(WorldSettingsPanel_EditsUndo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LevelScene scene(env);
    REQUIRE(scene.Start(env));
    PanelScene setup(env.allocator);
    REQUIRE(setup.Make(env.allocator, *scene.levels));
    WorldSettingsPanel& panel = *setup.panel;
    REQUIRE(panel.Initialize());
    REQUIRE(scene.levels->Open(FixedId(MainLevelId)));
    World& world = *scene.levels->GetWorld();
    REQUIRE(PanelShowsLevelSettings(panel, world));

    FieldHandle director = panel.View()->FindField(PanelDirectorRow);
    REQUIRE(director.IsValid());
    CHECK(director.IsEditable());
    FieldValue value(env.allocator);
    REQUIRE(director.Read(value));
    CHECK(value.guid == TypeId{});
    value.guid = ObjectTypeIdOf<Actor>();
    auto set = director.Set(value);
    REQUIRE(set);
    CHECK(set.Value().IsSuccess());
    CHECK(PanelDirectorOf(world, panel.Target()) == ObjectTypeIdOf<Actor>());
    CHECK(scene.levels->Document()->History().NextUndoTitle() == PanelDirectorEditTitle);
    CHECK(scene.levels->IsDirty());

    const editor::WorldDocument& document = *scene.levels->Document();
    CHECK(scene.levels->Commands()
              .Undo(CommandHeader{.requestId = 1,
                                  .document = document.Id(),
                                  .expectedRevision = document.Revision()})
              .status == CommandStatus::Success);
    panel.View()->FlushPending();
    CHECK(PanelDirectorOf(world, panel.Target()) == TypeId{});
    FieldValue restored(env.allocator);
    REQUIRE(director.Read(restored));
    CHECK(restored.guid == TypeId{});
    CHECK(scene.levels->Close(true));
}

// Director Override 후보(41.6절 2 WSP1d2): 기본 WorldSettings 배치가 ClassRef<Actor> 행을
// GameDirector로 좁혀 후보가 모두 GameDirector이거나 파생이고, GameDirector를 포함하며
// WorldSettings· Actor 같은 다른 Actor 클래스는 없다.
TEST(WorldSettingsPanel_DirectorChoicesAreDirectors) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LevelScene scene(env);
    scene.extraTypes = &RegisterPanelGameplayTypes;
    REQUIRE(scene.Start(env));
    PanelScene setup(env.allocator);
    REQUIRE(setup.Make(env.allocator, *scene.levels));
    WorldSettingsPanel& panel = *setup.panel;
    REQUIRE(panel.Initialize());
    REQUIRE(scene.levels->Open(FixedId(MainLevelId)));
    REQUIRE(PanelShowsLevelSettings(panel, *scene.levels->GetWorld()));

    FieldHandle director = panel.View()->FindField(PanelDirectorRow);
    REQUIRE(director.IsValid());
    Array<editor::InspectorTypeChoice> choices(env.allocator);
    REQUIRE(director.ClassChoices(choices));
    const TypeId root = GeneratedType<GameDirector>::Id();
    bool hasRoot = false;
    bool allDirectors = !choices.IsEmpty();
    for (const editor::InspectorTypeChoice& choice : choices) {
        auto lease = env.types.Acquire(choice.type);
        allDirectors = allDirectors && lease && lease.Value().IsA(root);
        hasRoot = hasRoot || choice.type == root;
        CHECK(choice.type != ObjectTypeIdOf<WorldSettings>());
        CHECK(choice.type != ObjectTypeIdOf<Actor>());
    }

    CHECK(allDirectors);
    CHECK(hasRoot);
    CHECK(scene.levels->Close(true));
}

// 읽기 전용 레벨(41.3절 1): 편집 명령을 넘기지 않아 행이 쓰기 불가이고 쓰기는 값을 바꾸지 않는다.
TEST(WorldSettingsPanel_ReadOnly) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LevelScene scene(env);
    REQUIRE(scene.Start(env));
    PanelScene setup(env.allocator);
    REQUIRE(setup.Make(env.allocator, *scene.levels));
    WorldSettingsPanel& panel = *setup.panel;
    REQUIRE(panel.Initialize());
    // 열린 패키지를 레벨 세션이 그대로 쓴다(OpenLevel) — 열기 전에 읽기 전용으로 둔다.
    REQUIRE(scene.base.session.Packages().Open(FixedId(OtherLevelId)));
    REQUIRE(scene.base.session.Packages().MarkReadOnly(FixedId(OtherLevelId)));
    REQUIRE(scene.levels->Open(FixedId(OtherLevelId)));
    REQUIRE(scene.levels->IsReadOnly());
    World& world = *scene.levels->GetWorld();
    REQUIRE(PanelShowsLevelSettings(panel, world));

    FieldHandle director = panel.View()->FindField(PanelDirectorRow);
    REQUIRE(director.IsValid());
    CHECK(!director.IsEditable());
    FieldValue value(env.allocator);
    REQUIRE(director.Read(value));
    value.guid = ObjectTypeIdOf<Actor>();
    auto set = director.Set(value);
    CHECK(!set || !set.Value().IsSuccess());
    CHECK(PanelDirectorOf(world, panel.Target()) == TypeId{});
    CHECK(scene.levels->Document()->History().UndoCount() == 0u);
    CHECK(scene.levels->Close(true));
}

// 뺀 객체를 버리기로 해 읽기 전용이 풀리면(BuildTargets 3.15절 BD65) 레벨을 다시 열지 않아도 행을
// 고칠 수 있다.
TEST(WorldSettingsPanel_ReadOnlyCleared) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Array<uint8> level(env.allocator);
    REQUIRE(MakeLevelWithFixtures(level));
    LevelScene scene(env);
    scene.hasFixtures = false;
    scene.foreignLevel = level.View();
    REQUIRE(scene.Start(env));
    PanelScene setup(env.allocator);
    REQUIRE(setup.Make(env.allocator, *scene.levels));
    WorldSettingsPanel& panel = *setup.panel;
    REQUIRE(panel.Initialize());
    REQUIRE(scene.levels->Open(FixedId(ForeignLevelId)));
    REQUIRE(scene.levels->IsReadOnly());
    FieldHandle director = panel.View()->FindField(PanelDirectorRow);
    REQUIRE(director.IsValid());
    CHECK(!director.IsEditable());

    REQUIRE(scene.levels->RemoveSkippedObjects());
    director = panel.View()->FindField(PanelDirectorRow);
    REQUIRE(director.IsValid());
    CHECK(director.IsEditable());
    CHECK(scene.levels->Close(true));
}

// 유효 WorldSettings 바뀜(41.3절 1 — World::AddWorldSettingsListener): 주 Level을 없애면 유효 것이
// persistent Level의 것이 되고 패널이 그 handle을 보인다(화면 트리 밖이라 바로). 패널을 없앤 뒤
// 레벨을 닫아도 된다(listener를 뗐다).
TEST(WorldSettingsPanel_ListenerRebinds) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LevelScene scene(env);
    REQUIRE(scene.Start(env));
    PanelScene setup(env.allocator);
    REQUIRE(setup.Make(env.allocator, *scene.levels));
    WorldSettingsPanel& panel = *setup.panel;
    REQUIRE(panel.Initialize());
    REQUIRE(scene.levels->Open(FixedId(MainLevelId)));
    World& world = *scene.levels->GetWorld();
    const ObjectHandle levelSettings = world.WorldSettingsActor();
    REQUIRE(PanelShowsLevelSettings(panel, world));

    REQUIRE(world.DestroyLevel(scene.levels->Level()));
    const ObjectHandle persistentSettings = world.WorldSettingsActor();
    CHECK(persistentSettings != levelSettings);
    CHECK(panel.Target() == persistentSettings);

    setup.panel.Reset();
    CHECK(scene.levels->Close(true));
}

// 화면 트리 안의 패널은 listener 콜백 안에서 격자를 다시 짓지 않고 다음 프레임에 한 번 다시 건다
// (41.3절 1 — Application 프레임 타이머).
TEST(WorldSettingsPanel_ListenerWaitsForFrame) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LevelScene scene(env);
    REQUIRE(scene.Start(env));
    PanelScene setup(env.allocator);
    REQUIRE(setup.Make(env.allocator, *scene.levels));
    WorldSettingsPanel& panel = *setup.panel;
    REQUIRE(panel.Initialize());
    ui::ManualClock clock;
    ui::Application app(env.allocator);
    app.SetClock(clock.Function());
    auto host = SharedPtr<ui::Overlay>::TryMake(env.allocator, env.allocator);
    REQUIRE(host);
    REQUIRE(host.Value()->TryAddChild(setup.panel));
    app.SetRoot(host.Value());
    const auto frame = [&app, &clock]() noexcept {
        clock.Advance(PanelFrameSeconds);
        app.BeginFrame();
        return static_cast<bool>(app.PrepareLayout(ui::Geometry::Root(PanelFrameViewport, {}), 1));
    };
    REQUIRE(frame());
    REQUIRE(scene.levels->Open(FixedId(MainLevelId)));
    World& world = *scene.levels->GetWorld();
    const ObjectHandle levelSettings = world.WorldSettingsActor();
    REQUIRE(PanelShowsLevelSettings(panel, world));

    REQUIRE(world.DestroyLevel(scene.levels->Level()));
    const ObjectHandle persistentSettings = world.WorldSettingsActor();
    CHECK(persistentSettings != levelSettings);
    // 콜백 뒤에는 아직 앞 handle이다.
    CHECK(panel.Target() == levelSettings);
    REQUIRE(frame());
    CHECK(panel.Target() == persistentSettings);
    // 한 번 뒤에는 타이머가 멈춘다(다음 프레임도 같은 대상).
    REQUIRE(frame());
    CHECK(panel.Target() == persistentSettings);

    app.SetRoot({});
    setup.panel.Reset();
    CHECK(scene.levels->Close(true));
}

} // namespace world_settings_panel_tests_file

#endif
