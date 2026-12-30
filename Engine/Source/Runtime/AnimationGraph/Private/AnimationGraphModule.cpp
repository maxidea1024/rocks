#include <AnimationGraph/AnimationGraph.module.generated.h>
#include <AnimationGraph/AnimationGraphModule.h>
#include <Core/Module/ModuleEntry.h>

// AnimationGraph 모듈의 진입점이다(Docs/Design/AnimationGraph 13장).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, AnimationGraph)

namespace rocks {

Result<void> RegisterAnimationGraphTypes(ModuleRegistration& registration) noexcept {
    return generated::AnimationGraph::RegisterModuleTypes(registration);
}

} // namespace rocks
