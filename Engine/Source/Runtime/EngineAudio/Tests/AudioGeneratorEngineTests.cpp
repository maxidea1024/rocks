#include "AudioEngineTestSupport.h"

#include <Audio/AudioGenerator.h>
#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>

// AU10f1 생성기 원본 엔진 시험이다(Docs/Design/AudioSystem 3.57.11·3.57.13절): 팩토리 재생(재생마다
// 생성기를 만들고 놓음), PCM 큐 재생(Finish로 끝, 큐는 한 번에 한 재생), 원본 검사(loop·시작 위치).
// mono 원본의 Direct 패닝은 양쪽 0.5다.
using namespace rocks;
namespace audio_generator_engine_tests_file {

using namespace rocks::engine_audio_test;

namespace {

constexpr float LevelTolerance = 1.0e-4f;
constexpr uint32 StartFrames = 6;
constexpr float ConstantLevel = 0.4f;
constexpr float QueueLevel = 0.2f;
constexpr float DirectGain = 0.5f;
constexpr uint32 QueueCapacity = audio::StreamRingMinFrames;

bool Near(float actual, float expected) noexcept {
    return math::Abs(actual - expected) <= LevelTolerance;
}

// 상수를 내는 무한 mono 생성기다(살아 있는 수를 센다).
class ConstantGenerator final : public audio::AudioGenerator {
public:
    explicit ConstantGenerator(uint32* alive) noexcept : alive_(alive) {
        ++*alive_;
    }

    ~ConstantGenerator() override {
        --*alive_;
    }

    ConstantGenerator(const ConstantGenerator&) = delete;
    ConstantGenerator& operator=(const ConstantGenerator&) = delete;

    uint32 Channels() const noexcept override {
        return 1;
    }

    uint32 SampleRate() const noexcept override {
        return TestRate;
    }

    void Generate(const audio::PlanarView& out) noexcept override {
        for (uint32 frame = 0; frame < out.frameCount; ++frame) {
            out.channels[0][frame] = ConstantLevel;
        }
    }

    uint64 EndFrame() const noexcept override {
        return audio::NoGeneratorEndFrame;
    }

    void Reset() noexcept override {
    }

private:
    uint32* alive_ = nullptr;
};

class ConstantFactory final : public SoundGeneratorFactory {
public:
    uint32 Channels() const noexcept override {
        return 1;
    }

    uint32 SampleRate() const noexcept override {
        return TestRate;
    }

    Result<UniquePtr<audio::AudioGenerator>> Create(Allocator& allocator) noexcept override {
        ++created;
        auto made = UniquePtr<ConstantGenerator>::TryMake(allocator, &alive);
        if (!made) {
            return Result<UniquePtr<audio::AudioGenerator>>::Failure(made.Error());
        }

        return Result<UniquePtr<audio::AudioGenerator>>::Success(
            UniquePtr<audio::AudioGenerator>(Move(made.Value())));
    }

    uint32 created = 0;
    uint32 alive = 0;
};

SoundSourceRef GeneratorSound(Allocator& allocator,
                              SharedPtr<SoundGeneratorFactory> factory) noexcept {
    SoundPlayable playable;
    playable.generator = Move(factory);
    auto sound = SoundSourceRef::TryCreate(allocator, playable);
    return sound ? sound.Value() : SoundSourceRef{};
}

float Peak(AudioEngine& fixture) noexcept {
    Array<float> chunk(fixture.allocator);
    if (!chunk.TryResize(static_cast<usize>(PumpFrames) * 2)) {
        return -1.0f;
    }

    return CapturePeak(fixture, chunk).left;
}

} // namespace

// 팩토리 재생: 재생마다 생성기를 하나 만들고(출력 = 생성 값 × Direct), 끝나면 제어 쪽에서 놓는다.
// loop·시작 위치가 있는 생성기 재생은 InvalidArgument다.
TEST(EngineAudio_GeneratorFactoryPlayback) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    auto made = SharedPtr<ConstantFactory>::TryMake(fixture.allocator);
    REQUIRE(made);
    ConstantFactory& factory = *made.Value().Get();
    const SoundSourceRef sound =
        GeneratorSound(fixture.allocator, SharedPtr<SoundGeneratorFactory>(made.Value()));
    REQUIRE(sound.IsValid());
    const PlaybackHandle handle = fixture.audio->Play2D(sound).Value();
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Near(Peak(fixture), ConstantLevel * DirectGain));
    CHECK(factory.created == 1 && factory.alive == 1);
    CHECK(fixture.audio->ControlStats().generatorVoices == 1);
    REQUIRE(fixture.audio->Stop(handle, 0));
    REQUIRE(fixture.RunUntilIdle());
    CHECK(factory.alive == 0);
    CHECK(fixture.audio->ControlStats().generatorVoices == 0);

    SoundPlayable looping;
    looping.generator = SharedPtr<SoundGeneratorFactory>(made.Value());
    looping.looping = true;
    CHECK(SoundSourceRef::TryCreate(fixture.allocator, looping).Error() ==
          ErrorCode::InvalidArgument);
    PlayOptions options;
    options.startFrame = 10;
    CHECK(fixture.audio->Play2D(sound, Move(options)).Error() == ErrorCode::InvalidArgument);
}

// PCM 큐 재생: 넣은 PCM이 나오고 Finish 뒤 비면 끝난다. 끝난 뒤에는 같은 큐로 다시 재생할 수
// 있다(큐 하나는 한 번에 한 재생).
TEST(EngineAudio_GeneratorPcmQueuePlayback) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    auto queue = audio::AudioPcmQueue::TryCreate(fixture.allocator, 1, TestRate, QueueCapacity);
    REQUIRE(queue);
    auto factory = MakePcmQueueFactory(queue.Value(), fixture.allocator);
    REQUIRE(factory);
    const SoundSourceRef sound = GeneratorSound(fixture.allocator, factory.Value());
    REQUIRE(sound.IsValid());
    Array<float> samples(fixture.allocator);
    REQUIRE(samples.TryResize(QueueCapacity / 2));
    for (float& sample : samples) {
        sample = QueueLevel;
    }

    audio::PlanarConstView pcm;
    pcm.channelCount = 1;
    pcm.frameCount = static_cast<uint32>(samples.Size());
    pcm.channels[0] = samples.Data();
    REQUIRE(queue.Value()->Queue(pcm));
    REQUIRE(fixture.audio->Play2D(sound));
    REQUIRE(fixture.Frames(2));
    CHECK(Near(Peak(fixture), QueueLevel * DirectGain));
    queue.Value()->Finish();
    REQUIRE(fixture.RunUntilIdle());
    CHECK(!queue.Value()->HasConsumer());
    CHECK(fixture.audio->ControlStats().generatorVoices == 0);
}

} // namespace audio_generator_engine_tests_file
