#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <ScriptWorld/ScriptWorld.module.generated.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>

// ScriptWorld 모듈 수명 객체다(Docs/Design/ModuleLoader 3.2절). 시작 때 스크립트 World 서비스를
// World catalog에 올린다(Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.93절 f-D1 — EngineRuntime 40장
// ERD135). 서비스는 바깥 계층이 스크립트 session을 내놓는 Game·Tryout World에만 생긴다.
namespace rocks {

namespace {

class ScriptWorldModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const WorldSubsystemType types[] = {ScriptWorldSubsystem::Type()};
        return offer_.Offer(context.Services().Find<WorldSubsystemCatalog>(), "ScriptWorld",
                            Span<const WorldSubsystemType>(types));
    }

    void Shutdown() noexcept override {
        offer_.Withdraw();
    }

private:
    SubsystemCatalogOffer<WorldSubsystemCatalog> offer_;
};

} // namespace

Result<void> RegisterScriptWorldTypes(ModuleRegistration& registration) noexcept {
    return generated::ScriptWorld::RegisterModuleTypes(registration);
}

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::ScriptWorldModule, ScriptWorld)
