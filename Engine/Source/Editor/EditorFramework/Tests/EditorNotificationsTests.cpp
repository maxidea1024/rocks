#include <EditorFramework/Notifications/EditorNotifications.h>

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiFramework/Notifications/NotificationList.h>

// 셸 알림 서비스 시험이다(Docs/Design/RocksStrata/27-NotificationsDialogs.ko.md 27.6절): 셸이 붙기
// 전 Add는 NotReady, Show Log 링크는 붙기 전 달지 않고 붙은 뒤 달아 그 동작을 부른다, 뗀 뒤 다시
// 붙지 않은 상태로 돌아간다. 목록에 알림이 쌓이는 것은 셸 self-test가 본다(창 Application 필요).

namespace editor_notifications_tests_file {

using namespace rocks;
using namespace rocks::editor;

namespace {

constexpr StringView TestNotificationText = "Test notification";

template <class T>
ErrorCode NotificationsErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

} // namespace

TEST(EditorNotifications_AddBeforeShellIsNotReady) {
    SystemAllocator allocator;
    EditorNotifications notifications;
    CHECK(!notifications.IsAttached());
    ui::NotificationInfo info(allocator);
    info.text = Text::FromValue(TestNotificationText);
    CHECK(NotificationsErrorOf(notifications.Add(Move(info))) == ErrorCode::NotReady);
}

TEST(EditorNotifications_ShowLogLinkFollowsShell) {
    SystemAllocator allocator;
    EditorNotifications notifications;
    ui::NotificationInfo info(allocator);
    info.text = Text::FromValue(TestNotificationText);
    CHECK(!notifications.AddShowLogLink(info));
    CHECK(!info.onHyperlink.IsBound());
    CHECK(!notifications.ShowLog());

    uint32 opened = 0;
    notifications.Attach(
        {}, EditorNotifications::ShowLogAction::CreateLambda([&opened]() noexcept { ++opened; }));
    // 목록이 없으면 붙지 않은 것이지만 Show Log 동작은 있다.
    CHECK(!notifications.IsAttached());
    REQUIRE(notifications.AddShowLogLink(info));
    REQUIRE(info.onHyperlink.IsBound());
    CHECK(info.hyperlinkText.IsEmpty());
    info.onHyperlink.Execute();
    CHECK(opened == 1);
    CHECK(notifications.ShowLog());
    CHECK(opened == 2);

    notifications.Detach();
    CHECK(!notifications.ShowLog());
    CHECK(opened == 2);
}

} // namespace editor_notifications_tests_file
