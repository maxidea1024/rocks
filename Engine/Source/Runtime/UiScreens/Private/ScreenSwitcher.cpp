#include <UiScreens/ScreenSwitcher.h>

namespace rocks::ui {

ScreenSwitcher::ScreenSwitcher(ObjectRegistry& objects, uint32 user,
                               ObjectHandle owningWidget) noexcept
    : ScreenContainer(objects, user, Order::Switcher, owningWidget) {
}

Result<void> ScreenSwitcher::SetActivePage(usize index) noexcept {
    return ActivateAt(index);
}
} // namespace rocks::ui
