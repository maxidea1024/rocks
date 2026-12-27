// Navigation 모듈 수명 객체, 형식 등록, 설정 검사, 모듈 할당기와 작은 값
// 형식(Docs/Design/Navigation 2.1·2.2·4.2절).
#include "Debugger/NavigationDebuggerCategories.h"
#include "NavDebugConfig.h"
#include "NavValidation.h"

#include <Base/NumericLimits.h>
#include <Base/PlacementNew.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Module/ModuleEntry.h>
#include <GameplayDebugger/GameplayDebuggerCategoryOffer.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>
#include <Config/ConfigContext.h>
#include <Navigation/NavAgentSettings.h>
#include <Navigation/NavMeshGenerationSettings.h>
#include <Navigation/Navigation.module.generated.h>
#include <Navigation/NavigationAllocator.h>
#include <Navigation/NavigationModule.h>
#include <Navigation/NavigationSettings.generated.h>
#include <Navigation/NavigationSettings.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <Navigation/Testing/NavTestSubsystem.h>

namespace rocks {

namespace {

// Navigation 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.2절). Recast hook은 처음 지을 때 건다
// (RecastRuntime — 모듈 시작 전에 짓는 시험·도구도 같은 hook을 쓴다). 시작 때 내비게이션 World
// Subsystem을 World catalog에 올린다(Docs/Design/EngineRuntime 40장 ERD135). navigation 설정은
// HostSettings가 설정 파일을 읽기 전에 모든 모듈의 RegisterSettings를 부를 때 등록한다(Navigation
// 5.6절 NV5b2 — 실행 World와 쿠킹 지문 검사가 같은 프로젝트 설정을 읽는다).
class NavigationModuleImplementation final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        if (auto registered = context.RegisterSettings<NavigationSettings>(); !registered) {
            return registered;
        }

        return navigation::RegisterNavDebugConfig(context);
    }

    // 이 모듈의 World Subsystem을 World catalog에 올린다(Docs/Design/EngineRuntime 40장
    // ERD135 — GameInstanceConfig::moduleSubsystems로 시작한 게임 World가 만든다).
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const WorldSubsystemType types[] = {NavigationWorldSubsystem::Type(),
                                                   NavTestSubsystem::Type()};
        auto offered = offer_.Offer(context.Services().Find<WorldSubsystemCatalog>(), "Navigation",
                                    Span<const WorldSubsystemType>(types));
        if (!offered) {
            return offered;
        }

        return debuggerOffer_.Offer(context.Services(), "Navigation",
                                    navigation::NavigationDebuggerCategories());
    }

    void Shutdown() noexcept override {
        debuggerOffer_.Withdraw();
        offer_.Withdraw();
    }

private:
    SubsystemCatalogOffer<WorldSubsystemCatalog> offer_;
    GameplayDebuggerCategoryOffer debuggerOffer_;
};

bool InRange(float value, float minimum, float maximum) noexcept {
    return math::IsFinite(value) && value >= minimum && value <= maximum;
}

bool NonNegative(float value) noexcept {
    return math::IsFinite(value) && value >= 0.0f;
}

} // namespace

Allocator& NavigationAllocator() noexcept {
    // 소멸하지 않는 정적 저장소다(프로세스 종료 때 남은 navmesh가 있어도 할당기가 먼저 사라지지
    // 않게).
    alignas(SystemAllocator) static unsigned char storage[sizeof(SystemAllocator)];
    static SystemAllocator* allocator = ::new (static_cast<void*>(storage)) SystemAllocator();
    return *allocator;
}

Result<void> NavAgentSettings::Validate(const NavAgentSettings& settings) noexcept {
    const bool extentValid = navigation::IsValidExtent(settings.defaultQueryExtent);
    if (!InRange(settings.radius, 0.0f, MaxNavAgentSize) ||
        !InRange(settings.height, 0.0f, MaxNavAgentSize) || !NonNegative(settings.maxStepHeight) ||
        !InRange(settings.maxSlope, 0.0f, MaxNavAgentSlope) || !extentValid) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<void>
NavMeshGenerationSettings::Validate(const NavMeshGenerationSettings& settings) noexcept {
    const bool knownPartitioning = static_cast<uint8>(settings.partitioning) <=
                                   static_cast<uint8>(NavRegionPartitioning::Layers);
    if (!math::IsFinite(settings.tileSize) || settings.tileSize < MinNavTileSize ||
        !InRange(settings.cellSize, MinNavCellSize, MaxNavCellSize) ||
        !InRange(settings.cellHeight, MinNavCellSize, MaxNavCellSize) ||
        !NonNegative(settings.minRegionArea) || !NonNegative(settings.mergeRegionSize) ||
        !NonNegative(settings.maxSimplificationError) || !knownPartitioning ||
        settings.maxSearchNodes < MinNavSearchNodes ||
        settings.maxSearchNodes > MaxNavSearchNodes || !math::IsFinite(settings.heuristicScale) ||
        settings.heuristicScale < MinNavHeuristicScale ||
        !NonNegative(settings.verticalDeviationFromGroundCompensation)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<void> RegisterNavigationTypes(ModuleRegistration& registration) noexcept {
    return generated::Navigation::RegisterModuleTypes(registration);
}

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::NavigationModuleImplementation, Navigation)
