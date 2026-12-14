#pragma once

#include <Core/Module/HostServiceKey.h>
#include <World/SubsystemCatalog.h>

namespace rocks {

class GameInstanceSubsystem;

// 적재된 모듈의 GameInstance Subsystem 설명 목록이다(Docs/Design/EngineRuntime 40장 ERD135).
// Gameplay 모듈 Startup이 만들어 호스트 서비스로 올리고 Shutdown이 뗀다. 게임 모듈은 자기
// GameInstance Subsystem을 SubsystemCatalogOffer로 올리고, GameInstanceClient가
// GameInstanceConfig::moduleSubsystems로 시작할 때 설정 목록 뒤에 붙인다.
//
// 사용 예(게임 모듈 Startup):
//   static const GameInstanceSubsystemType types[] = {
//       MakeSubsystemType<GameInstanceSubsystem, SaveSlots>("SaveSlots")};
//   return offer_.Offer(context.Services().Find<GameInstanceSubsystemCatalog>(), "MyGame",
//                       Span<const GameInstanceSubsystemType>(types));
class GameInstanceSubsystemCatalog final : public SubsystemCatalog<GameInstanceSubsystem> {
public:
    static constexpr const char* KindName = "GameInstance";

    explicit GameInstanceSubsystemCatalog(Allocator& allocator) noexcept
        : SubsystemCatalog(allocator, KindName) {
    }
};

} // namespace rocks

ROCKS_DECLARE_HOST_SERVICE(rocks::GameInstanceSubsystemCatalog, ROCKS_GAMEPLAY_API)
