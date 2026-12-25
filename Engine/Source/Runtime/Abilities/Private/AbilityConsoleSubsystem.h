#pragma once

#include "AbilityConsole.h"

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Gameplay/GameInstance.h>

namespace rocks::detail {

// 콘솔 명령 game.abilities.*를 이 게임의 World에 잇는다(Docs/Design/Abilities 11.1.2절). 한
// 프로세스에 게임이 둘이면 나중에 시작한 게임이 명령을 받는다.
class AbilityConsoleSubsystem final : public GameInstanceSubsystem {
public:
    // 이름 "AbilityConsoleSubsystem"이다.
    static GameInstanceSubsystemType Type() noexcept;

    Result<void> Initialize(GameInstance& game) noexcept override;
    void Deinitialize(GameInstance& game) noexcept override;
    Result<void> OnWorldOpening(GameInstance& game, World& world,
                                const MapDesc& map) noexcept override;
    void OnWorldClosing(GameInstance& game, World& world) noexcept override;
    void OnInstanceTick(GameInstance& game) noexcept override;

private:
    UniquePtr<AbilityConsole> console_;
};

} // namespace rocks::detail
