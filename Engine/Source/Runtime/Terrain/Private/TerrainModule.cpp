// Terrain 모듈 진입점, 형식 등록과 모듈 할당기(Docs/Design/Terrain 10.1절 TN1a).
#include <Base/PlacementNew.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Module/ModuleEntry.h>
#include <Terrain/Terrain.module.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainModule.h>

namespace rocks {

Allocator& TerrainAllocator() noexcept {
    // 소멸하지 않는 정적 저장소다(프로세스 종료 때 남은 편집 원천이 있어도 할당기가 먼저 사라지지
    // 않게).
    alignas(SystemAllocator) static unsigned char storage[sizeof(SystemAllocator)];
    static SystemAllocator* allocator = ::new (static_cast<void*>(storage)) SystemAllocator();
    return *allocator;
}

Result<void> RegisterTerrainTypes(ModuleRegistration& registration) noexcept {
    return generated::Terrain::RegisterModuleTypes(registration);
}

} // namespace rocks

// Terrain 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, Terrain)
