#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Shell/ShellNavigationMenu.h"
#include "ShellNavigationTestSupport.h"
#include "ShellPreferencesTestSupport.h"

#include <Base/InitializerList.h>
#include <EditorBackend/AssetEditing/EditableContent.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Localization/TextContext.h>

// 셸의 navmesh 짓기 시험이다(Docs/Design/Navigation 15.7절): 시작하지 못하는 까닭, 끝과 취소와
// 실패의 알림, 진행 작업, 레벨의 dirty, viewport 알림이 뜨는 조건.
namespace rocks::shell_navigation_build_tests_file {

using namespace rocks::shell_navigation_test;

namespace {

constexpr StringView CompletedNotice = "Navigation building completed.";
constexpr StringView CancelledNotice = "Navigation building cancelled.";
constexpr StringView FailedNotice = "Navigation building failed.";

constexpr uint64 EngineLevelId = 5713;
constexpr StringView EngineLevelPath = "/Engine/Maps/NavigationBuild";

// 진행 중계에 있는 작업 하나다. 작업이 없거나 둘 이상이면 null이다.
const ProgressTaskView* OnlyTask(LightingProgressHub& hub) noexcept {
    return ProgressHub::Get().Snapshot(hub.snapshot, hub.cursor) && hub.snapshot.tasks.Size() == 1
               ? &hub.snapshot.tasks[0]
               : nullptr;
}

bool HasNoTask(LightingProgressHub& hub) noexcept {
    return ProgressHub::Get().Snapshot(hub.snapshot, hub.cursor) && hub.snapshot.tasks.IsEmpty();
}

bool ShowsAs(const Text& text, StringView expected) noexcept {
    SourceTextContextProvider source;
    auto shown = ResolveText(text, source.Acquire());
    return shown && shown.Value().value.View() == expected;
}

} // namespace

TEST(ShellNavigationBuild_OffReasons) {
    NavigationScene scene;
    REQUIRE(scene.ready);
    CHECK(scene.build->OffReason() == NavigationBuildOffReason::NoLevel);
    scene.build->Build();
    CHECK(!scene.build->IsBuilding());

    REQUIRE(scene.OpenLevel());
    CHECK(scene.build->OffReason() == NavigationBuildOffReason::None);
    scene.navigation->hasNavigation = false;
    CHECK(scene.build->OffReason() == NavigationBuildOffReason::Disabled);
    scene.navigation->hasNavigation = true;
    scene.tryout.inProgress = true;
    CHECK(scene.build->OffReason() == NavigationBuildOffReason::Tryout);
    scene.build->Build();
    CHECK(!scene.build->IsBuilding());
    CHECK(scene.navigation->requests == 0u);
    scene.tryout.inProgress = false;

    scene.build->Build();
    REQUIRE(scene.build->IsBuilding());
    CHECK(scene.build->OffReason() == NavigationBuildOffReason::Building);
    scene.build->Build();
    CHECK(scene.navigation->requests == 1u);
    CHECK(scene.notices.Count() == 0);
    scene.build->Cancel();

    // 저장할 수 없는 레벨은 지은 것을 남길 수 없다.
    REQUIRE(scene.levels.MakeLevel(scene.env, EngineLevelPath, EngineLevelId));
    auto& packages = scene.levels.base.session.Packages();
    REQUIRE(packages.Open(FixedId(EngineLevelId)));
    REQUIRE(MarkReadOnlyContent(packages, FixedId(EngineLevelId)));
    REQUIRE(scene.OpenLevel(EngineLevelId));
    CHECK(scene.build->OffReason() == NavigationBuildOffReason::ReadOnlyLevel);

    // 까닭마다 다른 툴팁이다.
    constexpr NavigationBuildOffReason Reasons[] = {
        NavigationBuildOffReason::None,          NavigationBuildOffReason::NoLevel,
        NavigationBuildOffReason::ReadOnlyLevel, NavigationBuildOffReason::Building,
        NavigationBuildOffReason::Tryout,        NavigationBuildOffReason::Disabled};
    for (usize index = 0; index < sizeof(Reasons) / sizeof(Reasons[0]); ++index) {
        const Text text = ShellNavigationMenu::BuildToolTip(Reasons[index]);
        CHECK(!text.SourcePattern().IsEmpty());
        for (usize other = 0; other < index; ++other) {
            CHECK(ShellNavigationMenu::BuildToolTip(Reasons[other]).SourcePattern() !=
                  text.SourcePattern());
        }
    }
}

// 다 지으면 알리고 레벨을 dirty로 둔다. 짓는 동안에는 다시 지으라고 하지 않는다.
TEST(ShellNavigationBuild_CompletesAndMarksTheLevel) {
    NavigationScene scene;
    REQUIRE((scene.ready && scene.OpenLevel()));
    LightingProgressHub hub(scene.env.allocator);
    REQUIRE(hub.ready);
    scene.navigation->status.neverBuilt = true;
    CHECK(scene.build->HasPendingWork());
    scene.build->Tick(0.0);
    CHECK(scene.build->NeedsRebuild());
    CHECK(!scene.build->HasPendingWork());

    scene.build->Build();
    REQUIRE(scene.build->IsBuilding());
    const ProgressTaskView* task = OnlyTask(hub);
    REQUIRE(task != nullptr);
    CHECK(task->cancellable);
    CHECK(task->presentation == ProgressPresentation::Background);
    CHECK(ShowsAs(task->DisplayMessage(), "Building Navigation"));
    scene.navigation->status.remainingTiles = 7;
    scene.build->Tick(0.1);
    CHECK((scene.build->IsBuilding() && scene.build->HasPendingWork()));
    CHECK(!scene.build->NeedsRebuild());
    task = OnlyTask(hub);
    REQUIRE(task != nullptr);
    CHECK(ShowsAs(task->DisplayMessage(), "Building Navigation (7)"));
    CHECK(!scene.Session().IsDirty());
    CHECK(scene.notices.Count() == 0);

    scene.navigation->status = NavigationBuildStatus{};
    scene.build->Tick(0.2);
    CHECK(!scene.build->IsBuilding());
    CHECK(!scene.build->NeedsRebuild());
    CHECK(scene.Session().IsDirty());
    CHECK((scene.notices.Count() == 1 && scene.notices.Last() == CompletedNotice));
    CHECK(HasNoTask(hub));
    CHECK(!scene.build->HasPendingWork());
}

// 메뉴의 취소와 상태 표시줄의 취소가 같다. 앞의 navmesh가 남으므로 레벨은 그대로다.
TEST(ShellNavigationBuild_Cancels) {
    for (const bool fromStatusBar : {false, true}) {
        NavigationScene scene;
        REQUIRE((scene.ready && scene.OpenLevel()));
        LightingProgressHub hub(scene.env.allocator);
        REQUIRE(hub.ready);
        scene.build->Cancel();
        CHECK(scene.navigation->cancels == 0u);
        scene.build->Build();
        REQUIRE(scene.build->IsBuilding());
        if (fromStatusBar) {
            REQUIRE(hub.CancelShownTasks());
        } else {
            scene.build->Cancel();
        }

        scene.build->Tick(0.0);
        CHECK(!scene.build->IsBuilding());
        CHECK(scene.navigation->cancels == 1u);
        CHECK((scene.notices.Count() == 1 && scene.notices.Last() == CancelledNotice));
        CHECK(!scene.Session().IsDirty());
        CHECK(HasNoTask(hub));
        // 그만둔 navmesh는 낡았다.
        CHECK(scene.build->NeedsRebuild());
    }
}

TEST(ShellNavigationBuild_ReportsFailures) {
    NavigationScene scene;
    REQUIRE((scene.ready && scene.OpenLevel()));
    // 시작하지 못했다.
    scene.navigation->requestError = ErrorCode::OutOfMemory;
    scene.build->Build();
    CHECK(!scene.build->IsBuilding());
    CHECK((scene.notices.Count() == 1 && scene.notices.Last() == FailedNotice));
    scene.build->Tick(0.0);
    CHECK(!scene.Session().IsDirty());

    // 다 짓지 못한 agent가 있다. 다른 agent의 navmesh는 바뀌었으므로 레벨은 dirty다.
    scene.navigation->requestError = ErrorCode::None;
    scene.build->Build();
    scene.navigation->status.building = false;
    scene.navigation->status.incomplete = true;
    scene.build->Tick(0.1);
    CHECK(!scene.build->IsBuilding());
    CHECK((scene.notices.Count() == 2 && scene.notices.Last() == FailedNotice));
    CHECK(scene.Session().IsDirty());
    CHECK(scene.build->NeedsRebuild());

    // 진행 작업이 있으면 실패는 진행 표시가 알린다. 두 번 알리지 않는다.
    LightingProgressHub hub(scene.env.allocator);
    REQUIRE(hub.ready);
    scene.build->Build();
    REQUIRE(OnlyTask(hub) != nullptr);
    scene.navigation->status.building = false;
    scene.build->Tick(0.2);
    CHECK(!scene.build->IsBuilding());
    CHECK(HasNoTask(hub));
    CHECK(scene.notices.Count() == 2);
}

// 짓는 동안 맵의 navigation을 끄면 지은 것이 없다.
TEST(ShellNavigationBuild_NavigationTurnedOffWhileBuilding) {
    NavigationScene scene;
    REQUIRE((scene.ready && scene.OpenLevel()));
    scene.build->Build();
    scene.navigation->hasNavigation = false;
    scene.navigation->status = NavigationBuildStatus{};
    scene.build->Tick(0.0);
    CHECK(!scene.build->IsBuilding());
    CHECK((scene.notices.Count() == 1 && scene.notices.Last() == CancelledNotice));
    CHECK(!scene.Session().IsDirty());
}

// 짓는 레벨을 닫는 것을 막지 않고, 닫은 뒤 알리지도 않는다.
TEST(ShellNavigationBuild_ClosingTheLevelDropsTheBuild) {
    NavigationScene scene;
    REQUIRE((scene.ready && scene.OpenLevel()));
    LightingProgressHub hub(scene.env.allocator);
    REQUIRE(hub.ready);
    scene.build->Build();
    REQUIRE(scene.build->IsBuilding());
    REQUIRE(scene.OpenLevel(OtherLevelId));
    CHECK(scene.build->HasPendingWork());
    scene.build->Tick(0.0);
    CHECK(!scene.build->IsBuilding());
    CHECK(scene.notices.Count() == 0);
    CHECK(HasNoTask(hub));
    CHECK(!scene.Session().IsDirty());
    CHECK(scene.build->OffReason() == NavigationBuildOffReason::None);
}

// 편집을 따라 짓는 것은 0.1초를 넘어야 보이고, 멎은 뒤 1초를 남아 있는다. 취소할 수 없다.
TEST(ShellNavigationBuild_AutomaticProgress) {
    NavigationScene scene;
    REQUIRE((scene.ready && scene.OpenLevel()));
    LightingProgressHub hub(scene.env.allocator);
    REQUIRE(hub.ready);
    NavigationBuildStatus& status = scene.navigation->status;
    status.pending = true;
    status.remainingTiles = 5;
    scene.build->Tick(10.0);
    scene.build->Tick(10.0625);
    CHECK(HasNoTask(hub));
    scene.build->Tick(10.125);
    const ProgressTaskView* task = OnlyTask(hub);
    REQUIRE(task != nullptr);
    CHECK(!task->cancellable);
    CHECK(ShowsAs(task->DisplayMessage(), "Building Navigation (5)"));
    CHECK(!scene.build->IsBuilding());

    status = NavigationBuildStatus{};
    scene.build->Tick(11.0);
    CHECK(OnlyTask(hub) != nullptr);
    CHECK(scene.build->HasPendingWork());
    // 남아 있는 동안 다시 지으면 같은 작업이 이어진다.
    status.pending = true;
    status.remainingTiles = 2;
    scene.build->Tick(11.0625);
    task = OnlyTask(hub);
    REQUIRE(task != nullptr);
    CHECK(ShowsAs(task->DisplayMessage(), "Building Navigation (2)"));
    status = NavigationBuildStatus{};
    scene.build->Tick(12.0);
    CHECK(OnlyTask(hub) != nullptr);
    scene.build->Tick(12.0625);
    CHECK(HasNoTask(hub));
    CHECK(!scene.build->HasPendingWork());
    CHECK(scene.notices.Count() == 0);
    CHECK(!scene.Session().IsDirty());

    // 금방 끝나는 것은 보이지 않는다.
    status.pending = true;
    status.remainingTiles = 1;
    scene.build->Tick(20.0);
    status = NavigationBuildStatus{};
    scene.build->Tick(20.5);
    CHECK(HasNoTask(hub));

    // 자동 갱신을 껐거나 Tryout이 도는 동안에는 짓지 않는다.
    status.pending = true;
    status.remainingTiles = 1;
    scene.tryout.inProgress = true;
    scene.build->Tick(30.0);
    scene.build->Tick(31.0);
    CHECK(HasNoTask(hub));
    scene.tryout.inProgress = false;
    scene.preferences.SetUpdatesAutomatically(false);
    scene.build->Tick(32.0);
    scene.build->Tick(33.0);
    CHECK(HasNoTask(hub));
}

// 저절로 풀릴 것이면 다시 지으라고 하지 않는다. 바뀔 때만 알린다.
TEST(ShellNavigationBuild_AsksForARebuild) {
    NavigationScene scene;
    REQUIRE((scene.ready && scene.OpenLevel()));
    uint32 changes = 0;
    uint32* counted = &changes;
    auto watched =
        scene.build->OnNeedsRebuildChanged().TryAddLambda([counted]() noexcept { ++*counted; });
    REQUIRE(watched);
    NavigationBuildStatus pending;
    pending.pending = true;
    NavigationBuildStatus waiting;
    waiting.waitingForGeometry = true;
    NavigationBuildStatus neverBuilt;
    neverBuilt.neverBuilt = true;
    NavigationBuildStatus unusable;
    unusable.unusable = true;
    NavigationBuildStatus storedOutdated;
    storedOutdated.storedOutdated = true;
    NavigationBuildStatus cancelled;
    cancelled.cancelled = true;
    NavigationBuildStatus incomplete;
    incomplete.incomplete = true;
    const struct {
        NavigationBuildStatus status;
        bool automatic;
        bool shown;
    } rows[] = {{pending, true, false},       {pending, false, true},
                {waiting, true, false},       {waiting, false, false},
                {neverBuilt, true, true},     {NavigationBuildStatus{}, true, false},
                {unusable, true, true},       {NavigationBuildStatus{}, false, false},
                {storedOutdated, true, true}, {NavigationBuildStatus{}, true, false},
                {cancelled, true, true},      {NavigationBuildStatus{}, true, false},
                {incomplete, true, true}};
    bool shown = false;
    uint32 expected = 0;
    for (const auto& row : rows) {
        scene.navigation->status = row.status;
        scene.preferences.SetUpdatesAutomatically(row.automatic);
        scene.build->Tick(0.0);
        CHECK(scene.build->NeedsRebuild() == row.shown);
        expected += row.shown != shown ? 1u : 0u;
        shown = row.shown;
        CHECK(changes == expected);
        scene.build->Tick(0.0);
        CHECK(changes == expected);
    }

    // Tryout이 도는 동안에는 숨는다.
    scene.tryout.inProgress = true;
    CHECK(scene.build->HasPendingWork());
    scene.build->Tick(0.0);
    CHECK(!scene.build->NeedsRebuild());
    scene.tryout.inProgress = false;
    scene.build->Tick(0.0);
    CHECK(scene.build->NeedsRebuild());
    (void)scene.build->OnNeedsRebuildChanged().Remove(watched.Value());
}

// 사용자가 알림을 끌 수 있다.
TEST(ShellNavigationBuild_MessageCanBeTurnedOff) {
    shell_preferences_test::PreferencesFixture settings("navigation-message");
    NavigationScene scene(settings.config.Get());
    REQUIRE((scene.ready && scene.OpenLevel()));
    scene.navigation->status.neverBuilt = true;
    scene.build->Tick(0.0);
    CHECK(scene.build->NeedsRebuild());
    REQUIRE(settings.config->AddAssignment(config::ConfigLayer::User, "test",
                                           "Editor.NavigationBuild.showUnbuiltMessage", "false"));
    REQUIRE(settings.config->Sync());
    CHECK(scene.build->HasPendingWork());
    scene.build->Tick(0.0);
    CHECK(!scene.build->NeedsRebuild());
}

// 낡음으로 저장한 뒤 navmesh가 다시 맞으면 저장본이 화면과 다르다. 한 번만 dirty로 둔다.
TEST(ShellNavigationBuild_OutdatedSaveIsMarkedOnce) {
    NavigationScene scene;
    REQUIRE((scene.ready && scene.OpenLevel()));
    scene.navigation->status.waitingForGeometry = true;
    REQUIRE(!scene.levels.Spawn().IsNull());
    REQUIRE(scene.levels.SaveSettled());
    REQUIRE(scene.Session().IsNavigationSavedOutdated());
    scene.build->Tick(0.0);
    CHECK(!scene.Session().IsDirty());

    // 편집 기록이 바쁘면 기다린다.
    TransactionHistory& history = scene.Session().Document()->History();
    const Result<uint64> dragging = history.Begin("Drag");
    REQUIRE(dragging);
    scene.navigation->status = NavigationBuildStatus{};
    CHECK(scene.build->HasPendingWork());
    scene.build->Tick(0.1);
    CHECK(!scene.Session().IsDirty());
    CHECK(scene.build->HasPendingWork());
    REQUIRE(history.End(dragging.Value()));
    scene.build->Tick(0.2);
    CHECK(scene.Session().IsDirty());
    CHECK(!scene.build->HasPendingWork());

    REQUIRE(scene.levels.SaveSettled());
    scene.build->Tick(0.3);
    CHECK(!scene.Session().IsDirty());
}

// 짓는 동안의 저장이 남은 것을 마저 지어 담으면 저장본이 화면과 같다.
TEST(ShellNavigationBuild_SavingFinishesTheBuild) {
    NavigationScene scene;
    REQUIRE((scene.ready && scene.OpenLevel()));
    REQUIRE(!scene.levels.Spawn().IsNull());
    scene.build->Build();
    REQUIRE(scene.build->IsBuilding());
    scene.navigation->finishesRequest = true;
    REQUIRE(scene.levels.SaveSettled());
    scene.build->Tick(0.0);
    CHECK(!scene.build->IsBuilding());
    CHECK((scene.notices.Count() == 1 && scene.notices.Last() == CompletedNotice));
    CHECK(!scene.Session().IsDirty());
    CHECK(!scene.build->HasPendingWork());

    // 앞 navmesh를 담은 저장 뒤에 끝났으면 저장본이 다르다.
    scene.navigation->finishesRequest = false;
    scene.build->Build();
    scene.navigation->status.pending = true;
    REQUIRE(!scene.levels.Spawn().IsNull());
    REQUIRE(scene.levels.SaveSettled());
    scene.navigation->status = NavigationBuildStatus{};
    scene.build->Tick(0.1);
    CHECK(!scene.build->IsBuilding());
    CHECK(scene.Session().IsDirty());

    // 저장이 navmesh를 내보내지 못했으면 저장본은 옛것이다.
    REQUIRE(scene.levels.SaveSettled());
    scene.build->Build();
    scene.navigation->finishesRequest = true;
    scene.navigation->exportError = ErrorCode::OutOfMemory;
    REQUIRE(!scene.levels.Spawn().IsNull());
    REQUIRE(scene.levels.SaveSettled());
    CHECK(!scene.Session().IsDirty());
    scene.build->Tick(0.2);
    CHECK(scene.Session().IsDirty());
}

// 취소를 누른 프레임에 짓기가 끝났으면 navmesh는 새것이다.
TEST(ShellNavigationBuild_CancelAfterTheEndIsTooLate) {
    NavigationScene scene;
    REQUIRE((scene.ready && scene.OpenLevel()));
    LightingProgressHub hub(scene.env.allocator);
    REQUIRE(hub.ready);
    scene.build->Build();
    REQUIRE(hub.CancelShownTasks());
    scene.navigation->status = NavigationBuildStatus{};
    scene.build->Tick(0.0);
    CHECK(scene.navigation->cancels == 0u);
    CHECK((scene.notices.Count() == 1 && scene.notices.Last() == CompletedNotice));
    CHECK(scene.Session().IsDirty());
}

TEST(ShellNavigationBuild_PassesSettingsToTheWorld) {
    NavigationScene scene;
    REQUIRE(scene.ready);
    // 열린 World가 없으면 넘길 곳도 없다.
    scene.build->PrepareWorldFrame();
    REQUIRE(scene.OpenLevel());
    scene.preferences.SetUpdatesAutomatically(false);
    scene.tryout.inProgress = true;
    scene.build->PrepareWorldFrame();
    CHECK((!scene.navigation->autoUpdate && scene.navigation->paused));
    // 시작을 기다리는 Tryout은 편집 World의 navmesh를 아직 받지 않았다. 그때까지 짓는다.
    scene.tryout.isWaiting = true;
    scene.build->PrepareWorldFrame();
    CHECK(!scene.navigation->paused);
    scene.tryout.isWaiting = false;
    scene.preferences.SetUpdatesAutomatically(true);
    scene.tryout.inProgress = false;
    scene.build->PrepareWorldFrame();
    CHECK((scene.navigation->autoUpdate && !scene.navigation->paused));
}

} // namespace rocks::shell_navigation_build_tests_file

#endif
