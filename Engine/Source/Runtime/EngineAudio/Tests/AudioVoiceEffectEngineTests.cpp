#include "AudioEngineTestSupport.h"

#include <Audio/Decibels.h>
#include <AudioAssets/AudioAssetsTypes.h>
#include <AudioAssets/AudioObjectKey.h>
#include <AudioAssets/MixBusData.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SoundDynamicsPreset.generated.h>
#include <AudioAssets/SoundDynamicsPreset.h>
#include <AudioAssets/SoundEffectChain.generated.h>
#include <AudioAssets/SoundEffectChain.h>
#include <AudioAssets/SoundEffectPreset.generated.h>
#include <AudioAssets/SoundBitCrusherPreset.generated.h>
#include <AudioAssets/SoundBitCrusherPreset.h>
#include <AudioAssets/SoundChorusPreset.generated.h>
#include <AudioAssets/SoundChorusPreset.h>
#include <AudioAssets/SoundFilterPreset.generated.h>
#include <AudioAssets/SoundFilterPreset.h>
#include <AudioAssets/SoundFoldbackPreset.generated.h>
#include <AudioAssets/SoundFoldbackPreset.h>
#include <AudioAssets/SoundMidSideSpreaderPreset.generated.h>
#include <AudioAssets/SoundMidSideSpreaderPreset.h>
#include <AudioAssets/SoundPannerPreset.generated.h>
#include <AudioAssets/SoundPannerPreset.h>
#include <AudioAssets/SoundPhaserPreset.generated.h>
#include <AudioAssets/SoundPhaserPreset.h>
#include <AudioAssets/SoundRingModulationPreset.generated.h>
#include <AudioAssets/SoundRingModulationPreset.h>
#include <AudioAssets/SoundStereoDelayPreset.generated.h>
#include <AudioAssets/SoundStereoDelayPreset.h>
#include <AudioAssets/SoundWaveShaperPreset.generated.h>
#include <AudioAssets/SoundWaveShaperPreset.h>
#include <AudioAssets/SoundEqPreset.generated.h>
#include <AudioAssets/SoundEqPreset.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Math/MathUtility.h>
#include <Core/Module/ModuleEntry.h>
#include <EngineAudio/AudioEngineSettings.h>
#include <Object/ObjectRegistry.h>
#include <TestSupport/Test.h>

// AU17b 소리마다 거는 효과 시험이다(Docs/Design/AudioSystem 3.72.3·3.72.6절).
// - 에셋: 프리셋과 체인의 값 스냅숏(기본값, 범위 밖, 빈 칸, 상한), 사운드에 실리는 체인.
// - 엔진(Inline 제어 + Manual 렌더): 재생의 체인이 사운드 것을 이김, 프리셋·체인 갱신, 채널과 칸
//   부족, CVar, 꼬리의 수명과 정지, 동시 발음, 음소거, 페이드, voice 여유.
// 크기는 limiter(peak, knee 0)가 정상 상태에서 문턱으로 맞추는 값으로 본다. mono 원본은 Direct로
// 절반이 나간다.
using namespace rocks;
namespace audio_voice_effect_engine_tests_file {

using namespace rocks::engine_audio_test;

namespace {

constexpr float LevelTolerance = 1.0e-4f;
constexpr uint32 StartFrames = 6;
// Play에서 Started가 게임에 닿기까지의 프레임 수다.
constexpr uint32 StartDelivery = 3;
constexpr uint32 MaxWaitFrames = 400;
constexpr float SourceValue = 0.2f;
constexpr float DirectLevel = 0.1f;
constexpr float DirectGain = 0.5f;
constexpr float SoundThresholdDb = -30.0f;
constexpr float OtherThresholdDb = -24.0f;
constexpr float DelayMs = 200.0f;
constexpr float DelayMaximumMs = 400.0f;
constexpr uint32 ShortFrames = 4800;
// 짧은 소리가 끝나고 메아리가 아직 나기 전까지의 프레임 수다(4800 < 12 × 512 < 9600).
constexpr uint32 GapFrames = 12;
constexpr uint64 SoundPresetKey = 0xA101;
constexpr uint64 OtherPresetKey = 0xA102;
constexpr uint64 DelayPresetKey = 0xA103;
constexpr uint64 SoundChainKey = 0xC101;
constexpr uint64 GroupKey = 0xB101;

bool Near(float actual, float expected, float tolerance = LevelTolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

float Limited(float thresholdDb) noexcept {
    return audio::DecibelsToLinear(thresholdDb) * DirectGain;
}

SoundEffectValue Limiter(uint64 presetKey, float thresholdDb) noexcept {
    SoundEffectValue value;
    value.presetKey = presetKey;
    value.params = audio::MakeAudioEffectParams(audio::AudioEffectKind::Dynamics);
    audio::DynamicsSettings& settings = value.params.dynamics.settings;
    settings.mode = audio::DynamicsMode::Limiter;
    settings.peakMode = audio::EnvelopePeakMode::Peak;
    settings.linkMode = audio::DynamicsLinkMode::Disabled;
    settings.thresholdDb = thresholdDb;
    settings.kneeBandwidthDb = 0.0f;
    settings.lookaheadMs = 0.0f;
    settings.attackMs = audio::MinDynamicsAttackMs;
    settings.releaseMs = audio::MinDynamicsReleaseMs;
    settings.analogMode = false;
    return value;
}

// 지연한 소리만 낸다.
SoundEffectValue Delay() noexcept {
    SoundEffectValue value;
    value.presetKey = DelayPresetKey;
    value.params = audio::MakeAudioEffectParams(audio::AudioEffectKind::Delay);
    value.params.delay.maximumDelayMs = DelayMaximumMs;
    value.params.delay.delayMs = DelayMs;
    return value;
}

SoundEffectChainRef Chain(Allocator& allocator, std::initializer_list<SoundEffectValue> effects,
                          bool playTails = false, uint32 bypassMask = 0,
                          uint64 chainKey = SoundChainKey) noexcept {
    auto made = SharedPtr<SoundEffectChainValue>::TryMake(allocator);
    if (!made) {
        return {};
    }

    SoundEffectChainValue& chain = *made.Value().Get();
    chain.chainKey = chainKey;
    chain.serial = NextMixBusSerial();
    chain.playTails = playTails;
    chain.bypassMask = bypassMask;
    for (const SoundEffectValue& effect : effects) {
        chain.entries[chain.count++] = effect;
    }

    return SoundEffectChainRef(made.Value());
}

struct SoundSetup {
    uint32 frames = TestRate;
    bool looping = true;
    bool grouped = false;
    AssetId asset;
};

SoundSourceRef Sound(Allocator& allocator, SoundEffectChainRef chain,
                     const SoundSetup& setup = {}) noexcept {
    SoundPlayable playable;
    playable.pcm = MakeConstantPcm(allocator, SourceValue, setup.frames);
    playable.looping = setup.looping;
    playable.effectChain = Move(chain);
    playable.asset = setup.asset;
    if (setup.grouped) {
        playable.concurrencyCount = 1;
        playable.concurrency[0].key = GroupKey;
        playable.concurrency[0].settings.maxCount = 1;
        playable.concurrency[0].settings.resolutionRule = SoundConcurrencyRule::PreventNew;
    }

    auto made = SoundSourceRef::TryCreate(allocator, playable);
    return made ? made.Value() : SoundSourceRef{};
}

// 메아리를 남기는 짧은 소리다.
SoundSourceRef Echoing(Allocator& allocator, bool grouped = false, AssetId asset = {}) noexcept {
    return Sound(allocator, Chain(allocator, {Delay()}, true),
                 SoundSetup{ShortFrames, false, grouped, asset});
}

float Peak(AudioEngine& fixture) noexcept {
    Array<float> chunk(fixture.allocator);
    if (!chunk.TryResize(static_cast<usize>(PumpFrames) * 2)) {
        return -1.0f;
    }

    return CapturePeak(fixture, chunk).left;
}

// frames 동안의 가장 큰 크기다.
float PeakOver(AudioEngine& fixture, uint32 frames) noexcept {
    float peak = 0.0f;
    for (uint32 frame = 0; frame < frames; ++frame) {
        peak = math::Max(peak, Peak(fixture));
    }

    return peak;
}

template <class Condition>
bool RunUntil(AudioEngine& fixture, Condition condition) noexcept {
    for (uint32 frame = 0; frame < MaxWaitFrames; ++frame) {
        if (condition(fixture.audio->ControlStats())) {
            return true;
        }

        if (!fixture.Frame()) {
            return false;
        }
    }

    return false;
}

bool HasTail(const AudioControlStats& stats) noexcept {
    return stats.tailPlaybacks != 0;
}

struct AssetRig {
    explicit AssetRig(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator),
          registered(static_cast<bool>(RegisterAudioAssetsTypes(registration))),
          objects(allocator, types, {0x564f494345465831ull, 1}) {
    }

    template <class T>
    ObjectHandle Make() noexcept {
        auto made = objects.NewObject<T>(objects.OwnerAccess(), TypeIdOf<T>());
        return made ? made.Value().Handle() : ObjectHandle{};
    }

    TypeRegistry types;
    ModuleRegistration registration;
    bool registered = false;
    ObjectRegistry objects;
};

// 칸 하나를 더하고 preset을 가리킨다(null이면 빈 칸).
bool AddEntry(AssetRig& rig, ObjectHandle owner, SoundEffectChain& chain, ObjectHandle preset,
              bool bypass = false) noexcept {
    const ObjectAccessContext& access = rig.objects.OwnerAccess();
    auto index = rig.objects.AddElement(access, owner, chain.entries);
    if (!index) {
        return false;
    }

    SoundEffectChainEntry& entry = chain.entries[index.Value()];
    entry.bypass = bypass;
    return preset.IsNull() || rig.objects
                                  .SetElementReference(access, owner, chain.entries, index.Value(),
                                                       entry.preset, preset)
                                  .IsOk();
}

} // namespace

// 프리셋 둘의 값: 기본값은 UE 소스 효과의 것(dynamics의 peak 기본값이 버스와 다르다), 키는 객체
// 키, 범위 밖은 InvalidArgument다.
TEST(EngineAudio_SoundEffectPresetSnapshots) {
    SystemAllocator allocator;
    AssetRig rig(allocator);
    REQUIRE(rig.registered);
    const ObjectAccessContext& access = rig.objects.OwnerAccess();
    const ObjectHandle eqHandle = rig.Make<SoundEqPreset>();
    const ObjectHandle dynamicsHandle = rig.Make<SoundDynamicsPreset>();
    REQUIRE(!eqHandle.IsNull() && !dynamicsHandle.IsNull());
    auto eqBorrow = rig.objects.Resolve<SoundEqPreset>(access, eqHandle);
    auto dynamicsBorrow = rig.objects.Resolve<SoundDynamicsPreset>(access, dynamicsHandle);
    REQUIRE(eqBorrow && dynamicsBorrow);
    SoundEqPreset& eq = *eqBorrow.Value().Get().Value();
    SoundEffectValue value;
    REQUIRE(eq.MakeEffectValue(value, rig.objects, access));
    CHECK(value.presetKey == AudioObjectKey(eqHandle));
    CHECK(value.params.kind == audio::AudioEffectKind::Eq && value.params.eq.bandCount == 0);
    REQUIRE(eq.bands.TryPushBack(BusEqBand{}));
    eq.bands[0].enabled = true;
    eq.bands[0].gainDb = 6.0f;
    REQUIRE(eq.MakeEffectValue(value, rig.objects, access));
    CHECK(value.params.eq.bandCount == 1 && value.params.eq.bands[0].enabled &&
          value.params.eq.bands[0].gainDb == 6.0f);
    for (uint32 index = 1; index <= audio::MaxEqBands; ++index) {
        REQUIRE(eq.bands.TryPushBack(BusEqBand{}));
    }

    CHECK(eq.MakeEffectValue(value, rig.objects, access).Error() == ErrorCode::InvalidArgument);

    SoundDynamicsPreset& dynamics = *dynamicsBorrow.Value().Get().Value();
    REQUIRE(dynamics.MakeEffectValue(value, rig.objects, access));
    CHECK(value.presetKey == AudioObjectKey(dynamicsHandle));
    const audio::DynamicsSettings& settings = value.params.dynamics.settings;
    CHECK(settings.mode == audio::DynamicsMode::Compressor &&
          settings.peakMode == audio::EnvelopePeakMode::RootMeanSquared &&
          settings.linkMode == audio::DynamicsLinkMode::Average && settings.analogMode);
    CHECK(settings.thresholdDb == -6.0f && settings.ratio == 1.5f &&
          settings.kneeBandwidthDb == 10.0f && settings.lookaheadMs == 3.0f &&
          settings.attackMs == 10.0f && settings.releaseMs == 100.0f);
    dynamics.stereoLinked = false;
    REQUIRE(dynamics.MakeEffectValue(value, rig.objects, access));
    CHECK(value.params.dynamics.settings.linkMode == audio::DynamicsLinkMode::Disabled);
    dynamics.thresholdDb = 1.0f;
    CHECK(dynamics.MakeEffectValue(value, rig.objects, access).Error() ==
          ErrorCode::InvalidArgument);
    dynamics.thresholdDb = -6.0f;
    dynamics.type = static_cast<BusDynamicsType>(200);
    CHECK(dynamics.MakeEffectValue(value, rig.objects, access).Error() ==
          ErrorCode::InvalidArgument);
}

namespace {

// 프리셋 에셋 하나를 만들어 기본값과 고친 값의 스냅숏을 본다.
template <class Preset, class Change>
bool SnapshotPreset(AssetRig& rig, audio::AudioEffectKind kind, SoundEffectValue& out,
                    Change change) noexcept {
    const ObjectAccessContext& access = rig.objects.OwnerAccess();
    const ObjectHandle handle = rig.Make<Preset>();
    if (handle.IsNull()) {
        return false;
    }

    auto borrow = rig.objects.Resolve<Preset>(access, handle);
    if (!borrow) {
        return false;
    }

    Preset& preset = *borrow.Value().Get().Value();
    if (!preset.MakeEffectValue(out, rig.objects, access) || out.params.kind != kind ||
        out.presetKey != AudioObjectKey(handle)) {
        return false;
    }

    change(preset);
    return preset.MakeEffectValue(out, rig.objects, access).IsOk();
}

} // namespace

// 음색·변조 프리셋: 모든 필드가 효과 값으로 옮겨진다. 범위 밖 값과 회로가 못 내는 필터 종류는
// InvalidArgument다.
TEST(EngineAudio_SoundEffectKindPresetSnapshots) {
    SystemAllocator allocator;
    AssetRig rig(allocator);
    REQUIRE(rig.registered);
    using audio::AudioEffectKind;
    SoundEffectValue value;
    REQUIRE(SnapshotPreset<SoundFilterPreset>(rig, AudioEffectKind::Filter, value,
                                              [](SoundFilterPreset& preset) noexcept {
                                                  preset.circuit = SoundFilterCircuit::Ladder;
                                                  preset.type = SoundFilterType::BandPass;
                                                  preset.cutoffHz = 1234.0f;
                                                  preset.q = 3.0f;
                                              }));
    CHECK(value.params.filter.circuit == audio::FilterEffectCircuit::Ladder &&
          value.params.filter.type == audio::FilterEffectType::BandPass &&
          value.params.filter.cutoffHz == 1234.0f && value.params.filter.q == 3.0f);
    CHECK(!SnapshotPreset<SoundFilterPreset>(rig, AudioEffectKind::Filter, value,
                                             [](SoundFilterPreset& preset) noexcept {
                                                 preset.circuit = SoundFilterCircuit::OnePole;
                                                 preset.type = SoundFilterType::BandStop;
                                             }));
    REQUIRE(SnapshotPreset<SoundChorusPreset>(rig, AudioEffectKind::Chorus, value,
                                              [](SoundChorusPreset& preset) noexcept {
                                                  preset.depth = 0.1f;
                                                  preset.frequency = 3.0f;
                                                  preset.feedback = 0.4f;
                                                  preset.wetLevel = 0.6f;
                                                  preset.dryLevel = 0.7f;
                                                  preset.spread = 0.8f;
                                              }));
    CHECK(value.params.chorus.depth == 0.1f && value.params.chorus.frequency == 3.0f &&
          value.params.chorus.feedback == 0.4f && value.params.chorus.wetLevel == 0.6f &&
          value.params.chorus.dryLevel == 0.7f && value.params.chorus.spread == 0.8f);
    REQUIRE(SnapshotPreset<SoundPhaserPreset>(rig, AudioEffectKind::Phaser, value,
                                              [](SoundPhaserPreset& preset) noexcept {
                                                  preset.wetLevel = 0.6f;
                                                  preset.frequency = 3.0f;
                                                  preset.feedback = 0.4f;
                                                  preset.lfoShape = LfoShape::RandomSampleHold;
                                                  preset.useQuadraturePhase = true;
                                              }));
    CHECK(value.params.phaser.wetLevel == 0.6f && value.params.phaser.frequency == 3.0f &&
          value.params.phaser.feedback == 0.4f && value.params.phaser.quadraturePhase &&
          value.params.phaser.shape == audio::ControlLfoShape::RandomSampleHold);
    REQUIRE(SnapshotPreset<SoundBitCrusherPreset>(rig, AudioEffectKind::BitCrusher, value,
                                                  [](SoundBitCrusherPreset& preset) noexcept {
                                                      preset.sampleRate = 4000.0f;
                                                      preset.bitDepth = 6.0f;
                                                  }));
    CHECK(value.params.bitCrusher.sampleRate == 4000.0f &&
          value.params.bitCrusher.bitDepth == 6.0f);
    REQUIRE(SnapshotPreset<SoundWaveShaperPreset>(rig, AudioEffectKind::WaveShaper, value,
                                                  [](SoundWaveShaperPreset& preset) noexcept {
                                                      preset.amount = 20.0f;
                                                      preset.outputGainDb = -4.0f;
                                                  }));
    CHECK(value.params.waveShaper.amount == 20.0f && value.params.waveShaper.outputGainDb == -4.0f);
    REQUIRE(SnapshotPreset<SoundFoldbackPreset>(rig, AudioEffectKind::Foldback, value,
                                                [](SoundFoldbackPreset& preset) noexcept {
                                                    preset.inputGainDb = 5.0f;
                                                    preset.thresholdDb = -12.0f;
                                                    preset.outputGainDb = -1.0f;
                                                }));
    CHECK(value.params.foldback.inputGainDb == 5.0f &&
          value.params.foldback.thresholdDb == -12.0f &&
          value.params.foldback.outputGainDb == -1.0f);
    REQUIRE(SnapshotPreset<SoundStereoDelayPreset>(
        rig, AudioEffectKind::StereoDelay, value, [](SoundStereoDelayPreset& preset) noexcept {
            preset.mode = SoundStereoDelayMode::Cross;
            preset.delayMs = 250.0f;
            preset.feedback = 0.3f;
            preset.delayRatio = -0.4f;
            preset.wetLevel = 0.5f;
            preset.dryLevel = 0.6f;
            preset.filterEnabled = true;
            preset.filterType = SoundStereoDelayFilterType::BandPass;
            preset.filterCutoffHz = 900.0f;
            preset.filterQ = 4.0f;
        }));
    const audio::StereoDelayEffectParams& delay = value.params.stereoDelay;
    CHECK(delay.mode == audio::StereoDelayMode::Cross && delay.delayMs == 250.0f &&
          delay.feedback == 0.3f && delay.delayRatio == -0.4f && delay.wetLevel == 0.5f &&
          delay.dryLevel == 0.6f && delay.filterEnabled &&
          delay.filterType == audio::StereoDelayFilterType::BandPass &&
          delay.filterCutoffHz == 900.0f && delay.filterQ == 4.0f);
    REQUIRE(SnapshotPreset<SoundMidSideSpreaderPreset>(
        rig, AudioEffectKind::MidSideSpreader, value,
        [](SoundMidSideSpreaderPreset& preset) noexcept {
            preset.spread = 0.8f;
            preset.inputMode = SoundStereoChannelMode::MidSide;
            preset.equalPower = true;
        }));
    CHECK(value.params.midSideSpreader.spread == 0.8f &&
          value.params.midSideSpreader.input == audio::StereoChannelMode::MidSide &&
          value.params.midSideSpreader.output == audio::StereoChannelMode::LeftRight &&
          value.params.midSideSpreader.equalPower);
    REQUIRE(SnapshotPreset<SoundPannerPreset>(rig, AudioEffectKind::Panner, value,
                                              [](SoundPannerPreset& preset) noexcept {
                                                  preset.spread = 0.5f;
                                                  preset.pan = -0.25f;
                                              }));
    CHECK(value.params.panner.spread == 0.5f && value.params.panner.pan == -0.25f);
    struct Shape {
        SoundRingModulatorShape asset;
        audio::OscShape expected;
    };

    for (const Shape& shape : {Shape{SoundRingModulatorShape::Sine, audio::OscShape::Sine},
                               Shape{SoundRingModulatorShape::Saw, audio::OscShape::Saw},
                               Shape{SoundRingModulatorShape::Triangle, audio::OscShape::Triangle},
                               Shape{SoundRingModulatorShape::Square, audio::OscShape::Square}}) {
        REQUIRE(SnapshotPreset<SoundRingModulationPreset>(
            rig, AudioEffectKind::RingModulation, value,
            [&](SoundRingModulationPreset& preset) noexcept {
                preset.shape = shape.asset;
                preset.frequency = 440.0f;
                preset.depth = 0.9f;
                preset.dryLevel = 0.2f;
                preset.wetLevel = 0.3f;
            }));
        CHECK(value.params.ringModulation.shape == shape.expected &&
              value.params.ringModulation.frequency == 440.0f &&
              value.params.ringModulation.depth == 0.9f &&
              value.params.ringModulation.dryLevel == 0.2f &&
              value.params.ringModulation.wetLevel == 0.3f);
    }

    CHECK(!SnapshotPreset<SoundRingModulationPreset>(
        rig, AudioEffectKind::RingModulation, value,
        [](SoundRingModulationPreset& preset) noexcept { preset.frequency = 4.0f; }));
}

// 체인: 빈 칸을 건너뛰고 남은 차례로 bypass bit를 맞춘다. 사운드에 걸면 재생 값에 실린다. 효과가
// 여덟을 넘으면 CapacityExceeded다.
TEST(EngineAudio_SoundEffectChainSnapshot) {
    SystemAllocator allocator;
    AssetRig rig(allocator);
    REQUIRE(rig.registered);
    const ObjectAccessContext& access = rig.objects.OwnerAccess();
    const ObjectHandle chainHandle = rig.Make<SoundEffectChain>();
    const ObjectHandle eqHandle = rig.Make<SoundEqPreset>();
    const ObjectHandle dynamicsHandle = rig.Make<SoundDynamicsPreset>();
    const ObjectHandle clipHandle = rig.Make<SoundClip>();
    REQUIRE(!chainHandle.IsNull() && !eqHandle.IsNull() && !dynamicsHandle.IsNull() &&
            !clipHandle.IsNull());
    auto chainBorrow = rig.objects.Resolve<SoundEffectChain>(access, chainHandle);
    REQUIRE(chainBorrow);
    SoundEffectChain& chain = *chainBorrow.Value().Get().Value();
    CHECK(!chain.playTails);
    REQUIRE(AddEntry(rig, chainHandle, chain, eqHandle));
    REQUIRE(AddEntry(rig, chainHandle, chain, ObjectHandle{}, true));
    REQUIRE(AddEntry(rig, chainHandle, chain, dynamicsHandle, true));
    chain.playTails = true;
    auto made = chain.MakeRef(allocator, rig.objects, access);
    REQUIRE(made);
    const SoundEffectChainValue& value = *made.Value().Get();
    CHECK(value.chainKey == AudioObjectKey(chainHandle) && value.serial != 0 && value.playTails);
    REQUIRE(value.count == 2);
    CHECK(value.entries[0].presetKey == AudioObjectKey(eqHandle));
    CHECK(value.entries[1].presetKey == AudioObjectKey(dynamicsHandle));
    CHECK(value.bypassMask == 2u);

    auto clipBorrow = rig.objects.Resolve<SoundClip>(access, clipHandle);
    REQUIRE(clipBorrow);
    SoundClip& clip = *clipBorrow.Value().Get().Value();
    REQUIRE(clip.SetPcm(MakeConstantPcm(allocator, SourceValue, 64)));
    auto plain = clip.MakePlayable(allocator, rig.objects, access);
    REQUIRE(plain);
    CHECK(!plain.Value().Get()->effectChain);
    REQUIRE(rig.objects.SetReference(access, clipHandle, clip.effectChain, chainHandle));
    auto playable = clip.MakePlayable(allocator, rig.objects, access);
    REQUIRE(playable);
    REQUIRE(playable.Value().Get()->effectChain);
    CHECK(playable.Value().Get()->effectChain->count == 2);

    while (chain.entries.Size() < audio::MaxVoiceEffects + 1) {
        REQUIRE(AddEntry(rig, chainHandle, chain, eqHandle));
    }

    // 빈 칸이 하나 있으므로 아직 여덟 개다.
    auto full = chain.MakeRef(allocator, rig.objects, access);
    REQUIRE(full);
    CHECK(full.Value().Get()->count == audio::MaxVoiceEffects);
    REQUIRE(AddEntry(rig, chainHandle, chain, eqHandle));
    CHECK(chain.MakeRef(allocator, rig.objects, access).Error() == ErrorCode::CapacityExceeded);
    CHECK(clip.MakePlayable(allocator, rig.objects, access).Error() == ErrorCode::CapacityExceeded);
}

// 값 검사: 키 0, 소리에 걸 수 없는 종류, 범위 밖 값은 재생과 갱신 모두 거부한다.
TEST(EngineAudio_SoundEffectValuesValidated) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    CHECK(ValidateSoundEffectValue(Limiter(SoundPresetKey, SoundThresholdDb)));
    SoundEffectValue wrong[] = {Limiter(0, SoundThresholdDb), Limiter(SoundPresetKey, 1.0f),
                                Limiter(SoundPresetKey, SoundThresholdDb)};
    wrong[2].params = audio::MakeAudioEffectParams(audio::AudioEffectKind::Convolution);
    const SoundSourceRef sound = Sound(fixture.allocator, {});
    REQUIRE(sound.IsValid());
    for (const SoundEffectValue& value : wrong) {
        CHECK(ValidateSoundEffectValue(value).Error() == ErrorCode::InvalidArgument);
        CHECK(fixture.audio->UpdateSoundEffectPreset(value).Error() == ErrorCode::InvalidArgument);
        const SoundEffectChainRef chain = Chain(fixture.allocator, {value});
        CHECK(fixture.audio->UpdateSoundEffectChain(chain).Error() == ErrorCode::InvalidArgument);
        CHECK(!Sound(fixture.allocator, chain).IsValid());
        PlayOptions options;
        options.effectChain = chain;
        CHECK(fixture.audio->Play2D(sound, Move(options)).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(fixture.audio->UpdateSoundEffectChain({}).Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.audio
              ->UpdateSoundEffectChain(Chain(
                  fixture.allocator, {Limiter(SoundPresetKey, SoundThresholdDb)}, false, 0, 0))
              .Error() == ErrorCode::InvalidArgument);
}

// 재생의 체인이 사운드 것을 이기고, 칸이 없는 체인은 사운드의 효과를 끈다. 재생을 멈추면 효과를
// 모두 놓는다.
TEST(EngineAudio_VoiceEffectPlaybackChainWins) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const SoundSourceRef sound = Sound(
        fixture.allocator, Chain(fixture.allocator, {Limiter(SoundPresetKey, SoundThresholdDb)}));
    REQUIRE(sound.IsValid());
    auto played = fixture.audio->Play2D(sound);
    REQUIRE(played);
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Near(Peak(fixture), Limited(SoundThresholdDb)));
    CHECK(fixture.audio->ControlStats().liveVoiceEffects == 1);
    REQUIRE(fixture.audio->Stop(played.Value()));
    REQUIRE(fixture.RunUntilIdle());
    CHECK(fixture.audio->ControlStats().liveVoiceEffects == 0);

    PlayOptions options;
    options.effectChain =
        Chain(fixture.allocator, {Limiter(OtherPresetKey, OtherThresholdDb)}, false, 0, 0);
    played = fixture.audio->Play2D(sound, Move(options));
    REQUIRE(played);
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Near(Peak(fixture), Limited(OtherThresholdDb)));
    REQUIRE(fixture.audio->Stop(played.Value()));
    REQUIRE(fixture.RunUntilIdle());

    PlayOptions none;
    none.effectChain = Chain(fixture.allocator, {}, false, 0, 0);
    played = fixture.audio->Play2D(sound, Move(none));
    REQUIRE(played);
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Near(Peak(fixture), DirectLevel));
    CHECK(fixture.audio->ControlStats().liveVoiceEffects == 0);
}

// 프리셋 갱신은 재생 중인 소리에 닿고, 먼저 만든 스냅숏으로 나중에 내는 재생도 새 값을 쓴다. 그
// 뒤에 만든 스냅숏은 제 값을 쓴다.
TEST(EngineAudio_VoiceEffectPresetUpdate) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const SoundSourceRef sound = Sound(
        fixture.allocator, Chain(fixture.allocator, {Limiter(SoundPresetKey, SoundThresholdDb)}));
    REQUIRE(sound.IsValid());
    auto played = fixture.audio->Play2D(sound);
    REQUIRE(played);
    REQUIRE(fixture.Frames(StartFrames));
    REQUIRE(fixture.audio->UpdateSoundEffectPreset(Limiter(OtherPresetKey, -40.0f)));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Near(Peak(fixture), Limited(SoundThresholdDb)));
    REQUIRE(fixture.audio->UpdateSoundEffectPreset(Limiter(SoundPresetKey, OtherThresholdDb)));
    REQUIRE(fixture.Frames(MaxTestFrames));
    CHECK(Near(Peak(fixture), Limited(OtherThresholdDb)));
    CHECK(fixture.audio->ControlStats().liveVoiceEffects == 1);
    REQUIRE(fixture.audio->Stop(played.Value()));
    REQUIRE(fixture.RunUntilIdle());

    played = fixture.audio->Play2D(sound);
    REQUIRE(played);
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Near(Peak(fixture), Limited(OtherThresholdDb)));
    REQUIRE(fixture.audio->Stop(played.Value()));
    REQUIRE(fixture.RunUntilIdle());

    const SoundSourceRef newer = Sound(
        fixture.allocator, Chain(fixture.allocator, {Limiter(SoundPresetKey, SoundThresholdDb)}));
    REQUIRE(newer.IsValid() && fixture.audio->Play2D(newer));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Near(Peak(fixture), Limited(SoundThresholdDb)));
}

// 체인 갱신: 구성이 같으면 bypass가 재생 중인 소리에 닿는다. 칸을 더한 것은 다음 재생부터 걸리고,
// 먼저 만든 사운드 스냅숏도 새 구성을 쓴다.
TEST(EngineAudio_VoiceEffectChainUpdate) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const SoundEffectValue limiter = Limiter(SoundPresetKey, SoundThresholdDb);
    const SoundSourceRef sound = Sound(fixture.allocator, Chain(fixture.allocator, {limiter}));
    REQUIRE(sound.IsValid());
    auto played = fixture.audio->Play2D(sound);
    REQUIRE(played);
    REQUIRE(fixture.Frames(StartFrames));
    REQUIRE(fixture.audio->UpdateSoundEffectChain(
        Chain(fixture.allocator, {limiter}, false, 1u, SoundChainKey + 1)));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Near(Peak(fixture), Limited(SoundThresholdDb)));
    REQUIRE(fixture.audio->UpdateSoundEffectChain(Chain(fixture.allocator, {limiter}, false, 1u)));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Near(Peak(fixture), DirectLevel));
    REQUIRE(fixture.audio->UpdateSoundEffectChain(Chain(fixture.allocator, {limiter})));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Near(Peak(fixture), Limited(SoundThresholdDb)));

    REQUIRE(fixture.audio->UpdateSoundEffectChain(
        Chain(fixture.allocator, {limiter, Limiter(OtherPresetKey, -40.0f)})));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Near(Peak(fixture), Limited(SoundThresholdDb)));
    CHECK(fixture.audio->ControlStats().liveVoiceEffects == 1);
    REQUIRE(fixture.audio->Stop(played.Value()));
    REQUIRE(fixture.RunUntilIdle());
    REQUIRE(fixture.audio->Play2D(sound));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(fixture.audio->ControlStats().liveVoiceEffects == 2);
    CHECK(Near(Peak(fixture), Limited(-40.0f)));
}

// 프리셋을 고치기 전에 만든 체인 스냅숏으로 체인을 갱신해도, 새 재생은 고친 프리셋 값을 쓴다.
TEST(EngineAudio_VoiceEffectOldChainKeepsPresetUpdate) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const SoundEffectValue limiter = Limiter(SoundPresetKey, SoundThresholdDb);
    const SoundSourceRef sound = Sound(fixture.allocator, Chain(fixture.allocator, {limiter}));
    const SoundEffectChainRef variant =
        Chain(fixture.allocator, {limiter, Limiter(OtherPresetKey, 0.0f)});
    REQUIRE(sound.IsValid() && variant);
    REQUIRE(fixture.audio->UpdateSoundEffectPreset(Limiter(SoundPresetKey, OtherThresholdDb)));
    REQUIRE(fixture.audio->UpdateSoundEffectChain(variant));
    REQUIRE(fixture.audio->Play2D(sound));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(fixture.audio->ControlStats().liveVoiceEffects == 2);
    CHECK(Near(Peak(fixture), Limited(OtherThresholdDb)));
}

// 채널이 둘보다 많은 소리는 체인 없이 난다.
TEST(EngineAudio_VoiceEffectChannelLimit) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    auto pcm = SoundPcm::TryAllocate(fixture.allocator, 4, TestRate, TestRate);
    REQUIRE(pcm);
    for (uint32 channel = 0; channel < 4; ++channel) {
        for (float& sample : pcm.Value()->MutableChannel(channel)) {
            sample = SourceValue;
        }
    }

    SoundPlayable playable;
    playable.pcm = SharedPtr<const SoundPcm>(Move(pcm.Value()));
    playable.looping = true;
    playable.effectChain = Chain(fixture.allocator, {Limiter(SoundPresetKey, -60.0f)});
    auto sound = SoundSourceRef::TryCreate(fixture.allocator, playable);
    REQUIRE(sound);
    REQUIRE(fixture.audio->Play2D(sound.Value()));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Peak(fixture) > DirectLevel);
    const AudioControlStats stats = fixture.audio->ControlStats();
    CHECK(stats.activeVoices == 1 && stats.liveVoiceEffects == 0 && stats.voiceEffectFailures == 0);
}

// CVar: 효과 칸 수와 꼬리 상한이 믹서 설정이 된다. 칸이 모자란 체인은 일부만 걸지 않고 효과 없이
// 난다. audio.effects.voices가 0이면 새 재생에 걸지 않는다.
TEST(EngineAudio_VoiceEffectSettings) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterEngineAudioSettings(context));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                  "audio.mixer.maxvoiceeffects", "1"));
    REQUIRE(
        context.AddAssignment(config::ConfigLayer::Session, "test", "audio.voice.maxtailms", "50"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    AudioEngine fixture(DeterministicOptions(true), &context);
    REQUIRE(fixture.initialized);
    const audio::AudioMixerConfig& config = fixture.audio->Device()->Mixer().Config();
    CHECK(config.maxVoiceEffects == 1);
    CHECK(config.maxTailFrames == config.sampleRate / 20);
    const SoundEffectValue limiter = Limiter(SoundPresetKey, SoundThresholdDb);
    auto played = fixture.audio->Play2D(
        Sound(fixture.allocator,
              Chain(fixture.allocator, {limiter, Limiter(OtherPresetKey, OtherThresholdDb)})));
    REQUIRE(played);
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Near(Peak(fixture), DirectLevel));
    AudioControlStats stats = fixture.audio->ControlStats();
    CHECK(stats.voiceEffectFailures == 1 && stats.liveVoiceEffects == 0);
    REQUIRE(fixture.audio->Stop(played.Value()));
    REQUIRE(fixture.RunUntilIdle());

    const SoundSourceRef single = Sound(fixture.allocator, Chain(fixture.allocator, {limiter}));
    played = fixture.audio->Play2D(single);
    REQUIRE(played);
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Near(Peak(fixture), Limited(SoundThresholdDb)));
    REQUIRE(
        context.AddAssignment(config::ConfigLayer::Session, "test", "audio.effects.voices", "0"));
    REQUIRE(context.Sync());
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Near(Peak(fixture), Limited(SoundThresholdDb)));
    REQUIRE(fixture.audio->Stop(played.Value()));
    REQUIRE(fixture.RunUntilIdle());
    REQUIRE(fixture.audio->Play2D(single));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Near(Peak(fixture), DirectLevel));
    stats = fixture.audio->ControlStats();
    CHECK(stats.voiceEffectFailures == 1 && stats.liveVoiceEffects == 0);
}

// 꼬리: 원본이 끝나도 메아리를 낸 뒤 Ended(NaturalEnd)가 온다. 그동안 동시 발음을 막지 않고, 다
// 끝나면 voice와 효과를 놓는다.
TEST(EngineAudio_VoiceEffectTailOutlivesSource) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const SoundSourceRef sound = Echoing(fixture.allocator, true);
    REQUIRE(sound.IsValid());
    EventLog log(fixture.allocator);
    PlayOptions options;
    options.onEvent = log.Callback(fixture.allocator);
    REQUIRE(fixture.audio->Play2D(sound, Move(options)));
    // 아직 원본이 나는 동안은 그룹이 둘째를 받지 않는다.
    REQUIRE(fixture.Frames(2));
    EventLog rejected(fixture.allocator);
    PlayOptions second;
    second.onEvent = rejected.Callback(fixture.allocator);
    REQUIRE(fixture.audio->Play2D(sound, Move(second)));
    REQUIRE(fixture.Frames(2));
    CHECK(fixture.audio->ControlStats().concurrencyRejects == 1);

    REQUIRE(RunUntil(fixture, HasTail));
    CHECK(log.Count(PlaybackEventKind::Ended) == 0);
    EventLog accepted(fixture.allocator);
    PlayOptions third;
    third.onEvent = accepted.Callback(fixture.allocator);
    REQUIRE(fixture.audio->Play2D(sound, Move(third)));
    REQUIRE(fixture.Frames(StartDelivery));
    CHECK(accepted.Count(PlaybackEventKind::Started) == 1);
    CHECK(Near(PeakOver(fixture, GapFrames), DirectLevel));
    REQUIRE(RunUntil(fixture, [](const AudioControlStats& stats) noexcept {
        return stats.activeVoices + stats.stoppingVoices + stats.releasingVoices == 0;
    }));
    REQUIRE(fixture.Frames(2));
    REQUIRE(log.Count(PlaybackEventKind::Ended) == 1);
    CHECK(log.events[log.events.Size() - 1].reason == PlaybackEndReason::NaturalEnd);
    // 200 ms 뒤의 메아리까지 낸 뒤다.
    CHECK(log.events[log.events.Size() - 1].mixFrame > ShortFrames + 9600);
    CHECK(fixture.audio->ControlStats().liveVoiceEffects == 0);
    CHECK(fixture.audio->ControlStats().tailPlaybacks == 0);
}

// 사용자의 정지는 메아리를 남긴다. 멈춘 재생을 다시 멈추면 메아리도 자른다.
TEST(EngineAudio_VoiceEffectStopKeepsTail) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const SoundSourceRef loop = Sound(fixture.allocator, Chain(fixture.allocator, {Delay()}, true));
    REQUIRE(loop.IsValid());
    for (uint32 round = 0; round < 2; ++round) {
        EventLog log(fixture.allocator);
        PlayOptions options;
        options.onEvent = log.Callback(fixture.allocator);
        auto played = fixture.audio->Play2D(loop, Move(options));
        REQUIRE(played);
        REQUIRE(fixture.Frames(MaxTestFrames));
        CHECK(Near(Peak(fixture), DirectLevel));
        REQUIRE(fixture.audio->Stop(played.Value()));
        REQUIRE(RunUntil(fixture, HasTail));
        CHECK(Near(Peak(fixture), DirectLevel));
        CHECK(log.Count(PlaybackEventKind::Ended) == 0);
        if (round == 1) {
            REQUIRE(fixture.audio->Stop(played.Value()));
            REQUIRE(fixture.Frames(StartFrames));
            CHECK(log.Count(PlaybackEventKind::Ended) == 1);
            CHECK(Peak(fixture) == 0.0f);
        }

        REQUIRE(RunUntil(fixture, [](const AudioControlStats& stats) noexcept {
            return stats.activeVoices + stats.stoppingVoices + stats.releasingVoices == 0;
        }));
        REQUIRE(fixture.Frames(2));
        REQUIRE(log.Count(PlaybackEventKind::Ended) == 1);
        CHECK(log.events[log.events.Size() - 1].reason == PlaybackEndReason::Stopped);
    }
}

// 원본이 끝난 뒤의 FadeOut은 메아리를 줄이고, 다 내려가면 재생을 끝낸다.
TEST(EngineAudio_VoiceEffectFadeLowersTail) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    EventLog log(fixture.allocator);
    PlayOptions options;
    options.onEvent = log.Callback(fixture.allocator);
    auto played = fixture.audio->Play2D(Echoing(fixture.allocator), Move(options));
    REQUIRE(played);
    REQUIRE(RunUntil(fixture, HasTail));
    REQUIRE(fixture.audio->AdjustPlaybackVolume(played.Value(), PlayFade{0.0f, 0.25f}));
    // 메아리는 원본의 가장 큰 크기로 돌아온다. 그 4분의 1만 들린다.
    CHECK(Near(PeakOver(fixture, GapFrames + 2), DirectLevel * 0.25f));
    REQUIRE(fixture.audio->FadeOutPlayback(played.Value(), PlayFade{0.0f, 0.0f}));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Peak(fixture) == 0.0f);
    CHECK(log.Count(PlaybackEventKind::Ended) == 1);
}

// 정지한 뒤에 남은 메아리도 FadeOut으로 줄이고 끝낸다. 사유는 정지다.
TEST(EngineAudio_VoiceEffectFadeAfterStop) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const SoundSourceRef loop = Sound(fixture.allocator, Chain(fixture.allocator, {Delay()}, true));
    EventLog log(fixture.allocator);
    PlayOptions options;
    options.onEvent = log.Callback(fixture.allocator);
    auto played = fixture.audio->Play2D(loop, Move(options));
    REQUIRE(played);
    REQUIRE(fixture.Frames(MaxTestFrames));
    REQUIRE(fixture.audio->Stop(played.Value()));
    REQUIRE(RunUntil(fixture, HasTail));
    REQUIRE(fixture.audio->AdjustPlaybackVolume(played.Value(), PlayFade{0.0f, 0.5f}));
    REQUIRE(fixture.Frames(3));
    CHECK(Near(Peak(fixture), DirectLevel * 0.5f));
    REQUIRE(fixture.audio->FadeOutPlayback(played.Value(), PlayFade{0.0f, 0.0f}));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Peak(fixture) == 0.0f);
    REQUIRE(log.Count(PlaybackEventKind::Ended) == 1);
    CHECK(log.Count(PlaybackEventKind::FadedIn) == 0);
    CHECK(log.events[log.events.Size() - 1].reason == PlaybackEndReason::Stopped);
}

// 원본이 저절로 끝난 뒤의 정지는 한 번에 메아리를 자른다.
TEST(EngineAudio_VoiceEffectStopCutsNaturalTail) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    EventLog log(fixture.allocator);
    PlayOptions options;
    options.onEvent = log.Callback(fixture.allocator);
    auto played = fixture.audio->Play2D(Echoing(fixture.allocator), Move(options));
    REQUIRE(played);
    REQUIRE(RunUntil(fixture, HasTail));
    REQUIRE(fixture.audio->Stop(played.Value()));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(log.Count(PlaybackEventKind::Ended) == 1);
    CHECK(fixture.audio->ControlStats().liveVoiceEffects == 0);
    CHECK(PeakOver(fixture, GapFrames + 8) == 0.0f);
}

// 메아리를 내던 재생을 멈췄다 풀면 남은 메아리가 이어지고, 멈춘 채 정지하면 바로 끝난다.
TEST(EngineAudio_VoiceEffectPausedTail) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    for (uint32 round = 0; round < 2; ++round) {
        EventLog log(fixture.allocator);
        PlayOptions options;
        options.onEvent = log.Callback(fixture.allocator);
        auto played = fixture.audio->Play2D(Echoing(fixture.allocator), Move(options));
        REQUIRE(played);
        REQUIRE(RunUntil(fixture, HasTail));
        REQUIRE(fixture.audio->SetPlaybackPaused(played.Value(), true));
        REQUIRE(fixture.Frames(3));
        // 멈추지 않았다면 이 사이에 메아리가 다 난다.
        CHECK(PeakOver(fixture, GapFrames + 12) == 0.0f);
        CHECK(log.Count(PlaybackEventKind::Ended) == 0);
        if (round == 0) {
            REQUIRE(fixture.audio->SetPlaybackPaused(played.Value(), false));
            CHECK(Near(PeakOver(fixture, GapFrames + 2), DirectLevel));
        } else {
            REQUIRE(fixture.audio->Stop(played.Value()));
            REQUIRE(fixture.Frames(StartFrames + 1));
            CHECK(log.Count(PlaybackEventKind::Ended) == 1);
        }

        REQUIRE(fixture.RunUntilIdle());
        // 이벤트는 다음 프레임에 온다.
        REQUIRE(fixture.Frames(StartFrames));
        CHECK(log.Count(PlaybackEventKind::Ended) == 1);
        CHECK(fixture.audio->ControlStats().liveVoiceEffects == 0);
    }
}

// 메아리를 내는 중에 scene을 없애면 메아리를 자르고 효과를 놓는다.
TEST(EngineAudio_VoiceEffectSceneRemovalCutsTail) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const AudioSceneId scene = fixture.audio->RegisterScene();
    REQUIRE(fixture.audio->Play2DInScene(scene, Echoing(fixture.allocator)));
    REQUIRE(RunUntil(fixture, HasTail));
    fixture.audio->UnregisterScene(scene);
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(PeakOver(fixture, GapFrames + 8) == 0.0f);
    const AudioControlStats stats = fixture.audio->ControlStats();
    CHECK(stats.liveVoiceEffects == 0 && stats.tailPlaybacks == 0);
    CHECK(stats.activeVoices + stats.stoppingVoices + stats.releasingVoices == 0);
}

// 동시 발음으로 빼앗긴 소리는 메아리를 남기지 않는다.
TEST(EngineAudio_VoiceEffectConcurrencyStealHasNoTail) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    SoundPlayable playable;
    playable.pcm = MakeConstantPcm(fixture.allocator, SourceValue, TestRate);
    playable.looping = true;
    playable.virtualizationMode = SoundVirtualizationMode::Disabled;
    playable.concurrencyCount = 1;
    playable.concurrency[0].key = GroupKey;
    playable.concurrency[0].settings.maxCount = 1;
    playable.concurrency[0].settings.resolutionRule = SoundConcurrencyRule::StopOldest;
    playable.concurrency[0].settings.voiceStealReleaseTime = 0.02f;
    auto sound = SoundSourceRef::TryCreate(fixture.allocator, playable);
    REQUIRE(sound);
    EventLog log(fixture.allocator);
    PlayOptions echoing;
    echoing.onEvent = log.Callback(fixture.allocator);
    echoing.effectChain = Chain(fixture.allocator, {Delay()}, true);
    REQUIRE(fixture.audio->Play2D(sound.Value(), Move(echoing)));
    REQUIRE(fixture.Frames(MaxTestFrames));
    CHECK(Near(Peak(fixture), DirectLevel));
    PlayOptions limited;
    limited.effectChain = Chain(fixture.allocator, {Limiter(OtherPresetKey, SoundThresholdDb)});
    REQUIRE(fixture.audio->Play2D(sound.Value(), Move(limited)));
    // 빼앗는 fade와 정지 fade가 끝나면 새 소리만 남는다.
    REQUIRE(fixture.Frames(8));
    CHECK(Near(Peak(fixture), Limited(SoundThresholdDb)));
    CHECK(log.Count(PlaybackEventKind::Ended) == 1);
    CHECK(fixture.audio->ControlStats().liveVoiceEffects == 1);
}

// 끈 소리는 메아리도 들리지 않는다.
TEST(EngineAudio_VoiceEffectMuteSilencesTail) {
#if !ROCKS_BUILD_RELEASE || ROCKS_WITH_EDITOR
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.audio->BeginInspection());
    AssetId asset;
    asset.value.low = 77;
    REQUIRE(fixture.audio->Play2D(Echoing(fixture.allocator, false, asset)));
    REQUIRE(RunUntil(fixture, HasTail));
    REQUIRE(fixture.audio->SetSoundMuted(asset, true));
    REQUIRE(fixture.Frames(3));
    CHECK(HasTail(fixture.audio->ControlStats()));
    CHECK(PeakOver(fixture, GapFrames) == 0.0f);
    fixture.audio->EndInspection();
#endif
}

// voice를 빼앗긴 loop는 메아리를 남기지 않고, 돌아온 소리는 지연선을 비우고 시작한다.
TEST(EngineAudio_VoiceEffectResumesWithoutOldEcho) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterEngineAudioSettings(context));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", "audio.voices.max", "1"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    AudioEngine fixture(DeterministicOptions(true), &context);
    REQUIRE(fixture.initialized);
    const SoundSourceRef loop = Sound(fixture.allocator, Chain(fixture.allocator, {Delay()}, true));
    PlayOptions low;
    low.priority = 0.5f;
    REQUIRE(fixture.audio->Play2D(loop, Move(low)));
    REQUIRE(fixture.Frames(MaxTestFrames));
    CHECK(Near(Peak(fixture), DirectLevel));
    PlayOptions high;
    high.priority = 10.0f;
    high.effectChain = Chain(fixture.allocator, {Limiter(OtherPresetKey, SoundThresholdDb)});
    auto winner = fixture.audio->Play2D(loop, Move(high));
    REQUIRE(winner);
    REQUIRE(fixture.Frames(StartFrames));
    // 200 ms짜리 메아리를 남겼다면 아직 들린다.
    CHECK(Near(Peak(fixture), Limited(SoundThresholdDb)));
    CHECK(fixture.audio->ControlStats().stoppingVoices == 0);
    REQUIRE(fixture.audio->Stop(winner.Value()));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(fixture.audio->ControlStats().activeVoices == 1);
    CHECK(Peak(fixture) == 0.0f);
    REQUIRE(fixture.Frames(MaxTestFrames));
    CHECK(Near(Peak(fixture), DirectLevel));
}

// voice 상한이 하나여도 메아리는 난다.
TEST(EngineAudio_VoiceEffectTailWithOneVoice) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterEngineAudioSettings(context));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", "audio.voices.max", "1"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    AudioEngine fixture(DeterministicOptions(true), &context);
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.audio->Play2D(Echoing(fixture.allocator)));
    REQUIRE(RunUntil(fixture, HasTail));
    CHECK(Near(PeakOver(fixture, GapFrames + 2), DirectLevel));
    CHECK(fixture.audio->ControlStats().tailCuts == 0);
}

// 꼬리가 voice 여유의 절반을 넘으면 작은 것부터 자른다. 새 소리는 자리가 없어 거절되지 않는다.
TEST(EngineAudio_VoiceEffectTailsLeaveHeadroom) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterEngineAudioSettings(context));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", "audio.voices.max", "4"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    AudioEngine fixture(DeterministicOptions(true), &context);
    REQUIRE(fixture.initialized);
    const SoundSourceRef sound = Echoing(fixture.allocator);
    // 처음과 셋째가 작다. 그 둘이 잘린다.
    for (uint32 index = 0; index < 4; ++index) {
        PlayOptions options;
        options.volume = index % 2 == 0 ? 0.25f : 1.0f;
        REQUIRE(fixture.audio->Play2D(sound, Move(options)));
    }

    REQUIRE(RunUntil(fixture, HasTail));
    REQUIRE(fixture.Frames(3));
    const AudioControlStats stats = fixture.audio->ControlStats();
    CHECK(stats.tailCuts == 2);
    CHECK(stats.tailPlaybacks == 2);
    CHECK(Near(PeakOver(fixture, GapFrames), DirectLevel * 2.0f));
    for (uint32 index = 0; index < 4; ++index) {
        REQUIRE(fixture.audio->Play2D(sound));
    }

    REQUIRE(fixture.Frames(StartFrames));
    CHECK(fixture.audio->ControlStats().activeVoices == 4);
    CHECK(fixture.audio->ControlStats().voiceLimitRejects == 0);
}

} // namespace audio_voice_effect_engine_tests_file
