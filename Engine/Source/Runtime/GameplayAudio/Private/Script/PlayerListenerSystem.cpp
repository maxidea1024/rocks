#include <GameplayAudio/Script/PlayerListenerSystem.h>

#include <Core/Error.h>
#include <GameplayAudio/PlayerListenerSubsystem.h>
#include <World/World.h>
#include "../GameplayAudioLog.h"

namespace rocks {

namespace {

PlayerListenerSubsystem* ListenerOf(const PlayerListenerSystem& system) noexcept {
    World* const world = system.BoundWorld();
    return world != nullptr ? world->GetSubsystem<PlayerListenerSubsystem>() : nullptr;
}

bool Report(const Result<void>& set, StringView function) noexcept {
    if (!set) {
        Log::Warning(LogGameplayAudio, "Sparks '{Function}' was refused ({Error})", function,
                     ErrorCodeName(set.Error()));
    }

    return set.IsOk();
}

} // namespace

PlayerListenerSystem::PlayerListenerSystem(Allocator& allocator) noexcept
    : ScriptWorldSystem(allocator) {
}

PlayerListenerSystem::~PlayerListenerSystem() noexcept = default;

bool PlayerListenerSystem::SetListenerOverride(WeakObjectRef<SceneComponent> attachTo,
                                               Vec3d location,
                                               Rotator<double> rotation) const noexcept {
    PlayerListenerSubsystem* const listener = ListenerOf(*this);
    return listener == nullptr ||
           Report(listener->SetListenerOverride(attachTo.Handle(), location, rotation),
                  "PlayerListenerSystem.SetListenerOverride");
}

void PlayerListenerSystem::ClearListenerOverride() const noexcept {
    if (PlayerListenerSubsystem* const listener = ListenerOf(*this)) {
        listener->ClearListenerOverride();
    }
}

bool PlayerListenerSystem::SetAttenuationOverride(WeakObjectRef<SceneComponent> attachTo,
                                                  Vec3d location) const noexcept {
    PlayerListenerSubsystem* const listener = ListenerOf(*this);
    return listener == nullptr ||
           Report(listener->SetAttenuationOverride(attachTo.Handle(), location),
                  "PlayerListenerSystem.SetAttenuationOverride");
}

void PlayerListenerSystem::ClearAttenuationOverride() const noexcept {
    if (PlayerListenerSubsystem* const listener = ListenerOf(*this)) {
        listener->ClearAttenuationOverride();
    }
}

} // namespace rocks
