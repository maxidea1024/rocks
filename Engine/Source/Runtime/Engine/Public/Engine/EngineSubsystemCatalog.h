#pragma once

#include <Core/Module/HostServiceKey.h>
#include <World/SubsystemCatalog.h>

namespace rocks {

class EngineSubsystem;

// 적재된 모듈의 엔진 Subsystem 설명 목록이다(Docs/Design/EngineRuntime 40장 ERD135). Engine 모듈
// Startup이 만들어 호스트 서비스로 올리고 Shutdown이 뗀다. 모듈은 자기 엔진 Subsystem을
// SubsystemCatalogOffer로 올리고, EngineConfig::moduleSubsystems로 시작하는 Engine이 설정 목록 뒤에
// 붙인다.
//
// 모든 호스트가 모든 엔진 Subsystem을 쓰지는 않는다. 그래서 올린 항목의 필수 의존이 그 호스트의
// 목록에 없으면 Engine은 그 항목을 건너뛴다(Info 로그). 호스트가 꼭 골라야 하는 Subsystem은 올리지
// 않고 EngineConfig::subsystems에 적는다.
//
// 사용 예(모듈 Startup):
//   static const EngineSubsystemType types[] = {ScriptModulesSubsystem::Type()};
//   return offer_.Offer(context.Services().Find<EngineSubsystemCatalog>(), "ScriptModules",
//                       Span<const EngineSubsystemType>(types));
class EngineSubsystemCatalog final : public SubsystemCatalog<EngineSubsystem> {
public:
    static constexpr const char* KindName = "Engine";

    explicit EngineSubsystemCatalog(Allocator& allocator) noexcept
        : SubsystemCatalog(allocator, KindName) {
    }
};

} // namespace rocks

ROCKS_DECLARE_HOST_SERVICE(rocks::EngineSubsystemCatalog, ROCKS_ENGINE_API)
