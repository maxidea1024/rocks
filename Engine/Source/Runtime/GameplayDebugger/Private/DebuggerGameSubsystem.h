#pragma once

#include "DebuggerConsole.h"

#include <Core/Result.h>
#include <Gameplay/GameInstance.h>

namespace rocks::detail {

// 이 게임이 여는 World의 디버거를 플레이어와 항목의 목록에 잇고, 콘솔 명령을 그 World에
// 묶는다(Docs/Design/GameplayDebugger 3.2절, 3.6절). 한 프로세스에 게임이 둘이면 나중에 시작한
// 게임이 명령을 받는다.
class DebuggerGameSubsystem final : public GameInstanceSubsystem {
public:
    // 이름 "GameplayDebuggerGame"이다.
    static ROCKS_GAMEPLAYDEBUGGER_API GameInstanceSubsystemType Type() noexcept;

    Result<void> Initialize(GameInstance& game) noexcept override;
    void Deinitialize(GameInstance& game) noexcept override;
    Result<void> OnWorldOpening(GameInstance& game, World& world,
                                const MapDesc& map) noexcept override;
    void OnWorldClosing(GameInstance& game, World& world) noexcept override;

private:
    DebuggerConsole console_;
};

} // namespace rocks::detail
