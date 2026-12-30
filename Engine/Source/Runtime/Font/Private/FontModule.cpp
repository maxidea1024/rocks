#include <Core/Module/ModuleEntry.h>
#include <Font/Font.module.generated.h>
#include <Font/FontModule.h>

// Font 모듈의 진입점이다(Docs/Design/Font/04-Assets.ko.md).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, Font)

namespace rocks {

Result<void> RegisterFontTypes(ModuleRegistration& registration) noexcept {
    return generated::Font::RegisterModuleTypes(registration);
}

} // namespace rocks
