#include <Core/Module/ModuleEntry.h>
#include <SoundGraph/SoundGraph.module.generated.h>
#include <SoundGraph/SoundGraphModuleTypes.h>

// SoundGraph 모듈의 진입점이다(Docs/Design/AudioSystem 3.57절). 시작할 일이 없다 — 리플렉션 타입은
// 엔진·에셋 명령 세션의 모듈 타입 등록기가 등록한다.
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, SoundGraph)

namespace rocks {

Result<void> RegisterSoundGraphTypes(ModuleRegistration& registration) noexcept {
    return generated::SoundGraph::RegisterModuleTypes(registration);
}

} // namespace rocks
