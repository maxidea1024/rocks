#include <Audio/AudioCaptureStream.h>

#include <Audio/AudioFormat.h>
#include <Audio/AudioLog.h>
#include <Audio/AudioMixerTypes.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Memory.h>

// 마이크 입력 stream·생성기·reader다(Docs/Design/AudioSystem 3.57.45.3·3.57.45.4절).
namespace rocks::audio {

using platform::MemoryOrder;

namespace {

bool IsValidRequest(const AudioCaptureRequest& request) noexcept {
    if (!IsSupportedClipChannelCount(request.channels)) {
        return false;
    }

    return request.sampleRate == 0 ||
           (request.sampleRate >= MinClipSampleRate && request.sampleRate <= MaxClipSampleRate);
}

bool IsValidOptions(const AudioCaptureOptions& options) noexcept {
    return options.ringMilliseconds >= MinCaptureRingMilliseconds &&
           options.ringMilliseconds <= MaxCaptureRingMilliseconds &&
           options.jitterFrames <= MaxCaptureJitterFrames;
}

// 링 용량이다(3.57.45.3절): rate × ms와 jitter·drift 불변식이 요구하는 값 중 큰 쪽.
uint32 RingCapacity(const AudioCaptureFormat& format, const AudioCaptureOptions& options) noexcept {
    const uint64 timed = uint64{format.sampleRate} * options.ringMilliseconds / 1000;
    const uint32 period =
        format.callbackFrames > CaptureChunkFrames ? format.callbackFrames : CaptureChunkFrames;
    const uint64 invariant =
        2 * (uint64{options.jitterFrames} + period) + MaxBlockFrames + CaptureChunkFrames;
    const uint64 capacity = timed > invariant ? timed : invariant;
    return capacity > StreamRingMaxFrames ? StreamRingMaxFrames : static_cast<uint32>(capacity);
}

void ZeroTail(const PlanarView& out, uint32 from) noexcept {
    if (from >= out.frameCount) {
        return;
    }

    for (uint32 channel = 0; channel < out.channelCount; ++channel) {
        platform::MemoryZero(out.channels[channel] + from,
                             static_cast<usize>(out.frameCount - from) * sizeof(float));
    }
}

} // namespace

const char* AudioCaptureStateName(AudioCaptureState state) noexcept {
    switch (state) {
    case AudioCaptureState::Running:
        return "Running";
    case AudioCaptureState::Stopped:
        return "Stopped";
    case AudioCaptureState::Lost:
        return "Lost";
    case AudioCaptureState::Closed:
        return "Closed";
    }

    return "Unknown";
}

// stream을 읽는 생성기다(재생 하나 — 3.57.45.4절). AudioRT에서 돈다(무할당·무잠금).
class AudioCaptureStream::Generator final : public AudioGenerator {
public:
    explicit Generator(SharedPtr<AudioCaptureStream> stream) noexcept : stream_(Move(stream)) {
    }

    ~Generator() override {
        stream_->ReleaseConsumer();
    }

    Generator(const Generator&) = delete;
    Generator& operator=(const Generator&) = delete;

    uint32 Channels() const noexcept override {
        return stream_->format_.channels;
    }

    uint32 SampleRate() const noexcept override {
        return stream_->format_.sampleRate;
    }

    void Generate(const PlanarView& out) noexcept override {
        AudioCaptureStream& stream = *stream_;
        const uint32 frames = out.frameCount;
        // 장치가 돌지 않으면 링이 채워지지 않는다. 계수 없이 0을 내고, 다시 돌면 jitter부터 모은다.
        if (stream.State() != AudioCaptureState::Running) {
            ZeroTail(out, 0);
            priming_ = true;
            return;
        }

        AudioSignalPatchRing& ring = *stream.ring_;
        const uint32 target = stream.jitter_ + frames;
        uint32 available = ring.AvailableFrames();
        if (priming_) {
            // 시작 지연이다(굶음이 아니다). jitter + B가 모이면 그만 남기고 읽기 시작한다.
            if (available < target) {
                ZeroTail(out, 0);
                return;
            }

            (void)ring.Discard(available - target);
            available = target;
            priming_ = false;
        } else if (available > target + stream.SlackFrames()) {
            // capture 장치가 출력보다 빨라 쌓인 지연을 jitter + B로 줄인다.
            const uint32 discarded = ring.Discard(available - target);
            (void)stream.driftDiscardFrames_.FetchAdd<MemoryOrder::Relaxed>(discarded);
        }

        const uint32 got = ring.Read(out.channels, out.channelCount, frames);
        if (got < frames) {
            ZeroTail(out, got);
            (void)stream.underrunFrames_.FetchAdd<MemoryOrder::Relaxed>(frames - got);
            priming_ = true;
        }
    }

    uint64 EndFrame() const noexcept override {
        return NoGeneratorEndFrame;
    }

    void Reset() noexcept override {
        AudioSignalPatchRing& ring = *stream_->ring_;
        (void)ring.Discard(ring.AvailableFrames());
        priming_ = true;
    }

private:
    SharedPtr<AudioCaptureStream> stream_;
    bool priming_ = true;
};

Result<SharedPtr<AudioCaptureStream>>
AudioCaptureStream::TryOpen(const AudioCaptureRequest& request,
                            UniquePtr<AudioCaptureBackend> backend,
                            const AudioCapturePermissionApi& permission,
                            const AudioCaptureOptions& options, Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<AudioCaptureStream>>;
    if (!backend || !IsValidRequest(request) || !IsValidOptions(options)) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    // 런타임 권한 창이 있는 플랫폼은 열기 전에 판정한다. 권한 없이 열면 무음을 주는 플랫폼이 있어
    // 조용한 무음 대신 이유를 돌려준다. 묵시 요청은 하지 않는다(창은 게임이 고른 때에 뜬다).
    if (permission.runtimePrompt && !permission.IsValid()) {
        // 계약 위반이다(런타임 권한 창이 있다면서 판정 함수가 없다). 판정 없이 열지 않는다.
        Log::Warning(LogAudio, "Audio capture was not opened: the permission API claims a runtime "
                               "prompt but has no query or request function");
        return Made::Failure(ErrorCode::Unsupported);
    }

    if (permission.runtimePrompt) {
        const AudioCapturePermission state = permission.Query();
        if (state == AudioCapturePermission::NotDetermined ||
            state == AudioCapturePermission::Pending) {
            Log::Warning(LogAudio,
                         "Audio capture was not opened: microphone permission is {State} "
                         "(request it before opening)",
                         AudioCapturePermissionName(state));
            return Made::Failure(ErrorCode::NotReady);
        }

        if (state == AudioCapturePermission::Denied) {
            Log::Warning(LogAudio,
                         "Audio capture was not opened: microphone permission was denied");
            return Made::Failure(ErrorCode::PermissionDenied);
        }
    }

    auto made = SharedPtr<AudioCaptureStream>::TryMake(allocator, ConstructKey{}, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    AudioCaptureStream& stream = *made.Value();
    auto opened = backend->Open(request, stream);
    // 이름은 Open 뒤에 복사한다(miniaudio backend는 Open 뒤에야 실제 OS backend 이름을 안다).
    const char* name = backend->Name();
    usize length = 0;
    for (; name != nullptr && name[length] != '\0' && length + 1 < sizeof(stream.backendName_);
         ++length) {
        stream.backendName_[length] = name[length];
    }

    if (!opened) {
        if (opened.Error() == ErrorCode::PermissionDenied) {
            Log::Warning(
                LogAudio,
                "Audio capture was not opened: the OS denied microphone access ({Backend}, "
                "native {Native}) — check the system privacy settings",
                stream.backendName_, backend->LastNativeError());
        } else {
            Log::Warning(LogAudio,
                         "Audio capture was not opened: {Backend} could not open the device "
                         "({Error}, native {Native})",
                         stream.backendName_, ErrorCodeName(opened.Error()),
                         backend->LastNativeError());
        }

        return Made::Failure(opened.Error());
    }

    const AudioCaptureFormat format = opened.Value();
    // 협상 주기는 1초 이하여야 한다(링 용량 불변식 — 3.57.45.3절). 더 크면 링을 과하게 잡지 않고
    // 거부한다.
    if (format.callbackFrames > format.sampleRate) {
        Log::Warning(LogAudio,
                     "Audio capture was not opened: {Backend} negotiated a callback period of "
                     "{Frames} frames at {Rate} Hz (more than one second)",
                     stream.backendName_, format.callbackFrames, format.sampleRate);
        backend->Close();
        return Made::Failure(ErrorCode::Unsupported);
    }

    if (format.channels != request.channels || format.sampleRate < MinClipSampleRate ||
        format.sampleRate > MaxClipSampleRate) {
        Log::Warning(LogAudio,
                     "Audio capture was not opened: {Backend} negotiated {Channels} channels at "
                     "{Rate} Hz (requested {Requested} channels, rate must be {Min}-{Max} Hz)",
                     stream.backendName_, format.channels, format.sampleRate, request.channels,
                     MinClipSampleRate, MaxClipSampleRate);
        backend->Close();
        return Made::Failure(ErrorCode::Unsupported);
    }

    stream.format_ = format;
    stream.jitter_ = options.jitterFrames;
    stream.capacity_ = RingCapacity(format, options);
    auto ring = AudioSignalPatchRing::TryCreate(allocator, format.channels, stream.capacity_);
    if (!ring) {
        backend->Close();
        return Made::Failure(ring.Error());
    }

    if (!stream.scratch_.TryResize(static_cast<usize>(CaptureChunkFrames) * format.channels)) {
        backend->Close();
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    stream.ring_ = Move(ring.Value());
    stream.backend_ = Move(backend);
    stream.SetState(AudioCaptureState::Stopped);
    if (auto started = stream.Start(); !started) {
        stream.Shutdown();
        return Made::Failure(started.Error());
    }

    return Made::Success(Move(made.Value()));
}

AudioCaptureStream::AudioCaptureStream(ConstructKey, Allocator& allocator) noexcept
    : scratch_(allocator) {
}

AudioCaptureStream::~AudioCaptureStream() noexcept {
    Shutdown();
}

AudioCaptureStats AudioCaptureStream::Stats() const noexcept {
    AudioCaptureStats stats;
    stats.capturedFrames = capturedFrames_.Load<MemoryOrder::Relaxed>();
    stats.overrunFrames = overrunFrames_.Load<MemoryOrder::Relaxed>();
    stats.idleDroppedFrames = idleDroppedFrames_.Load<MemoryOrder::Relaxed>();
    stats.underrunFrames = underrunFrames_.Load<MemoryOrder::Relaxed>();
    stats.driftDiscardFrames = driftDiscardFrames_.Load<MemoryOrder::Relaxed>();
    stats.nonFiniteSamples = nonFiniteSamples_.Load<MemoryOrder::Relaxed>();
    stats.bufferedFrames = ring_ ? ring_->AvailableFrames() : 0;
    stats.maxCallbackFrames = maxCallbackFrames_.Load<MemoryOrder::Relaxed>();
    return stats;
}

Result<void> AudioCaptureStream::Start() noexcept {
    if (State() != AudioCaptureState::Stopped) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 콜백이 Running을 보기 전에 상태를 바꾼다(첫 콜백이 Start 안에서 올 수 있다).
    SetState(AudioCaptureState::Running);
    return suspended_ ? Result<void>::Success() : StartBackend();
}

Result<void> AudioCaptureStream::Stop() noexcept {
    if (State() != AudioCaptureState::Running) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // backend 계약상 Stop은 실패해도 돌아오면 콜백이 없다(OS 스트림이 돌아도 gate가 막는다). 그래서
    // 상태는 Stopped로 두고 실패만 알린다.
    auto stopped = suspended_ ? Result<void>::Success() : StopBackend();
    SetState(AudioCaptureState::Stopped);
    return stopped;
}

void AudioCaptureStream::SetSuspended(bool suspended) noexcept {
    if (suspended_ == suspended) {
        return;
    }

    suspended_ = suspended;
    if (State() != AudioCaptureState::Running) {
        return;
    }

    // 실패는 아래 함수가 알렸다.
    if (suspended) {
        (void)StopBackend();
    } else {
        (void)StartBackend();
    }
}

Result<void> AudioCaptureStream::StartBackend() noexcept {
    auto started = backend_->Start();
    if (!started) {
        SetState(AudioCaptureState::Stopped);
        Log::Warning(LogAudio,
                     "Audio capture could not start ({Backend}: {Error}, native {Native})",
                     backendName_, ErrorCodeName(started.Error()), backend_->LastNativeError());
    }

    return started;
}

Result<void> AudioCaptureStream::StopBackend() noexcept {
    auto stopped = backend_->Stop();
    if (!stopped) {
        Log::Warning(LogAudio,
                     "Audio capture did not stop cleanly ({Backend}: {Error}, native {Native})",
                     backendName_, ErrorCodeName(stopped.Error()), backend_->LastNativeError());
    }

    return stopped;
}

void AudioCaptureStream::Shutdown() noexcept {
    if (backend_) {
        backend_->Close();
        backend_.Reset();
    }

    SetState(AudioCaptureState::Closed);
}

uint32 AudioCaptureStream::Update() noexcept {
    if (!backend_) {
        return 0;
    }

    const uint32 events = backend_->PollDeviceEvents();
    if ((events & AudioDeviceEventLost) != 0 && State() != AudioCaptureState::Closed) {
        SetState(AudioCaptureState::Lost);
        if (!lostWarned_) {
            lostWarned_ = true;
            Log::Warning(LogAudio,
                         "Audio capture device was lost ({Backend}); close and reopen the capture",
                         backendName_);
        }
    }

    return events;
}

uint32 AudioCaptureStream::SlackFrames() const noexcept {
    const uint32 observed = maxCallbackFrames_.Load<MemoryOrder::Relaxed>();
    const uint32 wanted = jitter_ > observed ? jitter_ : observed;
    // TryOpen의 용량 식이 이 차를 jitter 이상으로 지킨다.
    const uint32 limit = capacity_ - jitter_ - MaxBlockFrames - CaptureChunkFrames;
    return wanted < limit ? wanted : limit;
}

Result<UniquePtr<AudioGenerator>>
AudioCaptureStream::CreateGenerator(Allocator& allocator) noexcept {
    using Made = Result<UniquePtr<AudioGenerator>>;
    if (State() == AudioCaptureState::Closed) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    SharedPtr<AudioCaptureStream> self = SharedFromThis();
    ROCKS_ASSERT(self);
    if (!TryAcquireConsumer(Consumer::Generator)) {
        return Made::Failure(ErrorCode::Busy);
    }

    auto made = UniquePtr<Generator>::TryMake(allocator, Move(self));
    if (!made) {
        ReleaseConsumer();
        return Made::Failure(made.Error());
    }

    return Made::Success(UniquePtr<AudioGenerator>(Move(made.Value())));
}

Result<UniquePtr<AudioCaptureReader>>
AudioCaptureStream::AcquireReader(Allocator& allocator) noexcept {
    using Made = Result<UniquePtr<AudioCaptureReader>>;
    if (State() == AudioCaptureState::Closed) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    SharedPtr<AudioCaptureStream> self = SharedFromThis();
    ROCKS_ASSERT(self);
    if (!TryAcquireConsumer(Consumer::Reader)) {
        return Made::Failure(ErrorCode::Busy);
    }

    auto made = UniquePtr<AudioCaptureReader>::TryMake(allocator, ConstructKey{}, Move(self));
    if (!made) {
        ReleaseConsumer();
        return Made::Failure(made.Error());
    }

    // 앞 소비자가 남긴 묵은 PCM을 버린다(이 reader가 이제 읽는 쪽이다).
    (void)ring_->Discard(ring_->AvailableFrames());
    return Made::Success(Move(made.Value()));
}

void AudioCaptureStream::Captured(const AudioCaptureView& view) noexcept {
    ROCKS_ASSERT(view.channels == format_.channels && (view.data != nullptr || view.frames == 0));
    if (view.channels != format_.channels || view.data == nullptr) {
        return;
    }

    (void)maxCallbackFrames_.FetchMax<MemoryOrder::Relaxed>(view.frames);
    (void)capturedFrames_.FetchAdd<MemoryOrder::Relaxed>(view.frames);
    const uint32 channels = format_.channels;
    uint64 nonFinite = 0;
    for (uint32 offset = 0; offset < view.frames; offset += CaptureChunkFrames) {
        const uint32 remaining = view.frames - offset;
        const uint32 frames = remaining < CaptureChunkFrames ? remaining : CaptureChunkFrames;
        const float* source = view.data + static_cast<usize>(offset) * channels;
        float* target = scratch_.Data();
        const usize samples = static_cast<usize>(frames) * channels;
        // 비유한 표본은 믹서 필터 상태를 영구히 망가뜨리므로 0으로 바꾼다(마이크 입력은 손상
        // 데이터가 아니라 장치 값이라 stream을 끝내지 않는다).
        for (usize index = 0; index < samples; ++index) {
            const float sample = source[index];
            if (math::IsFinite(sample)) {
                target[index] = sample;
            } else {
                target[index] = 0.0f;
                ++nonFinite;
            }
        }

        if (!ring_->WriteInterleaved(target, channels, frames)) {
            const bool consuming =
                consumer_.Load<MemoryOrder::Relaxed>() != static_cast<uint32>(Consumer::None);
            (void)(consuming ? overrunFrames_ : idleDroppedFrames_)
                .FetchAdd<MemoryOrder::Relaxed>(frames);
        }
    }

    if (nonFinite != 0) {
        (void)nonFiniteSamples_.FetchAdd<MemoryOrder::Relaxed>(nonFinite);
    }
}

bool AudioCaptureStream::TryAcquireConsumer(Consumer kind) noexcept {
    uint32 expected = static_cast<uint32>(Consumer::None);
    return consumer_.CompareExchangeStrong<MemoryOrder::AcquireRelease, MemoryOrder::Acquire>(
        expected, static_cast<uint32>(kind));
}

void AudioCaptureStream::ReleaseConsumer() noexcept {
    // 다음 소비자가 링 읽기 위치(plain)를 이어받으므로 release로 놓는다.
    consumer_.Store<MemoryOrder::Release>(static_cast<uint32>(Consumer::None));
}

void AudioCaptureStream::SetState(AudioCaptureState state) noexcept {
    state_.Store<MemoryOrder::Release>(static_cast<uint32>(state));
}

AudioCaptureReader::AudioCaptureReader(AudioCaptureStream::ConstructKey,
                                       SharedPtr<AudioCaptureStream> stream) noexcept
    : stream_(Move(stream)) {
}

AudioCaptureReader::~AudioCaptureReader() noexcept {
    stream_->ReleaseConsumer();
}

uint32 AudioCaptureReader::AvailableFrames() const noexcept {
    if (stream_->State() == AudioCaptureState::Closed) {
        return 0;
    }

    return stream_->ring_->AvailableFrames();
}

uint32 AudioCaptureReader::Read(const PlanarView& out) noexcept {
    if (stream_->State() == AudioCaptureState::Closed) {
        return 0;
    }

    return stream_->ring_->Read(out.channels, out.channelCount, out.frameCount);
}

} // namespace rocks::audio
