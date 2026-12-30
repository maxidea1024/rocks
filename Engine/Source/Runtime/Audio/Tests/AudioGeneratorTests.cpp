#include "AudioTestSupport.h"

#include <Audio/AudioGenerator.h>
#include <Audio/OfflineAudioRender.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>

// AU10f1 믹서 생성기 voice 시험이다(Docs/Design/AudioSystem 3.57.8·3.57.11·3.57.13절): 등록 규칙·
// 소유(Busy·StaleHandle·UnregisterClip 거부), 1배속 생성 출력, EndFrame 자연 끝(pitch 1·2), 다시
// 재생 Reset, PCM 큐(굶음 0 채움·계수, Finish 끝, CapacityExceeded, Reset 요청).
// 렌더는 OfflineAudioRender로 블록마다 직접 한다. mono 원본의 Direct 패닝은 양쪽 0.5다.
using namespace rocks;
namespace audio_generator_tests_file {

using namespace rocks::audio;

namespace {

constexpr uint32 Block = 256;
constexpr float DirectGain = 0.5f;
constexpr float Tolerance = 1.0e-5f;
constexpr float RampStep = 1.0e-4f;

bool Near(float actual, float expected) noexcept {
    return math::Abs(actual - expected) <= Tolerance;
}

// Started 호출 기록이다(3.57.44절 f7e — 횟수, 마지막 인자, 그때 생성 누계).
struct StartRecord {
    uint32 count = 0;
    uint64 mixFrame = 0;
    uint64 sourceFrame = 0;
    uint64 generatedAtStart = 0;
};

// frame 번호 × RampStep을 내고 endFrame(없으면 무한)에서 끝나는 mono 생성기다.
class RampGenerator final : public AudioGenerator {
public:
    explicit RampGenerator(uint64 end, uint32* resets = nullptr,
                           StartRecord* starts = nullptr) noexcept
        : end_(end), resets_(resets), starts_(starts) {
    }

    uint32 Channels() const noexcept override {
        return 1;
    }

    uint32 SampleRate() const noexcept override {
        return DefaultMixSampleRate;
    }

    void Generate(const PlanarView& out) noexcept override {
        for (uint32 frame = 0; frame < out.frameCount; ++frame) {
            const uint64 at = generated_ + frame;
            out.channels[0][frame] = at < end_ ? static_cast<float>(at) * RampStep : 0.0f;
        }

        generated_ += out.frameCount;
        if (end_ != NoGeneratorEndFrame && generated_ >= end_) {
            known_ = end_;
        }
    }

    uint64 EndFrame() const noexcept override {
        return known_;
    }

    void Reset() noexcept override {
        generated_ = 0;
        known_ = NoGeneratorEndFrame;
        if (resets_ != nullptr) {
            ++*resets_;
        }
    }

    void Started(uint64 mixFrame, uint64 sourceFrame) noexcept override {
        if (starts_ != nullptr) {
            ++starts_->count;
            starts_->mixFrame = mixFrame;
            starts_->sourceFrame = sourceFrame;
            starts_->generatedAtStart = generated_;
        }
    }

private:
    uint64 end_ = NoGeneratorEndFrame;
    uint64 generated_ = 0;
    uint64 known_ = NoGeneratorEndFrame;
    uint32* resets_ = nullptr;
    StartRecord* starts_ = nullptr;
};

OfflineAudioRender MakeRig(Allocator& allocator) noexcept {
    AudioMixerConfig config;
    config.blockFrames = Block;
    config.layout = ChannelLayout::Stereo;
    config.masterLimiterEnabled = false;
    config.maxVoices = 4;
    config.maxClips = 4;
    auto created = OfflineAudioRender::TryCreate(config, allocator);
    if (!created) {
        platform::Fatal("Generator test mixer was rejected");
    }

    return Move(created.Value());
}

AudioClipId RegisterRamp(AudioMixer& mixer, uint64 end, Allocator& allocator,
                         uint32* resets = nullptr, StartRecord* starts = nullptr) noexcept {
    auto made = UniquePtr<RampGenerator>::TryMake(allocator, end, resets, starts);
    if (!made) {
        platform::Fatal("Generator test generator was not allocated");
    }

    auto registered =
        mixer.RegisterGenerator(UniquePtr<AudioGenerator>(Move(made.Value())), allocator);
    if (!registered) {
        platform::Fatal("Generator test generator was rejected");
    }

    return registered.Value();
}

AudioVoiceHandle Play(OfflineAudioRender& rig, AudioClipId clip, float pitch = 1.0f) noexcept {
    auto voice = rig.Mixer().AcquireVoice();
    if (!voice) {
        platform::Fatal("Generator test voice was not acquired");
    }

    AudioVoiceParams params;
    params.pitch = pitch;
    auto play = rig.Mixer().PreparePlay(voice.Value(), clip, 0, false, params);
    if (!play || !rig.Submit(play.Value())) {
        platform::Fatal("Generator test play was rejected");
    }

    return voice.Value();
}

// blocks 블록을 렌더해 왼쪽 채널을 돌려준다.
Array<float> RenderLeft(OfflineAudioRender& rig, uint32 blocks, Allocator& allocator) noexcept {
    Array<float> interleaved(allocator);
    Array<float> left(allocator);
    const usize frames = static_cast<usize>(blocks) * Block;
    if (!interleaved.TryResize(frames * 2) || !left.TryResize(frames) ||
        !rig.Render(Span<float>(interleaved.Data(), interleaved.Size()), blocks)) {
        platform::Fatal("Generator test render failed");
    }

    for (usize frame = 0; frame < frames; ++frame) {
        left[frame] = interleaved[frame * 2];
    }

    return left;
}

// voice가 끝났으면 그 terminal을 돌려준다.
bool Finished(AudioMixer& mixer, AudioVoiceTerminal& out) noexcept {
    AudioVoiceTerminal terminals[4];
    const uint32 count = mixer.CollectFinished(Span<AudioVoiceTerminal>(terminals));
    if (count == 0) {
        return false;
    }

    out = terminals[0];
    return true;
}

} // namespace

// 등록 규칙과 소유: null·채널 3·rate 범위 밖 InvalidArgument, UnregisterClip은 생성기 칸에
// InvalidArgument, 묶인 voice가 있으면 Busy, 놓은 뒤 생성기를 돌려받고 낡은 handle은 StaleHandle,
// loop 재생은 InvalidArgument다.
TEST(Audio_GeneratorRegistration) {
    SystemAllocator allocator;
    OfflineAudioRender rig = MakeRig(allocator);
    AudioMixer& mixer = rig.Mixer();
    CHECK(mixer.RegisterGenerator(UniquePtr<AudioGenerator>{}, allocator).Error() ==
          ErrorCode::InvalidArgument);
    const AudioClipId clip = RegisterRamp(mixer, NoGeneratorEndFrame, allocator);
    CHECK(mixer.UnregisterClip(clip).Error() == ErrorCode::InvalidArgument);
    auto voice = mixer.AcquireVoice();
    REQUIRE(voice);
    CHECK(mixer.PreparePlay(voice.Value(), clip, 0, true, AudioVoiceParams{}).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(mixer.ReleaseVoice(voice.Value()));
    const AudioVoiceHandle playing = Play(rig, clip);
    (void)RenderLeft(rig, 1, allocator);
    CHECK(mixer.UnregisterGenerator(clip).Error() == ErrorCode::Busy);
    REQUIRE(mixer.RequestStop(playing, 0));
    AudioVoiceTerminal terminal;
    bool finished = false;
    for (uint32 block = 0; block < 4 && !finished; ++block) {
        (void)RenderLeft(rig, 1, allocator);
        finished = Finished(mixer, terminal);
    }

    REQUIRE(finished);
    (void)RenderLeft(rig, 1, allocator);
    REQUIRE(mixer.ReleaseVoice(playing));
    auto released = mixer.UnregisterGenerator(clip);
    REQUIRE(released);
    CHECK(released.Value()->Channels() == 1);
    CHECK(mixer.UnregisterGenerator(clip).Error() == ErrorCode::StaleHandle);
}

// 1배속 생성: 출력은 생성 값 × Direct 이득이고, EndFrame에서 자연 끝이다(앞 frame까지 들린다).
// pitch 2면 끝이 출력 frame 절반에서 온다. 같은 생성기를 다시 재생하면 Reset한다.
TEST(Audio_GeneratorOutputAndEnd) {
    SystemAllocator allocator;
    constexpr uint64 End = 1000;
    uint32 resets = 0;
    OfflineAudioRender rig = MakeRig(allocator);
    AudioMixer& mixer = rig.Mixer();
    const AudioClipId clip = RegisterRamp(mixer, End, allocator, &resets);
    const AudioVoiceHandle first = Play(rig, clip);
    Array<float> left = RenderLeft(rig, 6, allocator);
    bool ramp = true;
    for (uint32 frame = 0; frame < End; ++frame) {
        ramp = ramp && Near(left[frame], static_cast<float>(frame) * RampStep * DirectGain);
    }

    CHECK(ramp);
    CHECK(left[End] == 0.0f);
    AudioVoiceTerminal terminal;
    REQUIRE(Finished(mixer, terminal));
    CHECK(terminal.reason == AudioVoiceEndReason::NaturalEnd);
    CHECK(terminal.endMixFrame == End);
    CHECK(resets == 0);
    REQUIRE(mixer.ReleaseVoice(first));

    // 다시 재생: Reset 뒤 처음부터, pitch 2면 출력 500 frame에서 끝난다.
    const uint64 start = rig.Mixer().CompletedMixFrame();
    const AudioVoiceHandle second = Play(rig, clip, 2.0f);
    left = RenderLeft(rig, 4, allocator);
    CHECK(resets == 1);
    CHECK(Near(left[1], 2.0f * RampStep * DirectGain));
    REQUIRE(Finished(mixer, terminal));
    CHECK(terminal.reason == AudioVoiceEndReason::NaturalEnd);
    CHECK(terminal.endMixFrame == start + End / 2);
    REQUIRE(mixer.ReleaseVoice(second));
}

// voice 시작 알림(3.57.44절 f7e): 첫 재생은 그 블록의 믹스 frame·생성 frame 0으로, 다시 재생은
// Reset 뒤(생성 누계 0) 새 시작 frame으로 Started를 한 번씩 받는다.
TEST(Audio_GeneratorStartedFrame) {
    SystemAllocator allocator;
    constexpr uint64 End = 600;
    StartRecord starts;
    OfflineAudioRender rig = MakeRig(allocator);
    AudioMixer& mixer = rig.Mixer();
    const AudioClipId clip = RegisterRamp(mixer, End, allocator, nullptr, &starts);
    (void)RenderLeft(rig, 2, allocator);
    CHECK(starts.count == 0);
    const uint64 firstStart = mixer.CompletedMixFrame();
    const AudioVoiceHandle first = Play(rig, clip);
    (void)RenderLeft(rig, 4, allocator);
    CHECK(starts.count == 1);
    CHECK(starts.mixFrame == firstStart);
    CHECK(starts.sourceFrame == 0);
    CHECK(starts.generatedAtStart == 0);
    AudioVoiceTerminal terminal;
    REQUIRE(Finished(mixer, terminal));
    REQUIRE(mixer.ReleaseVoice(first));

    const uint64 secondStart = mixer.CompletedMixFrame();
    const AudioVoiceHandle second = Play(rig, clip);
    (void)RenderLeft(rig, 4, allocator);
    CHECK(starts.count == 2);
    CHECK(starts.mixFrame == secondStart);
    CHECK(starts.generatedAtStart == 0);
    REQUIRE(Finished(mixer, terminal));
    REQUIRE(mixer.ReleaseVoice(second));
}

// PCM 큐: 넣은 만큼 나오고 비면 0(굶음 계수·횟수), Finish 뒤 비면 끝, 자리가 모자라면
// CapacityExceeded(하나도 넣지 않음), Finish 뒤 Queue는 InvalidArgument, Reset 요청은 넣어 둔 PCM을
// 버린다.
TEST(Audio_GeneratorPcmQueue) {
    SystemAllocator allocator;
    constexpr uint32 Capacity = StreamRingMinFrames;
    constexpr uint32 Queued = 300;
    constexpr float Level = 0.25f;
    auto made = AudioPcmQueue::TryCreate(allocator, 1, DefaultMixSampleRate, Capacity);
    REQUIRE(made);
    SharedPtr<AudioPcmQueue> queue = made.Value();
    CHECK(AudioPcmQueue::TryCreate(allocator, 3, DefaultMixSampleRate, Capacity).Error() ==
          ErrorCode::InvalidArgument);
    PlanarBuffer pcm = audiotest::MakeBuffer(1, Queued, allocator);
    audiotest::Fill(pcm.View(Queued), Level);
    REQUIRE(queue->Queue(pcm.View(Queued)));
    // 자리가 모자라면 하나도 넣지 않는다(용량을 다 채운 다른 큐).
    auto other = AudioPcmQueue::TryCreate(allocator, 1, DefaultMixSampleRate, Capacity);
    REQUIRE(other);
    PlanarBuffer half = audiotest::MakeBuffer(1, Capacity / 2, allocator);
    REQUIRE(other.Value()->Queue(half.View(Capacity / 2)));
    REQUIRE(other.Value()->Queue(half.View(Capacity / 2)));
    CHECK(other.Value()->Queue(pcm.View(1)).Error() == ErrorCode::CapacityExceeded);
    CHECK(other.Value()->WritableFrames() == 0);

    OfflineAudioRender rig = MakeRig(allocator);
    AudioMixer& mixer = rig.Mixer();
    auto generator = CreatePcmQueueGenerator(queue, allocator);
    REQUIRE(generator);
    auto registered = mixer.RegisterGenerator(Move(generator.Value()), allocator);
    REQUIRE(registered);
    const AudioVoiceHandle voice = Play(rig, registered.Value());
    Array<float> left = RenderLeft(rig, 2, allocator);
    CHECK(Near(left[0], Level * DirectGain));
    CHECK(Near(left[Queued - 1], Level * DirectGain));
    CHECK(left[Queued] == 0.0f);
    CHECK(queue->StarvedFrames() != 0);
    CHECK(queue->StarvedEpisodes() == 1);

    // Reset 요청은 넣어 둔 PCM을 버린다(다음 Generate 앞에서).
    REQUIRE(queue->Queue(pcm.View(Queued)));
    queue->RequestReset();
    left = RenderLeft(rig, 1, allocator);
    CHECK(left[10] == 0.0f);

    REQUIRE(queue->Queue(pcm.View(Queued)));
    queue->Finish();
    CHECK(queue->Queue(pcm.View(Queued)).Error() == ErrorCode::InvalidArgument);
    left = RenderLeft(rig, 3, allocator);
    CHECK(Near(left[10], Level * DirectGain));
    AudioVoiceTerminal terminal;
    REQUIRE(Finished(mixer, terminal));
    CHECK(terminal.reason == AudioVoiceEndReason::NaturalEnd);
    REQUIRE(mixer.ReleaseVoice(voice));
}

} // namespace audio_generator_tests_file
