#include <Core/Module/ModuleEntry.h>
#include <VirtualTextureTypes/VirtualTextureTypes.h>
#include <VirtualTextureTypes/VirtualTextureTypes.module.generated.h>

// VirtualTextureTypes 모듈의 진입점이다(Docs/Design/VirtualTexture 5.1절).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, VirtualTextureTypes)

namespace rocks {

Result<void> RegisterVirtualTextureTypes(ModuleRegistration& registration) noexcept {
    return generated::VirtualTextureTypes::RegisterModuleTypes(registration);
}

} // namespace rocks
