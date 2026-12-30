#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>
#include <Prefab/Prefab.module.generated.h>
#include <Prefab/PrefabModule.h>
#include <Prefab/PrefabSubsystem.h>

namespace rocks {

namespace {

// Prefab 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.2절). 시작 때 prefab World Subsystem을
// World catalog에 올린다(Docs/Design/EngineRuntime 40장 ERD135).
class PrefabModule final : public ModuleImplementation {
public:
    // 이 모듈의 World Subsystem을 World catalog에 올린다(Docs/Design/EngineRuntime 40장
    // ERD135 — GameInstanceConfig::moduleSubsystems로 시작한 게임 World가 만든다).
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const WorldSubsystemType types[] = {PrefabSubsystem::Type()};
        return offer_.Offer(context.Services().Find<WorldSubsystemCatalog>(), "Prefab",
                            Span<const WorldSubsystemType>(types));
    }

    void Shutdown() noexcept override {
        offer_.Withdraw();
    }

private:
    SubsystemCatalogOffer<WorldSubsystemCatalog> offer_;
};

} // namespace

Result<void> RegisterPrefabTypes(ModuleRegistration& registration) noexcept {
    return generated::Prefab::RegisterModuleTypes(registration);
}

} // namespace rocks

// Prefab 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::PrefabModule, Prefab)
