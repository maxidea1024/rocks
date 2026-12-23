#include <Core/Module/ModuleEntry.h>
#include <Gameplay/GameInstanceSubsystemCatalog.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <NetGame/NetGame.module.generated.h>
#include <NetGame/NetGameSettings.h>
#include <NetGame/NetInstanceSubsystem.h>
#include <World/SubsystemCatalogOffer.h>

namespace rocks::net {
namespace {

// NetGame 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.1절). GameInstance Subsystem을 올리고
// 설정을 등록한다.
class NetGameModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return RegisterNetGameSettings(context);
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const GameInstanceSubsystemType types[] = {NetInstanceSubsystem::Type()};
        return offer_.Offer(context.Services().Find<GameInstanceSubsystemCatalog>(), "NetGame",
                            Span<const GameInstanceSubsystemType>(types));
    }

    void Shutdown() noexcept override {
        offer_.Withdraw();
    }

private:
    SubsystemCatalogOffer<GameInstanceSubsystemCatalog> offer_;
};

} // namespace
} // namespace rocks::net

ROCKS_IMPLEMENT_MODULE(rocks::net::NetGameModule, NetGame)
