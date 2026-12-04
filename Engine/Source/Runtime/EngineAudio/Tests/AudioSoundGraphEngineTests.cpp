#include "AudioEngineTestSupport.h"

#include <AudioAssets/SoundPcm.h>
#include <Core/Math/MathUtility.h>
#include <SoundGraph/SoundGraphGeneratorFactory.h>
#include <SoundGraph/SoundGraphProgram.h>
#include <TestSupport/Test.h>

// AU10f4b SoundGraph 엔진 재생 시험이다(Docs/Design/AudioSystem 3.57.6·3.57.18절): 그래프 팩토리
// 재생(생성기 원본), 파라미터(시작 전 값은 첫 블록 전에, 재생 중 값은 다음 블록부터), 모르는 이름·
// 다른 타입은 무시하고 계수, 그래프는 시작 위치를 StartTime으로 받는다. mono 원본의 Direct 패닝은
// 양쪽 0.5다.
using namespace rocks;
namespace audio_sound_graph_engine_tests_file {

using namespace rocks::engine_audio_test;
using namespace rocks::soundgraph;

namespace {

constexpr float GraphLevelTolerance = 1.0e-4f;
constexpr float GraphDirectGain = 0.5f;
constexpr float DefaultLevel = 0.5f;
constexpr float FirstLevel = 0.25f;
constexpr float SecondLevel = 0.75f;
constexpr uint32 GraphClipSeconds = 4;
// Gain은 블록 ramp라 값이 바뀐 뒤 몇 블록 지나 잰다.
constexpr uint32 SettleFrames = 8;

bool GraphNear(float actual, float expected) noexcept {
    return math::Abs(actual - expected) <= GraphLevelTolerance;
}

float GraphPeak(AudioEngine& fixture) noexcept {
    Array<float> chunk(fixture.allocator);
    if (!chunk.TryResize(static_cast<usize>(PumpFrames) * 2)) {
        return -1.0f;
    }

    return CapturePeak(fixture, chunk).left;
}

// OnPlay → Clip Player(1.0 상수 clip) → Gain(파라미터 Level) → mono 출력인 재생 원본이다.
SoundSourceRef LevelGraphSound(Allocator& allocator) noexcept {
    const uint32 frames = TestRate * GraphClipSeconds;
    auto pcm = SoundPcm::TryAllocate(allocator, 1, frames, TestRate);
    if (!pcm) {
        return SoundSourceRef{};
    }

    Span<float> samples = pcm.Value()->MutableChannel(0);
    for (uint32 frame = 0; frame < frames; ++frame) {
        samples[frame] = 1.0f;
    }

    SoundGraphBuilder builder(allocator);
    SoundNodeSettings mono;
    mono.ints[0] = 1;
    auto player = builder.AddNode("Sound.ClipPlayer", mono);
    auto gain = builder.AddNode("Sound.Gain", {});
    auto clip = builder.AddClip(SharedPtr<const SoundPcm>(Move(pcm.Value())));
    auto level = builder.AddInput("Level", SoundPinType::Float, SoundValue::Float(DefaultLevel));
    if (!player || !gain || !clip || !level) {
        return SoundSourceRef{};
    }

    SoundValue clipValue = SoundValue::Of(SoundPinType::Clip);
    clipValue.intValue = static_cast<int32>(clip.Value());
    const bool ok = builder.ConnectInput(SoundGraphOnPlayInput, player.Value(), 0).IsOk() &&
                    builder.SetDefault(player.Value(), 2, clipValue).IsOk() &&
                    builder.Connect(player.Value(), 4, gain.Value(), 0).IsOk() &&
                    builder.ConnectInput(level.Value(), gain.Value(), 1).IsOk() &&
                    builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
                    builder.ConnectOutput(0, gain.Value(), 0).IsOk() &&
                    builder.ConnectFinished(player.Value(), 1).IsOk();
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    if (!ok || !built) {
        return SoundSourceRef{};
    }

    auto factory =
        SharedPtr<SoundGraphGeneratorFactory>::TryMake(allocator, Move(built.Value()), TestRate);
    if (!factory) {
        return SoundSourceRef{};
    }

    SoundPlayable playable;
    playable.generator = SharedPtr<SoundGeneratorFactory>(Move(factory.Value()));
    auto sound = SoundSourceRef::TryCreate(allocator, playable);
    return sound ? sound.Value() : SoundSourceRef{};
}

} // namespace

// 파라미터: 시작 전에 낸 값은 첫 블록 전에 적용되고, 재생 중 값은 다음 블록부터다. 모르는 이름·다른
// 타입은 무시하고 graphParameterUnknown을 센다.
TEST(EngineAudio_SoundGraphParameters) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const SoundSourceRef sound = LevelGraphSound(fixture.allocator);
    REQUIRE(sound.IsValid());
    const PlaybackHandle handle = fixture.audio->Play2D(sound).Value();
    REQUIRE(fixture.audio->SetFloatParameter(handle, "Level", FirstLevel));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(GraphNear(GraphPeak(fixture), FirstLevel * GraphDirectGain));
    REQUIRE(fixture.audio->SetFloatParameter(handle, "Level", SecondLevel));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(GraphNear(GraphPeak(fixture), SecondLevel * GraphDirectGain));

    // 모르는 이름·다른 타입·사용자 입력이 아닌 내장 입력은 무시하고 센다.
    REQUIRE(fixture.audio->SetFloatParameter(handle, "Missing", 1.0f));
    REQUIRE(fixture.audio->SetIntParameter(handle, "Level", 1));
    REQUIRE(fixture.audio->TriggerParameter(handle, "OnPlay"));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(fixture.audio->ControlStats().graphParameterUnknown == 3);
    CHECK(GraphNear(GraphPeak(fixture), SecondLevel * GraphDirectGain));
    CHECK(fixture.audio->SetFloatParameter(PlaybackHandle{}, "Level", 1.0f).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(fixture.audio->Stop(handle, 0));
    REQUIRE(fixture.RunUntilIdle());
    CHECK(fixture.audio->ControlStats().generatorVoices == 0);
}

// 시작 위치: 그래프는 시작 위치를 StartTime으로 받는다(생성기 원본인데도 거부하지 않는다). 기본
// 파라미터 값이 나온다.
TEST(EngineAudio_SoundGraphStartTime) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const SoundSourceRef sound = LevelGraphSound(fixture.allocator);
    REQUIRE(sound.IsValid());
    PlayOptions options;
    options.startFrame = TestRate;
    options.graphSeed = 7;
    auto played = fixture.audio->Play2D(sound, Move(options));
    REQUIRE(played);
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(GraphNear(GraphPeak(fixture), DefaultLevel * GraphDirectGain));
}

} // namespace audio_sound_graph_engine_tests_file
