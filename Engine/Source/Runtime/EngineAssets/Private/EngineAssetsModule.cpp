#include <Core/Module/ModuleEntry.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>
#include <EngineAssets/EngineAssetsSubsystem.h>

namespace rocks {

namespace {

// EngineAssets 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.1·3.10절). 시작 때 컴포넌트 에셋
// 적재 World Subsystem을 World catalog에 올리고(Docs/Design/EngineRuntime 40장 ERD135),
// `asset.*` CVar는 HostSettings가 설정 파일을 읽기 전에 모든 모듈의 RegisterSettings를 부를 때
// 등록한다(Docs/Design/AssetSystem 11.8절 3).
class EngineAssetsModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return RegisterEngineAssetsSettings(context);
    }

    // 이 모듈의 World Subsystem을 World catalog에 올린다(Docs/Design/EngineRuntime 40장
    // ERD135 — GameInstanceConfig::moduleSubsystems로 시작한 게임 World가 만든다).
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const WorldSubsystemType types[] = {ComponentAssetLoader::Type()};
        return offer_.Offer(context.Services().Find<WorldSubsystemCatalog>(), "EngineAssets",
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

ROCKS_IMPLEMENT_MODULE(rocks::EngineAssetsModule, EngineAssets)
