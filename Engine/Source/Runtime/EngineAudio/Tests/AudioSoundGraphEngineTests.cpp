#include "AudioEngineTestSupport.h"

#include <AudioAssets/SoundPcm.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <EngineAudio/AudioEngineSettings.h>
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
// loop 그래프 감쇠의 내부 반경과 가청 거리 밖 위치(cm — 기본 falloff 3600)다.
constexpr float GraphInnerRadius = 400.0f;
constexpr double GraphFarDistance = 60000.0;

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
// looping이면 loop 그래프(가상화 대상 — 감쇠 1인 넓은 내부 반경의 비공간 감쇠)다.
SoundSourceRef
LevelGraphSound(Allocator& allocator, bool looping = false,
                SoundVirtualizationMode mode = SoundVirtualizationMode::Restart) noexcept {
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
    playable.looping = looping;
    playable.virtualizationMode = mode;
    if (looping) {
        SoundAttenuation attenuation;
        attenuation.spatialize = false;
        attenuation.shapeExtents.x = GraphInnerRadius;
        playable.attenuation = attenuation;
    }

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

// loop 그래프(oneShot 거짓): 가청 거리 밖이면 voice 없이 가상으로 시작하고(인스턴스 없음), 가상
// 동안 낸 값은 캐시에 남아 실현 때 적용된다(Restart — OnPlay부터). SeekRestart loop 그래프는 원본
// 검사가 거부한다.
TEST(EngineAudio_SoundGraphLoopVirtualization) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    CHECK(
        !LevelGraphSound(fixture.allocator, true, SoundVirtualizationMode::SeekRestart).IsValid());
    const SoundSourceRef sound = LevelGraphSound(fixture.allocator, true);
    REQUIRE(sound.IsValid());
    const AudioSceneId scene = fixture.audio->RegisterScene();
    auto played = fixture.audio->PlayAtInScene(scene, sound, Vec3d(GraphFarDistance, 0.0, 0.0));
    REQUIRE(played);
    const PlaybackHandle handle = played.Value();
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(fixture.audio->ControlStats().virtualPlaybacks == 1);
    CHECK(fixture.audio->ControlStats().registeredClips == 0);

    // 가상 동안 낸 값(Level 0.5 → 0.25)은 실현 때 적용된다.
    REQUIRE(fixture.audio->SetFloatParameter(handle, "Level", FirstLevel));
    fixture.audio->SetSceneListener(scene, Vec3d(GraphFarDistance, 0.0, 0.0), Quatd::Identity());
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(fixture.audio->ControlStats().virtualPlaybacks == 0);
    CHECK(fixture.audio->ControlStats().generatorVoices == 1);
    const float quarter = GraphPeak(fixture);
    REQUIRE(fixture.audio->SetFloatParameter(handle, "Level", DefaultLevel));
    REQUIRE(fixture.Frames(SettleFrames));
    const float half = GraphPeak(fixture);
    CHECK(quarter > 0.0f);
    CHECK(GraphNear(half, quarter * 2.0f));
    REQUIRE(fixture.audio->Stop(handle, 0));
    REQUIRE(fixture.RunUntilIdle());
    CHECK(fixture.audio->ControlStats().generatorVoices == 0);
}

// 블록 예산(3.57.8절): 예산 0 %(모든 블록이 넘는다 — 시간에 기대지 않는 결정적 시험)·연속 1블록이면
// 첫 블록에서 끝나고 graphBudgetStops를 센다. audio.graph.seed는 seed 흐름의 시작값이다. 통계는
// 인스턴스 수·arena byte를 센다.
TEST(EngineAudio_SoundGraphBudgetStop) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterEngineAudioSettings(context));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", "audio.graph.budgetpercent",
                                  "0"));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", "audio.graph.budgetblocks",
                                  "1"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    AudioEngine fixture(DeterministicOptions(true), &context);
    REQUIRE(fixture.initialized);
    const SoundSourceRef sound = LevelGraphSound(fixture.allocator);
    REQUIRE(sound.IsValid());
    REQUIRE(fixture.audio->Play2D(sound));
    REQUIRE(fixture.Frames(SettleFrames));
    REQUIRE(fixture.RunUntilIdle());
    const AudioControlStats stats = fixture.audio->ControlStats();
    CHECK(stats.graphBudgetStops == 1);
    CHECK(stats.graphInstances == 0 && stats.generatorVoices == 0);
}

// 통계: 도는 그래프의 인스턴스 수·arena byte·voice 수다.
TEST(EngineAudio_SoundGraphStats) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const SoundSourceRef sound = LevelGraphSound(fixture.allocator);
    REQUIRE(sound.IsValid());
    const PlaybackHandle handle = fixture.audio->Play2D(sound).Value();
    REQUIRE(fixture.Frames(SettleFrames));
    const AudioControlStats stats = fixture.audio->ControlStats();
    CHECK(stats.graphVoices == 1 && stats.graphInstances == 1);
    CHECK(stats.graphInstanceBytes > 0);
    CHECK(stats.graphBudgetStops == 0);
    REQUIRE(fixture.audio->Stop(handle, 0));
    REQUIRE(fixture.RunUntilIdle());
    CHECK(fixture.audio->ControlStats().graphInstances == 0);
}

} // namespace audio_sound_graph_engine_tests_file
