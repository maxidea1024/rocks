#include <Config/ConfigContext.h>
#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <UiWorld/EngineFontSettings.h>
#include <UiWorld/InputIconSettings.h>
#include <UiWorld/WorldWidgetSubsystem.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>

namespace rocks {

namespace {

// UiWorld 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.1절). 시작 때 월드 위젯 Subsystem을
// World catalog에 올린다(53.11.4절). 입력 아이콘 설정(InputIconSettings·`ui.input.show_keys` —
// Docs/Design/UiToolkit 51.7절 UG3a 2항), 엔진 글꼴 설정(Docs/Design/Font 15.5절)과 UiWorld의
// CVar는 호스트가 설정 파일을 읽기 전에 모든 모듈의 RegisterSettings를 부를 때 등록한다. 타입
// 등록은 RegisterUiWorldTypes다.
class UiWorldModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        if (auto registered = RegisterInputIconSettings(context); !registered) {
            return registered;
        }

        return RegisterEngineFontSettings(context);
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const WorldSubsystemType types[] = {ui::WorldWidgetSubsystem::Type()};
        return offer_.Offer(context.Services().Find<WorldSubsystemCatalog>(), "UiWorld",
                            Span<const WorldSubsystemType>(types));
    }

    void Shutdown() noexcept override {
        offer_.Withdraw();
    }

private:
    SubsystemCatalogOffer<WorldSubsystemCatalog> offer_;
};

} // namespace

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::UiWorldModule, UiWorld)
