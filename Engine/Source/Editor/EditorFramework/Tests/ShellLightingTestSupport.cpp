#include "ShellLightingTestSupport.h"

#include <AssetCooker/AssetCooker.module.generated.h>

namespace rocks::shell_lighting_test {

Result<void> RegisterLightingCookTypes(ModuleRegistration& modules) noexcept {
    return generated::AssetCooker::RegisterModuleTypes(modules);
}

} // namespace rocks::shell_lighting_test
