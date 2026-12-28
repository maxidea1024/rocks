#include "ProceduralMeshAllocator.h"
#include "RuntimeCollisionCookSubsystem.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <ProceduralMesh/ProceduralMesh.module.generated.h>
#include <ProceduralMesh/ProceduralMeshModule.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>

namespace rocks {
namespace {

// ProceduralMesh 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.1절). 비동기 충돌의 World 하위
// 시스템을 엔진의 목록에 올린다.
class ProceduralMeshModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const WorldSubsystemType types[] = {RuntimeCollisionCookSubsystem::Type()};
        return worldOffer_.Offer(context.Services().Find<WorldSubsystemCatalog>(), "ProceduralMesh",
                                 Span<const WorldSubsystemType>(types));
    }

    void Shutdown() noexcept override {
        worldOffer_.Withdraw();
    }

private:
    SubsystemCatalogOffer<WorldSubsystemCatalog> worldOffer_;
};

} // namespace

Allocator& detail::ProceduralMeshAllocator() noexcept {
    // 소멸하지 않는 정적 저장소다. 프로세스가 끝날 때 남은 형상보다 먼저 사라지지 않는다.
    alignas(SystemAllocator) static unsigned char storage[sizeof(SystemAllocator)];
    static SystemAllocator* const allocator = ::new (static_cast<void*>(storage)) SystemAllocator();
    return *allocator;
}

Result<void> RegisterProceduralMeshTypes(ModuleRegistration& registration) noexcept {
    return generated::ProceduralMesh::RegisterModuleTypes(registration);
}

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::ProceduralMeshModule, ProceduralMesh)
