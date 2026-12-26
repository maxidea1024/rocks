#include <Core/Module/ModuleEntry.h>
#include <GameplayAudio/GameplayAudio.module.generated.h>
#include <GameplayAudio/GameplayAudioModule.h>
#include <GameplayAudio/PlayerListenerSubsystem.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>

namespace rocks {

namespace {

// GameplayAudio 모듈의 수명 객체다(Docs/Design/AudioSystem 3.64절). 시작 때 듣는 자리 Subsystem을
// World catalog에 올린다.
class GameplayAudioModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const WorldSubsystemType types[] = {PlayerListenerSubsystem::Type()};
        return offer_.Offer(context.Services().Find<WorldSubsystemCatalog>(), "GameplayAudio",
                            Span<const WorldSubsystemType>(types));
    }

    void Shutdown() noexcept override {
        offer_.Withdraw();
    }

private:
    SubsystemCatalogOffer<WorldSubsystemCatalog> offer_;
};

} // namespace

Result<void> RegisterGameplayAudioTypes(ModuleRegistration& registration) noexcept {
    return generated::GameplayAudio::RegisterModuleTypes(registration);
}

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::GameplayAudioModule, GameplayAudio)
