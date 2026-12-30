#include <Core/Module/ModuleEntry.h>
#include <UiWindowHost/Services/UiAccessibilitySettings.h>
#include <UiWindowHost/Text/UiFontSettings.h>

namespace rocks {

namespace {

// UiWindowHost 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.1·3.10절).
// ui.font.*·ui.accessibility.* 설정은 HostSettings가 설정 파일을 읽기 전에 모든 모듈의
// RegisterSettings를 부를 때 등록한다 (Docs/Design/UiToolkit 49.2절 UO1b1).
class UiWindowHostModule final : public DefaultModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        if (auto registered = ui::RegisterUiFontSettings(context); !registered) {
            return registered;
        }

        return ui::RegisterUiAccessibilitySettings(context);
    }
};

} // namespace

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::UiWindowHostModule, UiWindowHost)
