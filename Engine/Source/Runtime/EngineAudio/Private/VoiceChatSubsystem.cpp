#include "AudioEngineSettingsInternal.h"
#include "VoiceChatSettings.h"

#include <AudioAssets/SoundSourceRef.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <EngineAudio/VoiceChatSubsystem.h>
#include <EngineAudio/VoiceTalkerComponent.generated.h>
#include <EngineAudio/VoiceTalkerComponent.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Platform/Clock.h>
#include <VoiceChat/VoicePacket.h>
#include <World/World.h>

// 음성 채팅의 마이크와 재생 연결이다(Docs/Design/AudioSystem 3.69.6절).
ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::VoiceChatSubsystem)

namespace rocks {

namespace {

constexpr uint64 VoiceMillisecond = 1'000'000;
// 게임 스레드가 멈춘 동안에도 마이크 소리를 버리지 않을 링이다.
constexpr uint32 MicrophoneRingMilliseconds = 1000;
constexpr uint64 ReopenNanoseconds = 2'000 * VoiceMillisecond;
// 이만큼 말이 없으면 재생을 멈춰 voice 자리를 비우고, 더 지나면 사람 자리를 놓는다.
constexpr uint64 IdlePlaybackNanoseconds = 1'000 * VoiceMillisecond;
constexpr uint64 ForgetNanoseconds = 60'000 * VoiceMillisecond;
// 재생을 시작하지 못했거나 바로 끝났을 때 다시 해 보는 간격이다.
constexpr uint64 RetryPlaybackNanoseconds = 1'000 * VoiceMillisecond;
// 끝 묶음을 못 받은 말은 이만큼 묶음이 없을 때까지 이어지는 것으로 본다.
constexpr uint64 TalkHoldNanoseconds = 400 * VoiceMillisecond;
constexpr uint32 MaxPermissionRequests = 3;

// 수신기의 생성기를 재생에 준다. 엔진은 재생마다 제어 쪽에서 Create를 부른다.
class VoiceGeneratorFactory final : public SoundGeneratorFactory {
public:
    explicit VoiceGeneratorFactory(SharedPtr<voicechat::VoiceReceiver> receiver) noexcept
        : receiver_(Move(receiver)) {
    }

    uint32 Channels() const noexcept override {
        return 1;
    }

    uint32 SampleRate() const noexcept override {
        return voicechat::VoiceSampleRate;
    }

    Result<UniquePtr<audio::AudioGenerator>> Create(Allocator& allocator) noexcept override {
        return receiver_->CreateGenerator(allocator);
    }

    bool FixedRate() const noexcept override {
        return true;
    }

private:
    SharedPtr<voicechat::VoiceReceiver> receiver_;
};

bool IsSameSenderSettings(const voicechat::VoiceSenderSettings& left,
                          const voicechat::VoiceSenderSettings& right) noexcept {
    return left.activation == right.activation &&
           left.activationThreshold == right.activationThreshold &&
           left.activationAttackMilliseconds == right.activationAttackMilliseconds &&
           left.activationReleaseMilliseconds == right.activationReleaseMilliseconds &&
           left.gateThreshold == right.gateThreshold &&
           left.gateAttackMilliseconds == right.gateAttackMilliseconds &&
           left.gateReleaseMilliseconds == right.gateReleaseMilliseconds &&
           left.inputGain == right.inputGain;
}

uint64 ElapsedSince(uint64 then, uint64 now) noexcept {
    return now > then ? now - then : 0;
}

} // namespace

const char* VoiceInputStateName(VoiceInputState state) noexcept {
    switch (state) {
    case VoiceInputState::Stopped:
        return "Stopped";
    case VoiceInputState::WaitingForPermission:
        return "WaitingForPermission";
    case VoiceInputState::Open:
        return "Open";
    case VoiceInputState::Lost:
        return "Lost";
    case VoiceInputState::Denied:
        return "Denied";
    }

    return "Unknown";
}

VoiceChatSubsystem::VoiceChatSubsystem(Allocator& allocator) noexcept
    : allocator_(allocator), talkers_(allocator), preferences_(allocator), places_(allocator),
      events_(allocator) {
}

VoiceChatSubsystem::~VoiceChatSubsystem() = default;

Result<void> VoiceChatSubsystem::Initialize(Engine& engine) noexcept {
    audio_ = engine.GetSubsystem<AudioEngineSubsystem>();
    if (audio_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!talkers_.TryReserve(MaxVoiceTalkers) || !events_.TryReserve(MaxVoiceTalkers)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (ModuleLoader* modules = engine.Modules()) {
        codecs_ = modules->Services().Find<voicechat::VoiceCodecRegistry>();
    }

    if (config::ConfigContext* settings = engine.Settings()) {
        boundSettings_ = settings;
        for (const cvar::ConsoleCommand* command : engine_audio_detail::VoiceCommands()) {
            if (auto bound = settings->BindCommand(*command, *this); !bound) {
                Log::Warning(LogEngineAudio, "Voice console command could not be bound ({Error})",
                             ErrorCodeName(bound.Error()));
            }
        }
    }

    ApplySettings();
    return Result<void>::Success();
}

void VoiceChatSubsystem::Deinitialize(Engine& engine) noexcept {
    (void)engine;
    callback_ = {};
    sink_ = nullptr;
    loopback_ = false;
    StopVoice();
    sender_.Reset();
    while (!talkers_.IsEmpty()) {
        RemoveTalker(talkers_.Size() - 1);
    }

    places_.Clear();

    if (boundSettings_ != nullptr) {
        for (const cvar::ConsoleCommand* command : engine_audio_detail::VoiceCommands()) {
            (void)boundSettings_->UnbindCommand(*command, *this);
        }

        boundSettings_ = nullptr;
    }

    codecs_ = nullptr;
    audio_ = nullptr;
}

void VoiceChatSubsystem::ApplySettings() noexcept {
    if (boundSettings_ == nullptr) {
        return;
    }

    const engine_audio_detail::VoiceSettings settings = engine_audio_detail::VoiceFromSettings();
    maxDecoding_ = settings.maxDecoding;
    unplaced_ = settings.unplaced;
    if (!IsSameSenderSettings(settings.sender, senderSettings_)) {
        senderSettings_ = settings.sender;
        if (sender_) {
            (void)sender_->SetSettings(senderSettings_);
        }
    }

    if (settings.bitrate != bitrate_) {
        bitrate_ = settings.bitrate;
        if (sender_) {
            (void)sender_->SetBitrate(bitrate_);
        }
    }

    if (settings.receiver.minDelayMilliseconds != receiverSettings_.minDelayMilliseconds ||
        settings.receiver.maxDelayMilliseconds != receiverSettings_.maxDelayMilliseconds) {
        receiverSettings_ = settings.receiver;
        for (Talker& talker : talkers_) {
            (void)talker.receiver->SetSettings(receiverSettings_);
        }
    }
}

void VoiceChatSubsystem::OnFrameBegin(Engine& engine) noexcept {
    (void)engine;
    ApplySettings();
    const uint64 now = clock_();
    UpdateInput(now);
    UpdateTalkers(now);
}

void VoiceChatSubsystem::OnFrameEnd(Engine& engine) noexcept {
    (void)engine;
    if (inputState_ != VoiceInputState::Open || inBackground_) {
        return;
    }

    if (auto updated = sender_->Update(*reader_, *this); !updated) {
        Log::Warning(LogEngineAudio, "Voice capture stopped ({Error})",
                     ErrorCodeName(updated.Error()));
        StopVoice();
    }
}

void VoiceChatSubsystem::OnAppLifecycleEvent(Engine& engine,
                                             platform::AppLifecycleEvent event) noexcept {
    (void)engine;
    if (event == platform::AppLifecycleEvent::EnteredBackground) {
        inBackground_ = true;
        SetTalking(false);
        if (inputState_ == VoiceInputState::Open) {
            sender_->EndTalk(*this);
        }
    } else if (event == platform::AppLifecycleEvent::EnteredForeground) {
        inBackground_ = false;
    } else if (event == platform::AppLifecycleEvent::Deactivated) {
        // 창이 뒤로 가면 단추를 놓은 사건이 오지 않는다.
        SetTalking(false);
    }
}

// --- 내 목소리 ---

Result<void> VoiceChatSubsystem::StartVoice() noexcept {
    if (audio_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // loopback이 연 마이크여도 이제는 부른 쪽의 것이다.
    loopbackOpened_ = false;
    if (inputState_ == VoiceInputState::Open || inputState_ == VoiceInputState::Lost ||
        inputState_ == VoiceInputState::WaitingForPermission) {
        return Result<void>::Success();
    }

    if (codecs_ == nullptr || !codecs_->IsAvailable()) {
        Log::Warning(LogEngineAudio, "Voice chat was not started: no voice codec is registered");
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (!sender_) {
        auto encoder = codecs_->CreateEncoder(allocator_, bitrate_);
        if (!encoder) {
            Log::Warning(LogEngineAudio, "Voice encoder could not be created ({Error})",
                         ErrorCodeName(encoder.Error()));
            return Result<void>::Failure(encoder.Error());
        }

        // 다시 접속했을 때 앞의 번호와 이어진 것으로 보이지 않게 실행마다 다른 값에서 시작한다.
        const uint64 seed = clock_() / 1000;
        auto sender = voicechat::VoiceSender::TryCreate(
            allocator_, Move(encoder.Value()), senderSettings_, static_cast<uint16>(seed),
            static_cast<uint8>((seed >> 16) % voicechat::VoiceTalkNumberCount));
        if (!sender) {
            return Result<void>::Failure(sender.Error());
        }

        sender_ = Move(sender.Value());
        sender_->SetMuted(muted_);
    }

    permissionRequests_ = 0;
    auto opened = OpenMicrophone();
    if (!opened) {
        inputState_ = opened.Error() == ErrorCode::PermissionDenied ? VoiceInputState::Denied
                                                                    : VoiceInputState::Stopped;
    }

    return opened;
}

Result<void> VoiceChatSubsystem::OpenMicrophone() noexcept {
    audio::AudioCaptureRequest request;
    request.sampleRate = voicechat::VoiceSampleRate;
    request.channels = 1;
    request.voiceProcessing = true;
    audio::AudioCaptureOptions options;
    options.ringMilliseconds = MicrophoneRingMilliseconds;
    auto stream = audio_->OpenCapture(request, options);
    if (!stream) {
        if (stream.Error() != ErrorCode::NotReady) {
            return Result<void>::Failure(stream.Error());
        }

        // 권한을 아직 고르지 않았다. 한 번 묻고 답을 기다린다.
        if (permissionRequests_ == 0) {
            if (auto requested = audio_->RequestMicrophonePermission(); !requested) {
                return requested;
            }

            permissionRequests_ = 1;
        }

        nextOpen_ = clock_() + ReopenNanoseconds;
        inputState_ = VoiceInputState::WaitingForPermission;
        return Result<void>::Success();
    }

    if (stream.Value()->Format().sampleRate != voicechat::VoiceSampleRate) {
        Log::Warning(LogEngineAudio, "Voice chat needs a 48000 Hz microphone but got {Rate} Hz",
                     stream.Value()->Format().sampleRate);
        stream.Value()->Shutdown();
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto reader = stream.Value()->AcquireReader(allocator_);
    if (!reader) {
        stream.Value()->Shutdown();
        return Result<void>::Failure(reader.Error());
    }

    microphone_ = Move(stream.Value());
    reader_ = Move(reader.Value());
    inputState_ = VoiceInputState::Open;
    sender_->SetTalking(talkHeld_);
    return Result<void>::Success();
}

void VoiceChatSubsystem::CloseMicrophone() noexcept {
    if (sender_) {
        // 단추를 먼저 놓는다. 끝낸 뒤에 놓으면 다시 열었을 때 놓은 말의 나머지를 보낸다.
        sender_->SetTalking(false);
        sender_->EndTalk(*this);
    }

    reader_.Reset();
    if (microphone_) {
        microphone_->Shutdown();
        microphone_.Reset();
    }
}

void VoiceChatSubsystem::StopVoice() noexcept {
    CloseMicrophone();
    inputState_ = VoiceInputState::Stopped;
    loopbackOpened_ = false;
}

void VoiceChatSubsystem::UpdateInput(uint64 now) noexcept {
    if (inputState_ == VoiceInputState::Open &&
        microphone_->State() != audio::AudioCaptureState::Running) {
        // 잃은 것과 밖에서 닫힌 것을 같이 다룬다. 장치의 Warning은 stream이 남겼다.
        CloseMicrophone();
        inputState_ = VoiceInputState::Lost;
        nextOpen_ = now + ReopenNanoseconds;
        return;
    }

    if (inBackground_) {
        return;
    }

    if (inputState_ == VoiceInputState::WaitingForPermission) {
        const audio::AudioCapturePermission permission = audio_->MicrophonePermission();
        if (permission == audio::AudioCapturePermission::NotDetermined) {
            RequestPermissionAgain(now);
            return;
        }

        if (permission != audio::AudioCapturePermission::Granted &&
            permission != audio::AudioCapturePermission::Denied) {
            return;
        }
    } else if (inputState_ != VoiceInputState::Lost || now < nextOpen_) {
        return;
    }

    const bool wasLost = inputState_ == VoiceInputState::Lost;
    if (auto opened = OpenMicrophone(); !opened) {
        if (opened.Error() == ErrorCode::PermissionDenied) {
            inputState_ = VoiceInputState::Denied;
        } else if (wasLost) {
            nextOpen_ = now + ReopenNanoseconds;
        } else {
            inputState_ = VoiceInputState::Stopped;
        }
    }
}

void VoiceChatSubsystem::RequestPermissionAgain(uint64 now) noexcept {
    // 요청은 받아들여졌지만 권한 창이 뜨지 못했다(Android에서 그 사이 액티비티가 멈춤).
    if (now < nextOpen_) {
        return;
    }

    if (permissionRequests_ >= MaxPermissionRequests) {
        Log::Warning(LogEngineAudio,
                     "Voice chat was stopped: the microphone permission prompt was not shown");
        StopVoice();
        return;
    }

    ++permissionRequests_;
    nextOpen_ = now + ReopenNanoseconds;
    if (auto requested = audio_->RequestMicrophonePermission(); !requested) {
        Log::Warning(LogEngineAudio, "Microphone permission could not be requested ({Error})",
                     ErrorCodeName(requested.Error()));
    }
}

void VoiceChatSubsystem::SetTalking(bool talking) noexcept {
    talkHeld_ = talking;
    if (inputState_ == VoiceInputState::Open) {
        sender_->SetTalking(talking);
    }
}

void VoiceChatSubsystem::SetMuted(bool muted) noexcept {
    muted_ = muted;
    if (sender_) {
        sender_->SetMuted(muted);
    }
}

bool VoiceChatSubsystem::IsTalking() const noexcept {
    return sender_ && sender_->IsTalking();
}

float VoiceChatSubsystem::LocalLevel() const noexcept {
    return inputState_ == VoiceInputState::Open ? sender_->Level() : 0.0f;
}

void VoiceChatSubsystem::OnVoicePacket(Span<const uint8> bytes) noexcept {
    if (sink_ != nullptr) {
        sink_->OnVoicePacket(bytes);
    }

    if (loopback_) {
        (void)SubmitPacket(LoopbackVoiceTalker, bytes, clock_());
    }
}

Result<void> VoiceChatSubsystem::SetLoopback(bool enabled) noexcept {
    if (!enabled) {
        loopback_ = false;
        if (loopbackOpened_) {
            StopVoice();
        }

        ForgetTalker(LoopbackVoiceTalker);
        return Result<void>::Success();
    }

    if (inputState_ == VoiceInputState::Stopped || inputState_ == VoiceInputState::Denied) {
        if (auto started = StartVoice(); !started) {
            return started;
        }

        loopbackOpened_ = true;
    }

    loopback_ = true;
    return Result<void>::Success();
}

// --- 남의 목소리 ---

Result<void> VoiceChatSubsystem::SubmitPacket(VoiceTalkerId id, Span<const uint8> bytes,
                                              uint64 arrivalNanoseconds) noexcept {
    if (id == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (audio_ == nullptr || codecs_ == nullptr || !codecs_->IsAvailable()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const auto packet = voicechat::ParseVoicePacket(bytes);
    if (!packet) {
        ++stats_.malformed;
        return Result<void>::Failure(packet.Error());
    }

    if (IsTalkerMuted(id)) {
        ++stats_.muted;
        return Result<void>::Success();
    }

    const uint64 now = clock_();
    Talker* talker = FindTalker(id);
    if (talker == nullptr) {
        auto added = AddTalker(id, now);
        if (!added) {
            if (added.Error() == ErrorCode::CapacityExceeded) {
                ++stats_.refused;
                return Result<void>::Success();
            }

            ++stats_.failed;
            return Result<void>::Failure(added.Error());
        }

        talker = added.Value();
    }

    // 이 묶음을 적기 전에 본다. 적고 나면 늘 말하는 중이다.
    const bool speaking = IsSpeaking(*talker, now);
    const voicechat::VoicePacketHeader& header = packet.Value().header;
    const bool sameTalk = speaking && talker->talk == header.talk;
    // 내지 않기로 한 말은 번호로 가린다. 끝난 뒤 늦게 온 묶음이나 음소거로 쉰 뒤의 나머지가 새 말로
    // 보이면 2D로 들린다.
    if (!talker->started || talker->talk != header.talk) {
        talker->silenced = false;
        talker->ownPlayback = false;
    }

    talker->lastPacket = now;
    talker->talk = header.talk;
    talker->started = true;
    talker->ended = header.last || (sameTalk && talker->ended);
    if (talker->silenced || (unplaced_ == UnplacedVoice::Silent && FindPlace(id) == nullptr)) {
        // 들리지 않을 사람이 푸는 자리(maxDecoding_)를 차지하지 않는다.
        talker->accepted = false;
        talker->refusing = false;
        ++stats_.unheard;
        return Result<void>::Success();
    }

    if (sameTalk && talker->refusing) {
        ++stats_.refused;
        return Result<void>::Success();
    }

    if (!(speaking && talker->accepted)) {
        // 거절하면 말의 가운데부터 들리지 않게 이 말은 끝날 때까지 받지 않는다.
        talker->accepted = CountAccepted(*talker, now) < maxDecoding_;
        talker->refusing = !talker->accepted;
        if (talker->refusing) {
            ++stats_.refused;
            return Result<void>::Success();
        }
    }

    const auto playing = EnsurePlayback(*talker, now);
    if (!playing) {
        ++stats_.failed;
        return Result<void>::Failure(playing.Error());
    }

    if (!playing.Value()) {
        talker->accepted = false;
        ++stats_.unheard;
        return Result<void>::Success();
    }

    return talker->receiver->Push(bytes, arrivalNanoseconds);
}

bool VoiceChatSubsystem::IsSpeaking(const Talker& talker, uint64 now) const noexcept {
    // 수신기는 받지 않기로 한 말과 늦게 꺼낸 묶음(게임 스레드가 밀린 뒤)을 말하는 중으로 보지
    // 않는다.
    return talker.receiver->IsTalking(now) ||
           (talker.started && !talker.ended &&
            ElapsedSince(talker.lastPacket, now) < TalkHoldNanoseconds);
}

uint32 VoiceChatSubsystem::CountAccepted(const Talker& except, uint64 now) const noexcept {
    uint32 count = 0;
    for (const Talker& talker : talkers_) {
        count += talker.id != except.id && talker.accepted && IsSpeaking(talker, now) ? 1 : 0;
    }

    return count;
}

Result<bool> VoiceChatSubsystem::EnsurePlayback(Talker& talker, uint64 now) noexcept {
    using Ensured = Result<bool>;
    if (talker.playback.IsValid()) {
        const PlaybackStatus status = audio_->Status(talker.playback);
        if (status == PlaybackStatus::Pending || status == PlaybackStatus::Playing) {
            return Ensured::Success(true);
        }

        if (talker.heard) {
            // 동시 발음 그룹이나 사라진 자리가 끝냈다. 이 말에서 시작한 재생이면 되살리지
            // 않는다(서로 빼앗기를 되풀이한다). 앞의 말에서 시작한 것이면 이 말의 재생을 새로
            // 시작한다.
            StopPlayback(talker);
            if (talker.ownPlayback) {
                talker.silenced = true;
                return Ensured::Success(false);
            }
        }
    }

    // 소리 장치가 없거나 재생이 바로 끝나는 동안 묶음마다 새로 시작하지 않는다.
    if (talker.lastPlay != 0 && ElapsedSince(talker.lastPlay, now) < RetryPlaybackNanoseconds) {
        return Ensured::Success(true);
    }

    talker.lastPlay = now;
    if (const audio::AudioOutputDevice* device = audio_->Device()) {
        const audio::AudioOutputFormat& format = device->Info().format;
        if (format.sampleRate != 0) {
            talker.receiver->SetPlaybackBurst(
                static_cast<uint32>(static_cast<uint64>(format.callbackFrames) *
                                    voicechat::VoiceSampleRate / format.sampleRate));
        }
    }

    auto played = StartPlayback(talker);
    if (!played) {
        if (played.Error() == ErrorCode::NotFound) {
            // 자리가 없는 사람은 내지 않는다(voice.unplaced).
            talker.lastPlay = 0;
            return Ensured::Success(false);
        }

        Log::Warning(LogEngineAudio, "Voice playback could not be started ({Error})",
                     ErrorCodeName(played.Error()));
        return Ensured::Failure(played.Error());
    }

    talker.playback = played.Value();
    talker.heard = false;
    talker.ownPlayback = true;
    return Ensured::Success(true);
}

Result<PlaybackHandle> VoiceChatSubsystem::StartPlayback(Talker& talker) noexcept {
    using Played = Result<PlaybackHandle>;
    // 묶음을 넣기 전에 앞 재생의 권한을 거둔다. 지금부터 온 묶음은 새 재생이 낸다.
    talker.receiver->BeginPlayback();
    const float volume = TalkerVolume(talker.id);
    if (const Place* place = FindPlace(talker.id)) {
        const auto started = place->world->With<VoiceTalkerComponent>(
            place->component, [&](VoiceTalkerComponent& component) noexcept {
                return component.StartVoice(talker.sound, volume);
            });
        if (started) {
            talker.placeVolume = started.Value().volume;
            return Played::Success(started.Value().playback);
        }

        if (started.Error() != ErrorCode::NotFound && started.Error() != ErrorCode::StaleHandle) {
            return Played::Failure(started.Error());
        }
    }

    if (unplaced_ == UnplacedVoice::Silent) {
        return Played::Failure(ErrorCode::NotFound);
    }

    talker.placeVolume = 1.0f;
    PlayOptions options;
    options.volume = volume;
    options.remainActiveIfDropped = true;
    options.suppressSubtitles = true;
    return audio_->Play2D(talker.sound, Move(options));
}

void VoiceChatSubsystem::StopPlayback(Talker& talker) noexcept {
    if (talker.playback.IsValid()) {
        (void)audio_->Stop(talker.playback);
        talker.playback = {};
    }

    talker.heard = false;
    // 스스로 멈춘 것이므로 다음 말은 기다리지 않고 시작한다.
    talker.lastPlay = 0;
}

void VoiceChatSubsystem::UpdateTalkers(uint64 now) noexcept {
    for (usize index = talkers_.Size(); index-- != 0;) {
        Talker& talker = talkers_[index];
        talker.receiver->Update(now);
        const bool talking = talker.receiver->IsTalking(now);
        if (talking != talker.talking) {
            talker.talking = talking;
            QueueTalkEvent(talker.id, talking);
        }

        talker.heard = talker.heard || (talker.playback.IsValid() &&
                                        audio_->Status(talker.playback) == PlaybackStatus::Playing);
        const uint64 quiet = ElapsedSince(talker.lastPacket, now);
        if (!talking && quiet >= ForgetNanoseconds) {
            RemoveTalker(index);
        } else if (!talking && quiet >= IdlePlaybackNanoseconds && talker.playback.IsValid()) {
            StopPlayback(talker);
        }
    }

    // callback이 사람을 지우면 알림이 늘 수 있으므로 복사해 두고 부른다.
    for (usize index = 0; index < events_.Size(); ++index) {
        const VoiceTalkEvent event = events_[index];
        if (callback_) {
            callback_(event);
        }

        NotifyPlace(event.talker, event.talking);
    }

    events_.Clear();
}

void VoiceChatSubsystem::QueueTalkEvent(VoiceTalkerId id, bool talking) noexcept {
    if (!events_.TryPushBack(VoiceTalkEvent{id, talking})) {
        Log::Warning(LogEngineAudio, "Voice talk event was dropped: out of memory");
    }
}

VoiceChatSubsystem::Talker* VoiceChatSubsystem::FindTalker(VoiceTalkerId id) noexcept {
    return const_cast<Talker*>(static_cast<const VoiceChatSubsystem*>(this)->FindTalker(id));
}

const VoiceChatSubsystem::Talker* VoiceChatSubsystem::FindTalker(VoiceTalkerId id) const noexcept {
    for (const Talker& talker : talkers_) {
        if (talker.id == id) {
            return &talker;
        }
    }

    return nullptr;
}

Result<VoiceChatSubsystem::Talker*> VoiceChatSubsystem::AddTalker(VoiceTalkerId id,
                                                                  uint64 now) noexcept {
    using Added = Result<Talker*>;
    if (talkers_.Size() >= MaxVoiceTalkers) {
        // 가장 오래 조용한 사람의 자리를 쓴다. 모두 말하고 있으면 거절한다.
        usize quietest = talkers_.Size();
        for (usize index = 0; index < talkers_.Size(); ++index) {
            if (!IsSpeaking(talkers_[index], now) &&
                (quietest == talkers_.Size() ||
                 talkers_[index].lastPacket < talkers_[quietest].lastPacket)) {
                quietest = index;
            }
        }

        if (quietest == talkers_.Size()) {
            return Added::Failure(ErrorCode::CapacityExceeded);
        }

        RemoveTalker(quietest);
    }

    auto decoder = codecs_->CreateDecoder(allocator_);
    if (!decoder) {
        return Added::Failure(decoder.Error());
    }

    auto receiver =
        voicechat::VoiceReceiver::TryCreate(allocator_, Move(decoder.Value()), receiverSettings_);
    if (!receiver) {
        return Added::Failure(receiver.Error());
    }

    auto factory = SharedPtr<VoiceGeneratorFactory>::TryMake(allocator_, receiver.Value());
    if (!factory) {
        return Added::Failure(factory.Error());
    }

    SoundPlayable playable;
    playable.generator = SharedPtr<SoundGeneratorFactory>(Move(factory.Value()));
    // 들리지 않는 동안에도 수신기가 흘러가야 다시 들릴 때 지금 말이 나온다.
    playable.virtualizationMode = SoundVirtualizationMode::PlayWhenSilent;
    // 자리에서 낼 때 컴포넌트에 감쇠가 없으면 쓴다. 감쇠가 없으면 위치가 있어도 2D로 난다.
    playable.attenuation = SoundAttenuation{};
    auto sound = SoundSourceRef::TryCreate(allocator_, playable);
    if (!sound) {
        return Added::Failure(sound.Error());
    }

    Talker talker;
    talker.id = id;
    talker.receiver = Move(receiver.Value());
    talker.sound = Move(sound.Value());
    talker.lastPacket = now;
    if (auto pushed = talkers_.TryPushBack(Move(talker)); !pushed) {
        return Added::Failure(pushed.Error());
    }

    return Added::Success(&talkers_.Last());
}

void VoiceChatSubsystem::RemoveTalker(usize index) noexcept {
    if (talkers_[index].talking) {
        QueueTalkEvent(talkers_[index].id, false);
    }

    StopPlayback(talkers_[index]);
    (void)talkers_.TryRemoveAt(index);
}

void VoiceChatSubsystem::ForgetTalker(VoiceTalkerId id) noexcept {
    for (usize index = 0; index < talkers_.Size(); ++index) {
        if (talkers_[index].id == id) {
            RemoveTalker(index);
            break;
        }
    }

    for (usize index = 0; index < preferences_.Size(); ++index) {
        if (preferences_[index].id == id) {
            (void)preferences_.TryRemoveAt(index);
            break;
        }
    }
}

const VoiceChatSubsystem::Preference*
VoiceChatSubsystem::FindPreference(VoiceTalkerId id) const noexcept {
    for (const Preference& preference : preferences_) {
        if (preference.id == id) {
            return &preference;
        }
    }

    return nullptr;
}

Result<VoiceChatSubsystem::Preference*>
VoiceChatSubsystem::EditPreference(VoiceTalkerId id) noexcept {
    using Edited = Result<Preference*>;
    if (id == 0) {
        return Edited::Failure(ErrorCode::InvalidArgument);
    }

    for (Preference& preference : preferences_) {
        if (preference.id == id) {
            return Edited::Success(&preference);
        }
    }

    Preference preference;
    preference.id = id;
    if (auto pushed = preferences_.TryPushBack(preference); !pushed) {
        return Edited::Failure(pushed.Error());
    }

    return Edited::Success(&preferences_.Last());
}

Result<void> VoiceChatSubsystem::SetTalkerMuted(VoiceTalkerId id, bool muted) noexcept {
    auto preference = EditPreference(id);
    if (!preference) {
        return Result<void>::Failure(preference.Error());
    }

    preference.Value()->muted = muted;
    if (Talker* talker = FindTalker(id); muted && talker != nullptr) {
        StopPlayback(*talker);
    }

    return Result<void>::Success();
}

bool VoiceChatSubsystem::IsTalkerMuted(VoiceTalkerId id) const noexcept {
    const Preference* preference = FindPreference(id);
    return preference != nullptr && preference->muted;
}

Result<void> VoiceChatSubsystem::SetTalkerVolume(VoiceTalkerId id, float volume) noexcept {
    if (!math::IsFinite(volume) || volume < 0.0f || volume > MaxVoiceTalkerVolume) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto preference = EditPreference(id);
    if (!preference) {
        return Result<void>::Failure(preference.Error());
    }

    preference.Value()->volume = volume;
    if (Talker* talker = FindTalker(id); talker != nullptr && talker->playback.IsValid()) {
        return audio_->SetParameter(talker->playback, PlaybackParameter::Volume,
                                    math::Min(volume * talker->placeVolume, audio::MaxVoiceGain));
    }

    return Result<void>::Success();
}

float VoiceChatSubsystem::TalkerVolume(VoiceTalkerId id) const noexcept {
    const Preference* preference = FindPreference(id);
    return preference != nullptr ? preference->volume : 1.0f;
}

const VoiceChatSubsystem::Place* VoiceChatSubsystem::FindPlace(VoiceTalkerId id) const noexcept {
    for (const Place& place : places_) {
        if (place.id == id) {
            return &place;
        }
    }

    return nullptr;
}

Result<void> VoiceChatSubsystem::SetTalkerPlace(VoiceTalkerId id, World& world,
                                                ObjectHandle component) noexcept {
    if (id == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 정리한 뒤에 켜지는 컴포넌트는 남기지 않는다.
    if (audio_ == nullptr) {
        return Result<void>::Success();
    }

    Place previous;
    if (const Place* current = FindPlace(id)) {
        if (current->world == &world && current->component == component) {
            return Result<void>::Success();
        }

        previous = *current;
        *const_cast<Place*>(current) = Place{id, &world, component};
    } else if (auto pushed = places_.TryPushBack(Place{id, &world, component}); !pushed) {
        return pushed;
    }

    bool talking = false;
    if (Talker* talker = FindTalker(id)) {
        talking = talker->talking;
        // 자리를 잃어 내지 않던 말도 여기서 이어 낸다.
        talker->silenced = false;
        // 음소거한 사람은 재생이 없다(SetTalkerMuted).
        const bool resume = talker->playback.IsValid() && talker->receiver->IsTalking(clock_());
        StopPlayback(*talker);
        if (resume) {
            (void)EnsurePlayback(*talker, clock_());
        }
    }

    // 알림은 컴포넌트를 파괴하거나 자리를 바꿀 수 있으므로 끝에 한다. 진 쪽의 끝은 사람이 이미
    // 지워졌어도 알린다. 기다리던 끝 알림은 이제 새 자리로 가기 때문이다.
    if (previous.world != nullptr) {
        (void)previous.world->With<VoiceTalkerComponent>(
            previous.component,
            [](VoiceTalkerComponent& loser) noexcept { loser.NotifyTalking(false); });
    }

    if (talking) {
        NotifyPlace(id, true);
    }

    return Result<void>::Success();
}

void VoiceChatSubsystem::ClearTalkerPlace(VoiceTalkerId id, ObjectHandle component) noexcept {
    for (usize index = 0; index < places_.Size(); ++index) {
        if (places_[index].id != id || places_[index].component != component) {
            continue;
        }

        (void)places_.TryRemoveAt(index);
        if (Talker* talker = FindTalker(id)) {
            // 멀리서 작게 들리던 말이 2D로 크게 바뀌지 않게, 이 말은 더 내지 않는다.
            talker->silenced = IsSpeaking(*talker, clock_());
            StopPlayback(*talker);
        }

        return;
    }
}

void VoiceChatSubsystem::NotifyPlace(VoiceTalkerId id, bool talking) noexcept {
    if (const Place* found = FindPlace(id)) {
        const Place place = *found;
        (void)place.world->With<VoiceTalkerComponent>(
            place.component, [talking](VoiceTalkerComponent& component) noexcept {
                component.NotifyTalking(talking);
            });
    }
}

bool VoiceChatSubsystem::IsTalkerTalking(VoiceTalkerId id) const noexcept {
    const Talker* talker = FindTalker(id);
    return talker != nullptr && !IsTalkerMuted(id) && talker->receiver->IsTalking(clock_());
}

float VoiceChatSubsystem::TalkerLevel(VoiceTalkerId id) const noexcept {
    return IsTalkerTalking(id) ? FindTalker(id)->receiver->Level() : 0.0f;
}

void VoiceChatSubsystem::SetTalkCallback(VoiceTalkCallback callback) noexcept {
    callback_ = Move(callback);
}

Result<void> VoiceChatSubsystem::Describe(StringBuilderBase& out) const noexcept {
    const voicechat::VoiceSenderStats sent =
        sender_ ? sender_->Stats() : voicechat::VoiceSenderStats{};
    (void)out.TryAppendFormat(
        "voice input={} muted={} talking={} level={:.3f} bitrate={} packets={} talks={} "
        "dropped={} errors={} loopback={}\n",
        VoiceInputStateName(inputState_), muted_, IsTalking(), LocalLevel(), bitrate_, sent.packets,
        sent.talks, sent.droppedFrames, sent.encodeErrors, loopback_);
    (void)out.TryAppendFormat("voice talkers={} muted={} refused={} malformed={} failed={} "
                              "unheard={} placed={}\n",
                              static_cast<uint32>(talkers_.Size()), stats_.muted, stats_.refused,
                              stats_.malformed, stats_.failed, stats_.unheard,
                              static_cast<uint32>(places_.Size()));
    for (const Talker& talker : talkers_) {
        const voicechat::VoiceReceiverStats stats = talker.receiver->Stats();
        (void)out.TryAppendFormat(
            "[{}] talking={} muted={} volume={:.2f} level={:.3f} buffered={}ms target={}ms "
            "received={} late={} duplicate={} overflow={} notRendered={} decoded={} recovered={} "
            "concealed={} starved={} skipped={} restarted={}\n",
            talker.id, IsTalkerTalking(talker.id), IsTalkerMuted(talker.id),
            TalkerVolume(talker.id), TalkerLevel(talker.id), stats.bufferedMilliseconds,
            stats.targetMilliseconds, stats.received, stats.late, stats.duplicate, stats.overflow,
            stats.notRendered, stats.decoded, stats.recovered, stats.concealed, stats.starved,
            stats.skipped, stats.restarted);
    }

    return Result<void>::Success();
}

EngineSubsystemType VoiceChatSubsystemType() noexcept {
    static const SubsystemKey Dependencies[] = {SubsystemKeyOf<AudioEngineSubsystem>()};
    EngineSubsystemType type;
    type.key = SubsystemKeyOf<VoiceChatSubsystem>();
    type.name = "VoiceChat";
    type.dependencies = Dependencies;
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<EngineSubsystem>> {
        auto created = UniquePtr<VoiceChatSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<EngineSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<EngineSubsystem>>::Success(
            UniquePtr<EngineSubsystem>(Move(created.Value())));
    };
    return type;
}

} // namespace rocks
