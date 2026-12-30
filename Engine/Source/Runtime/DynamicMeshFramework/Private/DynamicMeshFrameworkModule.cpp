#include "DynamicMeshConfig.h"

#include <Config/ConfigContext.h>
#include <Core/Module/ModuleEntry.h>
#include <DynamicMeshFramework/DynamicMeshFramework.module.generated.h>
#include <DynamicMeshFramework/DynamicMeshFrameworkModule.h>

namespace rocks {
namespace {

// DynamicMeshFramework 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.2절). 설정만 등록한다.
class DynamicMeshFrameworkModuleImplementation final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return detail::RegisterDynamicMeshConfig(context);
    }
};

} // namespace

Result<void> RegisterDynamicMeshFrameworkTypes(ModuleRegistration& registration) noexcept {
    return generated::DynamicMeshFramework::RegisterModuleTypes(registration);
}

} // namespace rocks

// DynamicMeshFramework 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::DynamicMeshFrameworkModuleImplementation, DynamicMeshFramework)
