// Foliage 모듈의 진입점과 형식·설정 등록(Docs/Design/Foliage 8.2절).
#include <Base/PlacementNew.h>
#include <Config/ConfigContext.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Module/ModuleEntry.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <Foliage/Foliage.module.generated.h>
#include <Foliage/FoliageAllocator.h>
#include <Foliage/FoliageConsoleSettings.h>
#include <Foliage/FoliageModule.h>
#include <Foliage/FoliageSettings.generated.h>
#include <Foliage/FoliageSettings.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>

namespace rocks {

namespace {

// Foliage 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.2절). 설정과 콘솔 변수는 HostSettings가
// 설정 파일을 읽기 전에 모든 모듈의 RegisterSettings를 부를 때 등록한다. World Subsystem은
// Startup에서 World catalog에 올린다.
class FoliageModuleImplementation final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        if (auto registered = context.RegisterSettings<FoliageSettings>(); !registered) {
            return registered;
        }

        return foliage::RegisterFoliageConsoleSettings(context);
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const WorldSubsystemType types[] = {FoliageWorldSubsystem::Type()};
        return offer_.Offer(context.Services().Find<WorldSubsystemCatalog>(), "Foliage",
                            Span<const WorldSubsystemType>(types));
    }

    void Shutdown() noexcept override {
        offer_.Withdraw();
    }

private:
    SubsystemCatalogOffer<WorldSubsystemCatalog> offer_;
};

} // namespace

Allocator& FoliageAllocator() noexcept {
    // 소멸하지 않는 정적 저장소다. 프로세스가 끝날 때 남은 식생 데이터가 있어도 할당기가 먼저
    // 사라지지 않는다.
    alignas(SystemAllocator) static unsigned char storage[sizeof(SystemAllocator)];
    static SystemAllocator* allocator = ::new (static_cast<void*>(storage)) SystemAllocator();
    return *allocator;
}

Result<void> RegisterFoliageTypes(ModuleRegistration& registration) noexcept {
    return generated::Foliage::RegisterModuleTypes(registration);
}

} // namespace rocks

// Foliage 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::FoliageModuleImplementation, Foliage)
