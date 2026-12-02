#include <Core/Module/ModuleEntry.h>
#include <PhysicsAssets/PhysicsAssets.module.generated.h>
#include <PhysicsAssets/PhysicsAssetsTypes.h>

// PhysicsAssets 모듈의 진입점이다(Docs/Design/PhysicsModule 7.1.31절 PH7a2). 시작할 일이 없다 —
// 리플렉션 타입은 엔진·에셋 명령 세션의 모듈 타입 등록기가 등록한다.
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, PhysicsAssets)

namespace rocks {

Result<void> RegisterPhysicsAssetsTypes(ModuleRegistration& registration) noexcept {
    return generated::PhysicsAssets::RegisterModuleTypes(registration);
}

} // namespace rocks
