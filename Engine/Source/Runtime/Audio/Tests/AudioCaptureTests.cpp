#include <Audio/AudioCaptureStream.h>
#include <Audio/AudioMixerTypes.h>
#include <Audio/AudioSignalPatchRing.h>
#include <Audio/NullAudioCapture.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

#include <string.h>

// AU10f8a 마이크 입력 시험이다(Docs/Design/AudioSystem 3.57.45절): 열기 형식·링 용량 불변식, 인자
// 검사, 권한 판정(runtimePrompt 참·거짓)과 권한 상태 기계, backend 오류 전달, 협상 불일치, 조각
// 나눔·비유한 0, 소비자 유무별 버림, 생성기 Priming·drift 버림·모자람, Reset, 소비자 하나(Busy·
// 인계 때 묵은 PCM 버림), Stop·Start·Shutdown, 장치 사라짐, 링 interleaved 쓰기 감김.
// capture 스레드 노릇은 시험 스레드가 Push로 하고, 생성기는 직접 Generate한다.
using namespace rocks;
namespace audio_capture_tests_file {

using namespace rocks::audio;

namespace {

constexpr uint32 TestRate = 16000;
constexpr uint32 Block = 128;
constexpr uint32 Jitter = 256;
constexpr uint32 SmallPush = 100;
constexpr uint32 MaxTestFrames = 4096;

AudioCaptureRequest MonoRequest() noexcept {
    AudioCaptureRequest request;
    request.sampleRate = TestRate;
    request.channels = 1;
    request.callbackFrames = 160;
    return request;
}

AudioCaptureOptions SmallJitter() noexcept {
    AudioCaptureOptions options;
    options.jitterFrames = Jitter;
    return options;
}

// Null 권한·호스트·registry 묶음이다. 권한은 기본 Granted다.
struct Rig {
    SystemAllocator allocator;
    NullAudioCapturePermission permission;
    NullAudioCaptureHost host{permission};
    AudioCaptureBackendRegistry registry;

    explicit Rig(bool runtimePrompt = true) noexcept {
        permission.SetRuntimePrompt(runtimePrompt);
        permission.SetState(AudioCapturePermission::Granted);
        host.Register(registry);
    }

    Result<SharedPtr<AudioCaptureStream>>
    Open(const AudioCaptureRequest& request = MonoRequest(),
         const AudioCaptureOptions& options = SmallJitter()) noexcept {
        auto backend = registry.Factory().Create(allocator);
        if (!backend) {
            platform::Fatal("Null capture backend was not created");
        }

        return AudioCaptureStream::TryOpen(request, Move(backend.Value()), registry.Permission(),
                                           options, allocator);
    }

    SharedPtr<AudioCaptureStream>
    OpenOrDie(const AudioCaptureRequest& request = MonoRequest(),
              const AudioCaptureOptions& options = SmallJitter()) noexcept {
        auto opened = Open(request, options);
        if (!opened) {
            platform::Fatal("Null capture stream was not opened");
        }

        return Move(opened.Value());
    }
};

// 0, 1, 2, …(frame 번호 + start)를 낸다(mono).
struct Ramp {
    float samples[MaxTestFrames];

    void Fill(uint32 start, uint32 frames) noexcept {
        for (uint32 frame = 0; frame < frames; ++frame) {
            samples[frame] = static_cast<float>(start + frame);
        }
    }
};

// mono 블록 출력이다.
struct MonoBlock {
    float samples[MaxTestFrames];
    PlanarView view;

    explicit MonoBlock(uint32 frames) noexcept {
        for (float& sample : samples) {
            sample = -1.0f;
        }

        view.channels[0] = samples;
        view.channelCount = 1;
        view.frameCount = frames;
    }
};

bool AllZero(const MonoBlock& block) noexcept {
    for (uint32 frame = 0; frame < block.view.frameCount; ++frame) {
        if (block.samples[frame] != 0.0f) {
            return false;
        }
    }

    return true;
}

UniquePtr<AudioGenerator> MakeGenerator(AudioCaptureStream& stream, Allocator& allocator) noexcept {
    auto made = stream.CreateGenerator(allocator);
    if (!made) {
        platform::Fatal("Capture generator was not created");
    }

    return Move(made.Value());
}

// 늘 요청보다 채널 하나를 더 협상하는 backend다(협상 불일치 시험).
class WrongChannelsBackend final : public AudioCaptureBackend {
public:
    Result<AudioCaptureFormat> Open(const AudioCaptureRequest& request,
                                    AudioCaptureCallback&) noexcept override {
        AudioCaptureFormat format;
        format.sampleRate = TestRate;
        format.channels = request.channels + 1;
        format.callbackFrames = 160;
        return Result<AudioCaptureFormat>::Success(format);
    }

    Result<void> Start() noexcept override {
        return Result<void>::Success();
    }

    Result<void> Stop() noexcept override {
        return Result<void>::Success();
    }

    void Close() noexcept override {
        ++closes;
    }

    Result<uint32> EnumerateDevices(Span<AudioDeviceInfo>) noexcept override {
        return Result<uint32>::Success(0);
    }

    const char* Name() const noexcept override {
        return "Wrong";
    }

    int32 LastNativeError() const noexcept override {
        return 0;
    }

    uint32 closes = 0;
};

} // namespace

// 협상 형식과 링 용량: 2 × (jitter + max(주기, 1024)) + MaxBlockFrames + 1024와 rate × ms 중 큰
// 값이다. 열면 곧 Running이다.
TEST(Audio_CaptureOpenFormatAndRing) {
    Rig rig;
    SharedPtr<AudioCaptureStream> stream = rig.OpenOrDie();
    CHECK(stream->Format().sampleRate == TestRate);
    CHECK(stream->Format().channels == 1);
    CHECK(stream->Format().callbackFrames == 160);
    CHECK(stream->State() == AudioCaptureState::Running);
    CHECK(strcmp(stream->BackendName(), "Null") == 0);
    CHECK(stream->JitterFrames() == Jitter);
    CHECK(stream->CapacityFrames() ==
          2 * (Jitter + CaptureChunkFrames) + MaxBlockFrames + CaptureChunkFrames);
    CHECK(rig.host.LastBackend()->IsStarted());

    // 긴 링(2 s × 48 kHz)이면 시간 쪽이 크다.
    AudioCaptureRequest wide = MonoRequest();
    wide.sampleRate = 48000;
    AudioCaptureOptions longRing = SmallJitter();
    longRing.ringMilliseconds = MaxCaptureRingMilliseconds;
    SharedPtr<AudioCaptureStream> second = rig.OpenOrDie(wide, longRing);
    CHECK(second->CapacityFrames() == 96000);
}

TEST(Audio_CaptureRejectsInvalidArguments) {
    Rig rig;
    AudioCaptureRequest request = MonoRequest();
    request.channels = 3;
    CHECK(rig.Open(request).Error() == ErrorCode::InvalidArgument);
    request = MonoRequest();
    request.sampleRate = MinClipSampleRate - 1;
    CHECK(rig.Open(request).Error() == ErrorCode::InvalidArgument);
    AudioCaptureOptions options = SmallJitter();
    options.ringMilliseconds = MinCaptureRingMilliseconds - 1;
    CHECK(rig.Open(MonoRequest(), options).Error() == ErrorCode::InvalidArgument);
    options = SmallJitter();
    options.jitterFrames = MaxCaptureJitterFrames + 1;
    CHECK(rig.Open(MonoRequest(), options).Error() == ErrorCode::InvalidArgument);
    CHECK(AudioCaptureStream::TryOpen(MonoRequest(), UniquePtr<AudioCaptureBackend>(),
                                      rig.registry.Permission(), SmallJitter(), rig.allocator)
              .Error() == ErrorCode::InvalidArgument);
}

// runtimePrompt 참: 미정·대기 NotReady, 거부 PermissionDenied(backend를 열지 않는다). 거짓
// (Windows): 상태와 무관하게 열고 backend 오류를 그대로 올린다.
TEST(Audio_CapturePermissionGate) {
    Rig rig;
    rig.permission.SetState(AudioCapturePermission::NotDetermined);
    CHECK(rig.Open().Error() == ErrorCode::NotReady);
    rig.permission.SetState(AudioCapturePermission::Pending);
    CHECK(rig.Open().Error() == ErrorCode::NotReady);
    rig.permission.SetState(AudioCapturePermission::Denied);
    CHECK(rig.Open().Error() == ErrorCode::PermissionDenied);
    rig.permission.SetState(AudioCapturePermission::Granted);
    CHECK(static_cast<bool>(rig.Open()));

    Rig windows(false);
    windows.permission.SetState(AudioCapturePermission::Denied);
    CHECK(static_cast<bool>(windows.Open()));
    windows.host.FailNextOpen(ErrorCode::PermissionDenied);
    CHECK(windows.Open().Error() == ErrorCode::PermissionDenied);
    windows.host.FailNextOpen(ErrorCode::NotFound);
    CHECK(windows.Open().Error() == ErrorCode::NotFound);
    windows.host.FailNextOpen(ErrorCode::Busy);
    CHECK(windows.Open().Error() == ErrorCode::Busy);
}

// NotDetermined → Pending → Granted, Pending 중 요청 무동작, Denied에서 다시 요청하면 Pending.
// 창이 없는 플랫폼은 요청이 상태를 바꾸지 않는다.
TEST(Audio_CapturePermissionStateMachine) {
    NullAudioCapturePermission permission;
    const AudioCapturePermissionApi api = permission.Api();
    REQUIRE(api.IsValid());
    CHECK(api.runtimePrompt);
    CHECK(api.Query() == AudioCapturePermission::NotDetermined);
    REQUIRE(api.Request());
    CHECK(api.Query() == AudioCapturePermission::Pending);
    REQUIRE(api.Request());
    CHECK(api.Query() == AudioCapturePermission::Pending);
    permission.Resolve(true);
    CHECK(api.Query() == AudioCapturePermission::Granted);
    REQUIRE(api.Request());
    CHECK(api.Query() == AudioCapturePermission::Granted);
    permission.SetState(AudioCapturePermission::Denied);
    REQUIRE(api.Request());
    CHECK(api.Query() == AudioCapturePermission::Pending);
    permission.Resolve(false);
    CHECK(api.Query() == AudioCapturePermission::Denied);
    CHECK(permission.Requests() == 4);
    permission.SetRequestError(ErrorCode::NotReady);
    CHECK(api.Request().Error() == ErrorCode::NotReady);

    NullAudioCapturePermission desktop;
    desktop.SetRuntimePrompt(false);
    desktop.SetState(AudioCapturePermission::Granted);
    const AudioCapturePermissionApi desktopApi = desktop.Api();
    CHECK(!desktopApi.runtimePrompt);
    REQUIRE(desktopApi.Request());
    CHECK(desktopApi.Query() == AudioCapturePermission::Granted);

    CHECK(strcmp(AudioCapturePermissionName(AudioCapturePermission::Pending), "Pending") == 0);
    CHECK(strcmp(AudioCapturePermissionName(static_cast<AudioCapturePermission>(9)), "Unknown") ==
          0);
    CHECK(strcmp(AudioCaptureStateName(AudioCaptureState::Lost), "Lost") == 0);
}

// 협상 채널이 요청과 다르면 Unsupported이고 backend를 닫는다.
TEST(Audio_CaptureRejectsNegotiatedMismatch) {
    SystemAllocator allocator;
    auto made = UniquePtr<WrongChannelsBackend>::TryMake(allocator);
    REQUIRE(made);
    auto opened = AudioCaptureStream::TryOpen(
        MonoRequest(), UniquePtr<AudioCaptureBackend>(Move(made.Value())),
        AudioCapturePermissionApi{}, SmallJitter(), allocator);
    CHECK(opened.Error() == ErrorCode::Unsupported);

    // 협상 주기가 1초를 넘으면 링을 과하게 잡지 않고 거부한다.
    Rig rig;
    AudioCaptureRequest slow = MonoRequest();
    slow.callbackFrames = slow.sampleRate + 1;
    CHECK(rig.Open(slow).Error() == ErrorCode::Unsupported);
    slow.callbackFrames = slow.sampleRate;
    CHECK(static_cast<bool>(rig.Open(slow)));

    // 런타임 권한 창이 있다면서 함수가 없는 권한 API는 계약 위반이라 판정 없이 열지 않는다.
    AudioCapturePermissionApi broken;
    broken.runtimePrompt = true;
    auto backend = rig.registry.Factory().Create(rig.allocator);
    REQUIRE(backend);
    CHECK(AudioCaptureStream::TryOpen(MonoRequest(), Move(backend.Value()), broken, SmallJitter(),
                                      rig.allocator)
              .Error() == ErrorCode::Unsupported);
}

// 1024 넘는 콜백은 조각으로 나눠 쓰고, 비유한 표본은 0으로 바꿔 센다.
TEST(Audio_CaptureChunksAndNonFinite) {
    Rig rig;
    SharedPtr<AudioCaptureStream> stream = rig.OpenOrDie();
    static Ramp ramp;
    constexpr uint32 Frames = 2500;
    ramp.Fill(0, Frames);
    ramp.samples[10] = platform::PlatformMath::QuietNaN<float>();
    ramp.samples[2000] = platform::PlatformMath::Infinity<float>();
    auto reader = stream->AcquireReader(rig.allocator);
    REQUIRE(reader);
    REQUIRE(rig.host.LastBackend()->Push(ramp.samples, Frames));
    const AudioCaptureStats stats = stream->Stats();
    CHECK(stats.capturedFrames == Frames);
    CHECK(stats.nonFiniteSamples == 2);
    CHECK(stats.bufferedFrames == Frames);
    CHECK(stats.maxCallbackFrames == Frames);
    static MonoBlock out(Frames);
    CHECK(reader.Value()->Read(out.view) == Frames);
    CHECK(out.samples[9] == 9.0f);
    CHECK(out.samples[10] == 0.0f);
    CHECK(out.samples[1999] == 1999.0f);
    CHECK(out.samples[2000] == 0.0f);
    CHECK(out.samples[2499] == 2499.0f);
}

// 자리가 모자라면 그 조각을 버린다. 소비자가 없으면 idle, 있으면 overrun으로 센다.
TEST(Audio_CaptureDropsWhenFull) {
    Rig rig;
    SharedPtr<AudioCaptureStream> stream = rig.OpenOrDie();
    const uint32 capacity = stream->CapacityFrames();
    static Ramp ramp;
    ramp.Fill(0, CaptureChunkFrames);
    uint32 pushed = 0;
    while (pushed + CaptureChunkFrames <= capacity) {
        REQUIRE(rig.host.LastBackend()->Push(ramp.samples, CaptureChunkFrames));
        pushed += CaptureChunkFrames;
    }

    REQUIRE(rig.host.LastBackend()->Push(ramp.samples, CaptureChunkFrames));
    CHECK(stream->Stats().idleDroppedFrames == CaptureChunkFrames);
    CHECK(stream->Stats().overrunFrames == 0);
    CHECK(stream->Stats().bufferedFrames == pushed);

    auto reader = stream->AcquireReader(rig.allocator);
    REQUIRE(reader);
    CHECK(reader.Value()->AvailableFrames() == 0);
    while (reader.Value()->AvailableFrames() + CaptureChunkFrames <= capacity) {
        REQUIRE(rig.host.LastBackend()->Push(ramp.samples, CaptureChunkFrames));
    }

    REQUIRE(rig.host.LastBackend()->Push(ramp.samples, CaptureChunkFrames));
    CHECK(stream->Stats().overrunFrames == CaptureChunkFrames);
}

// Priming: jitter + B가 모일 때까지 0(굶음 아님), 모이면 앞을 버리고 jitter + B만 남긴 채 읽는다.
// 모자라면 0과 underrun, 다시 Priming이다.
TEST(Audio_CaptureGeneratorPrimingAndUnderrun) {
    Rig rig;
    SharedPtr<AudioCaptureStream> stream = rig.OpenOrDie();
    UniquePtr<AudioGenerator> generator = MakeGenerator(*stream, rig.allocator);
    CHECK(generator->Channels() == 1);
    CHECK(generator->SampleRate() == TestRate);
    CHECK(generator->EndFrame() == NoGeneratorEndFrame);
    static Ramp ramp;
    NullAudioCapture& backend = *rig.host.LastBackend();
    ramp.Fill(0, 300);
    REQUIRE(backend.Push(ramp.samples, 300));
    MonoBlock first(Block);
    generator->Generate(first.view);
    CHECK(AllZero(first));
    CHECK(stream->Stats().underrunFrames == 0);

    ramp.Fill(300, SmallPush);
    REQUIRE(backend.Push(ramp.samples, SmallPush));
    // 400 모임 → jitter + B = 384만 남기고 앞 16을 버린다.
    MonoBlock second(Block);
    generator->Generate(second.view);
    CHECK(second.samples[0] == 16.0f);
    CHECK(second.samples[Block - 1] == static_cast<float>(16 + Block - 1));
    CHECK(stream->Stats().bufferedFrames == Jitter);

    MonoBlock third(Block);
    generator->Generate(third.view);
    CHECK(third.samples[0] == static_cast<float>(16 + Block));
    MonoBlock fourth(Block);
    generator->Generate(fourth.view);
    CHECK(stream->Stats().bufferedFrames == 0);
    MonoBlock fifth(Block);
    generator->Generate(fifth.view);
    CHECK(AllZero(fifth));
    CHECK(stream->Stats().underrunFrames == Block);

    // 다시 Priming이다: 조금 들어와도 0이고 계수는 그대로다.
    ramp.Fill(1000, SmallPush);
    REQUIRE(backend.Push(ramp.samples, SmallPush));
    MonoBlock sixth(Block);
    generator->Generate(sixth.view);
    CHECK(AllZero(sixth));
    CHECK(stream->Stats().underrunFrames == Block);
}

// Running에서 jitter + B + slack(관측 콜백 100 < jitter라 jitter)을 넘으면 jitter + B로 줄인다.
TEST(Audio_CaptureGeneratorDriftDiscard) {
    Rig rig;
    SharedPtr<AudioCaptureStream> stream = rig.OpenOrDie();
    UniquePtr<AudioGenerator> generator = MakeGenerator(*stream, rig.allocator);
    NullAudioCapture& backend = *rig.host.LastBackend();
    static Ramp ramp;
    uint32 next = 0;
    auto push = [&](uint32 count) {
        for (uint32 i = 0; i < count; ++i) {
            ramp.Fill(next, SmallPush);
            CHECK(backend.Push(ramp.samples, SmallPush));
            next += SmallPush;
        }
    };

    push(4);
    MonoBlock primed(Block);
    generator->Generate(primed.view);
    CHECK(stream->SlackFrames() == Jitter);
    CHECK(stream->Stats().bufferedFrames == Jitter);
    // 256 + 600 = 856 > 384 + 256 → 버리고 384에서 128 읽는다.
    push(6);
    MonoBlock drifted(Block);
    generator->Generate(drifted.view);
    CHECK(stream->Stats().driftDiscardFrames == 856 - (Jitter + Block));
    CHECK(drifted.samples[0] == static_cast<float>(next - (Jitter + Block)));
    CHECK(stream->Stats().bufferedFrames == Jitter);

    // 문턱 이하(256 + 300 = 556 ≤ 640)면 버리지 않는다.
    push(3);
    MonoBlock kept(Block);
    generator->Generate(kept.view);
    CHECK(stream->Stats().driftDiscardFrames == 856 - (Jitter + Block));
}

// 소비자는 하나다. 놓으면 다른 소비자가 묵은 PCM을 버리고 이어받는다. Reset은 링을 비우고
// Priming이다.
TEST(Audio_CaptureSingleConsumer) {
    Rig rig;
    SharedPtr<AudioCaptureStream> stream = rig.OpenOrDie();
    NullAudioCapture& backend = *rig.host.LastBackend();
    static Ramp ramp;
    ramp.Fill(0, 500);
    {
        UniquePtr<AudioGenerator> generator = MakeGenerator(*stream, rig.allocator);
        CHECK(stream->CreateGenerator(rig.allocator).Error() == ErrorCode::Busy);
        CHECK(stream->AcquireReader(rig.allocator).Error() == ErrorCode::Busy);
        REQUIRE(backend.Push(ramp.samples, 500));
        generator->Reset();
        CHECK(stream->Stats().bufferedFrames == 0);
        REQUIRE(backend.Push(ramp.samples, 300));
        MonoBlock priming(Block);
        generator->Generate(priming.view);
        CHECK(AllZero(priming));
    }

    REQUIRE(backend.Push(ramp.samples, 500));
    auto reader = stream->AcquireReader(rig.allocator);
    REQUIRE(reader);
    CHECK(reader.Value()->AvailableFrames() == 0);
    CHECK(reader.Value()->Channels() == 1);
    CHECK(reader.Value()->SampleRate() == TestRate);
    CHECK(stream->CreateGenerator(rig.allocator).Error() == ErrorCode::Busy);
    ramp.Fill(7, 3);
    REQUIRE(backend.Push(ramp.samples, 3));
    MonoBlock out(8);
    CHECK(reader.Value()->Read(out.view) == 3);
    CHECK(out.samples[0] == 7.0f && out.samples[2] == 9.0f);
    CHECK(out.samples[3] == -1.0f);
}

// Stop 뒤 콜백 없음·생성기 0(계수 없음), Start로 다시, Shutdown 뒤 Closed·0·새 소비자 거부.
TEST(Audio_CaptureStopStartShutdown) {
    Rig rig;
    SharedPtr<AudioCaptureStream> stream = rig.OpenOrDie();
    NullAudioCapture& backend = *rig.host.LastBackend();
    UniquePtr<AudioGenerator> generator = MakeGenerator(*stream, rig.allocator);
    static Ramp ramp;
    ramp.Fill(1, 600);
    CHECK(stream->Start().Error() == ErrorCode::InvalidArgument);
    REQUIRE(stream->Stop());
    CHECK(stream->State() == AudioCaptureState::Stopped);
    CHECK(!backend.Push(ramp.samples, 600));
    CHECK(stream->Stop().Error() == ErrorCode::InvalidArgument);
    MonoBlock stopped(Block);
    generator->Generate(stopped.view);
    CHECK(AllZero(stopped));
    CHECK(stream->Stats().underrunFrames == 0);

    REQUIRE(stream->Start());
    REQUIRE(backend.Push(ramp.samples, 600));
    MonoBlock running(Block);
    generator->Generate(running.view);
    CHECK(!AllZero(running));

    stream->Shutdown();
    CHECK(stream->State() == AudioCaptureState::Closed);
    MonoBlock closed(Block);
    generator->Generate(closed.view);
    CHECK(AllZero(closed));
    CHECK(stream->Stats().underrunFrames == 0);
    CHECK(stream->Start().Error() == ErrorCode::InvalidArgument);
    generator.Reset();
    CHECK(stream->CreateGenerator(rig.allocator).Error() == ErrorCode::InvalidArgument);
    CHECK(stream->AcquireReader(rig.allocator).Error() == ErrorCode::InvalidArgument);
    stream->Shutdown();
}

// 앱이 뒤로 간 동안 장치만 멈춘다. 게임이 정한 상태는 그대로이고, 풀 때 Running인 것만 다시 돈다.
TEST(Audio_CaptureSuspendKeepsState) {
    Rig rig;
    SharedPtr<AudioCaptureStream> stream = rig.OpenOrDie();
    NullAudioCapture& backend = *rig.host.LastBackend();
    static Ramp ramp;
    ramp.Fill(1, 600);
    stream->SetSuspended(true);
    CHECK(stream->State() == AudioCaptureState::Running && !backend.Push(ramp.samples, 600));
    stream->SetSuspended(false);
    CHECK(stream->State() == AudioCaptureState::Running && backend.Push(ramp.samples, 600));

    // 뒤에 있는 동안 게임이 멈춘 것은 돌아와도 멈춰 있다.
    stream->SetSuspended(true);
    REQUIRE(stream->Stop());
    stream->SetSuspended(false);
    CHECK(stream->State() == AudioCaptureState::Stopped && !backend.Push(ramp.samples, 600));

    // 뒤에 있는 동안 시작한 것은 돌아온 뒤 돈다.
    stream->SetSuspended(true);
    REQUIRE(stream->Start());
    CHECK(stream->State() == AudioCaptureState::Running && !backend.Push(ramp.samples, 600));
    stream->SetSuspended(false);
    CHECK(backend.Push(ramp.samples, 600));
    stream->SetSuspended(true);
    stream->Shutdown();
    stream->SetSuspended(false);
    CHECK(stream->State() == AudioCaptureState::Closed);
}

// 장치가 사라지면 Update가 Lost로 바꾸고 생성기는 0이다.
TEST(Audio_CaptureDeviceLost) {
    Rig rig;
    SharedPtr<AudioCaptureStream> stream = rig.OpenOrDie();
    UniquePtr<AudioGenerator> generator = MakeGenerator(*stream, rig.allocator);
    CHECK(stream->Update() == 0);
    rig.host.LastBackend()->SignalLost();
    CHECK((stream->Update() & AudioDeviceEventLost) != 0);
    CHECK(stream->State() == AudioCaptureState::Lost);
    MonoBlock lost(Block);
    generator->Generate(lost.view);
    CHECK(AllZero(lost));
    CHECK(stream->Update() == 0);
    CHECK(stream->State() == AudioCaptureState::Lost);
}

// interleaved 쓰기가 링 끝에서 감겨도 frame 순서가 맞다.
TEST(Audio_SignalPatchRingWriteInterleavedWraps) {
    SystemAllocator allocator;
    auto ring = AudioSignalPatchRing::TryCreate(allocator, 2, 4);
    REQUIRE(ring);
    const float first[] = {1.0f, -1.0f, 2.0f, -2.0f, 3.0f, -3.0f};
    REQUIRE(ring.Value()->WriteInterleaved(first, 2, 3));
    float left[4] = {};
    float right[4] = {};
    float* targets[] = {left, right};
    CHECK(ring.Value()->Read(targets, 2, 2) == 2);
    const float second[] = {4.0f, -4.0f, 5.0f, -5.0f, 6.0f, -6.0f};
    REQUIRE(ring.Value()->WriteInterleaved(second, 2, 3));
    CHECK(!ring.Value()->WriteInterleaved(second, 2, 1));
    CHECK(ring.Value()->AvailableFrames() == 4);
    CHECK(ring.Value()->Read(targets, 2, 4) == 4);
    CHECK(left[0] == 3.0f && left[1] == 4.0f && left[2] == 5.0f && left[3] == 6.0f);
    CHECK(right[0] == -3.0f && right[3] == -6.0f);
}

} // namespace audio_capture_tests_file
