#pragma once

#include <Gameplay/GameInstance.h>
#include <NetGame/NetHost.h>

namespace rocks::net {

// GameInstance에 네트워크를 붙이는 Subsystem이다(Docs/Design/EngineRuntime 44.4절). NetGame 모듈이
// 목록에 올리므로 GameInstanceConfig::moduleSubsystems를 켠 게임은 링크만 하면 된다.
//
// 사용 예(목록을 직접 주는 게임):
//   const GameInstanceSubsystemType types[] = {net::NetInstanceSubsystem::Type()};
//   game.subsystems = types;
class ROCKS_NETGAME_API NetInstanceSubsystem final : public GameInstanceSubsystem {
public:
    static GameInstanceSubsystemType Type() noexcept;

    NetHost& Host() noexcept {
        return host_;
    }

    Result<void> Initialize(GameInstance& game) noexcept override;
    void Deinitialize(GameInstance& game) noexcept override;
    Result<void> OnWorldOpening(GameInstance& game, World& world,
                                const MapDesc& map) noexcept override;
    void OnWorldEnding(GameInstance& game, World& world) noexcept override;
    void OnWorldClosing(GameInstance& game, World& world) noexcept override;
    void OnInstanceTick(GameInstance& game) noexcept override;

private:
    NetHost host_;
};

} // namespace rocks::net

// 게임 모듈이 GetSubsystem<NetInstanceSubsystem>()으로 찾으므로 모듈 사이에 같은 키를 쓴다.
ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::net::NetInstanceSubsystem, ROCKS_NETGAME_API)
