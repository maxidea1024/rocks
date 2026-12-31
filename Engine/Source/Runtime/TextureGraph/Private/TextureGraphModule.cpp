#include <Core/Module/ModuleEntry.h>
#include <TextureGraph/TextureGraph.module.generated.h>
#include <TextureGraph/TextureGraphModuleTypes.h>

// TextureGraph 모듈의 진입점이다(Docs/Design/TextureGraph.ko.md 3장). 리플렉션 타입은 에셋 세션의
// 모듈 타입 등록기가 등록한다.
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, TextureGraph)

namespace rocks {

Result<void> RegisterTextureGraphTypes(ModuleRegistration& registration) noexcept {
    return generated::TextureGraph::RegisterModuleTypes(registration);
}

} // namespace rocks
