#include <Config/ConfigContext.h>
#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>
#include <WorldIntegration/Components/AnimationAttributeSettings.generated.h>
#include <WorldIntegration/Components/AnimationAttributeSettings.h>
#include <WorldIntegration/Materials/ParameterCollectionSubsystem.h>
#include <WorldIntegration/Physics/BodyMaterialResolverSubsystem.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>
#include <WorldIntegration/WorldIntegration.module.generated.h>
#include <WorldIntegration/WorldIntegrationSettings.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

// WorldIntegration 모듈 등록이다. 시작 때 물리 재질 해석·파라미터 컬렉션·렌더 장면 World
// Subsystem을 World catalog에 올리고(Docs/Design/EngineRuntime 40장 ERD135), CVar와 설정 struct는
// HostSettings가 설정 파일을 읽기 전에 RegisterSettings로 등록한다(38.7절).
namespace rocks {

Result<void> RegisterWorldIntegrationTypes(ModuleRegistration& registration) noexcept {
    return generated::WorldIntegration::RegisterModuleTypes(registration);
}

namespace {

class WorldIntegrationModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        if (auto registered = RegisterWorldIntegrationSettings(context); !registered) {
            return registered;
        }

        return context.RegisterSettings<AnimationAttributeSettings>();
    }

    // 이 모듈의 World Subsystem을 World catalog에 올린다(Docs/Design/EngineRuntime 40장
    // ERD135 — GameInstanceConfig::moduleSubsystems로 시작한 게임 World가 만든다).
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const WorldSubsystemType types[] = {BodyMaterialResolverSubsystem::Type(),
                                                   ParameterCollectionSubsystem::Type(),
                                                   RenderSceneSubsystem::Type()};
        return offer_.Offer(context.Services().Find<WorldSubsystemCatalog>(), "WorldIntegration",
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

ROCKS_IMPLEMENT_MODULE(rocks::WorldIntegrationModule, WorldIntegration)
