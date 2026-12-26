// Terrain 모듈 진입점, 형식·설정 등록과 모듈 할당기(Docs/Design/Terrain 10.1절 TN1a·TN2a).
#include <Base/PlacementNew.h>
#include <Config/ConfigContext.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <Terrain/Render/TerrainConsoleSettings.h>
#include <Terrain/Terrain.module.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainModule.h>
#include <Terrain/TerrainSettings.generated.h>
#include <Terrain/TerrainSettings.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>

namespace rocks {

namespace {

// Terrain 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.2절). 지형 설정(TerrainSettings — 7.5절)은
// HostSettings가 설정 파일을 읽기 전에 모든 모듈의 RegisterSettings를 부를 때 등록한다. World
// Subsystem(TerrainWorldSubsystem — 2.7절 TN2c1)은 Startup에서 World catalog에 올린다
// (EngineRuntime 40장 ERD135 — 편집 World도 catalog에서 받는다).
class TerrainModuleImplementation final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        if (auto registered = context.RegisterSettings<TerrainSettings>(); !registered) {
            return registered;
        }

        return terrain::RegisterTerrainConsoleSettings(context);
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const WorldSubsystemType types[] = {TerrainWorldSubsystem::Type()};
        return offer_.Offer(context.Services().Find<WorldSubsystemCatalog>(), "Terrain",
                            Span<const WorldSubsystemType>(types));
    }

    void Shutdown() noexcept override {
        offer_.Withdraw();
    }

private:
    SubsystemCatalogOffer<WorldSubsystemCatalog> offer_;
};

SystemAllocator& TerrainSystemAllocator() noexcept {
    // 소멸하지 않는 정적 저장소다(프로세스 종료 때 남은 편집 소스가 있어도 할당기가 먼저 사라지지
    // 않게).
    alignas(SystemAllocator) static unsigned char storage[sizeof(SystemAllocator)];
    static SystemAllocator* allocator = ::new (static_cast<void*>(storage)) SystemAllocator();
    return *allocator;
}

} // namespace

Allocator& TerrainAllocator() noexcept {
    return TerrainSystemAllocator();
}

AllocationStats TerrainAllocatorStats() noexcept {
    return TerrainSystemAllocator().Stats();
}

Result<void> RegisterTerrainTypes(ModuleRegistration& registration) noexcept {
    return generated::Terrain::RegisterModuleTypes(registration);
}

} // namespace rocks

// Terrain 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::TerrainModuleImplementation, Terrain)
