#include <Core/Module/ModuleEntry.h>
#include <Engine/EngineSubsystemCatalog.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <ScriptModules/ScriptModulesSubsystem.h>
#include <World/SubsystemCatalogOffer.h>

namespace rocks {

namespace {

// ScriptModules 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.2절). `sparks.modules.*`를 등록하고
// ScriptModulesSubsystem을 엔진 Subsystem catalog에 올린다(Docs/Design/EngineRuntime 40장 ERD135).
class ScriptModulesModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return RegisterScriptModuleSettings(context);
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const EngineSubsystemType types[] = {ScriptModulesSubsystem::Type()};
        return offer_.Offer(context.Services().Find<EngineSubsystemCatalog>(), "ScriptModules",
                            Span<const EngineSubsystemType>(types));
    }

    void Shutdown() noexcept override {
        offer_.Withdraw();
    }

private:
    SubsystemCatalogOffer<EngineSubsystemCatalog> offer_;
};

} // namespace

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::ScriptModulesModule, ScriptModules)
