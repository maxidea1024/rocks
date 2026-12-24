#include "AudioTestSupport.h"

#include <Audio/OfflineAudioRender.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>

// AU8a 믹서 진단 시험이다(Docs/Design/AudioSystem 3.49.3·3.49.4절): 버스 meter(기본 꺼짐, peak·RMS,
// 마지막 읽기 이후 누적, ResetBusMeters, 잡지 않은 칸 0)와 출력 캡처(최종 출력과 bit까지 같음,
// 블록 중간에서 끝남, 다 차면 쓰지 않음, 중단, Busy·인자 오류). mono clip의 Direct 패닝은 양쪽
// 0.5다.
using namespace rocks;
namespace audio_mixer_diagnostics_tests_file {

using namespace rocks::audio;

namespace {

constexpr uint32 Block = 256;
constexpr uint32 ClipFrames = 8192;
constexpr float DirectGain = 0.5f;
constexpr float BusGain = 0.5f;
constexpr float Tolerance = 1.0e-6f;
constexpr float GuardValue = 7.0f;
constexpr usize GuardSamples = 16;

struct Signals {
    Signals() noexcept {
        for (uint32 frame = 0; frame < ClipFrames; ++frame) {
            ones[frame] = 1.0f;
            ramp[frame] = static_cast<float>(frame % Block) / static_cast<float>(Block);
        }
    }

    float ones[ClipFrames];
    float ramp[ClipFrames];
};

AudioMixerConfig ConfigOf() noexcept {
    AudioMixerConfig config;
    config.blockFrames = Block;
    config.layout = ChannelLayout::Stereo;
    config.masterLimiterEnabled = false;
    config.maxVoices = 8;
    config.maxClips = 4;
    return config;
}

OfflineAudioRender MakeRig(Allocator& allocator) noexcept {
    auto created = OfflineAudioRender::TryCreate(ConfigOf(), allocator);
    if (!created) {
        platform::Fatal("Audio diagnostics test configuration was rejected");
    }

    return Move(created.Value());
}

AudioClipId RegisterMono(AudioMixer& mixer, const float* samples) noexcept {
    AudioClipDesc desc;
    desc.channels[0] = samples;
    desc.channelCount = 1;
    desc.frameCount = ClipFrames;
    desc.sampleRate = DefaultMixSampleRate;
    auto registered = mixer.RegisterClip(desc);
    if (!registered) {
        platform::Fatal("Audio diagnostics test clip was rejected");
    }

    return registered.Value();
}

AudioVoiceRoute RouteTo(AudioBusHandle bus) noexcept {
    AudioVoiceRoute route;
    route.sendCount = 1;
    route.sends[0].bus = bus;
    route.sends[0].level = 1.0f;
    route.sends[0].stage = AudioSendStage::PostAttenuation;
    return route;
}

AudioVoiceHandle Play(OfflineAudioRender& rig, AudioClipId clip,
                      const AudioVoiceRoute& route) noexcept {
    auto voice = rig.Mixer().AcquireVoice();
    if (!voice) {
        platform::Fatal("Audio diagnostics test voice was not acquired");
    }

    auto play = rig.Mixer().PreparePlay(voice.Value(), clip, 0, true, AudioVoiceParams{}, route);
    if (!play || !rig.Submit(play.Value())) {
        platform::Fatal("Audio diagnostics test play was rejected");
    }

    return voice.Value();
}

Array<float> Render(OfflineAudioRender& rig, uint32 blocks, Allocator& allocator) noexcept {
    Array<float> output(allocator);
    const usize floats = static_cast<usize>(blocks) * Block * rig.Mixer().OutputChannelCount();
    if (!output.TryResize(floats) ||
        !rig.Render(Span<float>(output.Data(), output.Size()), blocks)) {
        platform::Fatal("Audio diagnostics test render failed");
    }

    return output;
}

bool Near(float actual, float expected) noexcept {
    return math::Abs(actual - expected) <= Tolerance;
}

} // namespace

// meter는 기본 꺼짐이다(켜기 전 블록은 누적하지 않는다).
TEST(Audio_MixerDiagnostics_MeterOffByDefault) {
    SystemAllocator allocator;
    const Signals signals;
    OfflineAudioRender rig = MakeRig(allocator);
    Play(rig, RegisterMono(rig.Mixer(), signals.ones), AudioMixer::MasterRoute());
    (void)Render(rig, 2, allocator);
    const AudioBusMeter master = rig.Mixer().BusMeter(AudioMixer::MasterBus());
    CHECK(master.peak == 0.0f && master.rms == 0.0f);
}

// 켜면 칸마다 출력(버스 gain 뒤, Master는 limiter 앞 합)의 peak·RMS를 마지막 Reset 이후 누적한다.
// Reset 뒤 첫 블록부터 새로 센다. 잡지 않은 칸·옛 generation은 0이다.
TEST(Audio_MixerDiagnostics_MeterPeakRmsAccumulateAndReset) {
    SystemAllocator allocator;
    const Signals signals;
    OfflineAudioRender rig = MakeRig(allocator);
    AudioMixer& mixer = rig.Mixer();
    auto acquired = mixer.AcquireBus();
    REQUIRE(acquired);
    const AudioBusHandle bus = acquired.Value();
    AudioBusLink link;
    link.bus = bus;
    link.parent = AudioMixer::MasterBus();
    link.initialParams.outputGain = BusGain;
    REQUIRE(mixer.PublishBusPlan(Span<const AudioBusLink>(&link, 1)));
    mixer.SetBusMetering(true);
    Play(rig, RegisterMono(mixer, signals.ones), RouteTo(bus));
    (void)Render(rig, 2, allocator);

    // 상수 입력: peak = RMS = 0.5 × 0.5다.
    const float level = DirectGain * BusGain;
    AudioBusMeter meter = mixer.BusMeter(bus);
    CHECK(Near(meter.peak, level) && Near(meter.rms, level));
    AudioBusMeter master = mixer.BusMeter(AudioMixer::MasterBus());
    CHECK(Near(master.peak, level) && Near(master.rms, level));

    // gain을 1로 올린 블록(한 블록 ramp)을 더하면 peak는 새 최대이고 RMS는 둘 사이다(누적).
    AudioBusParams louder;
    louder.outputGain = 1.0f;
    REQUIRE(mixer.PublishBusParams(bus, louder));
    (void)Render(rig, 2, allocator);
    meter = mixer.BusMeter(bus);
    CHECK(Near(meter.peak, DirectGain));
    CHECK(meter.rms > level + Tolerance && meter.rms < DirectGain - Tolerance);

    // Reset 뒤에는 그 뒤 블록만 센다.
    mixer.ResetBusMeters();
    (void)Render(rig, 1, allocator);
    meter = mixer.BusMeter(bus);
    CHECK(Near(meter.peak, DirectGain) && Near(meter.rms, DirectGain));

    // 끄면 더 누적하지 않는다(게시 값은 그대로).
    mixer.SetBusMetering(false);
    mixer.ResetBusMeters();
    (void)Render(rig, 1, allocator);
    meter = mixer.BusMeter(bus);
    CHECK(Near(meter.peak, DirectGain));

    // 옛 generation과 잡지 않은 칸은 0이다.
    AudioBusHandle stale = bus;
    ++stale.generation;
    CHECK(mixer.BusMeter(stale).peak == 0.0f);
    AudioBusHandle unused = bus;
    ++unused.index;
    CHECK(mixer.BusMeter(unused).peak == 0.0f);
}

// RMS는 칸의 모든 표본(채널 × frame)에 대한 제곱 평균의 제곱근이다(0..1 톱니).
TEST(Audio_MixerDiagnostics_MeterRmsOfRamp) {
    SystemAllocator allocator;
    const Signals signals;
    OfflineAudioRender rig = MakeRig(allocator);
    AudioMixer& mixer = rig.Mixer();
    mixer.SetBusMetering(true);
    Play(rig, RegisterMono(mixer, signals.ramp), AudioMixer::MasterRoute());
    const Array<float> output = Render(rig, 2, allocator);
    double squares = 0.0;
    float peak = 0.0f;
    for (const float sample : output) {
        squares += static_cast<double>(sample) * static_cast<double>(sample);
        peak = math::Max(peak, math::Abs(sample));
    }

    const float expected =
        static_cast<float>(math::Sqrt(squares / static_cast<double>(output.Size())));
    const AudioBusMeter master = mixer.BusMeter(AudioMixer::MasterBus());
    CHECK(master.peak == peak);
    CHECK(Near(master.rms, expected));
}

// voice 크기: 기본 꺼짐이고, 켜면 앞서 읽은 뒤의 최대 표본이다. 읽으면 0부터 다시 잰다. 옛
// generation·범위 밖은 0이다.
TEST(Audio_MixerDiagnostics_VoicePeak) {
    SystemAllocator allocator;
    const Signals signals;
    OfflineAudioRender rig = MakeRig(allocator);
    AudioMixer& mixer = rig.Mixer();
    const AudioVoiceHandle voice =
        Play(rig, RegisterMono(mixer, signals.ones), AudioMixer::MasterRoute());
    (void)Render(rig, 1, allocator);
    CHECK(mixer.TakeVoicePeak(voice) == 0.0f);

    mixer.SetVoiceMetering(true);
    (void)Render(rig, 1, allocator);
    CHECK(Near(mixer.TakeVoicePeak(voice), 1.0f));
    CHECK(mixer.TakeVoicePeak(voice) == 0.0f);
    (void)Render(rig, 1, allocator);
    AudioVoiceHandle stale = voice;
    ++stale.generation;
    CHECK(mixer.TakeVoicePeak(stale) == 0.0f);
    AudioVoiceHandle outside = voice;
    outside.index = MaxMixerVoices;
    CHECK(mixer.TakeVoicePeak(outside) == 0.0f);
    CHECK(Near(mixer.TakeVoicePeak(voice), 1.0f));

    mixer.SetVoiceMetering(false);
    (void)Render(rig, 1, allocator);
    CHECK(mixer.TakeVoicePeak(voice) == 0.0f);
}

// 캡처는 최종 출력(교차)과 bit까지 같고 블록 중간에서 끝나며, 다 차면 더 쓰지 않는다. 진행 중에는
// Busy이고 다 찬 뒤 새 캡처는 다음 블록부터 받는다.
TEST(Audio_MixerDiagnostics_CaptureMatchesOutput) {
    SystemAllocator allocator;
    const Signals signals;
    OfflineAudioRender rig = MakeRig(allocator);
    AudioMixer& mixer = rig.Mixer();
    Play(rig, RegisterMono(mixer, signals.ramp), AudioMixer::MasterRoute());
    const uint32 channels = mixer.OutputChannelCount();
    const usize capacity = (static_cast<usize>(Block) + Block / 2) * channels;
    Array<float> buffer(allocator);
    REQUIRE(buffer.TryResize(capacity + GuardSamples));
    for (float& sample : buffer) {
        sample = GuardValue;
    }

    REQUIRE(mixer.StartCapture(buffer.Data(), capacity));
    CHECK(mixer.IsCaptureActive());
    CHECK(mixer.CaptureSamplesWritten() == 0);
    float other[2] = {};
    CHECK(mixer.StartCapture(other, 2).Error() == ErrorCode::Busy);

    const Array<float> output = Render(rig, 3, allocator);
    CHECK(mixer.CaptureSamplesWritten() == capacity);
    CHECK(!mixer.IsCaptureActive());
    bool same = true;
    for (usize index = 0; index < capacity; ++index) {
        same = same && buffer[index] == output[index];
    }

    CHECK(same);
    bool guarded = true;
    for (usize index = capacity; index < buffer.Size(); ++index) {
        guarded = guarded && buffer[index] == GuardValue;
    }

    CHECK(guarded);

    // 다 찬 뒤의 새 캡처는 채택한 블록부터 쓴다.
    Array<float> next(allocator);
    const usize nextCapacity = static_cast<usize>(Block) * channels;
    REQUIRE(next.TryResize(nextCapacity));
    REQUIRE(mixer.StartCapture(next.Data(), nextCapacity));
    const Array<float> later = Render(rig, 1, allocator);
    CHECK(mixer.CaptureSamplesWritten() == nextCapacity);
    bool nextSame = true;
    for (usize index = 0; index < nextCapacity; ++index) {
        nextSame = nextSame && next[index] == later[index];
    }

    CHECK(nextSame);
}

// 중단: 그때까지 쓴 수(블록 단위)를 돌려주고, RT가 중단을 채택하면(IsCaptureReleased) 그 뒤로
// 버퍼를 쓰지 않는다. 채택 전에 중단하면 0이다. 진행 중 캡처가 없으면 NotFound다.
TEST(Audio_MixerDiagnostics_CaptureStop) {
    SystemAllocator allocator;
    const Signals signals;
    OfflineAudioRender rig = MakeRig(allocator);
    AudioMixer& mixer = rig.Mixer();
    CHECK(mixer.IsCaptureReleased());
    CHECK(mixer.StopCapture().Error() == ErrorCode::NotFound);
    Play(rig, RegisterMono(mixer, signals.ones), AudioMixer::MasterRoute());
    const uint32 channels = mixer.OutputChannelCount();
    const usize blockSamples = static_cast<usize>(Block) * channels;
    Array<float> buffer(allocator);
    REQUIRE(buffer.TryResize(blockSamples * 4));
    for (float& sample : buffer) {
        sample = GuardValue;
    }

    REQUIRE(mixer.StartCapture(buffer.Data(), buffer.Size()));
    CHECK(!mixer.IsCaptureReleased());
    (void)Render(rig, 2, allocator);
    CHECK(mixer.IsCaptureReleased());
    auto stopped = mixer.StopCapture();
    REQUIRE(stopped);
    CHECK(stopped.Value() == blockSamples * 2);
    CHECK(!mixer.IsCaptureActive());
    CHECK(!mixer.IsCaptureReleased());
    CHECK(mixer.StopCapture().Error() == ErrorCode::NotFound);
    (void)Render(rig, 2, allocator);
    CHECK(mixer.IsCaptureReleased());
    bool written = true;
    for (usize index = 0; index < blockSamples * 2; ++index) {
        written = written && buffer[index] == DirectGain;
    }

    bool untouched = true;
    for (usize index = blockSamples * 2; index < buffer.Size(); ++index) {
        untouched = untouched && buffer[index] == GuardValue;
    }

    CHECK(written);
    CHECK(untouched);

    // 채택 전 중단은 0이고 RT는 그 버퍼를 한 번도 쓰지 않는다.
    Array<float> early(allocator);
    REQUIRE(early.TryResize(blockSamples));
    for (float& sample : early) {
        sample = GuardValue;
    }

    REQUIRE(mixer.StartCapture(early.Data(), early.Size()));
    auto immediate = mixer.StopCapture();
    REQUIRE(immediate);
    CHECK(immediate.Value() == 0);
    (void)Render(rig, 1, allocator);
    CHECK(mixer.IsCaptureReleased());
    bool earlyUntouched = true;
    for (const float sample : early) {
        earlyUntouched = earlyUntouched && sample == GuardValue;
    }

    CHECK(earlyUntouched);
}

// 인자 검사: 빈 버퍼·0·채널 수의 배수가 아닌 크기는 InvalidArgument다.
TEST(Audio_MixerDiagnostics_CaptureArguments) {
    SystemAllocator allocator;
    OfflineAudioRender rig = MakeRig(allocator);
    AudioMixer& mixer = rig.Mixer();
    float samples[4] = {};
    CHECK(mixer.StartCapture(nullptr, 4).Error() == ErrorCode::InvalidArgument);
    CHECK(mixer.StartCapture(samples, 0).Error() == ErrorCode::InvalidArgument);
    CHECK(mixer.StartCapture(samples, 3).Error() == ErrorCode::InvalidArgument);
    CHECK(!mixer.IsCaptureActive());
    CHECK(mixer.CaptureSamplesWritten() == 0);
}

} // namespace audio_mixer_diagnostics_tests_file
