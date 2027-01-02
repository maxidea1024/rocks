#include "AudioEngineSettingsInternal.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Engine/Engine.h>
#include <EngineAudio/AudioComponent.generated.h>
#include <EngineAudio/AudioComponent.h>
#include <EngineAudio/VoiceTalkerComponent.generated.h>
#include <EngineAudio/VoiceTalkerComponent.h>
#include <World/World.h>

// 캐릭터의 자리에서 나는 목소리다(Docs/Design/AudioSystem 3.70절).
namespace rocks {

VoiceTalkerComponent::VoiceTalkerComponent(Allocator& allocator) noexcept
    : Component(allocator), talkingStarted(allocator), talkingEnded(allocator) {
}

VoiceChatSubsystem* VoiceTalkerComponent::Voice() const noexcept {
    return HasWorld() ? GetEngineSubsystem<VoiceChatSubsystem>(GetWorld()) : nullptr;
}

void VoiceTalkerComponent::SetTalker(VoiceTalkerId talker) noexcept {
    if (talker == talker_) {
        return;
    }

    Withdraw();
    talker_ = talker;
    if (!active_) {
        return;
    }

    // 끝 알림이 자신을 파괴할 수 있다. 그 뒤에는 handle로 다시 찾는다.
    World& world = GetWorld();
    const ObjectHandle self = Handle();
    NotifyTalking(false);
    (void)world.With<VoiceTalkerComponent>(
        self, [](VoiceTalkerComponent& voice) noexcept { voice.Place(); });
}

void VoiceTalkerComponent::Place() noexcept {
    if (VoiceChatSubsystem* voice = Voice(); voice != nullptr && active_ && talker_ != 0) {
        if (auto placed = voice->SetTalkerPlace(talker_, GetWorld(), Handle()); !placed) {
            Log::Warning(LogEngineAudio, "Voice talker could not be placed in the world ({Error})",
                         ErrorCodeName(placed.Error()));
            return;
        }

        placed_ = voice;
    }
}

void VoiceTalkerComponent::Withdraw() noexcept {
    if (placed_ != nullptr) {
        placed_->ClearTalkerPlace(talker_, Handle());
        placed_ = nullptr;
    }
}

bool VoiceTalkerComponent::IsTalking() const noexcept {
    const VoiceChatSubsystem* voice = Voice();
    return voice != nullptr && talker_ != 0 && voice->IsTalkerTalking(talker_);
}

float VoiceTalkerComponent::Level() const noexcept {
    const VoiceChatSubsystem* voice = Voice();
    return voice != nullptr && talker_ != 0 ? voice->TalkerLevel(talker_) : 0.0f;
}

Result<void> VoiceTalkerComponent::SetMuted(bool muted) noexcept {
    VoiceChatSubsystem* voice = Voice();
    return voice != nullptr && talker_ != 0 ? voice->SetTalkerMuted(talker_, muted)
                                            : Result<void>::Failure(ErrorCode::NotReady);
}

bool VoiceTalkerComponent::IsMuted() const noexcept {
    const VoiceChatSubsystem* voice = Voice();
    return voice != nullptr && talker_ != 0 && voice->IsTalkerMuted(talker_);
}

Result<void> VoiceTalkerComponent::SetVolume(float volume) noexcept {
    VoiceChatSubsystem* voice = Voice();
    return voice != nullptr && talker_ != 0 ? voice->SetTalkerVolume(talker_, volume)
                                            : Result<void>::Failure(ErrorCode::NotReady);
}

float VoiceTalkerComponent::Volume() const noexcept {
    const VoiceChatSubsystem* voice = Voice();
    return voice != nullptr && talker_ != 0 ? voice->TalkerVolume(talker_) : 1.0f;
}

void VoiceTalkerComponent::OnEnable() noexcept {
    active_ = true;
    Place();
}

void VoiceTalkerComponent::OnDisable() noexcept {
    Withdraw();
    active_ = false;
    talking_ = false;
}

void VoiceTalkerComponent::OnUnregister() noexcept {
    // 켜진 채 해제되는 길에서도 자리를 남기지 않는다.
    Withdraw();
    active_ = false;
    talking_ = false;
    Component::OnUnregister();
}

Result<VoiceTalkerComponent::Started>
VoiceTalkerComponent::StartVoice(const SoundSourceRef& sound, float talkerVolume) noexcept {
    using Made = Result<Started>;
    World& world = GetWorld();
    const TypeId type = ObjectTypeIdOf<AudioComponent>();
    const ObjectHandle found = audioComponentTag.IsNone()
                                   ? world.FindComponent(GetOwner(), type)
                                   : world.FindComponentByTag(GetOwner(), type, audioComponentTag);
    if (found.IsNull()) {
        if (!warned_) {
            warned_ = true;
            Log::Warning(LogEngineAudio,
                         "Voice talker has no audio component to place the voice; the voice is "
                         "treated as unplaced");
        }

        return Made::Failure(ErrorCode::NotFound);
    }

    return world.With<AudioComponent>(found, [&](AudioComponent& audio) noexcept -> Made {
        Started started;
        started.volume = math::Clamp(audio.volumeMultiplier, 0.0f, audio::MaxVoiceGain);
        PlayOptions options = audio.MakePlayOptions();
        options.volume = math::Min(started.volume * talkerVolume, audio::MaxVoiceGain);
        options.remainActiveIfDropped = true;
        options.suppressSubtitles = true;
        // 게임이 멈춰도 대화는 이어진다.
        options.isUiSound = true;
        auto played = audio.PlayHere(sound, Move(options));
        if (!played) {
            return Made::Failure(played.Error());
        }

        started.playback = played.Value();
        return Made::Success(started);
    });
}

void VoiceTalkerComponent::NotifyTalking(bool talking) noexcept {
    if (talking_ == talking || !active_) {
        return;
    }

    talking_ = talking;
    World& world = GetWorld();
    (talking ? talkingStarted : talkingEnded)
        .Broadcast({world.Objects(), world.Access(), Handle()});
}

} // namespace rocks
