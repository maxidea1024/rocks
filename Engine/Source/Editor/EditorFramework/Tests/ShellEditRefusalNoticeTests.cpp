#include <Base/Compiler.h>

// 거부한 편집의 화면 알림 시험이다(Docs/Design/Prefab/38-Pf10Stages.ko.md 16.45.16절): 명령 하나에
// 알림 하나이고, 보이는 동안은 쌓지 않으며, 사라진 뒤에는 다시 띄운다. 다른 까닭은 띄우지 않고,
// 레벨을 바꾸면 새 문서를 듣는다.
#if ROCKS_WITH_EDITOR_DATA

#include "../../EditorBackend/Tests/EditorLevelSessionTestSupport.h"
#include "../../EditorBackend/Tests/PlacedPrefabTestSupport.h"
#include "../Private/Shell/ShellEditRefusalNotice.h"
#include "ShellNotificationTestSupport.h"

#include <EditorFramework/Notifications/EditorNotifications.h>
#include <TestSupport/Test.h>
#include <UiCore/FrameTime.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>

namespace shell_edit_refusal_notice_tests_file {

using namespace rocks;
using namespace rocks::shell_notification_test;
using asset_test::AssetEnv;
using asset_test::FixedId;
using editor::CommandIssue;
using editor::EditorNotifications;
using editor::ShellEditRefusalNotice;
using editor_level_session_test::LevelScene;
using editor_level_session_test::MainLevelId;
using editor_level_session_test::OtherLevelId;
using placed_prefab_test::PlacedPrefabMark;

namespace {

constexpr Vec2 RefusalNoticeArea{800.0f, 600.0f};
// 알림이 나타나고 머물고 사라지기에 넉넉한 시간(초)과 그 걸음 수다.
// UI 시간은 한 프레임에 MaxFrameDeltaSeconds까지만 흐르므로 걸음도 그만큼이다.
constexpr double RefusalStepSeconds = ui::MaxFrameDeltaSeconds;
constexpr uint32 RefusalSteps = 240;

struct RefusalBench {
    explicit RefusalBench(AssetEnv& env) noexcept : app(env.allocator), scene(env) {
        auto shaper = SharedPtr<NotificationTestShaper>::TryMake(env.allocator, env.allocator);
        auto overlay = SharedPtr<ui::Overlay>::TryMake(env.allocator, env.allocator);
        if (!shaper || !overlay || !scene.Start(env)) {
            return;
        }

        root = overlay.Value();
        auto made = SharedPtr<ui::NotificationList>::TryMake(
            env.allocator, env.allocator, SharedPtr<ui::TextShaper>(shaper.Value()),
            ui::Platform{});
        if (!made || !root->TryAddSlot(made.Value(), 0)) {
            return;
        }

        list = made.Value();
        app.SetClock(clock.Function());
        app.SetRoot(root);
        app.SetNotificationList(list);
        app.BeginFrame();
        notifications.Attach(list, {});
        ready = Paint();
    }

    ~RefusalBench() {
        notifications.Detach();
    }

    bool Paint() noexcept {
        return app.UpdatePaintCache(ui::Geometry::Root(RefusalNoticeArea, {}), ++frame).IsOk();
    }

    // 보이던 알림이 모두 사라질 때까지 시간을 보낸다.
    void WaitUntilGone() noexcept {
        for (uint32 step = 0; step < RefusalSteps && list->Count() != 0; ++step) {
            clock.Advance(RefusalStepSeconds);
            app.BeginFrame();
            CHECK(Paint());
        }
    }

    // 인스턴스의 Actor를 지우려 한다. 거부됐으면 참이다.
    bool TryDestroy(ObjectHandle actor) noexcept {
        const ObjectHandle doomed[] = {actor};
        return scene.levels->StructureCommands().DestroyObjects(scene.Header(), doomed).issue ==
               CommandIssue::PlacedPrefab;
    }

    ui::ManualClock clock;
    ui::Application app;
    SharedPtr<ui::Overlay> root;
    SharedPtr<ui::NotificationList> list;
    EditorNotifications notifications;
    LevelScene scene;
    uint64 frame = 0;
    bool ready = false;
};

} // namespace

TEST(ShellEditRefusalNotice_OneNoticeWhileShown) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RefusalBench bench(env);
    REQUIRE(bench.ready);
    ShellEditRefusalNotice refusals(env.allocator, *bench.scene.levels, bench.notifications);
    REQUIRE(refusals.Start());
    REQUIRE(bench.scene.levels->Open(FixedId(MainLevelId)));
    const ObjectHandle placed = bench.scene.Spawn();
    REQUIRE(!placed.IsNull());
    PlacedPrefabMark mark(*bench.scene.levels->GetWorld());
    REQUIRE(mark.Place(placed));
    CHECK(bench.list->Count() == 0);

    REQUIRE(bench.TryDestroy(placed));
    REQUIRE(bench.list->Count() == 1);
    CHECK(NoticeText(*bench.list, 0) ==
          "This actor belongs to a prefab instance. It cannot be edited in the level yet.");
    CHECK(bench.TryDestroy(placed));
    CHECK(bench.list->Count() == 1);

    bench.WaitUntilGone();
    CHECK(bench.list->Count() == 0);
    CHECK(bench.TryDestroy(placed));
    CHECK(bench.list->Count() == 1);
}

TEST(ShellEditRefusalNotice_FollowsTheOpenLevel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RefusalBench bench(env);
    REQUIRE(bench.ready);
    // 이미 열린 레벨도 듣는다.
    REQUIRE(bench.scene.levels->Open(FixedId(MainLevelId)));
    {
        ShellEditRefusalNotice refusals(env.allocator, *bench.scene.levels, bench.notifications);
        REQUIRE(refusals.Start());
        // 다른 까닭은 알리지 않는다.
        bench.scene.levels->Document()->NotifyEditRefused(CommandIssue::InvalidTarget);
        CHECK(bench.list->Count() == 0);

        REQUIRE(bench.scene.levels->Open(FixedId(OtherLevelId)));
        bench.scene.levels->Document()->NotifyEditRefused(CommandIssue::PlacedPrefab);
        CHECK(bench.list->Count() == 1);
        bench.WaitUntilGone();
        REQUIRE(bench.list->Count() == 0);
    }

    // 놓은 뒤에는 듣지 않는다.
    bench.scene.levels->Document()->NotifyEditRefused(CommandIssue::PlacedPrefab);
    CHECK(bench.list->Count() == 0);
}

} // namespace shell_edit_refusal_notice_tests_file

#endif
