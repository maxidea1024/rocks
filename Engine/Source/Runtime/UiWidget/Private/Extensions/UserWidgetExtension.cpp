#include <UiWidget/Extensions/UserWidgetExtension.h>
#include <UiWidget/Extensions/UserWidgetExtension.generated.h>

namespace rocks::ui {

UserWidgetExtension::UserWidgetExtension(Allocator&) noexcept {
}

void UserWidgetExtension::OnInitialize(ObjectRegistry&, UserWidget&) noexcept {
}

void UserWidgetExtension::OnPreConstruct(ObjectRegistry&, UserWidget&) noexcept {
}

void UserWidgetExtension::OnConstruct(ObjectRegistry&, UserWidget&) noexcept {
}

void UserWidgetExtension::OnHostAttached(ObjectRegistry&, UserWidget&) noexcept {
}

void UserWidgetExtension::OnDestruct(ObjectRegistry&, UserWidget&) noexcept {
}

} // namespace rocks::ui
