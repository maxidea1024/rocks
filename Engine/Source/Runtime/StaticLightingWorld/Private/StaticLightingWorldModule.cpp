#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <StaticLightingWorld/LevelLightingRegistry.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>

namespace rocks {

namespace {

// StaticLightingWorld 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.1·3.10절). 시작 때 조명 자료
// 등록부 World Subsystem을 World catalog에 올린다(Docs/Design/EngineRuntime 40장 ERD135 — 게임
// World와 편집 World가 받는다, Docs/Design/Ignis 14.6.8절).
class StaticLightingWorldModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const WorldSubsystemType types[] = {LevelLightingRegistry::Type()};
        return offer_.Offer(context.Services().Find<WorldSubsystemCatalog>(), "StaticLightingWorld",
                            Span<const WorldSubsystemType>(types));
    }

    void Shutdown() noexcept override {
        offer_.Withdraw();
    }

private:
    SubsystemCatalogOffer<WorldSubsystemCatalog> offer_;
};

} // namespace

} // namespace rocks

// StaticLightingWorld 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::StaticLightingWorldModule, StaticLightingWorld)
