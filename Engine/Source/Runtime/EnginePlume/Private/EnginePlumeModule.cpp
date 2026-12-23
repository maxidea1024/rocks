#include <Core/Module/ModuleEntry.h>
#include <EnginePlume/EnginePlume.module.generated.h>
#include <EnginePlume/EnginePlumeModule.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>

// EnginePlume 모듈 수명 객체와 타입 등록이다(Docs/Design/Plume/08-Simulation/
// 08.22-Pu5hWorldAndComponent.ko.md 8.22.3·8.22.12절). 리플렉션 타입(EffectComponent 등)은 엔진의
// 모듈 타입 등록기가 등록하고, 시작 때 PlumeWorldSubsystem을 World catalog에 올린다(EngineRuntime
// 40장 ERD135 — 이 모듈을 링크하지 않는 전용 서버 호스트에는 subsystem이 없다, PUD159).
namespace rocks {

namespace {

class EnginePlumeModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const WorldSubsystemType types[] = {PlumeWorldSubsystem::Type()};
        return offer_.Offer(context.Services().Find<WorldSubsystemCatalog>(), "EnginePlume",
                            Span<const WorldSubsystemType>(types));
    }

    void Shutdown() noexcept override {
        offer_.Withdraw();
    }

private:
    SubsystemCatalogOffer<WorldSubsystemCatalog> offer_;
};

} // namespace

Result<void> RegisterEnginePlumeTypes(ModuleRegistration& registration) noexcept {
    return generated::EnginePlume::RegisterModuleTypes(registration);
}

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::EnginePlumeModule, EnginePlume)
