#pragma once

#include <Core/Module/HostServiceKey.h>
#include <World/SubsystemCatalog.h>

namespace rocks {

class WorldSubsystem;

// 적재된 모듈의 World Subsystem 설명 목록이다(Docs/Design/EngineRuntime 40장 ERD135). World 모듈
// Startup이 만들어 호스트 서비스로 올리고 Shutdown이 뗀다. 엔진 모듈(Physics·EngineAudio 등)이 자기
// World Subsystem을 SubsystemCatalogOffer로 올리고, GameInstanceClient가
// GameInstanceConfig::moduleSubsystems로 시작할 때 게임 World 목록에 붙인다.
//
// 사용 예:
//   if (auto* catalog = context.Services().Find<WorldSubsystemCatalog>()) {
//       Array<WorldSubsystemType> types(allocator);
//       (void)catalog->Collect(types);
//   }
class WorldSubsystemCatalog final : public SubsystemCatalog<WorldSubsystem> {
public:
    static constexpr const char* KindName = "World";

    explicit WorldSubsystemCatalog(Allocator& allocator) noexcept
        : SubsystemCatalog(allocator, KindName) {
    }
};

} // namespace rocks

ROCKS_DECLARE_HOST_SERVICE(rocks::WorldSubsystemCatalog, ROCKS_WORLD_API)
