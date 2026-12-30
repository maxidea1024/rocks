#include <Config/ConfigContext.h>
#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>
#include <LevelAssets/LevelAssets.module.generated.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssets/LevelInstanceSubsystem.h>
#include <LevelAssets/LevelLoader.h>
#include <LevelAssets/MapsSettings.generated.h>
#include <LevelAssets/MapsSettings.h>

namespace rocks {

namespace {

// LevelAssets 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.2절). 시작 때 레벨 적재·레벨 인스턴스
// World Subsystem(Docs/Design/Prefab 16.42.3절)을 World catalog에 올리고(Docs/Design/EngineRuntime
// 40장 ERD135), 맵 설정(MapsSettings — Docs/Design/RocksStrata/38-StartupLevel.ko.md STD205)은
// HostSettings가 설정 파일을 읽기 전에 모든 모듈의 RegisterSettings를 부를 때 등록한다.
class LevelAssetsModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return context.RegisterSettings<MapsSettings>();
    }

    // 이 모듈의 World Subsystem을 World catalog에 올린다(Docs/Design/EngineRuntime 40장
    // ERD135 — GameInstanceConfig::moduleSubsystems로 시작한 게임 World가 만든다).
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const WorldSubsystemType types[] = {LevelLoader::Type(),
                                                   LevelInstanceSubsystem::Type()};
        return offer_.Offer(context.Services().Find<WorldSubsystemCatalog>(), "LevelAssets",
                            Span<const WorldSubsystemType>(types));
    }

    void Shutdown() noexcept override {
        offer_.Withdraw();
    }

private:
    SubsystemCatalogOffer<WorldSubsystemCatalog> offer_;
};

} // namespace

Result<void> RegisterLevelAssetsTypes(ModuleRegistration& registration) noexcept {
    return generated::LevelAssets::RegisterModuleTypes(registration);
}

} // namespace rocks

// LevelAssets 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::LevelAssetsModule, LevelAssets)
