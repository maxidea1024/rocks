// Foliage 모듈의 진입점과 형식·설정 등록(Docs/Design/Foliage 8.2절).
#include <Config/ConfigContext.h>
#include <Core/Module/ModuleEntry.h>
#include <Foliage/Foliage.module.generated.h>
#include <Foliage/FoliageConsoleSettings.h>
#include <Foliage/FoliageModule.h>
#include <Foliage/FoliageSettings.generated.h>
#include <Foliage/FoliageSettings.h>

namespace rocks {

namespace {

// Foliage 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.2절). 설정과 콘솔 변수는 HostSettings가
// 설정 파일을 읽기 전에 모든 모듈의 RegisterSettings를 부를 때 등록한다.
class FoliageModuleImplementation final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        if (auto registered = context.RegisterSettings<FoliageSettings>(); !registered) {
            return registered;
        }

        return foliage::RegisterFoliageConsoleSettings(context);
    }
};

} // namespace

Result<void> RegisterFoliageTypes(ModuleRegistration& registration) noexcept {
    return generated::Foliage::RegisterModuleTypes(registration);
}

} // namespace rocks

// Foliage 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::FoliageModuleImplementation, Foliage)
