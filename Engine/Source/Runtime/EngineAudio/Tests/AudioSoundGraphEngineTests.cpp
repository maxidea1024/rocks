#include "AudioEngineTestSupport.h"

#include <AudioAssets/SoundPcm.h>
#include <AudioAssets/WaveTableBank.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <EngineAudio/AudioEngineSettings.h>
#include <Core/Math/MathUtility.h>
#include <SoundGraph/SoundGraphGeneratorFactory.h>
#include <SoundGraph/SoundGraphProgram.h>
#include <TestSupport/Test.h>

// AU10f4b SoundGraph 엔진 재생 시험이다(Docs/Design/AudioSystem 3.57.6·3.57.18절): 그래프 팩토리
// 재생(생성기 원본), 파라미터(시작 전 값은 첫 블록 전에, 재생 중 값은 다음 블록부터), 모르는 이름·
// 다른 타입은 무시하고 계수, 그래프는 시작 위치를 StartTime으로 받는다. mono 원본의 Direct 패닝은
// 양쪽 0.5다. WaveTable·bank 파라미터(3.57.47절 f10d3)는 bank 배열 수로 확인한다.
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
// bank 수 그래프 clip 값이다(원소 둘이어도 master limiter에 닿지 않는다).
constexpr float BankClipLevel = 0.25f;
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
// looping이면 loop 그래프(가상화 대상 — 감쇠 1인 넓은 내부 반경의 비공간 감쇠)다. 출력 앞에 고정
// 이득 tail(Gain 기본값)을 한 번 더 곱하고, stereo면 같은 신호를 두 채널에 낸다(교체 시험).
SoundSourceRef LevelGraphSound(Allocator& allocator, bool looping = false,
                               SoundVirtualizationMode mode = SoundVirtualizationMode::Restart,
                               float tail = 1.0f, bool stereo = false) noexcept {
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
    auto last = builder.AddNode("Sound.Gain", {});
    auto clip = builder.AddClip(SharedPtr<const SoundPcm>(Move(pcm.Value())));
    auto level = builder.AddInput("Level", SoundPinType::Float, SoundValue::Float(DefaultLevel));
    if (!player || !gain || !last || !clip || !level) {
        return SoundSourceRef{};
    }

    SoundValue clipValue = SoundValue::Of(SoundPinType::Clip);
    clipValue.intValue = static_cast<int32>(clip.Value());
    const bool ok =
        builder.ConnectInput(SoundGraphOnPlayInput, player.Value(), 0).IsOk() &&
        builder.SetDefault(player.Value(), 2, clipValue).IsOk() &&
        builder.Connect(player.Value(), 10, gain.Value(), 0).IsOk() &&
        builder.ConnectInput(level.Value(), gain.Value(), 1).IsOk() &&
        builder.Connect(gain.Value(), 0, last.Value(), 0).IsOk() &&
        builder.SetDefault(last.Value(), 1, SoundValue::Float(tail)).IsOk() &&
        builder.SetOutputFormat(stereo ? audio::ChannelLayout::Stereo : audio::ChannelLayout::Mono)
            .IsOk() &&
        builder.ConnectOutput(0, last.Value(), 0).IsOk() &&
        (!stereo || builder.ConnectOutput(1, last.Value(), 0).IsOk()) &&
        builder.ConnectFinished(player.Value(), 1).IsOk();
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    if (!ok || !built) {
        return SoundSourceRef{};
    }

    auto factory = SharedPtr<SoundGraphGeneratorFactory>::TryMake(allocator, allocator,
                                                                  Move(built.Value()), TestRate);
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

// OnPlay → Clip Player(1.0 상수 clip) → Gain(Level = 배열 입력 Levels[0] — Get, trigger 입력 Pick)
// → mono 출력이다(3.57.31절 배열 파라미터).
SoundSourceRef ArrayLevelGraphSound(Allocator& allocator) noexcept {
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
    SoundNodeSettings floatArray;
    floatArray.ints[0] = static_cast<int32>(SoundPinType::FloatArray);
    auto player = builder.AddNode("Sound.ClipPlayer", mono);
    auto get = builder.AddNode("Sound.ArrayGet", floatArray);
    auto gain = builder.AddNode("Sound.Gain", {});
    auto clip = builder.AddClip(SharedPtr<const SoundPcm>(Move(pcm.Value())));
    auto levels = builder.AddInput("Levels", SoundPinType::FloatArray,
                                   SoundValue::Of(SoundPinType::FloatArray));
    auto pick =
        builder.AddInput("Pick", SoundPinType::Trigger, SoundValue::Of(SoundPinType::Trigger));
    if (!player || !get || !gain || !clip || !levels || !pick) {
        return SoundSourceRef{};
    }

    SoundValue clipValue = SoundValue::Of(SoundPinType::Clip);
    clipValue.intValue = static_cast<int32>(clip.Value());
    const bool ok = builder.ConnectInput(SoundGraphOnPlayInput, player.Value(), 0).IsOk() &&
                    builder.SetDefault(player.Value(), 2, clipValue).IsOk() &&
                    builder.ConnectInput(pick.Value(), get.Value(), 0).IsOk() &&
                    builder.ConnectInput(levels.Value(), get.Value(), 1).IsOk() &&
                    builder.Connect(player.Value(), 10, gain.Value(), 0).IsOk() &&
                    builder.Connect(get.Value(), 0, gain.Value(), 1).IsOk() &&
                    builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
                    builder.ConnectOutput(0, gain.Value(), 0).IsOk();
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    if (!ok || !built) {
        return SoundSourceRef{};
    }

    auto factory = SharedPtr<SoundGraphGeneratorFactory>::TryMake(allocator, allocator,
                                                                  Move(built.Value()), TestRate);
    if (!factory) {
        return SoundSourceRef{};
    }

    SoundPlayable playable;
    playable.generator = SharedPtr<SoundGeneratorFactory>(Move(factory.Value()));
    auto sound = SoundSourceRef::TryCreate(allocator, playable);
    return sound ? sound.Value() : SoundSourceRef{};
}

// OnPlay → Clip Player(BankClipLevel 상수 clip — master limiter 아래) → Gain(Level = bank 배열 입력
// Banks의 원소 수 — Num → Int To Float) → mono 출력이다. 입력
// Bank(WaveTableBank)·Table(WaveTable)은 파라미터 받기만 본다.
SoundSourceRef BankCountGraphSound(Allocator& allocator) noexcept {
    const uint32 frames = TestRate * GraphClipSeconds;
    auto pcm = SoundPcm::TryAllocate(allocator, 1, frames, TestRate);
    if (!pcm) {
        return SoundSourceRef{};
    }

    Span<float> samples = pcm.Value()->MutableChannel(0);
    for (uint32 frame = 0; frame < frames; ++frame) {
        samples[frame] = BankClipLevel;
    }

    SoundGraphBuilder builder(allocator);
    SoundNodeSettings mono;
    mono.ints[0] = 1;
    SoundNodeSettings bankArray;
    bankArray.ints[0] = static_cast<int32>(SoundPinType::WaveTableBankArray);
    SoundNodeSettings intToFloat;
    intToFloat.ints[0] = static_cast<int32>(SoundPinType::Int);
    intToFloat.ints[1] = static_cast<int32>(SoundPinType::Float);
    auto player = builder.AddNode("Sound.ClipPlayer", mono);
    auto count = builder.AddNode("Sound.ArrayNum", bankArray);
    auto convert = builder.AddNode("Sound.Convert", intToFloat);
    auto gain = builder.AddNode("Sound.Gain", {});
    auto clip = builder.AddClip(SharedPtr<const SoundPcm>(Move(pcm.Value())));
    auto banks = builder.AddInput("Banks", SoundPinType::WaveTableBankArray,
                                  SoundValue::Of(SoundPinType::WaveTableBankArray));
    const bool inputs =
        builder
            .AddInput("Bank", SoundPinType::WaveTableBank,
                      SoundValue::Of(SoundPinType::WaveTableBank))
            .IsOk() &&
        builder.AddInput("Table", SoundPinType::WaveTable, SoundValue::Of(SoundPinType::WaveTable))
            .IsOk();
    if (!player || !count || !convert || !gain || !clip || !banks || !inputs) {
        return SoundSourceRef{};
    }

    SoundValue clipValue = SoundValue::Of(SoundPinType::Clip);
    clipValue.intValue = static_cast<int32>(clip.Value());
    const bool ok = builder.ConnectInput(SoundGraphOnPlayInput, player.Value(), 0).IsOk() &&
                    builder.SetDefault(player.Value(), 2, clipValue).IsOk() &&
                    builder.ConnectInput(banks.Value(), count.Value(), 0).IsOk() &&
                    builder.Connect(count.Value(), 0, convert.Value(), 0).IsOk() &&
                    builder.Connect(player.Value(), 10, gain.Value(), 0).IsOk() &&
                    builder.Connect(convert.Value(), 0, gain.Value(), 1).IsOk() &&
                    builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
                    builder.ConnectOutput(0, gain.Value(), 0).IsOk();
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    if (!ok || !built) {
        return SoundSourceRef{};
    }

    auto factory = SharedPtr<SoundGraphGeneratorFactory>::TryMake(allocator, allocator,
                                                                  Move(built.Value()), TestRate);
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

// 재생 교체(3.57.10절): 같은 voice에서 새 그래프로 바꾸고(교차 페이드 뒤 새 그래프 출력), 같은
// 이름· 타입의 값 파라미터는 다시 적용한다. 출력 채널이 다른 그래프·그래프가 아닌 원본·범위 밖
// fade는 InvalidArgument다. 교체 중 인스턴스는 둘로 센다.
TEST(EngineAudio_SoundGraphReplace) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const SoundSourceRef sound = LevelGraphSound(fixture.allocator);
    const SoundSourceRef halved =
        LevelGraphSound(fixture.allocator, false, SoundVirtualizationMode::Restart, 0.5f);
    const SoundSourceRef stereo =
        LevelGraphSound(fixture.allocator, false, SoundVirtualizationMode::Restart, 1.0f, true);
    REQUIRE(sound.IsValid() && halved.IsValid() && stereo.IsValid());
    const PlaybackHandle handle = fixture.audio->Play2D(sound).Value();
    REQUIRE(fixture.audio->SetFloatParameter(handle, "Level", FirstLevel));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(GraphNear(GraphPeak(fixture), FirstLevel * GraphDirectGain));

    CHECK(fixture.audio->ReplaceGraph(handle, stereo, 0.0f).Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.audio->ReplaceGraph(handle, sound, -1.0f).Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.audio->ReplaceGraph(handle, SoundSourceRef{}, 0.0f).Error() ==
          ErrorCode::InvalidArgument);

    // 교차 페이드 0.1 s 뒤에는 새 그래프(꼬리 이득 0.5)에 캐시 값(Level 0.25)이 적용된 출력이다.
    constexpr float ReplaceFadeSeconds = 0.1f;
    REQUIRE(fixture.audio->ReplaceGraph(handle, halved, ReplaceFadeSeconds));
    REQUIRE(fixture.Frames(1));
    CHECK(fixture.audio->ControlStats().graphReplacements == 1);
    REQUIRE(fixture.Frames(SettleFrames * 4));
    CHECK(GraphNear(GraphPeak(fixture), FirstLevel * 0.5f * GraphDirectGain));
    CHECK(fixture.audio->ControlStats().graphInstances == 1);
    CHECK(fixture.audio->ControlStats().graphReplaceFailures == 0);
    REQUIRE(fixture.audio->Stop(handle, 0));
    REQUIRE(fixture.RunUntilIdle());
    CHECK(fixture.audio->ControlStats().graphInstances == 0);
}

// 배열 파라미터(3.57.31절): 시작 전 배열은 첫 블록 전에, 새 배열은 Pick 뒤에 나온다. 같은 내용은
// 쥔 소유자를 다시 써 상한에 닿지 않고, 다른 내용이 MaxGraphValueHolds를 넘으면 버리고 센다.
// 타입이 다르면 무시하고 센다, 원소 상한·비유한 수는 InvalidArgument다.
TEST(EngineAudio_SoundGraphArrayParameters) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const SoundSourceRef sound = ArrayLevelGraphSound(fixture.allocator);
    REQUIRE(sound.IsValid());
    const PlaybackHandle handle = fixture.audio->Play2D(sound).Value();
    const float first[] = {FirstLevel};
    const float second[] = {SecondLevel};
    REQUIRE(fixture.audio->SetFloatArrayParameter(handle, "Levels", Span<const float>(first)));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(GraphNear(GraphPeak(fixture), FirstLevel * GraphDirectGain));
    REQUIRE(fixture.audio->SetFloatArrayParameter(handle, "Levels", Span<const float>(second)));
    REQUIRE(fixture.audio->TriggerParameter(handle, "Pick"));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(GraphNear(GraphPeak(fixture), SecondLevel * GraphDirectGain));

    constexpr uint32 Repeats = 300;
    for (uint32 repeat = 0; repeat < Repeats; ++repeat) {
        REQUIRE(fixture.audio->SetFloatArrayParameter(handle, "Levels", Span<const float>(second)));
    }

    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(fixture.audio->ControlStats().graphParameterDropped == 0);
    for (uint32 repeat = 0; repeat < Repeats; ++repeat) {
        const float distinct[] = {static_cast<float>(repeat) * 1.0e-3f};
        REQUIRE(
            fixture.audio->SetFloatArrayParameter(handle, "Levels", Span<const float>(distinct)));
    }

    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(fixture.audio->ControlStats().graphParameterDropped > 0);

    REQUIRE(fixture.audio->SetStringParameter(handle, "Levels", "wrong type"));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(fixture.audio->ControlStats().graphParameterUnknown == 1);
    float tooMany[MaxSoundGraphArray + 1] = {};
    CHECK(fixture.audio->SetFloatArrayParameter(handle, "Levels", Span<const float>(tooMany))
              .Error() == ErrorCode::InvalidArgument);
    const float largest = NumericLimits<float>::Max();
    const float notFinite[] = {largest * 2.0f};
    CHECK(fixture.audio->SetFloatArrayParameter(handle, "Levels", Span<const float>(notFinite))
              .Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.audio->SetClipParameter(handle, "Levels", nullptr));
    REQUIRE(fixture.audio->Stop(handle, 0));
    REQUIRE(fixture.RunUntilIdle());
    CHECK(fixture.audio->ControlStats().generatorVoices == 0);
}

// WaveTable·bank 파라미터(3.57.47절 f10d3): bank 배열 값은 그래프가 원소 수로 읽고(null bank도
// 원소다), WaveTable·bank 값도 받는다(모르는 이름 계수 없음). 표가 없는 bank NotReady, 비유한 표본·
// 상한 초과 InvalidArgument다.
TEST(EngineAudio_SoundGraphWaveTableParameters) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const SoundSourceRef sound = BankCountGraphSound(fixture.allocator);
    REQUIRE(sound.IsValid());
    WaveTableBank loaded(fixture.allocator);
    auto data = SharedPtr<WaveTableBankData>::TryMake(fixture.allocator, fixture.allocator);
    REQUIRE(data);
    loaded.SetData(WaveTableBankRef(Move(data.Value())));
    const WaveTableBank empty(fixture.allocator);
    const PlaybackHandle handle = fixture.audio->Play2D(sound).Value();
    const WaveTableBank* one[] = {&loaded};
    REQUIRE(fixture.audio->SetWaveTableBankArrayParameter(handle, "Banks",
                                                          Span<const WaveTableBank* const>(one)));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(GraphNear(GraphPeak(fixture), BankClipLevel * GraphDirectGain));
    const WaveTableBank* two[] = {&loaded, nullptr};
    REQUIRE(fixture.audio->SetWaveTableBankArrayParameter(handle, "Banks",
                                                          Span<const WaveTableBank* const>(two)));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(GraphNear(GraphPeak(fixture), 2.0f * BankClipLevel * GraphDirectGain));

    const float ramp[] = {0.0f, 0.5f, 1.0f};
    REQUIRE(fixture.audio->SetWaveTableParameter(handle, "Table", Span<const float>(ramp)));
    REQUIRE(fixture.audio->SetWaveTableBankParameter(handle, "Bank", &loaded));
    REQUIRE(fixture.audio->SetWaveTableBankParameter(handle, "Bank", nullptr));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(fixture.audio->ControlStats().graphParameterUnknown == 0);

    CHECK(fixture.audio->SetWaveTableBankParameter(handle, "Bank", &empty).Error() ==
          ErrorCode::NotReady);
    const WaveTableBank* notLoaded[] = {&loaded, &empty};
    CHECK(fixture.audio
              ->SetWaveTableBankArrayParameter(handle, "Banks",
                                               Span<const WaveTableBank* const>(notLoaded))
              .Error() == ErrorCode::NotReady);
    const float largest = NumericLimits<float>::Max();
    const float notFinite[] = {largest * 2.0f};
    CHECK(fixture.audio->SetWaveTableParameter(handle, "Table", Span<const float>(notFinite))
              .Error() == ErrorCode::InvalidArgument);
    float tooMany[MaxSoundGraphArray + 1] = {};
    CHECK(
        fixture.audio->SetWaveTableParameter(handle, "Table", Span<const float>(tooMany)).Error() ==
        ErrorCode::InvalidArgument);
    const WaveTableBank* manyBanks[MaxSoundGraphArray + 1] = {};
    CHECK(fixture.audio
              ->SetWaveTableBankArrayParameter(handle, "Banks",
                                               Span<const WaveTableBank* const>(manyBanks))
              .Error() == ErrorCode::InvalidArgument);
    REQUIRE(fixture.audio->Stop(handle, 0));
    REQUIRE(fixture.RunUntilIdle());
    CHECK(fixture.audio->ControlStats().generatorVoices == 0);
}

} // namespace audio_sound_graph_engine_tests_file
