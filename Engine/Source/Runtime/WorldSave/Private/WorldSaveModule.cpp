#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>
#include <WorldSave/WorldSaveSubsystem.h>

namespace rocks {

namespace {

// 모듈이 시작할 때 WorldSaveSubsystem을 World catalog에 올린다(Docs/Design/EngineRuntime 40장).
class WorldSaveModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const WorldSubsystemType types[] = {WorldSaveSubsystem::Type(),
                                                   WorldSaveSubsystem::ClientGuardType()};
        return offer_.Offer(context.Services().Find<WorldSubsystemCatalog>(), "WorldSave",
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

// WorldSave 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::WorldSaveModule, WorldSave)
