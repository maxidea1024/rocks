#include "AudioEngineTestSupport.h"

#include <AudioAssets/Modulation/ControlModulatorData.h>
#include <AudioAssets/SignalBus/SignalBusData.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <TestSupport/Test.h>

// AU10c3 엔진 신호 버스 시험이다(Docs/Design/AudioSystem 3.54.4절): 재생 send가 신호 버스 원본
// 재생으로 들림, 자동 버스가 참조 0에서 빠짐, 수동 Start·Stop·IsSignalBusActive와 Stop이 원본
// 재생을 끝냄, 유한 duration one-shot, 재생 중 SetSignalBusSend(level 바꾸기·덧붙이기), envelope
// follower 값이 버스 peak를 따라 오르내림·invert·follower만 쥔 버스, 입력 오류를 본다.
using namespace rocks;
namespace audio_signal_bus_engine_tests_file {

using namespace rocks::engine_audio_test;

namespace {

constexpr uint64 SignalKey = 0x5349474e414c3031ull;
constexpr uint64 FollowerKey = 0x464f4c4c4f573031ull;
constexpr uint64 InvertedFollowerKey = 0x464f4c4c4f573032ull;
constexpr float SourceLevel = 0.25f;
constexpr float LevelTolerance = 0.01f;
constexpr float FollowerTolerance = 0.02f;
// 1 block 지연과 ramp가 끝날 만큼의 프레임이다.
constexpr uint32 SettleFrames = 6;
// one-shot 신호 원본 길이(초)와 그 frame이 PumpFrames 몇 개를 넘는지다.
constexpr float OneShotSeconds = 0.05f;
constexpr uint32 OneShotMinFrames =
    static_cast<uint32>(OneShotSeconds * static_cast<float>(TestRate)) / PumpFrames;
constexpr uint32 SourceFrames = TestRate;

bool Near(float actual, float expected, float tolerance = LevelTolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

SignalBusTarget Target() noexcept {
    return SignalBusTarget{SignalKey, 1};
}

float Peak(AudioEngine& fixture) noexcept {
    Array<float> chunk(fixture.allocator);
    if (!chunk.TryResize(static_cast<usize>(PumpFrames) * 2)) {
        return -1.0f;
    }

    return CapturePeak(fixture, chunk).left;
}

// 버스를 읽는 mono 신호 버스 원본이다(duration 0 = loop).
SoundSourceRef SignalSound(Allocator& allocator, float duration = 0.0f) noexcept {
    SoundPlayable playable;
    playable.signalSource = true;
    playable.signalBus = Target();
    playable.signalChannels = 1;
    playable.signalDuration = duration;
    playable.looping = duration == 0.0f;
    auto made = SoundSourceRef::TryCreate(allocator, playable);
    return made ? made.Value() : SoundSourceRef{};
}

SoundSourceRef Source(AudioEngine& fixture) noexcept {
    return MakeSound(fixture.allocator,
                     MakeConstantPcm(fixture.allocator, SourceLevel, SourceFrames), true);
}

PlayOptions SendOptions(audio::AudioSignalStage stage = audio::AudioSignalStage::PostEffect,
                        float level = 1.0f) noexcept {
    PlayOptions options;
    options.signalBusSendCount = 1;
    options.signalBusSends[0] = PlaySignalBusSend{Target(), stage, level};
    return options;
}

// 사운드에 신호 send(PostEffect, level)를 둔 원 재생이다(enable이 거짓이면 send는 level 0).
SoundSourceRef SourceWithSend(AudioEngine& fixture, float level, bool enable) noexcept {
    SoundPlayable playable;
    playable.pcm = MakeConstantPcm(fixture.allocator, SourceLevel, SourceFrames);
    playable.looping = true;
    playable.enableSignalBusSends = enable;
    playable.signalBusSendCount = 1;
    playable.signalBusSends[0].bus = Target();
    playable.signalBusSends[0].level = level;
    auto made = SoundSourceRef::TryCreate(fixture.allocator, playable);
    return made ? made.Value() : SoundSourceRef{};
}

ControlModulatorRef Follower(Allocator& allocator, uint64 key, bool invert,
                             uint64 busKey = SignalKey) noexcept {
    auto made = SharedPtr<ControlModulatorData>::TryMake(allocator);
    if (!made) {
        return {};
    }

    ControlModulatorData& data = *made.Value();
    data.key = key;
    data.serial = NextControlModulationSerial();
    data.kind = ControlModulatorKind::EnvelopeFollower;
    data.follower.bus = SignalBusTarget{busKey, 1};
    data.follower.invert = invert;
    return ControlModulatorRef(Move(made.Value()));
}

float ValueOr(AudioEngine& fixture, uint64 key, float missing = -1.0f) noexcept {
    const Optional<float> value = fixture.audio->ControlValue(key);
    return value ? value.Value() : missing;
}

bool RunUntilFinished(AudioEngine& fixture, PlaybackHandle handle, uint32& frames) noexcept {
    for (frames = 0; frames < MaxTestFrames; ++frames) {
        if (fixture.audio->Status(handle) == PlaybackStatus::Finished) {
            return true;
        }

        if (!fixture.Frame()) {
            return false;
        }
    }

    return false;
}

} // namespace

// 재생 send(PostEffect) → 신호 버스 원본 재생이 같은 신호를 한 번 더 낸다(원 재생 + 원본 = 2배).
// 원 재생을 멈추면 원본은 무음을 읽는다. 둘 다 끝나면 자동 버스가 빠진다.
TEST(EngineAudio_SignalBusSendPlaysThroughSignalSound) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    auto source = fixture.audio->Play2D(Source(fixture), SendOptions());
    REQUIRE(source);
    REQUIRE(fixture.Frames(SettleFrames));
    // 2D mono 재생 하나의 출력이다(원본 재생도 같은 경로).
    const float direct = Peak(fixture);
    CHECK(direct > LevelTolerance);
    CHECK(fixture.audio->ControlStats().signalBuses == 1);
    CHECK(fixture.audio->ControlStats().signalBusVoices == 0);

    auto reader = fixture.audio->Play2D(SignalSound(fixture.allocator));
    REQUIRE(reader);
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(fixture.audio->Status(reader.Value()) == PlaybackStatus::Playing);
    CHECK(Near(Peak(fixture), direct * 2.0f));
    CHECK(fixture.audio->ControlStats().signalBuses == 1);
    CHECK(fixture.audio->ControlStats().signalBusVoices == 1);

    REQUIRE(fixture.audio->Stop(source.Value(), 0));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Near(Peak(fixture), 0.0f));
    // 원본 clip이 버스를 쥔다.
    CHECK(fixture.audio->ControlStats().signalBuses == 1);

    REQUIRE(fixture.audio->Stop(reader.Value(), 0));
    REQUIRE(fixture.RunUntilIdle());
    REQUIRE(fixture.Frames(2));
    CHECK(fixture.audio->ControlStats().signalBuses == 0);
    CHECK(fixture.audio->ControlStats().signalBusVoices == 0);
}

// PreEffect send는 gain 전이다(재생 volume 0.5여도 버스에는 원 신호).
TEST(EngineAudio_SignalBusPreEffectIgnoresVolume) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    PlayOptions options = SendOptions(audio::AudioSignalStage::PreEffect);
    options.volume = 0.5f;
    auto source = fixture.audio->Play2D(Source(fixture), Move(options));
    REQUIRE(source);
    REQUIRE(fixture.Frames(SettleFrames));
    const float half = Peak(fixture);
    CHECK(half > LevelTolerance);
    auto reader = fixture.audio->Play2D(SignalSound(fixture.allocator));
    REQUIRE(reader);
    REQUIRE(fixture.Frames(SettleFrames));
    // 원 재생(0.5배) + 원본(1배) = 3 × 원 재생.
    CHECK(Near(Peak(fixture), half * 3.0f));
    REQUIRE(fixture.audio->Stop(source.Value(), 0));
    REQUIRE(fixture.audio->Stop(reader.Value(), 0));
    REQUIRE(fixture.RunUntilIdle());
}

// 수동 Start는 send·원본 없이도 버스를 남긴다. Stop은 IsSignalBusActive를 바로 거짓으로 하고 이
// 버스를 읽는 원본 재생을 끝내며, 참조가 없으면 버스가 빠진다. 켜지 않은 버스의 Stop은 아무 일도
// 없다.
TEST(EngineAudio_SignalBusManualStartStop) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    CHECK(!fixture.audio->IsSignalBusActive(Target()));
    REQUIRE(fixture.audio->StartSignalBus(Target()));
    CHECK(fixture.audio->IsSignalBusActive(Target()));
    REQUIRE(fixture.audio->StartSignalBus(Target()));
    REQUIRE(fixture.Frames(2));
    CHECK(fixture.audio->ControlStats().signalBuses == 1);

    auto reader = fixture.audio->Play2D(SignalSound(fixture.allocator));
    REQUIRE(reader);
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(fixture.audio->Status(reader.Value()) == PlaybackStatus::Playing);

    REQUIRE(fixture.audio->StopSignalBus(Target()));
    CHECK(!fixture.audio->IsSignalBusActive(Target()));
    uint32 frames = 0;
    CHECK(RunUntilFinished(fixture, reader.Value(), frames));
    REQUIRE(fixture.RunUntilIdle());
    REQUIRE(fixture.Frames(2));
    CHECK(fixture.audio->ControlStats().signalBuses == 0);
    CHECK(fixture.audio->StopSignalBus(Target()).IsOk());
}

// 유한 duration 원본은 그 길이만큼 재생하고 끝난다. 시작 위치는 0만 받는다.
TEST(EngineAudio_SignalBusFiniteDurationEnds) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const SoundSourceRef oneShot = SignalSound(fixture.allocator, OneShotSeconds);
    REQUIRE(oneShot.IsValid());
    PlayOptions late;
    late.startFrame = 1;
    CHECK(fixture.audio->Play2D(oneShot, Move(late)).Error() == ErrorCode::InvalidArgument);

    auto reader = fixture.audio->Play2D(oneShot);
    REQUIRE(reader);
    uint32 frames = 0;
    CHECK(RunUntilFinished(fixture, reader.Value(), frames));
    CHECK(frames >= OneShotMinFrames);
    REQUIRE(fixture.RunUntilIdle());
    REQUIRE(fixture.Frames(2));
    CHECK(fixture.audio->ControlStats().signalBuses == 0);
}

// 재생 중 SetSignalBusSend: 같은 대상·지점은 level만 바꾸고(1 → 0), 다른 지점은 덧붙인다(PreEffect
// 0.5). 끝난 재생은 아무 일도 없다.
TEST(EngineAudio_SignalBusSendOverrides) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    auto source = fixture.audio->Play2D(Source(fixture), SendOptions());
    REQUIRE(source);
    auto reader = fixture.audio->Play2D(SignalSound(fixture.allocator));
    REQUIRE(reader);
    REQUIRE(fixture.Frames(SettleFrames));
    const float both = Peak(fixture);
    CHECK(both > LevelTolerance);

    REQUIRE(fixture.audio->SetSignalBusSend(source.Value(), audio::AudioSignalStage::PostEffect,
                                            Target(), 0.0f));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Near(Peak(fixture), both * 0.5f));

    REQUIRE(fixture.audio->SetSignalBusSend(source.Value(), audio::AudioSignalStage::PreEffect,
                                            Target(), 0.5f));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Near(Peak(fixture), both * 0.75f));

    REQUIRE(fixture.audio->Stop(source.Value(), 0));
    REQUIRE(fixture.audio->Stop(reader.Value(), 0));
    REQUIRE(fixture.RunUntilIdle());
    CHECK(
        fixture.audio
            ->SetSignalBusSend(source.Value(), audio::AudioSignalStage::PostEffect, Target(), 1.0f)
            .IsOk());
}

// envelope follower: 버스 peak를 따라 오르고(invert는 1 − peak), 소리가 멈추면 내려간다. follower만
// 쥔 버스도 칸을 차지하고, 모듈레이터를 놓으면 빠진다.
TEST(EngineAudio_SignalBusFollowerTracksBus) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const ControlModulatorRef follower = Follower(fixture.allocator, FollowerKey, false);
    const ControlModulatorRef inverted = Follower(fixture.allocator, InvertedFollowerKey, true);
    REQUIRE(follower && inverted);
    REQUIRE(fixture.audio->RetainControlModulator(follower));
    REQUIRE(fixture.audio->RetainControlModulator(inverted));
    REQUIRE(fixture.Frames(2));
    CHECK(Near(ValueOr(fixture, FollowerKey), 0.0f, FollowerTolerance));
    CHECK(Near(ValueOr(fixture, InvertedFollowerKey), 1.0f, FollowerTolerance));
    CHECK(fixture.audio->ControlStats().signalBuses == 1);
    CHECK(fixture.audio->ControlStats().signalBusFollowers == 2);

    auto source = fixture.audio->Play2D(Source(fixture), SendOptions());
    REQUIRE(source);
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Near(ValueOr(fixture, FollowerKey), SourceLevel, FollowerTolerance));
    CHECK(Near(ValueOr(fixture, InvertedFollowerKey), 1.0f - SourceLevel, FollowerTolerance));

    // release(0.1 s)로 내려간다.
    REQUIRE(fixture.audio->Stop(source.Value(), 0));
    REQUIRE(fixture.RunUntilIdle());
    for (uint32 frame = 0;
         frame < MaxTestFrames && ValueOr(fixture, FollowerKey) >= FollowerTolerance; ++frame) {
        REQUIRE(fixture.Frame());
    }

    CHECK(ValueOr(fixture, FollowerKey) < FollowerTolerance);
    CHECK(ValueOr(fixture, InvertedFollowerKey) > 1.0f - FollowerTolerance);
    CHECK(fixture.audio->ControlStats().signalBuses == 1);

    REQUIRE(fixture.audio->ReleaseControlModulator(FollowerKey));
    REQUIRE(fixture.audio->ReleaseControlModulator(InvertedFollowerKey));
    for (uint32 frame = 0;
         frame < MaxTestFrames && fixture.audio->ControlStats().signalBusFollowers != 0; ++frame) {
        REQUIRE(fixture.Frame());
    }

    REQUIRE(fixture.Frames(2));
    CHECK(fixture.audio->ControlStats().signalBusFollowers == 0);
    CHECK(fixture.audio->ControlStats().signalBuses == 0);
}

// 도는 envelope follower를 고치면 envelope을 이은 채 새 설정으로 간다(3.60c.4절): invert는 바로
// 1 − 값이고 0으로 떨어졌다 오르는 묶음이 없다. 버스를 바꾸면 값이 이어서 내려가고 앞 버스 칸은
// 그것을 쓰는 재생이 끝날 때 빠진다.
TEST(EngineAudio_SignalBusFollowerUpdate) {
    constexpr uint64 QuietSignalKey = 0x5349474e414c3032ull;
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.audio->RetainControlModulator(Follower(fixture.allocator, FollowerKey, false)));
    auto source = fixture.audio->Play2D(Source(fixture), SendOptions());
    REQUIRE(source);
    REQUIRE(fixture.Frames(SettleFrames));
    REQUIRE(Near(ValueOr(fixture, FollowerKey), SourceLevel, FollowerTolerance));

    REQUIRE(fixture.audio->UpdateControlModulator(Follower(fixture.allocator, FollowerKey, true)));
    for (uint32 frame = 0; frame < SettleFrames; ++frame) {
        REQUIRE(fixture.Frame());
        const float value = ValueOr(fixture, FollowerKey);
        CHECK(Near(value, SourceLevel, FollowerTolerance) ||
              Near(value, 1.0f - SourceLevel, FollowerTolerance));
    }

    CHECK(Near(ValueOr(fixture, FollowerKey), 1.0f - SourceLevel, FollowerTolerance));
    CHECK(fixture.audio->ControlStats().signalBuses == 1);
    CHECK(fixture.audio->ControlStats().signalBusFollowers == 1);

    // 바꿔 두기도 같은 칸을 이어서 고친다.
    REQUIRE(
        fixture.audio->OverrideControlModulator(Follower(fixture.allocator, FollowerKey, false)));
    for (uint32 frame = 0; frame < SettleFrames; ++frame) {
        REQUIRE(fixture.Frame());
        CHECK(ValueOr(fixture, FollowerKey) > SourceLevel - FollowerTolerance);
    }

    CHECK(Near(ValueOr(fixture, FollowerKey), SourceLevel, FollowerTolerance));
    CHECK(fixture.audio->ControlStats().signalBusFollowers == 1);
    REQUIRE(fixture.audio->ClearControlModulatorOverride(FollowerKey));

    // 소리 없는 버스로: release를 따라 단조로 내려간다.
    REQUIRE(fixture.audio->UpdateControlModulator(
        Follower(fixture.allocator, FollowerKey, false, QuietSignalKey)));
    REQUIRE(fixture.Frames(2));
    float previous = ValueOr(fixture, FollowerKey);
    CHECK(previous > 0.0f && previous < SourceLevel + FollowerTolerance);
    for (uint32 frame = 0; frame < SettleFrames; ++frame) {
        REQUIRE(fixture.Frame());
        const float value = ValueOr(fixture, FollowerKey);
        CHECK(value <= previous);
        previous = value;
    }

    // 옛 버스를 계속 들으면 SourceLevel에 머문다.
    CHECK(previous < 0.7f * SourceLevel);
    CHECK(fixture.audio->ControlStats().signalBuses == 2);
    REQUIRE(fixture.audio->Stop(source.Value(), 0));
    REQUIRE(fixture.RunUntilIdle());
    REQUIRE(fixture.Frames(2));
    CHECK(fixture.audio->ControlStats().signalBuses == 1);
    CHECK(fixture.audio->ControlStats().signalBusFollowers == 1);
}

// 입력 오류: 잘못된 대상(키 0·채널 9)·음수 level·지점 밖·send 수 초과.
TEST(EngineAudio_SignalBusInvalidInputs) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    CHECK(fixture.audio->StartSignalBus(SignalBusTarget{0, 1}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(fixture.audio->StartSignalBus(SignalBusTarget{SignalKey, 9}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(fixture.audio->StopSignalBus(SignalBusTarget{0, 1}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(!fixture.audio->IsSignalBusActive(SignalBusTarget{0, 1}));

    const SoundSourceRef source = Source(fixture);
    CHECK(fixture.audio->Play2D(source, SendOptions(audio::AudioSignalStage::PostEffect, -1.0f))
              .Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.audio->Play2D(source, SendOptions(static_cast<audio::AudioSignalStage>(3), 1.0f))
              .Error() == ErrorCode::InvalidArgument);
    PlayOptions crowded = SendOptions();
    crowded.signalBusSendCount = MaxSoundSignalBusSends + 1;
    CHECK(fixture.audio->Play2D(source, Move(crowded)).Error() == ErrorCode::CapacityExceeded);

    auto playing = fixture.audio->Play2D(source);
    REQUIRE(playing);
    CHECK(fixture.audio
              ->SetSignalBusSend(playing.Value(), audio::AudioSignalStage::PostEffect,
                                 SignalBusTarget{SignalKey, 0}, 1.0f)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.audio
              ->SetSignalBusSend(PlaybackHandle{}, audio::AudioSignalStage::PostEffect, Target(),
                                 1.0f)
              .Error() == ErrorCode::InvalidArgument);
    REQUIRE(fixture.audio->Stop(playing.Value(), 0));
    REQUIRE(fixture.RunUntilIdle());
}

// 사운드 send(level 0.5)는 원본 재생에 절반을 더한다. 재생 단위 send가 같은 대상·지점이면 level만
// 바꾼다(0.5 → 1). enableSignalBusSends를 끄면 send는 level 0이다(재생 단위 send 포함 — UE).
TEST(EngineAudio_SignalBusSoundSendsAndDisable) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    auto reader = fixture.audio->Play2D(SignalSound(fixture.allocator));
    REQUIRE(reader);
    auto source = fixture.audio->Play2D(SourceWithSend(fixture, 0.5f, true));
    REQUIRE(source);
    REQUIRE(fixture.Frames(SettleFrames));
    const float half = Peak(fixture);
    REQUIRE(fixture.audio->Stop(source.Value(), 0));
    REQUIRE(fixture.Frames(SettleFrames));
    // 원본만(무음) 남는다.
    CHECK(Near(Peak(fixture), 0.0f));

    auto overridden = fixture.audio->Play2D(SourceWithSend(fixture, 0.5f, true), SendOptions());
    REQUIRE(overridden);
    REQUIRE(fixture.Frames(SettleFrames));
    // 원 재생 d, 원본 0.5d(위) → 1d(재정의): d + 0.5d = half, d + d = 4/3 half.
    CHECK(Near(Peak(fixture), half * 4.0f / 3.0f));
    REQUIRE(fixture.audio->Stop(overridden.Value(), 0));
    REQUIRE(fixture.Frames(SettleFrames));

    auto disabled = fixture.audio->Play2D(SourceWithSend(fixture, 1.0f, false), SendOptions());
    REQUIRE(disabled);
    REQUIRE(fixture.Frames(SettleFrames));
    // 원 재생 d만 = 2/3 half.
    CHECK(Near(Peak(fixture), half * 2.0f / 3.0f));
    CHECK(fixture.audio->ControlStats().signalBuses == 1);
    REQUIRE(fixture.audio->Stop(disabled.Value(), 0));
    REQUIRE(fixture.audio->Stop(reader.Value(), 0));
    REQUIRE(fixture.RunUntilIdle());
}

// 같은 키를 다른 채널로 청하면 처음 채널을 두고 Warning·계수한다.
TEST(EngineAudio_SignalBusChannelMismatchCounted) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    auto source = fixture.audio->Play2D(Source(fixture), SendOptions());
    REQUIRE(source);
    REQUIRE(fixture.Frames(2));
    REQUIRE(fixture.audio->StartSignalBus(SignalBusTarget{SignalKey, 2}));
    REQUIRE(fixture.Frames(2));
    CHECK(fixture.audio->ControlStats().signalBuses == 1);
    CHECK(fixture.audio->ControlStats().signalBusChannelMismatches == 1);
    REQUIRE(fixture.audio->StopSignalBus(SignalBusTarget{SignalKey, 2}));
    REQUIRE(fixture.audio->Stop(source.Value(), 0));
    REQUIRE(fixture.RunUntilIdle());
    REQUIRE(fixture.Frames(2));
    CHECK(fixture.audio->ControlStats().signalBuses == 0);
}

// 신호 버스 원본은 재생 pitch를 무시한다(커서 진행 1 — UE와 같다).
TEST(EngineAudio_SignalBusSoundIgnoresPitch) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    auto source = fixture.audio->Play2D(Source(fixture), SendOptions());
    REQUIRE(source);
    REQUIRE(fixture.Frames(SettleFrames));
    const float direct = Peak(fixture);
    PlayOptions fast;
    fast.pitch = 2.0f;
    auto reader = fixture.audio->Play2D(SignalSound(fixture.allocator), Move(fast));
    REQUIRE(reader);
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Near(Peak(fixture), direct * 2.0f));
    REQUIRE(fixture.audio->Stop(source.Value(), 0));
    REQUIRE(fixture.audio->Stop(reader.Value(), 0));
    REQUIRE(fixture.RunUntilIdle());
}

// 버스 meter: RequestBusMetering이 켜면 신호 버스마다 크기, 채널, 에셋, 켠 방법, 읽는 수를 싣는다.
// SetBusMetering과 따로 켜고 둘 다 꺼야 멈춘다.
TEST(EngineAudio_SignalBusMeters) {
    constexpr uint64 ManualKey = SignalKey + 1;
    AssetId asset;
    asset.value = {0x5349474d45544552ull, 1};
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    AudioEngineSubsystem& audio = *fixture.audio;
    REQUIRE(audio.Play2D(Source(fixture), SendOptions()));
    REQUIRE(audio.Play2D(SignalSound(fixture.allocator)));
    auto listener = audio.ListenSignalBus(Target(), TestRate);
    REQUIRE(listener);
    const ControlModulatorRef follower = Follower(fixture.allocator, FollowerKey, false);
    REQUIRE(follower);
    REQUIRE(audio.RetainControlModulator(follower));
    REQUIRE(audio.StartSignalBus(SignalBusTarget{ManualKey, 2, asset}));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(!audio.IsBusMetering() && audio.SignalBusMeters().Size() == 0);

    audio.RequestBusMetering(true);
    CHECK(audio.IsBusMetering());
    REQUIRE(fixture.Frames(SettleFrames));
    const auto find = [&audio](uint64 key) noexcept {
        for (const AudioSignalBusMeterSample& meter : audio.SignalBusMeters()) {
            if (meter.key == key) {
                return meter;
            }
        }

        return AudioSignalBusMeterSample{};
    };
    const AudioSignalBusMeterSample heard = find(SignalKey);
    CHECK(audio.SignalBusMeters().Size() == 2);
    CHECK(Near(heard.peak, SourceLevel) && Near(heard.rms, SourceLevel));
    CHECK(heard.channels == 1 && !heard.manual && heard.asset.IsNull());
    // 신호 버스 원본 재생, follower, 듣기다.
    CHECK(heard.readers == 3);
    const AudioSignalBusMeterSample manual = find(ManualKey);
    CHECK(manual.key == ManualKey && manual.peak == 0.0f && manual.rms == 0.0f);
    CHECK(manual.channels == 2 && manual.manual && manual.asset == asset && manual.readers == 0);

    StringBuilder<> text(fixture.allocator);
    REQUIRE(audio.DescribeBuses(text));
    CHECK(text.View().Find(StringView("2 signal buses"), StringComparison::CaseSensitive) !=
          IndexNone);

    audio.SetBusMetering(true);
    audio.RequestBusMetering(false);
    REQUIRE(fixture.Frames(2));
    CHECK(audio.IsBusMetering() && audio.SignalBusMeters().Size() == 2);
    audio.SetBusMetering(false);
    REQUIRE(fixture.Frames(2));
    CHECK(!audio.IsBusMetering() && audio.SignalBusMeters().Size() == 0);
}

} // namespace audio_signal_bus_engine_tests_file
