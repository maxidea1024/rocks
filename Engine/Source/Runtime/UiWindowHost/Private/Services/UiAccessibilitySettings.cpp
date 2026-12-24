#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <UiWindowHost/Services/UiAccessibilitySettings.h>

namespace rocks::ui {

namespace {

constinit CVar<bool> AccessibilityEnabledVar =
    cvar::Var("ui.accessibility.enabled", true)
        .Help("Answers screen readers and UI automation tools; false hides the user interface from "
              "them (UE Accessibility.Enable).");

} // namespace

Result<void> RegisterUiAccessibilitySettings(config::ConfigContext& context) noexcept {
    return context.Register(AccessibilityEnabledVar);
}

bool ReadUiAccessibilityEnabled() noexcept {
    return AccessibilityEnabledVar.Get();
}

} // namespace rocks::ui
