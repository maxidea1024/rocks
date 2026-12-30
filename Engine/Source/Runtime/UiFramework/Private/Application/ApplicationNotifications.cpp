#include <UiFramework/Application/Application.h>

#include <UiFramework/Notifications/NotificationList.h>

namespace rocks::ui {

void Application::SetNotificationList(const SharedPtr<NotificationList>& list) noexcept {
    notificationList_ = WeakPtr<NotificationList>(list);
}

NotificationList* Application::GetNotificationList() const noexcept {
    return notificationList_.Lock().Get();
}

} // namespace rocks::ui
