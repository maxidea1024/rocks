#pragma once

#include <Core/Module/HostServiceKey.h>
#include <World/SubsystemCatalog.h>

namespace rocks {

class LocalPlayerSubsystem;

// 적재된 모듈의 LocalPlayer Subsystem 설명 목록이다(Docs/Design/EngineRuntime 40장 ERD135).
// Gameplay 모듈 Startup이 만들어 호스트 서비스로 올리고 Shutdown이 뗀다. 게임 모듈은 자기
// LocalPlayer Subsystem을 SubsystemCatalogOffer로 올리고, GameInstanceClient가
// GameInstanceConfig::moduleSubsystems로 시작할 때 설정 목록 뒤에 붙인다(LocalPlayer를 만들 때마다
// 그 목록으로 초기화한다).
//
// 사용 예(게임 모듈 Startup):
//   static const LocalPlayerSubsystemType types[] = {
//       MakeSubsystemType<LocalPlayerSubsystem, PlayerProfile>("PlayerProfile")};
//   return offer_.Offer(context.Services().Find<LocalPlayerSubsystemCatalog>(), "MyGame",
//                       Span<const LocalPlayerSubsystemType>(types));
class LocalPlayerSubsystemCatalog final : public SubsystemCatalog<LocalPlayerSubsystem> {
public:
    static constexpr const char* KindName = "LocalPlayer";

    explicit LocalPlayerSubsystemCatalog(Allocator& allocator) noexcept
        : SubsystemCatalog(allocator, KindName) {
    }
};

} // namespace rocks

ROCKS_DECLARE_HOST_SERVICE(rocks::LocalPlayerSubsystemCatalog, ROCKS_GAMEPLAY_API)
