#pragma once

#include <Meta/Annotations.h>
#include <ScriptWorld/ScriptWorldSystem.h>

namespace rocks {

// Sparks가 내 마이크를 다루는 World 객체다(Docs/Design/AudioSystem 3.70.5절). C++는
// VoiceChatSubsystem을 바로 쓴다. 남의 목소리는 VoiceTalkerComponent로 다룬다.
//
// 음성 채팅은 엔진에 하나다. World가 끝나도 마이크는 닫히지 않는다. 음성 채팅이 없는 엔진(전용
// 서버)과 편집 World에서는 아무 일도 하지 않고 거짓이나 0을 돌려준다.
//
// 사용 예(Sparks — 말하기 단추):
//   on Start() { _ = World.System<VoiceChatSystem>().StartVoice(); }
//   on TalkPressed() { World.System<VoiceChatSystem>().SetTalking(true); }
//   on TalkReleased() { World.System<VoiceChatSystem>().SetTalking(false); }
ROCKS_CLASS(ScriptType)
class ROCKS_GAMEPLAYAUDIO_API VoiceChatSystem final : public ScriptWorldSystem {
    ROCKS_GENERATED_BODY()

public:
    explicit VoiceChatSystem(Allocator& allocator) noexcept;
    ~VoiceChatSystem() noexcept;

    // 마이크를 연다. 권한을 아직 고르지 않았으면 묻고 참이며, 허락하면 그때 연다. 열지 못하면
    // 거짓이고 까닭은 로그에 남는다.
    ROCKS_FUNCTION(ScriptCallable) bool StartVoice() const noexcept;
    // 하던 말을 끝내고 마이크를 닫는다.
    ROCKS_FUNCTION(ScriptCallable) void StopVoice() const noexcept;
    // 말하기 단추다(voice.activation이 push_to_talk일 때).
    ROCKS_FUNCTION(ScriptCallable) void SetTalking(bool talking) const noexcept;
    ROCKS_FUNCTION(ScriptCallable) void SetMuted(bool muted) const noexcept;
    ROCKS_FUNCTION(Pure, ScriptCallable) bool IsMuted() const noexcept;
    ROCKS_FUNCTION(Pure, ScriptCallable) bool IsTalking() const noexcept;
    // 내 마이크 소리의 크기다(0–1).
    ROCKS_FUNCTION(Pure, ScriptCallable) float LocalLevel() const noexcept;
};

} // namespace rocks
