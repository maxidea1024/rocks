#pragma once

#include <EngineAudio/VoiceChatSubsystem.h>
#include <Config/ConfigContext.h>
#include <VoiceChat/VoiceReceiver.h>
#include <VoiceChat/VoiceSender.h>

// voice.* CVar의 값이다(Docs/Design/AudioSystem 3.69.6절).
namespace rocks::engine_audio_detail {

struct VoiceSettings {
    voicechat::VoiceSenderSettings sender;
    voicechat::VoiceReceiverSettings receiver;
    uint32 bitrate = voicechat::DefaultVoiceBitrate;
    uint32 maxDecoding = 32;
    UnplacedVoice unplaced = UnplacedVoice::Play2D;
};

// 등록된 CVar의 지금 값이다(설정 문맥이 있을 때만 부른다). 최소 지연이 최대보다 크면 최대로 맞춘다.
VoiceSettings VoiceFromSettings() noexcept;
Result<void> RegisterVoiceSettings(config::ConfigContext& context) noexcept;
// 서브시스템이 묶고 푸는 콘솔 명령이다.
Span<cvar::ConsoleCommand* const> VoiceCommands() noexcept;

} // namespace rocks::engine_audio_detail
