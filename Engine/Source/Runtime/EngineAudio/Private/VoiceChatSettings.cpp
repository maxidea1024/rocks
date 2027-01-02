#include "VoiceChatSettings.h"

#include <Config/CVar.h>
#include <Config/CVarCommand.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <EngineAudio/VoiceChatSubsystem.h>

// voice.* CVar와 콘솔 명령이다(Docs/Design/AudioSystem 3.69.6절). 값은 프레임마다 읽는다.
namespace rocks::voicechat {

constexpr Span<const StringView> CVarEnumNames(VoiceActivation) noexcept {
    static constexpr StringView Names[] = {"push_to_talk", "open_mic"};
    return Names;
}

} // namespace rocks::voicechat

namespace rocks {

constexpr Span<const StringView> CVarEnumNames(UnplacedVoice) noexcept {
    static constexpr StringView Names[] = {"play_2d", "silent"};
    return Names;
}

} // namespace rocks

namespace rocks::engine_audio_detail {

namespace {

constexpr float MaxVoiceTimeMilliseconds = 10000.0f;

constinit cvar::CVar<voicechat::VoiceActivation> VoiceActivationVar =
    cvar::Var("voice.activation", voicechat::VoiceActivation::PushToTalk)
        .Help("When the microphone is sent: push_to_talk while the talk button is held, open_mic "
              "while you speak.")
        .UserSetting();

constinit cvar::CVar<float> VoiceActivationThresholdVar =
    cvar::Var("voice.activation_threshold", 0.08f)
        .Help("Microphone peak level (0-1) that starts sending in open_mic mode.")
        .Range(0.0f, 1.0f)
        .UserSetting();

constinit cvar::CVar<float> VoiceActivationReleaseVar =
    cvar::Var("voice.activation_release_ms", 1100.0f)
        .Help("How slowly the measured level falls after you stop speaking, in milliseconds.")
        .Range(0.0f, MaxVoiceTimeMilliseconds);

constinit cvar::CVar<float> VoiceGateThresholdVar =
    cvar::Var("voice.gate_threshold", 0.08f)
        .Help("Level (0-1) below which the noise gate fades the microphone out in open_mic mode.")
        .Range(0.0f, 1.0f);

constinit cvar::CVar<float> VoiceGateAttackVar =
    cvar::Var("voice.gate_attack_ms", 50.0f)
        .Help("Noise gate opening time in milliseconds.")
        .Range(0.0f, MaxVoiceTimeMilliseconds);

constinit cvar::CVar<float> VoiceGateReleaseVar =
    cvar::Var("voice.gate_release_ms", 300.0f)
        .Help("Noise gate closing time in milliseconds.")
        .Range(0.0f, MaxVoiceTimeMilliseconds);

constinit cvar::CVar<float> VoiceInputGainVar =
    cvar::Var("voice.input_gain", 1.0f)
        .Help("Microphone gain. It does not change the level used by voice.activation_threshold.")
        .Range(0.0f, 8.0f)
        .UserSetting();

constinit cvar::CVar<int32> VoiceBitrateVar =
    cvar::Var("voice.bitrate", static_cast<int32>(voicechat::DefaultVoiceBitrate))
        .Help("Voice bitrate in bits per second.")
        .Range(static_cast<int32>(voicechat::MinVoiceBitrate),
               static_cast<int32>(voicechat::MaxVoiceBitrate));

constinit cvar::CVar<int32> VoiceMinDelayVar =
    cvar::Var("voice.min_delay_ms", 40)
        .Help("Shortest playback delay that absorbs uneven packet arrival, in milliseconds.")
        .Range(20, 500);

constinit cvar::CVar<int32> VoiceMaxDelayVar = cvar::Var("voice.max_delay_ms", 300)
                                                   .Help("Longest playback delay in milliseconds.")
                                                   .Range(20, 500);

constinit cvar::CVar<int32> VoiceMaxDecodingVar =
    cvar::Var("voice.max_decoding", 32)
        .Help("How many people can be heard at the same time. Later talkers are skipped until "
              "they start speaking again.")
        .Range(1, static_cast<int32>(MaxVoiceTalkers));

constinit cvar::CVar<UnplacedVoice> VoiceUnplacedVar =
    cvar::Var("voice.unplaced", UnplacedVoice::Play2D)
        .Help("How to hear people without a place in the world: play_2d, or silent for games where "
              "voices come from characters only.");

Result<void> RunVoiceLoopback(cvar::CommandContext& context, bool enabled) noexcept {
    auto* voice = context.Target<VoiceChatSubsystem>();
    if (voice == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto changed = voice->SetLoopback(enabled); !changed) {
        return changed;
    }

    return context.Write(enabled ? "Voice loopback is on. Use headphones to avoid an echo.\n"
                                 : "Voice loopback is off.\n");
}

Result<void> RunVoiceTalkers(cvar::CommandContext& context) noexcept {
    const auto* voice = context.Target<VoiceChatSubsystem>();
    if (voice == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    StringBuilder<> text(context.GetAllocator());
    if (auto described = voice->Describe(text); !described) {
        return described;
    }

    return context.Write(text.View());
}

constinit cvar::ConsoleCommand VoiceLoopbackCommand =
    cvar::Command<&RunVoiceLoopback>("voice.loopback")
        .Help("Hear your own microphone after voice compression: voice.loopback true");

constinit cvar::ConsoleCommand VoiceTalkersCommand =
    cvar::Command<&RunVoiceTalkers>("voice.talkers")
        .Help("List the microphone state and every talker with delay and packet counts");

} // namespace

VoiceSettings VoiceFromSettings() noexcept {
    VoiceSettings settings;
    settings.sender.activation = VoiceActivationVar.Get();
    settings.sender.activationThreshold = VoiceActivationThresholdVar.Get();
    settings.sender.activationReleaseMilliseconds = VoiceActivationReleaseVar.Get();
    settings.sender.gateThreshold = VoiceGateThresholdVar.Get();
    settings.sender.gateAttackMilliseconds = VoiceGateAttackVar.Get();
    settings.sender.gateReleaseMilliseconds = VoiceGateReleaseVar.Get();
    settings.sender.inputGain = VoiceInputGainVar.Get();
    settings.bitrate = static_cast<uint32>(VoiceBitrateVar.Get());
    settings.receiver.maxDelayMilliseconds = static_cast<uint32>(VoiceMaxDelayVar.Get());
    settings.receiver.minDelayMilliseconds = math::Min(static_cast<uint32>(VoiceMinDelayVar.Get()),
                                                       settings.receiver.maxDelayMilliseconds);
    settings.maxDecoding = static_cast<uint32>(VoiceMaxDecodingVar.Get());
    settings.unplaced = VoiceUnplacedVar.Get();
    return settings;
}

Result<void> RegisterVoiceSettings(config::ConfigContext& context) noexcept {
    // voice는 기본 이름 영역이 아니다. 두 번 불러도 된다.
    if (auto region = context.RegisterConsoleRegion("voice");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    return context.Register(VoiceActivationVar, VoiceActivationThresholdVar,
                            VoiceActivationReleaseVar, VoiceGateThresholdVar, VoiceGateAttackVar,
                            VoiceGateReleaseVar, VoiceInputGainVar, VoiceBitrateVar,
                            VoiceMinDelayVar, VoiceMaxDelayVar, VoiceMaxDecodingVar,
                            VoiceUnplacedVar, VoiceLoopbackCommand, VoiceTalkersCommand);
}

Span<cvar::ConsoleCommand* const> VoiceCommands() noexcept {
    static cvar::ConsoleCommand* const Commands[] = {&VoiceLoopbackCommand, &VoiceTalkersCommand};
    return Span<cvar::ConsoleCommand* const>(Commands, sizeof(Commands) / sizeof(Commands[0]));
}

} // namespace rocks::engine_audio_detail
