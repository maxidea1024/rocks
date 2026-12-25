#include <Core/Module/ModuleEntry.h>
#include <WorldAudioTypes/WorldAudioTypes.module.generated.h>
#include <WorldAudioTypes/WorldAudioTypesModule.h>

namespace rocks {

Result<void> RegisterWorldAudioTypesTypes(ModuleRegistration& registration) noexcept {
    return generated::WorldAudioTypes::RegisterModuleTypes(registration);
}

} // namespace rocks

// WorldAudioTypes 모듈의 진입점이다.
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, WorldAudioTypes)
