#include "../../../Runtime/UiFramework/Tests/BasicsBench.h"
#include "../Private/Shell/ShellSparksDebug.h"
#include "../Private/Shell/ShellSparksPlayControls.h"
#include "../Private/Shell/ShellSparksStopNotice.h"

#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Notifications/EditorNotifications.h>

#include <Core/Text/String.h>
#include <Localization/Loc.h>
#include <ScriptDebug/ScriptDebugService.h>
#include <TestSupport/Test.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiFramework/Notifications/NotificationList.h>
#include <UiFramework/Text/TextLabel.h>

// 셸의 Sparks 디버거 채널과 멈춘 동안의 표시 시험이다(Docs/Design/SparksDebugger.ko.md 5.3절, 7절
// DB-D18). 창을 그리고 입력을 막는 일은 UiWindowHost_HeldFrames 시험이, Tryout 명령은 셸
// self-test가 본다.
using namespace rocks;
using namespace rocks::editor;
namespace shell_sparks_debug_tests_file {

namespace {

// 창 루트에 알림 목록을 둔 시험대다.
struct NoticeBench {
    ui::BasicsBench bench;
    SharedPtr<ui::NotificationList> list;
    EditorNotifications notifications;

    bool Make() noexcept {
        bench.shaper = ui::MakeShaper(bench.allocator);
        auto made = SharedPtr<ui::NotificationList>::TryMake(bench.allocator, bench.allocator,
                                                             bench.shaper, ui::Platform{});
        if (!bench.shaper || !made || !bench.Make(made.Value())) {
            return false;
        }

        list = made.Value();
        bench.app.SetNotificationList(list);
        notifications.Attach(list, {});
        return Frame();
    }

    // 알림이 들어가는 창 크기로 한 프레임 돈다.
    bool Frame() noexcept {
        bench.app.BeginFrame();
        return static_cast<bool>(
            bench.app.UpdatePaintCache(ui::Geometry::Root(Vec2{800, 600}, {}), 1));
    }

    // 알림의 보조 글자다.
    String Detail(const ui::NotificationItem& item) noexcept {
        String shown(bench.allocator);
        const ui::TextLabel* const label = item.SubTextLabel();
        CHECK(label != nullptr);
        if (label != nullptr) {
            CHECK(shown.TryAssign(label->GetText()));
        }

        return shown;
    }
};

} // namespace

// 열린 동안 프로그램의 서비스이고(Tryout의 ScriptDebugSubsystem이 이것을 찾는다), 부수면 비운다.
TEST(ShellSparksDebug_IsTheServiceOfTheProgramWhileOpen) {
    SystemAllocator allocator;
    EditorNotifications notifications;
    REQUIRE(ScriptDebugService::Active() == nullptr);
    {
        ShellSparksDebug debugging(allocator, notifications, nullptr);
        debugging.SetWindows(nullptr);
        debugging.Tick(); // 열기 전에는 할 일이 없다
        CHECK(ScriptDebugService::Active() == nullptr);
        debugging.Open("Castle");
        REQUIRE(debugging.IsOpen());
        REQUIRE(ScriptDebugService::Active() != nullptr);
        CHECK(!ScriptDebugService::Active()->Controller().IsStopped());
        debugging.Tick();

        // 둘째 서비스는 디버거 없이 계속한다.
        ShellSparksDebug second(allocator, notifications, nullptr);
        second.Open("Castle");
        CHECK(!second.IsOpen());
        second.Tick();
    }

    CHECK(ScriptDebugService::Active() == nullptr);
}

// 창이 없으면(셸이 끝나는 중) 기다리지 않고 이어 가게 한다. 정지는 Stopped와 Resumed 사이다.
TEST(ShellSparksDebug_DoesNotWaitWithoutWindows) {
    SystemAllocator allocator;
    EditorNotifications notifications;
    ShellSparksDebug debugging(allocator, notifications, nullptr);
    CHECK(!debugging.IsStopped());
    uint32 stops = 0;
    uint32 resumes = 0;
    debugging.SetStopChanged(
        Delegate<void(bool)>::CreateLambda([&stops, &resumes](bool stopped) noexcept {
            stops += stopped ? 1u : 0u;
            resumes += stopped ? 0u : 1u;
        }));
    debugging.Pump().Stopped({});
    CHECK(debugging.IsStopped() && stops == 1 && resumes == 0);
    CHECK(!debugging.Pump().Wait());
    debugging.Pump().Resumed(0);
    CHECK(!debugging.IsStopped() && !debugging.Notice().Shown());
    CHECK(stops == 1 && resumes == 1);
}

// 알림은 하나다: step마다 글자만 바뀌고, 멈춘 동안 누를 수 있는 것은 그 단추뿐이다.
TEST(ShellSparksDebug_NoticeFollowsTheStop) {
    NoticeBench scene;
    REQUIRE(scene.Make());
    ShellSparksStopNotice notice(scene.bench.allocator, scene.notifications);
    notice.Hide(); // 없으면 할 일이 없다
    CHECK(!notice.Shown() && notice.ControlAt(*scene.list) == StoppedControl::None);

    ScriptDebugStop stop;
    stop.path = "Game/Door.spark";
    stop.line = 12;
    notice.Show(stop);
    const SharedPtr<ui::NotificationItem> item = notice.Shown();
    REQUIRE(item && scene.list->Count() == 1);
    CHECK(scene.Detail(*item).View() == "Game/Door.spark:12");
    REQUIRE(item->ButtonAt(0) != nullptr && item->ButtonAt(1) != nullptr);
    CHECK(notice.ControlAt(*item->ButtonAt(0)) == StoppedControl::Resume);
    CHECK(notice.ControlAt(*item->ButtonAt(1)) == StoppedControl::Stop);
    CHECK(notice.ControlAt(*item) == StoppedControl::None);
    CHECK(notice.ControlAt(*scene.list) == StoppedControl::None);

    stop.line = 13;
    stop.fault = "IndexOutOfRange";
    notice.Show(stop);
    CHECK(notice.Shown() == item && scene.list->Count() == 1);
    CHECK(scene.Detail(*item).View() == "Game/Door.spark:13\nIndexOutOfRange");

    item->FinishIntro();
    REQUIRE(scene.Frame());
    // 창에서 단추 자리를 누르면 그 단추를 찾는다(UiWindowSet이 넘기는 가장 위 요소).
    const ui::Element* const hit =
        scene.bench.app.HitTest(ui::BasicsBench::Center(*item->ButtonAt(1)));
    REQUIRE(hit != nullptr);
    CHECK(notice.ControlAt(*hit) == StoppedControl::Stop);

    notice.Hide();
    CHECK(!notice.Shown() && notice.ControlAt(*item->ButtonAt(0)) == StoppedControl::None);
    // 사라지는 알림을 되살리지 않고 새로 띄운다.
    ScriptDebugStop waiting;
    waiting.waiting = true;
    notice.Show(waiting);
    REQUIRE(notice.Shown());
    CHECK(notice.Shown() != item);
}

// 툴바에서는 Resume과 Stop 단추와 그 안의 요소만이다.
TEST(ShellSparksDebug_OnlyResumeAndStopAreControls) {
    ui::BasicsBench bench;
    bench.shaper = ui::MakeShaper(bench.allocator);
    REQUIRE(bench.shaper);
    ui::CommandSet set(bench.allocator);
    ui::BindingManager bindings(bench.allocator);
    const Guid ids[] = {PlayWorldResumeCommand, PlayWorldSkipCommand, PlayWorldStopCommand};
    for (const Guid& id : ids) {
        REQUIRE(set.Add(id, Invariant("Command"), Invariant("Command")));
    }

    auto commands =
        SharedPtr<ui::CommandList>::TryMake(bench.allocator, bench.allocator, set, bindings);
    REQUIRE(commands);
    ui::ToolBarBuilder builder(bench.allocator, bench.shaper, commands.Value(),
                               ui::ToolBarKind::Slim);
    for (const Guid& id : ids) {
        builder.AddCommand(id);
    }

    builder.AddButton(Invariant("Other"), {},
                      {.execute = Delegate<void()>::CreateLambda([]() noexcept {})});
    auto bar = builder.MakeToolBar();
    REQUIRE(bar && bench.Make(bar.Value()));
    const ui::ToolBar& shown = *bar.Value();
    REQUIRE(shown.BlockCount() == 4);
    const StoppedControl expected[] = {StoppedControl::Resume, StoppedControl::None,
                                       StoppedControl::Stop, StoppedControl::None};
    for (usize index = 0; index < 4; ++index) {
        const ui::Element* const block = shown.BlockElement(index);
        REQUIRE(block != nullptr);
        CHECK(FindStoppedControl(shown, *block) == expected[index]);
        if (block->ChildCount() != 0) {
            CHECK(FindStoppedControl(shown, *block->ChildAt(0)) == expected[index]);
        }
    }

    CHECK(FindStoppedControl(shown, shown) == StoppedControl::None);
    CHECK(FindStoppedControl(shown, *bench.host) == StoppedControl::None);
    CHECK(!IsInsideElement(shown, nullptr) && IsInsideElement(shown, bench.host.Get()));
}

} // namespace shell_sparks_debug_tests_file
