#include "GameplayStateTreeSettings.h"

#include <Core/Module/ModuleEntry.h>
#include <GameplayStateTree/GameplayStateTree.module.generated.h>
#include <GameplayStateTree/GameplayStateTreeModule.h>
#include <GameplayStateTree/StateTreeDebugSubsystem.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>

namespace rocks {

namespace {

// GameplayStateTree 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.1절). CVar는 HostSettings가 설정
// 파일을 읽기 전에 모든 모듈의 RegisterSettings를 부를 때 등록한다.
class GameplayStateTreeModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return RegisterGameplayStateTreeSettings(context);
    }

    // StateTreeDebugSubsystem을 World catalog에 올린다(Docs/Design/StateTree 14.7절). Release
    // 구성에서는 만드는 조건이 거짓이라 World에 생기지 않는다.
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const WorldSubsystemType types[] = {StateTreeDebugSubsystem::Type()};
        return offer_.Offer(context.Services().Find<WorldSubsystemCatalog>(), "GameplayStateTree",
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

// GameplayStateTree 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::GameplayStateTreeModule, GameplayStateTree)

namespace rocks {

Result<void> RegisterGameplayStateTreeTypes(ModuleRegistration& registration) noexcept {
    return generated::GameplayStateTree::RegisterModuleTypes(registration);
}

} // namespace rocks
