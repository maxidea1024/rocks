#pragma once

#include <Core/Text/Name.h>
#include <EngineAudio/AudioPlayback.h>
#include <EngineAudio/VoiceChatSubsystem.h>
#include <Object/Event.h>
#include <World/Component.h>

// 음성 채팅의 목소리를 캐릭터의 자리에서 낸다(Docs/Design/AudioSystem 3.70절, UE UVOIPTalker 대응).
// 자리와 감쇠·차폐·버스·분류는 같은 Actor의 AudioComponent에서 빌린다. 그 컴포넌트의 재생은
// 아니므로 거기서 다른 소리를 재생하거나 멈춰도 목소리는 그대로다.
//
// 사용 예(캐릭터가 생겼을 때):
//   (void)world.With<VoiceTalkerComponent>(talker, [&](VoiceTalkerComponent& voice) noexcept {
//       voice.SetTalker(playerVoiceId);
//   });
//
// 음성 채팅이 없는 엔진(전용 서버)에서는 아무 일도 하지 않는다. World의 게임 스레드 전용이다.
namespace rocks {

ROCKS_CLASS(DisplayName = "Voice Talker", Category = "Audio")
class ROCKS_ENGINEAUDIO_API VoiceTalkerComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit VoiceTalkerComponent(Allocator& allocator) noexcept;

    // 자리를 빌릴 AudioComponent의 태그다. 비었으면 Actor의 첫 AudioComponent다.
    ROCKS_PROPERTY(Edit, Category = "Voice",
                   Help = "Tag of the audio component that places the voice. Empty uses the first "
                          "audio component of the actor.")
    rocks::Name audioComponentTag;

    // 이 사람이 말을 시작했거나 끝냈다. 말하는 중에 대상을 바꾸거나 같은 사람을 다른 컴포넌트가
    // 가져가면 끝이 온다. 컴포넌트가 꺼지거나 사라질 때는 오지 않는다. 받는 함수가 컴포넌트를
    // 파괴해도 된다.
    ROCKS_PROPERTY(Category = "Voice", ScriptAssignable) Event<> talkingStarted;
    ROCKS_PROPERTY(Category = "Voice", ScriptAssignable) Event<> talkingEnded;

    // 누구의 목소리인지 정한다(0이면 비운다). 저장하지 않는다. 컴포넌트가 켜져 있는 동안만 쓴다.
    // 같은 사람을 정한 컴포넌트가 둘이면 나중 것이 이긴다.
    void SetTalker(VoiceTalkerId talker) noexcept;

    VoiceTalkerId Talker() const noexcept {
        return talker_;
    }

    // 이 사람이 말하는 중인가와 목소리의 크기다(볼륨을 곱하기 전). 대상이 없으면 거짓과 0이다.
    ROCKS_FUNCTION(Pure, ScriptCallable) bool IsTalking() const noexcept;
    ROCKS_FUNCTION(Pure, ScriptCallable) float Level() const noexcept;
    // 이 사람을 듣지 않거나 볼륨 배수([0, MaxVoiceTalkerVolume])를 바꾼다. 사람의 값이라
    // 컴포넌트가 사라져도 남는다. 오류: 대상이 없거나 음성 채팅이 없으면 NotReady, 그 밖은
    // VoiceChatSubsystem의 같은 함수와 같다.
    ROCKS_FUNCTION(ScriptCallable) Result<void> SetMuted(bool muted) noexcept;
    ROCKS_FUNCTION(Pure, ScriptCallable) bool IsMuted() const noexcept;
    ROCKS_FUNCTION(ScriptCallable) Result<void> SetVolume(float volume) noexcept;
    ROCKS_FUNCTION(Pure, ScriptCallable) float Volume() const noexcept;

    void OnEnable() noexcept override;
    void OnDisable() noexcept override;

protected:
    void OnUnregister() noexcept override;

private:
    friend class VoiceChatSubsystem;

    // 목소리의 재생과, 시작할 때 읽은 AudioComponent의 볼륨이다.
    struct Started {
        PlaybackHandle playback;
        float volume = 1.0f;
    };

    VoiceChatSubsystem* Voice() const noexcept;
    void Place() noexcept;
    void Withdraw() noexcept;
    // 빌린 자리와 설정으로 sound를 낸다. AudioComponent가 없으면 NotFound다(Warning은 한 번).
    Result<Started> StartVoice(const SoundSourceRef& sound, float talkerVolume) noexcept;
    // 말하는 상태가 바뀌었으면 알린다. 알림이 자신을 파괴할 수 있으므로 부른 뒤 멤버를 만지지
    // 않는다.
    void NotifyTalking(bool talking) noexcept;

    ROCKS_NATIVE() VoiceTalkerId talker_ = 0;
    // 자리를 올린 곳이다. World가 끝나는 중에는 조회가 막히므로 기억해 두고 내린다. 엔진은 World를
    // 모두 파괴한 뒤에 서브시스템을 놓는다.
    ROCKS_NATIVE() VoiceChatSubsystem* placed_ = nullptr;
    // 켜져 있어 자리를 올릴 수 있다.
    ROCKS_NATIVE() bool active_ = false;
    ROCKS_NATIVE() bool talking_ = false;
    ROCKS_NATIVE() bool warned_ = false;
};

} // namespace rocks
