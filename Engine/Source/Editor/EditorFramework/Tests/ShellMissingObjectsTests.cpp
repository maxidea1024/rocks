#include "../../../Developer/ToolElements/Tests/DialogTestBench.h"
#include "../../EditorBackend/Tests/SkippedLevelTestSupport.h"
#include "../Private/Shell/ShellMissingObjects.h"
#include "../Private/Shell/ShellMissingPlugins.h"
#include "ShellNotificationTestSupport.h"

#include <AssetDatabase/ProjectLayout.h>
#include <Base/Compiler.h>
#include <Core/Module/ModuleEntry.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Projects/ProjectPluginSet.h>
#include <TestSupport/Test.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiFramework/Notifications/NotificationList.h>

// 뺀 객체를 버리는 알림과 물음의 시험이다(Docs/Design/BuildTargets 3.15절 BD65): 뺀 것이 있는
// 레벨만 알리고, 취소하면 그대로이며, 받아들이면 고칠 수 있는 레벨이 되고 알림이 사라진다. 레벨을
// 닫으면 물음과 알림이 함께 사라진다.
#if ROCKS_WITH_EDITOR_DATA

namespace shell_missing_objects_tests_file {

using namespace rocks;
using namespace rocks::editor_level_session_test;
using namespace rocks::shell_notification_test;
using editor::EditorNotifications;
using editor::MissingObjectsButton;
using editor::ShellMissingObjects;
using editor::ShellMissingPlugins;

namespace {

const ModuleEntry& MissingObjectsEntry() noexcept {
    static constexpr ModuleEntry entry =
        rocks::detail::MakeModuleEntry<DefaultModuleImplementation>("MissingObjects");
    return entry;
}

constexpr ModuleTableRow MissingObjectsRows[] = {
    {"MissingObjects", &MissingObjectsEntry, nullptr, 0, LoadingPhase::Default, false},
};

// fixture 타입 없이 그 타입이 든 레벨을 가진 셸이다. 프로젝트에 플러그인은 없다.
struct MissingObjectsBench {
    MissingObjectsBench() noexcept : level(env.allocator), scene(env) {
    }

    ~MissingObjectsBench() noexcept {
        missing.Reset();
        notifications.Detach();
    }

    bool Start() noexcept {
        if (!env.Ready() || !MakeLevelWithFixtures(level)) {
            return false;
        }

        scene.hasFixtures = false;
        scene.foreignLevel = level.View();
        Allocator& allocator = env.allocator;
        auto madeLoader = ModuleLoader::TryCreate(allocator, ModuleTable(MissingObjectsRows));
        if (!scene.Start(env) || !madeLoader || !dialogs.Make()) {
            return false;
        }

        loader = Move(madeLoader.Value());
        auto shaper = SharedPtr<NotificationTestShaper>::TryMake(allocator, allocator);
        if (!shaper) {
            return false;
        }

        auto madeList = SharedPtr<ui::NotificationList>::TryMake(
            allocator, allocator, SharedPtr<ui::TextShaper>(shaper.Value()), ui::Platform{});
        if (!madeList || !dialogs.owner.host->TryAddSlot(madeList.Value(), 0)) {
            return false;
        }

        list = madeList.Value();
        dialogs.owner.app.SetNotificationList(list);
        notifications.Attach(list, {});
        auto madePlugins = UniquePtr<ShellMissingPlugins>::TryMake(allocator, allocator, plugins,
                                                                   *loader, notifications);
        if (!madePlugins || !dialogs.owner.Frame()) {
            return false;
        }

        missingPlugins = Move(madePlugins.Value());
        auto madeMissing = UniquePtr<ShellMissingObjects>::TryMake(
            allocator, allocator, *scene.levels, *missingPlugins, notifications,
            dialogs.owner.shaper);
        if (!madeMissing || !madeMissing.Value()->Start()) {
            return false;
        }

        missing = Move(madeMissing.Value());
        missing->AttachWindow(dialogs.opener);
        return true;
    }

    // 알림이 들어가는 창 크기로, 알림의 자리가 다 열릴 때까지 돈다(시험대의 기본 화면은 알림보다
    // 작다).
    bool SettleNotice() noexcept {
        constexpr double FrameSeconds = 0.05;
        constexpr int32 Frames = 24;
        ui::BasicsBench& owner = dialogs.owner;
        for (int32 frame = 0; frame < Frames; ++frame) {
            owner.clock.Advance(FrameSeconds);
            owner.app.BeginFrame();
            if (!owner.app.UpdatePaintCache(ui::Geometry::Root(Vec2{800, 600}, {}), 1)) {
                return false;
            }
        }

        return true;
    }

    // 알림의 index번째 단추를 누른다.
    bool PressNotice(usize index) noexcept {
        const SharedPtr<ui::NotificationItem> notice = missing->Notice();
        ui::Button* button = notice ? notice->ButtonAt(index) : nullptr;
        if (button == nullptr || !SettleNotice()) {
            return false;
        }

        const Vec2 at = ui::BasicsBench::Center(*button);
        return dialogs.owner.Pointer(ui::PointerEventType::Down, at) &&
               dialogs.owner.Pointer(ui::PointerEventType::Up, at);
    }

    bool Answer(MissingObjectsButton button) noexcept {
        ui::CustomDialog* dialog = missing->Dialog();
        return dialog != nullptr && dialog->PressButton(static_cast<usize>(button)) &&
               dialogs.DialogFrame();
    }

    AssetEnv env;
    Array<uint8> level;
    LevelScene scene;
    ui::DialogBench dialogs;
    ProjectPluginSet plugins;
    UniquePtr<ModuleLoader> loader;
    SharedPtr<ui::NotificationList> list;
    EditorNotifications notifications;
    UniquePtr<ShellMissingPlugins> missingPlugins;
    UniquePtr<ShellMissingObjects> missing;
};

} // namespace

TEST(ShellMissingObjects_AsksBeforeRemoving) {
    MissingObjectsBench bench;
    REQUIRE(bench.Start());
    EditorLevelSession& levels = *bench.scene.levels;
    CHECK(bench.missing->Start().Error() == ErrorCode::InvalidArgument);
    CHECK(bench.missing->Ask().Error() == ErrorCode::NotReady);

    // 빠진 것이 없는 레벨은 알리지 않는다.
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    CHECK(!bench.missing->Notice());
    REQUIRE(levels.Close());

    REQUIRE(levels.Open(FixedId(ForeignLevelId)));
    REQUIRE(bench.missing->Notice());
    CHECK(bench.dialogs.service->opens == 0);
    REQUIRE(bench.PressNotice(0));
    ui::CustomDialog* dialog = bench.missing->Dialog();
    REQUIRE(dialog != nullptr);
    CHECK(bench.dialogs.service->title.View() == "Remove Missing Objects");
    const Optional<usize> focus = dialog->InitialFocusButton();
    CHECK(focus && *focus == static_cast<usize>(MissingObjectsButton::Cancel));
    CHECK(bench.missing->Ask().Error() == ErrorCode::AlreadyExists);

    REQUIRE(bench.Answer(MissingObjectsButton::Cancel));
    CHECK(levels.IsReadOnly() && !levels.IsDirty());
    CHECK(bench.missing->Dialog() == nullptr && bench.missing->Notice());

    REQUIRE(bench.PressNotice(0));
    REQUIRE(bench.Answer(MissingObjectsButton::Remove));
    CHECK(!levels.IsReadOnly() && levels.IsDirty());
    CHECK(bench.missing->Dialog() == nullptr && !bench.missing->Notice());
    CHECK(bench.missing->Ask().Error() == ErrorCode::NotReady);
    REQUIRE(bench.scene.SaveSettled());
    REQUIRE(levels.Close());
}

// 레벨을 닫으면 물음은 답 없이 닫히고 알림도 사라진다. Dismiss는 알림만 없앤다.
TEST(ShellMissingObjects_ClosesWithLevel) {
    MissingObjectsBench bench;
    REQUIRE(bench.Start());
    EditorLevelSession& levels = *bench.scene.levels;
    REQUIRE(levels.Open(FixedId(ForeignLevelId)));
    REQUIRE(bench.PressNotice(0));
    REQUIRE(levels.Close());
    REQUIRE(bench.dialogs.DialogFrame());
    CHECK(bench.missing->Dialog() == nullptr && !bench.missing->Notice());
    CHECK(bench.dialogs.service->closes == 1);

    REQUIRE(levels.Open(FixedId(ForeignLevelId)));
    CHECK(levels.IsReadOnly());
    REQUIRE(bench.missing->Notice());
    REQUIRE(bench.PressNotice(1));
    CHECK(!bench.missing->Notice() && levels.CanRemoveSkippedObjects());

    // 창이 없으면 묻지 못한다.
    bench.missing->DetachWindow();
    CHECK(bench.missing->Ask().Error() == ErrorCode::NotReady);
    REQUIRE(levels.Close());
}

} // namespace shell_missing_objects_tests_file

#endif
