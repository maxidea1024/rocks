#include <Audio/AudioMixer.h>
#include <Audio/AudioSignalPatchRing.h>
#include <Audio/OfflineAudioRender.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>

// AU10f7d 신호 버스 patch 시험이다(Docs/Design/AudioSystem 3.57.44절): 링 쓰기·읽기(interleaved
// 왕복), 전부 아니면 버림(dropped), 모자란 읽기, 무음·버리기, 채널 수 차이(남는 채널 0), 생성 검사,
// 믹서 Read patch(블록 끝 버스 버퍼 → 링), Write patch(링 → 다음 블록 버스 버퍼), patch 칸·검사
// 오류와 놓은 뒤 재사용 frame, 최종 출력 patch와 신호 버스 meter(3.61.5절). Offline 렌더(블록 256,
// stereo, limiter 끔).
using namespace rocks;
namespace audio_signal_patch_tests_file {

using namespace rocks::audio;

namespace {

constexpr uint32 Block = 256;
constexpr uint32 ClipFrames = 8192;
constexpr uint32 RingFrames = 16;
constexpr uint32 PatchRingFrames = 8 * Block;
constexpr float First = 0.25f;
constexpr float Second = -0.5f;
constexpr float MeterTolerance = 1.0e-6f;

struct Ones {
    Ones() noexcept {
        for (float& sample : samples) {
            sample = 1.0f;
        }
    }

    float samples[ClipFrames];
};

UniquePtr<AudioSignalPatchRing> MakeRing(Allocator& allocator, uint32 channels,
                                         uint32 frames) noexcept {
    auto ring = AudioSignalPatchRing::TryCreate(allocator, channels, frames);
    if (!ring) {
        platform::Fatal("Signal patch ring was not created");
    }

    return Move(ring.Value());
}

OfflineAudioRender MakeRig(Allocator& allocator, bool limiter = false) noexcept {
    AudioMixerConfig config;
    config.blockFrames = Block;
    config.layout = ChannelLayout::Stereo;
    config.masterLimiterEnabled = limiter;
    config.maxVoices = 8;
    config.maxClips = 8;
    auto created = OfflineAudioRender::TryCreate(config, allocator);
    if (!created) {
        platform::Fatal("Signal patch test configuration was rejected");
    }

    return Move(created.Value());
}

AudioSignalBusHandle Bus(AudioMixer& mixer, uint32 channels = 1) noexcept {
    auto bus = mixer.AcquireSignalBus(channels);
    if (!bus) {
        platform::Fatal("Signal patch test bus was not acquired");
    }

    return bus.Value();
}

void Play(OfflineAudioRender& rig, AudioClipId clip, const AudioVoiceRoute& route) noexcept {
    auto voice = rig.Mixer().AcquireVoice();
    if (!voice) {
        platform::Fatal("Signal patch test voice was not acquired");
    }

    auto play = rig.Mixer().PreparePlay(voice.Value(), clip, 0, true, AudioVoiceParams{}, route);
    if (!play || !rig.Submit(play.Value())) {
        platform::Fatal("Signal patch test play was rejected");
    }
}

AudioClipId RegisterOnes(OfflineAudioRender& rig, const Ones& ones) noexcept {
    AudioClipDesc desc;
    desc.channels[0] = ones.samples;
    desc.channelCount = 1;
    desc.frameCount = ClipFrames;
    desc.sampleRate = DefaultMixSampleRate;
    auto clip = rig.Mixer().RegisterClip(desc);
    if (!clip) {
        platform::Fatal("Signal patch test clip was rejected");
    }

    return clip.Value();
}

// 1을 bus로만 보내는 재생 voice다(Master level 0).
void PlayOnesInto(OfflineAudioRender& rig, const Ones& ones, AudioSignalBusHandle bus,
                  float level = 1.0f) noexcept {
    AudioVoiceRoute route = AudioMixer::MasterRoute();
    route.sends[0].level = 0.0f;
    route.signalSendCount = 1;
    route.signalSends[0].bus = bus;
    route.signalSends[0].level = level;
    Play(rig, RegisterOnes(rig, ones), route);
}

// bus를 읽어 Master로 내는 신호 버스 원본 voice다.
void PlayBusToMaster(OfflineAudioRender& rig, AudioSignalBusHandle bus) noexcept {
    AudioSignalClipDesc desc;
    desc.bus = bus;
    desc.channelCount = 1;
    auto clip = rig.Mixer().RegisterSignalClip(desc);
    if (!clip) {
        platform::Fatal("Signal patch test signal clip was rejected");
    }

    Play(rig, clip.Value(), AudioMixer::MasterRoute());
}

Array<float> Render(OfflineAudioRender& rig, uint32 blocks, Allocator& allocator) noexcept {
    Array<float> output(allocator);
    if (!output.TryResize(static_cast<usize>(blocks) * Block * 2) ||
        !rig.Render(Span<float>(output.Data(), output.Size()), blocks)) {
        platform::Fatal("Signal patch test render failed");
    }

    return output;
}

float Left(const Array<float>& output, uint32 frame) noexcept {
    return output[static_cast<usize>(frame) * 2];
}

} // namespace

// 2채널 쓰기 → 읽기 왕복, 무음, 버리기, 읽을 수 있는 frame 수다.
TEST(Audio_SignalPatchRingRoundTrip) {
    SystemAllocator allocator;
    UniquePtr<AudioSignalPatchRing> ring = MakeRing(allocator, 2, RingFrames);
    CHECK(ring->Channels() == 2);
    CHECK(ring->CapacityFrames() == RingFrames);
    const float left[] = {First, Second, First};
    const float right[] = {Second, First, Second};
    const float* sources[] = {left, right};
    REQUIRE(ring->Write(sources, 2, 3));
    REQUIRE(ring->WriteSilence(2));
    CHECK(ring->AvailableFrames() == 5);

    float outLeft[3] = {};
    float outRight[3] = {};
    float* targets[] = {outLeft, outRight};
    CHECK(ring->Read(targets, 2, 3) == 3);
    CHECK(outLeft[0] == First);
    CHECK(outLeft[1] == Second);
    CHECK(outRight[0] == Second);
    CHECK(outRight[2] == Second);
    CHECK(ring->Read(targets, 2, 3) == 2);
    CHECK(outLeft[0] == 0.0f);
    CHECK(outRight[1] == 0.0f);
    // 꺼내지 못한 자리는 건드리지 않는다.
    CHECK(outLeft[2] == First);

    REQUIRE(ring->Write(sources, 2, 3));
    CHECK(ring->Discard(2) == 2);
    CHECK(ring->AvailableFrames() == 1);
    CHECK(ring->Dropped() == 0);
    CHECK(ring->Underruns() == 0);
}

// 자리가 모자라면 아무것도 넣지 않고 dropped, 읽는 쪽이 센 부족은 underruns다. 감싸 돌아도 순서가
// 맞다.
TEST(Audio_SignalPatchRingOverflow) {
    SystemAllocator allocator;
    UniquePtr<AudioSignalPatchRing> ring = MakeRing(allocator, 1, 4);
    const float values[] = {1.0f, 2.0f, 3.0f, 4.0f, 5.0f};
    const float* sources[] = {values};
    REQUIRE(ring->Write(sources, 1, 3));
    CHECK(!ring->Write(sources, 1, 2));
    CHECK(ring->Dropped() == 1);
    CHECK(ring->AvailableFrames() == 3);

    float out[4] = {};
    float* targets[] = {out};
    CHECK(ring->Read(targets, 1, 2) == 2);
    const float* tail[] = {values + 3};
    REQUIRE(ring->Write(tail, 1, 2));
    CHECK(ring->Read(targets, 1, 4) == 3);
    CHECK(out[0] == 3.0f);
    CHECK(out[1] == 4.0f);
    CHECK(out[2] == 5.0f);
    ring->NoteUnderrun();
    CHECK(ring->Underruns() == 1);
    CHECK(!ring->WriteSilence(5));
    CHECK(ring->Dropped() == 2);
}

// 원본이 링보다 적으면 남는 링 채널 0(null 채널도 무음), 대상이 링보다 많으면 남는 대상 0이다.
// 원본이 많으면 남는 원본은 버린다. 채널 0·9·용량 0은 InvalidArgument다.
TEST(Audio_SignalPatchRingChannels) {
    SystemAllocator allocator;
    UniquePtr<AudioSignalPatchRing> ring = MakeRing(allocator, 2, RingFrames);
    const float mono[] = {First};
    const float* oneSource[] = {mono};
    REQUIRE(ring->Write(oneSource, 1, 1));
    const float* nullSource[] = {mono, nullptr};
    REQUIRE(ring->Write(nullSource, 2, 1));
    const float extra[] = {Second};
    const float* threeSources[] = {mono, mono, extra};
    REQUIRE(ring->Write(threeSources, 3, 1));

    float a[3] = {};
    float b[3] = {9.0f, 9.0f, 9.0f};
    float c[3] = {9.0f, 9.0f, 9.0f};
    float* targets[] = {a, b, c};
    CHECK(ring->Read(targets, 3, 3) == 3);
    CHECK(a[0] == First);
    CHECK(b[0] == 0.0f);
    CHECK(b[1] == 0.0f);
    CHECK(b[2] == First);
    CHECK(c[0] == 0.0f);
    CHECK(c[2] == 0.0f);

    CHECK(AudioSignalPatchRing::TryCreate(allocator, 0, RingFrames).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(
        AudioSignalPatchRing::TryCreate(allocator, MaxSignalBusChannels + 1, RingFrames).Error() ==
        ErrorCode::InvalidArgument);
    CHECK(AudioSignalPatchRing::TryCreate(allocator, 1, 0).Error() == ErrorCode::InvalidArgument);
}

// Read patch: 블록 끝마다 그 블록 버스 버퍼(재생 voice send — 같은 블록)를 링에 쓴다. 링이 버스보다
// 채널이 많으면 남는 채널은 0이다.
TEST(Audio_SignalPatchRead) {
    SystemAllocator allocator;
    const Ones ones;
    OfflineAudioRender rig = MakeRig(allocator);
    const AudioSignalBusHandle bus = Bus(rig.Mixer());
    PlayOnesInto(rig, ones, bus);
    UniquePtr<AudioSignalPatchRing> ring = MakeRing(allocator, 2, PatchRingFrames);
    AudioSignalPatchDesc desc;
    desc.bus = bus;
    desc.direction = AudioSignalPatchDirection::Read;
    desc.ring = ring.Get();
    REQUIRE(rig.Mixer().AcquireSignalPatch(desc));
    constexpr uint32 Blocks = 3;
    (void)Render(rig, Blocks, allocator);
    REQUIRE(ring->AvailableFrames() == Blocks * Block);

    Array<float> left(allocator);
    Array<float> right(allocator);
    REQUIRE(left.TryResize(Blocks * Block));
    REQUIRE(right.TryResize(Blocks * Block));
    float* targets[] = {left.Data(), right.Data()};
    REQUIRE(ring->Read(targets, 2, Blocks * Block) == Blocks * Block);
    CHECK(left[0] == 1.0f);
    CHECK(left[Blocks * Block - 1] == 1.0f);
    CHECK(right[Block] == 0.0f);
}

// Write patch: 블록 끝마다 링에서 한 블록을 꺼내 다음 블록 버스 버퍼에 더한다 — 첫 블록은 무음,
// 링에 둔 두 블록이 그다음 두 블록에 들리고, 링이 비면 다시 무음이다.
TEST(Audio_SignalPatchWrite) {
    SystemAllocator allocator;
    const Ones ones;
    OfflineAudioRender rig = MakeRig(allocator);
    const AudioSignalBusHandle bus = Bus(rig.Mixer());
    PlayBusToMaster(rig, bus);
    UniquePtr<AudioSignalPatchRing> ring = MakeRing(allocator, 1, PatchRingFrames);
    const float* sources[] = {ones.samples};
    REQUIRE(ring->Write(sources, 1, 2 * Block));
    AudioSignalPatchDesc desc;
    desc.bus = bus;
    desc.direction = AudioSignalPatchDirection::Write;
    desc.ring = ring.Get();
    REQUIRE(rig.Mixer().AcquireSignalPatch(desc));
    const Array<float> output = Render(rig, 4, allocator);
    CHECK(Left(output, Block / 2) == 0.0f);
    CHECK(Left(output, Block + Block / 2) > 0.01f);
    CHECK(Left(output, 2 * Block + Block / 2) > 0.01f);
    CHECK(Left(output, 3 * Block + Block / 2) == 0.0f);
    CHECK(ring->AvailableFrames() == 0);
}

// 검사: 링 없음 InvalidArgument, 잡지 않은 버스 StaleHandle, MaxSignalPatches 뒤 CapacityExceeded,
// 놓기는 지금 frame에서 세 블록 뒤를 돌려주고 두 번 놓으면 StaleHandle, 놓은 칸은 그 frame 전에는
// 다시 쓰지 않는다.
TEST(Audio_SignalPatchErrors) {
    SystemAllocator allocator;
    OfflineAudioRender rig = MakeRig(allocator);
    AudioMixer& mixer = rig.Mixer();
    const AudioSignalBusHandle bus = Bus(mixer);
    UniquePtr<AudioSignalPatchRing> ring = MakeRing(allocator, 1, RingFrames);
    AudioSignalPatchDesc desc;
    desc.bus = bus;
    CHECK(mixer.AcquireSignalPatch(desc).Error() == ErrorCode::InvalidArgument);
    desc.ring = ring.Get();
    AudioSignalPatchDesc stale = desc;
    stale.bus.generation += 1;
    CHECK(mixer.AcquireSignalPatch(stale).Error() == ErrorCode::StaleHandle);

    AudioSignalPatchHandle handles[MaxSignalPatches];
    for (uint32 index = 0; index < MaxSignalPatches; ++index) {
        auto acquired = mixer.AcquireSignalPatch(desc);
        REQUIRE(acquired);
        handles[index] = acquired.Value();
    }

    CHECK(mixer.AcquireSignalPatch(desc).Error() == ErrorCode::CapacityExceeded);
    auto released = mixer.ReleaseSignalPatch(handles[0]);
    REQUIRE(released);
    CHECK(released.Value() == mixer.CompletedMixFrame() + 3 * Block);
    CHECK(mixer.ReleaseSignalPatch(handles[0]).Error() == ErrorCode::StaleHandle);
    // 놓은 칸은 아직 RT가 볼 수 있어 다시 쓰지 않는다.
    CHECK(mixer.AcquireSignalPatch(desc).Error() == ErrorCode::CapacityExceeded);
    (void)Render(rig, 4, allocator);
    CHECK(mixer.CompletedMixFrame() >= released.Value());
    CHECK(mixer.AcquireSignalPatch(desc));
}

// Output patch: limiter와 자르기 뒤의 최종 출력을 그대로 링에 쓴다(버스는 보지 않는다). 채널 수가
// 출력과 다르면 InvalidArgument다. 놓으면 더 쓰지 않는다.
TEST(Audio_SignalPatchOutput) {
    constexpr uint32 Blocks = 4;
    // 넷이 겹치면 1을 넘어 limiter가 줄인다(mono의 Direct 패닝은 한쪽 0.5).
    constexpr uint32 Voices = 4;
    SystemAllocator allocator;
    const Ones ones;
    OfflineAudioRender rig = MakeRig(allocator, true);
    AudioMixer& mixer = rig.Mixer();
    const AudioClipId clip = RegisterOnes(rig, ones);
    for (uint32 voice = 0; voice < Voices; ++voice) {
        Play(rig, clip, AudioMixer::MasterRoute());
    }

    UniquePtr<AudioSignalPatchRing> mono = MakeRing(allocator, 1, PatchRingFrames);
    UniquePtr<AudioSignalPatchRing> ring = MakeRing(allocator, 2, PatchRingFrames);
    AudioSignalPatchDesc desc;
    desc.direction = AudioSignalPatchDirection::Output;
    desc.ring = mono.Get();
    CHECK(mixer.AcquireSignalPatch(desc).Error() == ErrorCode::InvalidArgument);
    desc.ring = ring.Get();
    auto patch = mixer.AcquireSignalPatch(desc);
    REQUIRE(patch);

    const Array<float> output = Render(rig, Blocks, allocator);
    REQUIRE(ring->AvailableFrames() == Blocks * Block);
    Array<float> left(allocator);
    Array<float> right(allocator);
    REQUIRE(left.TryResize(Blocks * Block));
    REQUIRE(right.TryResize(Blocks * Block));
    float* targets[] = {left.Data(), right.Data()};
    REQUIRE(ring->Read(targets, 2, Blocks * Block) == Blocks * Block);
    bool same = true;
    float peak = 0.0f;
    for (uint32 frame = 0; frame < Blocks * Block; ++frame) {
        const usize sample = static_cast<usize>(frame) * 2;
        same = same && left[frame] == output[sample] && right[frame] == output[sample + 1];
        peak = math::Max(peak, left[frame]);
    }

    CHECK(same);
    CHECK(peak > 0.0f && peak <= 1.0f);

    auto released = mixer.ReleaseSignalPatch(patch.Value());
    REQUIRE(released);
    (void)Render(rig, Blocks, allocator);
    CHECK(mixer.CompletedMixFrame() >= released.Value());
    (void)ring->Discard(PatchRingFrames);
    (void)Render(rig, 1, allocator);
    CHECK(ring->AvailableFrames() == 0);
}

// 신호 버스 meter: 믹스 버스 meter와 함께 켜고 끄고, 마지막 Reset 뒤의 peak와 RMS를 누적한다.
TEST(Audio_SignalBusMeter) {
    SystemAllocator allocator;
    const Ones ones;
    OfflineAudioRender rig = MakeRig(allocator);
    AudioMixer& mixer = rig.Mixer();
    const AudioSignalBusHandle bus = Bus(mixer);
    const AudioSignalBusHandle quiet = Bus(mixer, 2);
    (void)Render(rig, 1, allocator);
    CHECK(mixer.SignalBusMeter(bus).peak == 0.0f);

    // 무음 한 블록과 1 한 블록을 더하면 RMS는 √½이다.
    mixer.SetBusMetering(true);
    (void)Render(rig, 1, allocator);
    PlayOnesInto(rig, ones, bus);
    PlayOnesInto(rig, ones, quiet, 0.25f);
    (void)Render(rig, 1, allocator);
    AudioBusMeter meter = mixer.SignalBusMeter(bus);
    CHECK(meter.peak == 1.0f);
    CHECK(math::Abs(meter.rms - math::Sqrt(0.5f)) < MeterTolerance);
    // mono는 stereo 버스의 두 칸에 0.5씩 간다(3.50.4절).
    constexpr float QuietPeak = 0.125f;
    meter = mixer.SignalBusMeter(quiet);
    CHECK(meter.peak == QuietPeak);
    CHECK(math::Abs(meter.rms - QuietPeak * math::Sqrt(0.5f)) < MeterTolerance);

    mixer.ResetBusMeters();
    (void)Render(rig, 1, allocator);
    meter = mixer.SignalBusMeter(bus);
    CHECK(meter.peak == 1.0f && math::Abs(meter.rms - 1.0f) < MeterTolerance);

    // 끄면 마지막 값이 남는다. 이전 generation과 범위 밖은 0이다.
    mixer.SetBusMetering(false);
    mixer.ResetBusMeters();
    (void)Render(rig, 1, allocator);
    CHECK(mixer.SignalBusMeter(bus).peak == 1.0f);
    AudioSignalBusHandle stale = bus;
    ++stale.generation;
    CHECK(mixer.SignalBusMeter(stale).peak == 0.0f);
    AudioSignalBusHandle outside = bus;
    outside.index = MaxSignalBuses;
    CHECK(mixer.SignalBusMeter(outside).peak == 0.0f);
    CHECK(mixer.SignalBusMeter(AudioSignalBusHandle{}).peak == 0.0f);
}

} // namespace audio_signal_patch_tests_file
