#include "AudioEngineTestSupport.h"

#include <Audio/NullAudioCapture.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

#include <string.h>

// AU10f8a 마이크 입력 엔진 시험이다(Docs/Design/AudioSystem 3.57.45.6절): Null capture(16 kHz mono)
// → 생성기 재생 → Null 출력(48 kHz)의 진폭(rate 변환), 고정 rate(pitch 2 요청에도 1배속 — 소비가
// 늘지 않아 모자람 없음), 소비자 하나, backend 없음, 권한 판정·요청, MaxCaptureStreams·계수,
// audio.inputs 설명, 장치 사라짐 Update, Deinitialize가 stream을 닫음. 알리는 Warning은 템플릿으로
// 단언한다.
// mono 원본의 Direct 패닝은 양쪽 0.5다.
using namespace rocks;
namespace audio_capture_engine_tests_file {

using namespace rocks::engine_audio_test;

namespace {

constexpr uint32 CaptureRate = 16000;
constexpr uint32 CaptureJitter = 256;
// 엔진 프레임마다 넣는 capture frame이다. 1배속 소비(512 × 16/48 ≈ 171)보다 많고 2배속
// 소비(≈ 342)보다 적다.
constexpr uint32 PushPerFrame = 250;
constexpr uint32 WarmupFrames = 6;
constexpr uint32 RunFrames = 24;
constexpr float InputLevel = 0.4f;
constexpr float DirectGain = 0.5f;
constexpr float LevelTolerance = 1.0e-3f;

bool Near(float actual, float expected) noexcept {
    return math::Abs(actual - expected) <= LevelTolerance;
}

bool Contains(StringView text, StringView needle) noexcept {
    return text.Find(needle, StringComparison::CaseSensitive) != IndexNone;
}

// Warning 템플릿을 모은다(sink는 LogSystem보다 먼저 만들어 뒤에 파괴된다).
class WarningCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 32;
    static constexpr usize TextBytes = 192;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level != LogLevel::Warning || count_ == MaxRecords) {
            return Result<void>::Success();
        }

        const usize bytes = event.messageTemplate.ByteCount() < TextBytes - 1
                                ? event.messageTemplate.ByteCount()
                                : TextBytes - 1;
        platform::MemoryCopy(templates_[count_], event.messageTemplate.Data(), bytes);
        templates_[count_][bytes] = 0;
        ++count_;
        return Result<void>::Success();
    }

    // needle을 담은 템플릿 수다.
    uint32 Count(const char* needle) const noexcept {
        uint32 found = 0;
        for (uint32 index = 0; index < count_; ++index) {
            if (strstr(templates_[index], needle) != nullptr) {
                ++found;
            }
        }

        return found;
    }

private:
    char templates_[MaxRecords][TextBytes]{};
    uint32 count_ = 0;
};

LogSystemConfig ManualLogConfig() noexcept {
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    return config;
}

// 시험 동안 전역 로그를 Manual LogSystem으로 바꿔 Warning을 모은다.
struct WarningLog {
    WarningCapture capture;
    SystemAllocator allocator;
    LogSystem logs{allocator, ManualLogConfig()};
    bool ready = static_cast<bool>(logs.Start()) && static_cast<bool>(logs.AddSink(capture));
    LogInstallScope installed{logs};

    // 쌓인 기록을 비운 뒤 needle을 담은 Warning 수다.
    uint32 Count(const char* needle) noexcept {
        (void)logs.Pump();
        return capture.Count(needle);
    }
};

// Null 권한·호스트·registry다(엔진보다 먼저 만들고 늦게 놓는다). 권한은 기본 Granted다.
struct CaptureRig {
    // 엔진보다 오래 사는 stream의 allocator다(Deinitialize 시험 — stream은 엔진 allocator로
    // 만든다).
    SystemAllocator allocator;
    audio::NullAudioCapturePermission permission;
    audio::NullAudioCaptureHost host{permission};
    audio::AudioCaptureBackendRegistry registry;
    float level[PushPerFrame];

    CaptureRig() noexcept {
        permission.SetState(audio::AudioCapturePermission::Granted);
        host.Register(registry);
        for (float& sample : level) {
            sample = InputLevel;
        }
    }

    AudioEngineHostOptions Options() const noexcept {
        AudioEngineHostOptions options = DeterministicOptions(true);
        options.captureRegistry = &registry;
        return options;
    }
};

audio::AudioCaptureRequest MonoRequest() noexcept {
    audio::AudioCaptureRequest request;
    request.sampleRate = CaptureRate;
    request.channels = 1;
    request.callbackFrames = 160;
    return request;
}

audio::AudioCaptureOptions SmallJitter() noexcept {
    audio::AudioCaptureOptions options;
    options.jitterFrames = CaptureJitter;
    return options;
}

SoundSourceRef CaptureSound(Allocator& allocator,
                            const SharedPtr<audio::AudioCaptureStream>& stream) noexcept {
    auto factory = MakeCaptureFactory(stream, allocator);
    if (!factory) {
        return SoundSourceRef{};
    }

    SoundPlayable playable;
    playable.generator = factory.Value();
    auto sound = SoundSourceRef::TryCreate(allocator, playable);
    return sound ? sound.Value() : SoundSourceRef{};
}

// 프레임마다 capture를 넣고 돌린다. 마지막 프레임의 왼쪽 최대를 돌려준다.
float RunPushing(AudioEngine& fixture, CaptureRig& rig, uint32 frames) noexcept {
    Array<float> chunk(fixture.allocator);
    if (!chunk.TryResize(static_cast<usize>(PumpFrames) * 2)) {
        return -1.0f;
    }

    float peak = 0.0f;
    for (uint32 frame = 0; frame < frames; ++frame) {
        if (!rig.host.LastBackend()->Push(rig.level, PushPerFrame)) {
            return -1.0f;
        }

        peak = CapturePeak(fixture, chunk).left;
    }

    return peak;
}

} // namespace

// 마이크 PCM이 rate 변환을 거쳐 출력에 나온다(진폭 = 입력 × Direct). 재생 중에는 stream의 소비자
// 자리가 차 있다.
TEST(EngineAudio_CapturePlayback) {
    CaptureRig rig;
    AudioEngine fixture(rig.Options());
    REQUIRE(fixture.initialized);
    auto stream = fixture.audio->OpenCapture(MonoRequest(), SmallJitter());
    REQUIRE(stream);
    CHECK(fixture.audio->Stats().captureStreams == 1);
    const SoundSourceRef sound = CaptureSound(fixture.allocator, stream.Value());
    REQUIRE(sound.IsValid());
    REQUIRE(fixture.audio->Play2D(sound));
    (void)RunPushing(fixture, rig, WarmupFrames);
    CHECK(stream.Value()->CreateGenerator(fixture.allocator).Error() == ErrorCode::Busy);
    const uint64 underruns = stream.Value()->Stats().underrunFrames;
    const float peak = RunPushing(fixture, rig, RunFrames);
    CHECK(Near(peak, InputLevel * DirectGain));
    CHECK(stream.Value()->Stats().underrunFrames == underruns);
    CHECK(stream.Value()->Stats().driftDiscardFrames > 0);
}

// 같은 마이크 원본의 둘째 재생은 엔진 경로에서 생성기를 만들지 못한다(소비자 하나 — Busy).
TEST(EngineAudio_CaptureSecondPlaybackBusy) {
    WarningLog warnings;
    REQUIRE(warnings.ready);
    CaptureRig rig;
    AudioEngine fixture(rig.Options());
    REQUIRE(fixture.initialized);
    auto stream = fixture.audio->OpenCapture(MonoRequest(), SmallJitter());
    REQUIRE(stream);
    const SoundSourceRef sound = CaptureSound(fixture.allocator, stream.Value());
    REQUIRE(sound.IsValid());
    REQUIRE(fixture.audio->Play2D(sound));
    (void)RunPushing(fixture, rig, WarmupFrames);
    REQUIRE(fixture.audio->Play2D(sound));
    (void)RunPushing(fixture, rig, WarmupFrames);
    CHECK(warnings.Count("Sound generator could not be created") == 1);
    const float peak = RunPushing(fixture, rig, RunFrames);
    CHECK(Near(peak, InputLevel * DirectGain));
}

// 고정 rate: pitch 2를 요청해도 1배속으로 소비한다(2배속이면 프레임마다 넣는 양보다 많이 먹어
// 모자람이 생긴다).
TEST(EngineAudio_CaptureIgnoresPitch) {
    WarningLog warnings;
    REQUIRE(warnings.ready);
    CaptureRig rig;
    AudioEngine fixture(rig.Options());
    REQUIRE(fixture.initialized);
    auto stream = fixture.audio->OpenCapture(MonoRequest(), SmallJitter());
    REQUIRE(stream);
    const SoundSourceRef sound = CaptureSound(fixture.allocator, stream.Value());
    REQUIRE(sound.IsValid());
    PlayOptions options;
    options.pitch = 2.0f;
    auto handle = fixture.audio->Play2D(sound, Move(options));
    REQUIRE(handle);
    (void)RunPushing(fixture, rig, WarmupFrames);
    CHECK(warnings.Count("plays at a fixed rate") == 1);
    const uint64 underruns = stream.Value()->Stats().underrunFrames;
    const float peak = RunPushing(fixture, rig, RunFrames);
    CHECK(Near(peak, InputLevel * DirectGain));
    CHECK(stream.Value()->Stats().underrunFrames == underruns);

    // 재생 뒤 바꾼 pitch도 무시하고 알린다.
    REQUIRE(fixture.audio->SetParameter(handle.Value(), PlaybackParameter::Pitch, 1.5f, 0));
    (void)RunPushing(fixture, rig, 1);
    CHECK(warnings.Count("plays at a fixed rate") == 2);
    CHECK(stream.Value()->Stats().underrunFrames == underruns);
}

// backend가 없으면(전용 서버·backend 모듈 없음) 열기·요청이 Unsupported다.
TEST(EngineAudio_CaptureWithoutBackend) {
    WarningLog warnings;
    REQUIRE(warnings.ready);
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    CHECK(fixture.audio->OpenCapture(MonoRequest(), SmallJitter()).Error() ==
          ErrorCode::Unsupported);
    CHECK(warnings.Count("no audio capture backend is registered") == 1);
    CHECK(fixture.audio->RequestMicrophonePermission().Error() == ErrorCode::Unsupported);
    CHECK(warnings.Count("Microphone permission was not requested") == 1);
    CHECK(fixture.audio->MicrophonePermission() == audio::AudioCapturePermission::NotDetermined);
    StringBuilder<> text(fixture.allocator);
    REQUIRE(fixture.audio->DescribeCaptures(text));
    CHECK(Contains(text.View(), "capture backend=none"));
}

// 권한: 미정이면 NotReady, 요청 → Pending → 허용 뒤 열린다. 열린 수는 MaxCaptureStreams까지이고,
// 놓은 stream 자리는 다음 열기가 비운다.
TEST(EngineAudio_CapturePermissionAndLimit) {
    CaptureRig rig;
    rig.permission.SetState(audio::AudioCapturePermission::NotDetermined);
    AudioEngine fixture(rig.Options());
    REQUIRE(fixture.initialized);
    CHECK(fixture.audio->OpenCapture(MonoRequest(), SmallJitter()).Error() == ErrorCode::NotReady);
    REQUIRE(fixture.audio->RequestMicrophonePermission());
    CHECK(fixture.audio->MicrophonePermission() == audio::AudioCapturePermission::Pending);
    rig.permission.Resolve(true);
    CHECK(fixture.audio->MicrophonePermission() == audio::AudioCapturePermission::Granted);
    // 플랫폼 요청 실패(Android 액티비티가 resumed가 아님 등)는 그대로 돌려주고 알린다.
    {
        WarningLog warnings;
        REQUIRE(warnings.ready);
        rig.permission.SetRequestError(ErrorCode::NotReady);
        CHECK(fixture.audio->RequestMicrophonePermission().Error() == ErrorCode::NotReady);
        CHECK(warnings.Count("Microphone permission request failed") == 1);
        rig.permission.SetRequestError(ErrorCode::None);
    }

    SharedPtr<audio::AudioCaptureStream> streams[MaxCaptureStreams];
    for (SharedPtr<audio::AudioCaptureStream>& stream : streams) {
        auto opened = fixture.audio->OpenCapture(MonoRequest(), SmallJitter());
        REQUIRE(opened);
        stream = Move(opened.Value());
    }

    CHECK(fixture.audio->Stats().captureStreams == MaxCaptureStreams);
    CHECK(fixture.audio->OpenCapture(MonoRequest(), SmallJitter()).Error() ==
          ErrorCode::CapacityExceeded);
    StringBuilder<> text(fixture.allocator);
    REQUIRE(fixture.audio->DescribeCaptures(text));
    CHECK(Contains(text.View(), "permission=Granted streams=8"));
    CHECK(Contains(text.View(), "[7] Null state=Running 1ch 16000Hz"));

    streams[3] = SharedPtr<audio::AudioCaptureStream>();
    CHECK(fixture.audio->Stats().captureStreams == MaxCaptureStreams - 1);
    auto reopened = fixture.audio->OpenCapture(MonoRequest(), SmallJitter());
    CHECK(static_cast<bool>(reopened));

    rig.permission.SetState(audio::AudioCapturePermission::Denied);
    streams[4].Reset();
    CHECK(fixture.audio->OpenCapture(MonoRequest(), SmallJitter()).Error() ==
          ErrorCode::PermissionDenied);
}

// 장치가 사라지면 엔진 프레임의 Update가 Lost로 바꾼다. Deinitialize는 게임이 쥔 stream을 닫는다.
TEST(EngineAudio_CaptureLostAndShutdown) {
    WarningLog warnings;
    REQUIRE(warnings.ready);
    CaptureRig rig;
    SharedPtr<audio::AudioCaptureStream> kept;
    {
        AudioEngine fixture(rig.Options(), nullptr, &rig.allocator);
        REQUIRE(fixture.initialized);
        auto lost = fixture.audio->OpenCapture(MonoRequest(), SmallJitter());
        REQUIRE(lost);
        rig.host.LastBackend()->SignalLost();
        REQUIRE(fixture.Frame());
        CHECK(lost.Value()->State() == audio::AudioCaptureState::Lost);
        CHECK(warnings.Count("Audio capture device was lost") == 1);
        // backend 열기 실패는 오류 이름·native 값과 함께 알린다.
        rig.host.FailNextOpen(ErrorCode::Busy);
        CHECK(fixture.audio->OpenCapture(MonoRequest(), SmallJitter()).Error() == ErrorCode::Busy);
        CHECK(warnings.Count("could not open the device") == 1);

        auto opened = fixture.audio->OpenCapture(MonoRequest(), SmallJitter());
        REQUIRE(opened);
        kept = Move(opened.Value());
        CHECK(kept->State() == audio::AudioCaptureState::Running);
    }

    CHECK(kept->State() == audio::AudioCaptureState::Closed);
}

} // namespace audio_capture_engine_tests_file
