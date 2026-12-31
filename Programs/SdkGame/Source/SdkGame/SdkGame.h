#pragma once

#include <Core/Result.h>
#include <Gameplay/GameInstance.h>

namespace sdkgame {

// Process exit code when the engine ran but never opened the map of this game.
inline constexpr int ExitNoMap = 3;

// Makes the game open a map built in code. Pass it as DedicatedServerDesc::configureGame with a
// bool as configureContext: the bool becomes true when the map has its actors.
rocks::Result<void> ConfigureGame(rocks::GameInstanceConfig& game, void* populated) noexcept;

} // namespace sdkgame
