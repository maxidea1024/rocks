#pragma once

#include <Audio/AudioCaptureStream.h>
#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Function.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/TypeKey.h>
#include <Engine/Engine.h>
#include <AudioAssets/SoundSourceRef.h>
#include <EngineAudio/AudioPlayback.h>
#include <Object/ObjectHandle.h>
#include <Platform/Clock.h>
#include <VoiceChat/VoiceCodec.h>
#include <VoiceChat/VoiceReceiver.h>
#include <VoiceChat/VoiceSender.h>

// 음성 채팅을 엔진에 잇는다(Docs/Design/AudioSystem 3.69.6절): 마이크를 열어 묶음을 만들고, 받은
// 묶음을 말하는 사람마다 재생한다. 묶음을 나르는 일은 하지 않는다 — 만든 묶음은 SetPacketSink로
// 준 곳에 가고, 받은 묶음은 전송 쪽이 SubmitPacket으로 넣는다.
//
// 사용 예:
//   auto* voice = engine.GetSubsystem<VoiceChatSubsystem>();
//   voice->SetPacketSink(&transport);            // 만든 묶음을 서버로
//   (void)voice->StartVoice();                   // 접속했을 때
//   voice->SetTalking(talkKeyIsDown);            // voice.activation이 PushToTalk일 때
//   (void)voice->SubmitPacket(talker, bytes, arrivalNanoseconds);
//   voice->SetTalkerMuted(talker, true);         // 이 사람을 듣지 않는다
//
// AudioEngineSubsystemType()도 엔진 목록에 있어야 한다. 전용 서버는 넣지 않는다. 설정은 voice.*
// CVar다. 게임 스레드 전용이다.
namespace rocks {

class AudioEngineSubsystem;
class VoiceTalkerComponent;
class World;

// 말하는 사람의 번호다. 전송 쪽이 정하고 0은 무효다.
using VoiceTalkerId = uint64;
// voice.loopback이 내 목소리를 재생할 때 쓰는 번호다.
inline constexpr VoiceTalkerId LoopbackVoiceTalker = NumericLimits<uint64>::Max();

// 한 번에 들고 있는 사람 수다.
inline constexpr uint32 MaxVoiceTalkers = 64;
inline constexpr float MaxVoiceTalkerVolume = 4.0f;

// 마이크 상태다.
enum class VoiceInputState : uint8 {
    // StartVoice를 부르지 않았거나 StopVoice를 불렀다.
    Stopped,
    // 사용자가 마이크 권한을 고르기를 기다린다. 허락하면 스스로 연다. 권한 창이 뜨지 못하면 세
    // 번까지 다시 묻고 Stopped가 된다.
    WaitingForPermission,
    Open,
    // 장치를 잃었다. 2초마다 다시 연다.
    Lost,
    // 권한을 거절했다. StartVoice는 다시 묻지 않는다. 설정에서 허락하거나
    // AudioEngineSubsystem::RequestMicrophonePermission으로 다시 물은 뒤 StartVoice를 부른다.
    Denied
};

// 월드에 자리가 없는 사람의 목소리를 어떻게 내는가다(voice.unplaced — 3.70.4절).
enum class UnplacedVoice : uint8 {
    Play2D,
    Silent
};

// 진단용 이름이다(예: Open → "Open"). 모르는 값은 "Unknown"이다.
ROCKS_ENGINEAUDIO_API const char* VoiceInputStateName(VoiceInputState state) noexcept;

// 말을 시작했거나 끝냈다.
struct VoiceTalkEvent {
    VoiceTalkerId talker = 0;
    bool talking = false;
};

using VoiceTalkCallback = Function<void(const VoiceTalkEvent&)>;

// 누계다.
struct VoiceChatStats {
    // 형식이 틀려 버린 묶음이다.
    uint64 malformed = 0;
    // 음소거한 사람의 묶음이다.
    uint64 muted = 0;
    // voice.max_decoding을 넘거나 사람 자리가 없어 버린 묶음이다.
    uint64 refused = 0;
    // 재생을 시작하거나 수신기를 만들지 못해 버린 묶음이다.
    uint64 failed = 0;
    // 낼 자리가 없거나 재생이 밖에서 끝나 내지 않은 묶음이다.
    uint64 unheard = 0;
};

class ROCKS_ENGINEAUDIO_API VoiceChatSubsystem final : public EngineSubsystem,
                                                       private voicechat::VoicePacketSink {
public:
    explicit VoiceChatSubsystem(Allocator& allocator) noexcept;
    VoiceChatSubsystem(const VoiceChatSubsystem&) = delete;
    VoiceChatSubsystem& operator=(const VoiceChatSubsystem&) = delete;
    ~VoiceChatSubsystem() override;

    Result<void> Initialize(Engine& engine) noexcept override;
    // 권한·장치 상태를 보고 말하기 시작과 끝을 알린다.
    void OnFrameBegin(Engine& engine) noexcept override;
    // 이번 프레임의 SetTalking까지 반영해 마이크 소리를 묶음으로 만든다.
    void OnFrameEnd(Engine& engine) noexcept override;
    void OnAppLifecycleEvent(Engine& engine, platform::AppLifecycleEvent event) noexcept override;
    void Deinitialize(Engine& engine) noexcept override;

    // --- 내 목소리 ---

    // 마이크를 연다. 권한을 아직 묻지 않았으면 묻고 성공을 돌려주며, 허락하면 그때
    // 연다(InputState). 이미 열었으면 아무 일도 하지 않는다. 오류: 음성 codec이나 마이크 backend가
    // 없거나 48 kHz로 열리지 않음 Unsupported, 권한 거절 PermissionDenied, 그 밖은 장치의
    // 오류다(Warning을 남긴다).
    Result<void> StartVoice() noexcept;
    // 하던 말을 끝내고 마이크를 닫는다. 남의 목소리는 계속 들린다.
    void StopVoice() noexcept;

    VoiceInputState InputState() const noexcept {
        return inputState_;
    }

    // PushToTalk의 단추다. 창이 뒤로 가면 놓은 것으로 본다.
    void SetTalking(bool talking) noexcept;
    // 내 마이크를 음소거한다. StopVoice 뒤에도 남는다.
    void SetMuted(bool muted) noexcept;

    bool IsMuted() const noexcept {
        return muted_;
    }

    bool IsTalking() const noexcept;
    // 마이크 소리의 크기(peak 진폭)다. 열려 있지 않으면 0이다.
    float LocalLevel() const noexcept;

    // 만든 묶음을 받을 곳이다(null이면 버린다). sink는 바꾸거나 이 객체가 정리될 때까지 살아 있어야
    // 하고, 불린 안에서 StartVoice·StopVoice를 부르지 않는다.
    void SetPacketSink(voicechat::VoicePacketSink* sink) noexcept {
        sink_ = sink;
    }

    // --- 남의 목소리 ---

    // 받은 묶음을 넣는다. arrivalNanoseconds는 네트워크에서 받은
    // 시각(platform::MonotonicNanoseconds) 이다. 음소거했거나 자리가 없어 버린 것은 오류가 아니라
    // Stats에 남는다. 오류: talker 0 InvalidArgument, 형식이 틀리면 CorruptData, 수신기나 재생을
    // 만들지 못한 오류.
    Result<void> SubmitPacket(VoiceTalkerId talker, Span<const uint8> bytes,
                              uint64 arrivalNanoseconds) noexcept;
    // 이 사람의 재생을 끝내고 음소거와 볼륨까지 잊는다(접속을 끊었을 때).
    void ForgetTalker(VoiceTalkerId talker) noexcept;

    // 이 사람을 듣지 않는다. 아직 말한 적이 없어도 되고, 오래 조용해 자리를 놓아도 남는다. 오류:
    // talker 0 InvalidArgument, 할당 실패.
    Result<void> SetTalkerMuted(VoiceTalkerId talker, bool muted) noexcept;
    bool IsTalkerMuted(VoiceTalkerId talker) const noexcept;
    // 볼륨 배수([0, MaxVoiceTalkerVolume])다. 밖이면 InvalidArgument고, 나머지는 SetTalkerMuted와
    // 같다.
    Result<void> SetTalkerVolume(VoiceTalkerId talker, float volume) noexcept;
    float TalkerVolume(VoiceTalkerId talker) const noexcept;

    // 지금 말하는 중인가와 내는 소리의 크기다(모르는 사람은 거짓과 0).
    bool IsTalkerTalking(VoiceTalkerId talker) const noexcept;
    float TalkerLevel(VoiceTalkerId talker) const noexcept;
    // 말을 시작하거나 끝낼 때 OnFrameBegin에서 부른다. 안에서 이 함수만 빼고 이 객체를
    // 불러도 된다.
    void SetTalkCallback(VoiceTalkCallback callback) noexcept;

    uint32 TalkerCount() const noexcept {
        return static_cast<uint32>(talkers_.Size());
    }

    const VoiceChatStats& Stats() const noexcept {
        return stats_;
    }

    // 이 사람의 목소리를 낼 자리를 정한다(VoiceTalkerComponent가 부른다 — 3.70.3절). component는
    // world의 VoiceTalkerComponent고, 앞의 것을 대신한다. 말한 적이 없어도 되고 ForgetTalker가
    // 지우지 않는다. 오류: talker 0 InvalidArgument, 할당 실패.
    Result<void> SetTalkerPlace(VoiceTalkerId talker, World& world,
                                ObjectHandle component) noexcept;
    // 지금 자리가 component일 때만 지운다. 말하는 중이면 그 말은 더 내지 않는다.
    void ClearTalkerPlace(VoiceTalkerId talker, ObjectHandle component) noexcept;

    // --- 진단 ---

    // 내 목소리를 압축하고 풀어 스스로 듣는다(콘솔 voice.loopback). 묶음은 sink에도 그대로 간다.
    // 마이크가 닫혀 있으면 열고, 그렇게 연 마이크는 끌 때 닫는다. 오류는 StartVoice와 같다(켜지지
    // 않는다).
    Result<void> SetLoopback(bool enabled) noexcept;

    bool IsLoopback() const noexcept {
        return loopback_;
    }

    // 시각을 재는 함수를 바꾼다(기본 platform::MonotonicNanoseconds). 시험이 시간을 직접 움직인다.
    void SetClock(uint64 (*clock)() noexcept) noexcept {
        clock_ = clock;
    }

    // 콘솔 voice.talkers의 글이다.
    Result<void> Describe(StringBuilderBase& out) const noexcept;

private:
    struct Talker {
        VoiceTalkerId id = 0;
        SharedPtr<voicechat::VoiceReceiver> receiver;
        SoundSourceRef sound;
        PlaybackHandle playback;
        uint64 lastPacket = 0;
        // 재생을 마지막으로 시작해 본 시각이다(0은 없음).
        uint64 lastPlay = 0;
        bool talking = false;
        // 지금 말이다: 번호, 묶음을 받은 적이 있는가, 끝 묶음을 받았는가.
        uint8 talk = 0;
        bool started = false;
        bool ended = false;
        // 이 말을 풀기로 했는가와, 자리가 없어 받지 않기로 했는가다.
        bool accepted = false;
        bool refusing = false;
        // 이 말은 더 내지 않는다: 자리를 잃었거나 재생이 밖에서 끝났다.
        bool silenced = false;
        // 지금 재생이 소리를 내기 시작했는가와, 자리가 곱하는 볼륨이다.
        bool heard = false;
        // 지금 재생을 이 말에서 시작했다.
        bool ownPlayback = false;
        float placeVolume = 1.0f;
    };

    // 사람마다 정한 값이다. 자리를 놓아도 남는다.
    struct Preference {
        VoiceTalkerId id = 0;
        float volume = 1.0f;
        bool muted = false;
    };

    // 목소리를 낼 자리다. 컴포넌트는 쓸 때마다 handle로 찾는다.
    struct Place {
        VoiceTalkerId id = 0;
        World* world = nullptr;
        ObjectHandle component;
    };

    void OnVoicePacket(Span<const uint8> bytes) noexcept override;

    void ApplySettings() noexcept;
    Result<void> OpenMicrophone() noexcept;
    void CloseMicrophone() noexcept;
    void UpdateInput(uint64 now) noexcept;
    void RequestPermissionAgain(uint64 now) noexcept;
    void UpdateTalkers(uint64 now) noexcept;
    void QueueTalkEvent(VoiceTalkerId id, bool talking) noexcept;

    Talker* FindTalker(VoiceTalkerId id) noexcept;
    const Talker* FindTalker(VoiceTalkerId id) const noexcept;
    Result<Talker*> AddTalker(VoiceTalkerId id, uint64 now) noexcept;
    void RemoveTalker(usize index) noexcept;
    const Preference* FindPreference(VoiceTalkerId id) const noexcept;
    Result<Preference*> EditPreference(VoiceTalkerId id) noexcept;
    bool IsSpeaking(const Talker& talker, uint64 now) const noexcept;
    uint32 CountAccepted(const Talker& except, uint64 now) const noexcept;
    // 이 사람의 재생이 있게 한다. 결과는 묶음을 받을 재생이 있는가다.
    Result<bool> EnsurePlayback(Talker& talker, uint64 now) noexcept;
    Result<PlaybackHandle> StartPlayback(Talker& talker) noexcept;
    const Place* FindPlace(VoiceTalkerId id) const noexcept;
    // 지금 자리의 컴포넌트에 말하는 상태를 알린다.
    void NotifyPlace(VoiceTalkerId id, bool talking) noexcept;
    void StopPlayback(Talker& talker) noexcept;

    Allocator& allocator_;
    AudioEngineSubsystem* audio_ = nullptr;
    uint64 (*clock_)() noexcept = &platform::MonotonicNanoseconds;
    const voicechat::VoiceCodecRegistry* codecs_ = nullptr;
    config::ConfigContext* boundSettings_ = nullptr;
    voicechat::VoicePacketSink* sink_ = nullptr;

    // sender_는 마이크를 닫아도 남는다. 다시 열었을 때 칸 번호와 말 번호를 이어 쓴다.
    UniquePtr<voicechat::VoiceSender> sender_;
    SharedPtr<audio::AudioCaptureStream> microphone_;
    UniquePtr<audio::AudioCaptureReader> reader_;
    voicechat::VoiceSenderSettings senderSettings_;
    voicechat::VoiceReceiverSettings receiverSettings_;
    uint32 bitrate_ = voicechat::DefaultVoiceBitrate;
    uint32 maxDecoding_ = 32;
    UnplacedVoice unplaced_ = UnplacedVoice::Play2D;
    VoiceInputState inputState_ = VoiceInputState::Stopped;
    uint64 nextOpen_ = 0;
    uint32 permissionRequests_ = 0;
    bool muted_ = false;
    bool talkHeld_ = false;
    bool inBackground_ = false;
    bool loopback_ = false;
    // loopback을 켜느라 연 마이크다. 끌 때 닫는다.
    bool loopbackOpened_ = false;

    Array<Talker> talkers_;
    Array<Preference> preferences_;
    Array<Place> places_;
    Array<VoiceTalkEvent> events_;
    VoiceTalkCallback callback_;
    VoiceChatStats stats_;
};

// Engine 설정 목록에 넣을 생성 정보다(이름 "VoiceChat"). AudioEngineSubsystemType()이 있어야 한다.
ROCKS_ENGINEAUDIO_API EngineSubsystemType VoiceChatSubsystemType() noexcept;

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::VoiceChatSubsystem, ROCKS_ENGINEAUDIO_API)
