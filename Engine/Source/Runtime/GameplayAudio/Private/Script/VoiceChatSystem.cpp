#include <GameplayAudio/Script/VoiceChatSystem.h>

#include <Core/Error.h>
#include <Engine/Engine.h>
#include <EngineAudio/VoiceChatSubsystem.h>
#include <World/World.h>
#include "../GameplayAudioLog.h"

namespace rocks {

namespace {

VoiceChatSubsystem* VoiceOf(const VoiceChatSystem& system) noexcept {
    const World* const world = system.BoundWorld();
    return world != nullptr && world->Kind() != WorldKind::Editor
               ? GetEngineSubsystem<VoiceChatSubsystem>(*world)
               : nullptr;
}

} // namespace

VoiceChatSystem::VoiceChatSystem(Allocator& allocator) noexcept : ScriptWorldSystem(allocator) {
}

VoiceChatSystem::~VoiceChatSystem() noexcept = default;

bool VoiceChatSystem::StartVoice() const noexcept {
    VoiceChatSubsystem* const voice = VoiceOf(*this);
    if (voice == nullptr) {
        return false;
    }

    const auto started = voice->StartVoice();
    if (!started) {
        Log::Warning(LogGameplayAudio, "Sparks 'VoiceChatSystem.StartVoice' was refused ({Error})",
                     ErrorCodeName(started.Error()));
    }

    return started.IsOk();
}

void VoiceChatSystem::StopVoice() const noexcept {
    if (VoiceChatSubsystem* const voice = VoiceOf(*this)) {
        voice->StopVoice();
    }
}

void VoiceChatSystem::SetTalking(bool talking) const noexcept {
    if (VoiceChatSubsystem* const voice = VoiceOf(*this)) {
        voice->SetTalking(talking);
    }
}

void VoiceChatSystem::SetMuted(bool muted) const noexcept {
    if (VoiceChatSubsystem* const voice = VoiceOf(*this)) {
        voice->SetMuted(muted);
    }
}

bool VoiceChatSystem::IsMuted() const noexcept {
    const VoiceChatSubsystem* const voice = VoiceOf(*this);
    return voice != nullptr && voice->IsMuted();
}

bool VoiceChatSystem::IsTalking() const noexcept {
    const VoiceChatSubsystem* const voice = VoiceOf(*this);
    return voice != nullptr && voice->IsTalking();
}

float VoiceChatSystem::LocalLevel() const noexcept {
    const VoiceChatSubsystem* const voice = VoiceOf(*this);
    return voice != nullptr ? voice->LocalLevel() : 0.0f;
}

} // namespace rocks
