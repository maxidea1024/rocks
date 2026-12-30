#include "AudioTestSupport.h"

#include <Audio/AudioStreamRing.h>
#include <Audio/OfflineAudioRender.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>

// AU6b3 굶음 Skip·SkipToNow 믹서 시험이다(Docs/Design/AudioSystem 3.46.11절): 굶은 시간만큼 원본
// 위치를 건너뛴 뒤의 출력이 그 위치의 상주 재생 출력과 bit까지 같음(rate 같음·pitch 1), loop 감기,
// non-loop 끝에서 남은 빚 버리기, SkipToNow의 즉시 시작과 첫 PCM 뒤 clip 정책(Resume). 링은 시험이
// 블록마다 직접 채운다(시간 대기 없음).
using namespace rocks;
namespace audio_stream_skip_tests_file {

using namespace rocks::audio;

namespace {

constexpr uint32 Rate = DefaultMixSampleRate;
constexpr uint32 Block = 256;
constexpr uint32 Capacity = StreamRingMinFrames;
// 시작 수위를 넘겨 주는 앞부분 frame 수와 시험 상한 블록 수다.
constexpr uint32 FirstFeedFrames = 5000;
constexpr uint32 MaxBlocks = 400;

OfflineAudioRender MakeRig(Allocator& allocator) noexcept {
    AudioMixerConfig config;
    config.blockFrames = Block;
    config.masterLimiterEnabled = false;
    config.maxVoices = 8;
    config.maxClips = 8;
    auto created = OfflineAudioRender::TryCreate(config, allocator);
    if (!created) {
        platform::Fatal("Audio stream skip test configuration was rejected");
    }

    return Move(created.Value());
}

// 0이 없는 결정적 신호다(무음 구간과 헷갈리지 않게).
Array<float> Signal(Allocator& allocator, uint32 frames) noexcept {
    Array<float> out(allocator);
    CHECK(out.TryResize(frames));
    for (uint32 frame = 0; frame < frames; ++frame) {
        out[frame] = 0.25f + 0.5f * static_cast<float>((frame * 37u) % 101u) / 101.0f;
    }

    return out;
}

UniquePtr<AudioStreamRing> MakeRing(Allocator& allocator) noexcept {
    auto made = AudioStreamRing::TryCreate(allocator, 1, Capacity);
    if (!made) {
        platform::Fatal("Audio stream skip test ring was not created");
    }

    return Move(made.Value());
}

// 링에 source를 재생 순서로(loop면 감아서) 빈 칸만큼(또는 limit까지) 쓴다.
struct Feeder {
    const Array<float>* source = nullptr;
    uint64 cursor = 0;
    bool loop = false;

    uint32 Feed(AudioStreamRing& ring, uint32 limit = NumericLimits<uint32>::Max()) noexcept {
        uint32 written = 0;
        const uint32 end = static_cast<uint32>(source->Size());
        while (written < limit && ring.WritableFrames() > 0) {
            if (cursor >= end) {
                if (!loop) {
                    break;
                }

                cursor = 0;
            }

            uint32 frames = static_cast<uint32>(end - cursor);
            const uint32 writable = ring.WritableFrames();
            frames = frames < writable ? frames : writable;
            frames = frames < limit - written ? frames : limit - written;
            PlanarConstView view;
            view.channelCount = 1;
            view.frameCount = frames;
            view.channels[0] = source->Data() + cursor;
            CHECK(ring.Write(view));
            cursor += frames;
            written += frames;
        }

        return written;
    }

    bool Done() const noexcept {
        return !loop && cursor >= source->Size();
    }
};

AudioVoiceHandle PlayStream(OfflineAudioRender& rig, AudioStreamRing& ring, uint32 frames,
                            bool loop, bool skip, bool startNow, float pitch = 1.0f) noexcept {
    AudioStreamClipDesc desc;
    desc.ring = &ring;
    desc.channelCount = 1;
    desc.frameCount = frames;
    desc.sampleRate = Rate;
    desc.loop = loop;
    desc.skipStarvation = skip;
    desc.startNow = startNow;
    auto clip = rig.Mixer().RegisterStreamClip(desc);
    auto voice = rig.Mixer().AcquireVoice();
    if (!clip || !voice) {
        platform::Fatal("Audio stream skip test clip or voice was rejected");
    }

    AudioVoiceParams params;
    params.pitch = pitch;
    auto play = rig.Mixer().PreparePlay(voice.Value(), clip.Value(), 0, loop, params);
    if (!play) {
        platform::Fatal("Audio stream skip test play was rejected");
    }

    play.Value().mixFrame = 0;
    if (!rig.Submit(play.Value())) {
        platform::Fatal("Audio stream skip test play was not submitted");
    }

    return voice.Value();
}

void RenderBlock(OfflineAudioRender& rig, Array<float>& out) noexcept {
    float block[Block * 2] = {};
    REQUIRE(rig.Render(Span<float>(block, Block * 2), 1));
    for (uint32 frame = 0; frame < Block; ++frame) {
        CHECK(out.TryPushBack(block[frame * 2]));
    }
}

// 상주 clip을 blocks 블록 렌더한 왼쪽 채널이다(mix frame n = 원본 frame n — rate 같음).
Array<float> RenderResident(Allocator& allocator, const Array<float>& source, uint32 blocks,
                            bool loop) noexcept {
    OfflineAudioRender rig = MakeRig(allocator);
    AudioClipDesc desc;
    desc.channelCount = 1;
    desc.channels[0] = source.Data();
    desc.frameCount = static_cast<uint32>(source.Size());
    desc.sampleRate = Rate;
    auto clip = rig.Mixer().RegisterClip(desc);
    auto voice = rig.Mixer().AcquireVoice();
    if (!clip || !voice) {
        platform::Fatal("Audio stream skip test resident clip was rejected");
    }

    auto play = rig.Mixer().PreparePlay(voice.Value(), clip.Value(), 0, loop, AudioVoiceParams{});
    if (!play) {
        platform::Fatal("Audio stream skip test resident play was rejected");
    }

    play.Value().mixFrame = 0;
    if (!rig.Submit(play.Value())) {
        platform::Fatal("Audio stream skip test resident play was not submitted");
    }

    Array<float> out(allocator);
    for (uint32 block = 0; block < blocks; ++block) {
        RenderBlock(rig, out);
    }

    return out;
}

AudioVoiceStatus StatusOf(const AudioMixer& mixer, AudioVoiceHandle voice) noexcept {
    auto status = mixer.QueryVoice(voice);
    if (!status) {
        platform::Fatal("Audio stream skip test voice query failed");
    }

    return status.Value();
}

// 앞부분을 주고 링이 빈 뒤 dryBlocks 블록을 더 굶긴다. 굶은 frame 수를 돌려준다.
uint64 StarveAfterFirstFeed(OfflineAudioRender& rig, AudioStreamRing& ring, Feeder& feeder,
                            uint32 dryBlocks, Array<float>& out) noexcept {
    (void)feeder.Feed(ring, FirstFeedFrames);
    uint32 dry = 0;
    for (uint32 block = 0; block < MaxBlocks && dry < dryBlocks; ++block) {
        RenderBlock(rig, out);
        if (rig.Mixer().Counters().streamStarvedFrames > 0) {
            ++dry;
        }
    }

    return rig.Mixer().Counters().streamStarvedFrames;
}

// actual은 expected와 같은 앞부분 → 무음 starved frame → expected와 같은 자리(건너뛴 위치)다.
void CheckSkippedRun(const Array<float>& actual, const Array<float>& expected,
                     uint64 starved) noexcept {
    REQUIRE(actual.Size() <= expected.Size());
    usize prefix = 0;
    while (prefix < actual.Size() && actual[prefix] == expected[prefix]) {
        ++prefix;
    }

    REQUIRE(prefix > 0 && prefix + starved <= actual.Size());
    bool silent = true;
    for (usize index = prefix; index < prefix + starved; ++index) {
        silent = silent && actual[index] == 0.0f;
    }

    CHECK(silent);
    bool skipped = true;
    for (usize index = prefix + starved; index < actual.Size(); ++index) {
        skipped = skipped && actual[index] == expected[index];
    }

    CHECK(skipped);
}

} // namespace

// Skip: 굶은 frame만큼 원본 위치를 건너뛰어, 뒤 출력이 mix frame과 같은 원본 위치의 상주 출력과
// bit까지 같다(Resume이면 뒤로 밀린다 — Audio_Stream_StarvationInsertsSilence). 버린 frame 수는
// 굶은 frame 수와 같고, 끝은 NaturalEnd다.
TEST(Audio_StreamSkip_SkipsStarvedFrames) {
    SystemAllocator allocator;
    constexpr uint32 Frames = 30000;
    const Array<float> source = Signal(allocator, Frames);
    const Array<float> expected = RenderResident(allocator, source, MaxBlocks, false);
    OfflineAudioRender rig = MakeRig(allocator);
    UniquePtr<AudioStreamRing> ring = MakeRing(allocator);
    Feeder feeder;
    feeder.source = &source;
    const AudioVoiceHandle voice = PlayStream(rig, *ring, Frames, false, true, false);
    Array<float> actual(allocator);
    const uint64 starved = StarveAfterFirstFeed(rig, *ring, feeder, 3, actual);
    REQUIRE(starved > 0);
    CHECK(rig.Mixer().Counters().streamSkippedFrames == 0);
    for (uint32 block = 0; block < MaxBlocks / 2; ++block) {
        // 건너뛸 원본 frame을 버린 만큼 공급도 앞서 간다(생산자는 순서대로 쓴다).
        (void)feeder.Feed(*ring);
        if (feeder.Done()) {
            ring->MarkEnded();
        }

        RenderBlock(rig, actual);
    }

    CHECK(rig.Mixer().Counters().streamSkippedFrames == starved);
    CHECK(rig.Mixer().Counters().streamStarvedFrames == starved);
    const AudioVoiceStatus status = StatusOf(rig.Mixer(), voice);
    CHECK(status.state == AudioVoiceState::Finished &&
          status.endReason == AudioVoiceEndReason::NaturalEnd);
    // 끝 frame도 상주 재생과 같다(transport가 mix clock을 따라갔다).
    CHECK(status.endMixFrame == Frames);
    CheckSkippedRun(actual, expected, starved);
}

// Skip loop: 빚이 loop 끝을 넘으면 감은 위치에서 잇는다.
TEST(Audio_StreamSkip_LoopWraps) {
    SystemAllocator allocator;
    constexpr uint32 Frames = 6000;
    const Array<float> source = Signal(allocator, Frames);
    const Array<float> expected = RenderResident(allocator, source, MaxBlocks, true);
    OfflineAudioRender rig = MakeRig(allocator);
    UniquePtr<AudioStreamRing> ring = MakeRing(allocator);
    Feeder feeder;
    feeder.source = &source;
    feeder.loop = true;
    (void)PlayStream(rig, *ring, Frames, true, true, false);
    Array<float> actual(allocator);
    // 1000 frame 넘게 굶겨 빚(5000 + 굶은 frame)이 loop 끝 6000을 넘게 한다.
    const uint64 starved = StarveAfterFirstFeed(rig, *ring, feeder, 5, actual);
    REQUIRE(starved > Frames - FirstFeedFrames);
    for (uint32 block = 0; block < 60; ++block) {
        (void)feeder.Feed(*ring);
        RenderBlock(rig, actual);
    }

    CHECK(rig.Mixer().Counters().streamSkippedFrames == starved);
    CheckSkippedRun(actual, expected, starved);
}

// Skip non-loop 끝: 빚이 남은 frame보다 크면 끝까지 버리고(남은 빚은 버린다) NaturalEnd다.
TEST(Audio_StreamSkip_DebtPastEndEnds) {
    SystemAllocator allocator;
    constexpr uint32 Frames = 6000;
    const Array<float> source = Signal(allocator, Frames);
    OfflineAudioRender rig = MakeRig(allocator);
    UniquePtr<AudioStreamRing> ring = MakeRing(allocator);
    Feeder feeder;
    feeder.source = &source;
    const AudioVoiceHandle voice = PlayStream(rig, *ring, Frames, false, true, false);
    Array<float> actual(allocator);
    const uint64 starved = StarveAfterFirstFeed(rig, *ring, feeder, 5, actual);
    REQUIRE(starved > Frames - FirstFeedFrames);
    (void)feeder.Feed(*ring);
    REQUIRE(feeder.Done());
    ring->MarkEnded();
    RenderBlock(rig, actual);
    CHECK(rig.Mixer().Counters().streamSkippedFrames == Frames - FirstFeedFrames);
    const AudioVoiceStatus status = StatusOf(rig.Mixer(), voice);
    CHECK(status.state == AudioVoiceState::Finished &&
          status.endReason == AudioVoiceEndReason::NaturalEnd);
}

// SkipToNow: 시작 수위를 기다리지 않고 Play frame에서 시작하고(시작 대기 0), 첫 PCM까지 굶은 만큼
// 건너뛴다. 그 뒤 굶음은 clip 정책(Resume)이라 건너뛰지 않는다.
TEST(Audio_StreamSkip_SkipToNowStartsImmediately) {
    SystemAllocator allocator;
    constexpr uint32 Frames = 30000;
    constexpr uint32 WaitBlocks = 2;
    const Array<float> source = Signal(allocator, Frames);
    const Array<float> expected = RenderResident(allocator, source, MaxBlocks, false);
    OfflineAudioRender rig = MakeRig(allocator);
    UniquePtr<AudioStreamRing> ring = MakeRing(allocator);
    Feeder feeder;
    feeder.source = &source;
    const AudioVoiceHandle voice = PlayStream(rig, *ring, Frames, false, false, true);
    Array<float> actual(allocator);
    for (uint32 block = 0; block < WaitBlocks; ++block) {
        RenderBlock(rig, actual);
    }

    const AudioVoiceStatus started = StatusOf(rig.Mixer(), voice);
    CHECK(started.startMixFrame == 0);
    CHECK(rig.Mixer().Counters().streamStartDelayFrames == 0);
    CHECK(rig.Mixer().Counters().streamStarvedFrames == WaitBlocks * Block);
    // 링 한 칸 분량만 준다(첫 PCM). 건너뛴 뒤 출력은 mix frame과 같은 원본 위치다.
    (void)feeder.Feed(*ring);
    RenderBlock(rig, actual);
    CHECK(rig.Mixer().Counters().streamSkippedFrames == WaitBlocks * Block);
    usize index = WaitBlocks * Block;
    bool aligned = true;
    for (; index < actual.Size(); ++index) {
        aligned = aligned && actual[index] == expected[index];
    }

    CHECK(aligned);
    // 공급 없이 굶을 때까지 렌더한다 — Resume clip이라 더 건너뛰지 않는다.
    const uint64 starvedBefore = rig.Mixer().Counters().streamStarvedFrames;
    for (uint32 block = 0;
         block < MaxBlocks && rig.Mixer().Counters().streamStarvedFrames == starvedBefore;
         ++block) {
        RenderBlock(rig, actual);
    }

    CHECK(rig.Mixer().Counters().streamStarvedFrames > starvedBefore);
    (void)feeder.Feed(*ring);
    RenderBlock(rig, actual);
    CHECK(rig.Mixer().Counters().streamSkippedFrames == WaitBlocks * Block);
}

// pitch 2(리뷰 반영): 빚은 굶은 mix frame × 진행량이라 굶은 frame의 두 배를 버린다. 계수 스냅숏도
// 같은 값이다.
TEST(Audio_StreamSkip_PitchScalesDebt) {
    SystemAllocator allocator;
    constexpr uint32 Frames = 60000;
    constexpr float Pitch = 2.0f;
    const Array<float> source = Signal(allocator, Frames);
    OfflineAudioRender rig = MakeRig(allocator);
    UniquePtr<AudioStreamRing> ring = MakeRing(allocator);
    Feeder feeder;
    feeder.source = &source;
    (void)PlayStream(rig, *ring, Frames, false, true, false, Pitch);
    Array<float> actual(allocator);
    const uint64 starved = StarveAfterFirstFeed(rig, *ring, feeder, 3, actual);
    REQUIRE(starved > 0);
    (void)feeder.Feed(*ring);
    RenderBlock(rig, actual);
    CHECK(rig.Mixer().Counters().streamSkippedFrames == 2 * starved);
    CHECK(rig.Mixer().CountersSnapshot().streamSkippedFrames == 2 * starved);
}

} // namespace audio_stream_skip_tests_file
