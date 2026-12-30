#include <Core/Module/ModuleEntry.h>
#include <Engine/EngineSubsystemCatalog.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <ScriptEval/ScriptEvalSubsystem.h>
#include <World/SubsystemCatalogOffer.h>

namespace rocks {

namespace {

// ScriptEval 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.2절). `sparks.eval.*`를 등록하고
// ScriptEvalSubsystem을 엔진 Subsystem catalog에 올린다(Docs/Design/EngineRuntime 40장 ERD135).
class ScriptEvalModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return RegisterScriptEvalSettings(context);
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const EngineSubsystemType types[] = {ScriptEvalSubsystem::Type()};
        return offer_.Offer(context.Services().Find<EngineSubsystemCatalog>(), "ScriptEval",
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

ROCKS_IMPLEMENT_MODULE(rocks::ScriptEvalModule, ScriptEval)
