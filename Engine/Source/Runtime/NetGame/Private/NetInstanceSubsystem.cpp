#include <NetGame/NetInstanceSubsystem.h>

namespace rocks::net {

GameInstanceSubsystemType NetInstanceSubsystem::Type() noexcept {
    return MakeSubsystemType<GameInstanceSubsystem, NetInstanceSubsystem>("NetInstanceSubsystem");
}

Result<void> NetInstanceSubsystem::Initialize(GameInstance& game) noexcept {
    return host_.Initialize(game);
}

void NetInstanceSubsystem::Deinitialize(GameInstance& game) noexcept {
    host_.Deinitialize(game);
}

Result<void> NetInstanceSubsystem::OnWorldOpening(GameInstance& game, World& world,
                                                  const MapDesc& map) noexcept {
    return host_.OpenWorld(game, world, map);
}

void NetInstanceSubsystem::OnWorldEnding(GameInstance&, World& world) noexcept {
    host_.EndWorld(world);
}

void NetInstanceSubsystem::OnWorldClosing(GameInstance& game, World& world) noexcept {
    host_.CloseWorld(game, world);
}

void NetInstanceSubsystem::OnInstanceTick(GameInstance& game) noexcept {
    host_.Tick(game);
}

} // namespace rocks::net

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::net::NetInstanceSubsystem)
