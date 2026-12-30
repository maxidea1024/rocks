#include "AudioEngineTestSupport.h"

#include <Audio/AudioMixerTypes.h>
#include <Audio/Decibels.h>
#include <AudioAssets/AudioAssetsTypes.h>
#include <AudioAssets/AudioObjectKey.h>
#include <AudioAssets/BusDelayPreset.generated.h>
#include <AudioAssets/BusDynamicsPreset.generated.h>
#include <AudioAssets/BusEffectPreset.generated.h>
#include <AudioAssets/BusEqPreset.generated.h>
#include <AudioAssets/BusReverbPreset.generated.h>
#include <AudioAssets/MixBus.generated.h>
#include <Base/InitializerList.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Math/MathUtility.h>
#include <Core/Module/ModuleEntry.h>
#include <EngineAudio/AudioEngineSettings.h>
#include <Object/ObjectRegistry.h>
#include <TestSupport/Test.h>

// AU7g2b 버스 효과 시험이다(Docs/Design/AudioSystem 3.47.6·3.47.7절).
// - 에셋: 프리셋 넷의 값 스냅숏(UE 기본값·범위 밖·key 버스), MixBus 체인 스냅숏(효과 값·자동
//   비활성·9개 CapacityExceeded·체인 값 검사).
// - 엔진(Inline 제어 + Manual 렌더): 효과 버스 출력, 프리셋 값 갱신(재생성 없음)·delay 최대 길이
//   재생성·프리셋 열 재생성, 체인 재정의 fade·해제·놓기, key 버스·조상 key, 꼬리 수명, CVar.
// 출력은 mono 상수의 Direct(0.5배)가 버스 입력이다. limiter(peak, knee 0)는 정상 상태에서 출력
// 크기를 문턱 T로 맞추므로(key가 k면 입력 × T / k) 값으로 단언한다.
using namespace rocks;
namespace audio_bus_effect_tests_file {

using namespace rocks::engine_audio_test;

namespace {

constexpr float LevelTolerance = 1.0e-4f;
constexpr uint32 StartFrames = 6;
// 꼬리·재정의 회수를 기다리는 프레임 상한이다(시간 대기 없이 프레임을 돈다).
constexpr uint32 MaxWaitFrames = 200;
constexpr float SourceValue = 0.2f;
constexpr float DirectLevel = 0.1f;
constexpr float KeySourceValue = 0.4f;
constexpr float KeyDirectLevel = 0.2f;
constexpr float FadeSeconds = 0.1f;
constexpr float LowThresholdDb = -30.0f;
constexpr float RaisedThresholdDb = -26.0f;
constexpr float OverrideThresholdDb = -24.0f;
constexpr float DelayMs = 200.0f;
constexpr float DelayMaximumMs = 1000.0f;
constexpr float ShorterDelayMaximumMs = 500.0f;

// 시험 버스·프리셋 키다(객체 없이 사슬을 만든다).
constexpr uint64 LimiterBusKey = 0xE001;
constexpr uint64 DelayBusKey = 0xE002;
constexpr uint64 ExtraBusKey = 0xE003;
constexpr uint64 KeyBusKey = 0xE010;
constexpr uint64 KeyedBusKey = 0xE011;
constexpr uint64 ChildBusKey = 0xE020;
constexpr uint64 ParentBusKey = 0xE021;
constexpr uint64 LimiterPresetKey = 0xA001;
constexpr uint64 OtherLimiterPresetKey = 0xA002;
constexpr uint64 OverridePresetKey = 0xA003;
constexpr uint64 DelayPresetKey = 0xA004;

bool Near(float actual, float expected, float tolerance = LevelTolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

float Linear(float decibels) noexcept {
    return audio::DecibelsToLinear(decibels);
}

// 에셋 Registry 시험대다. 객체는 Borrow를 쥔 범위 안에서만 고친다(참조 쓰기 규칙).
struct AssetRig {
    explicit AssetRig(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator),
          registered(static_cast<bool>(RegisterAudioAssetsTypes(registration))),
          objects(allocator, types, {0x4245464654535431ull, 1}) {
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

// peak·knee 0·디지털 envelope limiter다(정상 상태 출력 크기 = 문턱).
BusEffectValue Limiter(uint64 presetKey, float thresholdDb, uint64 keyBusKey = 0) noexcept {
    BusEffectValue value;
    value.presetKey = presetKey;
    value.keyBusKey = keyBusKey;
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

BusEffectValue Delay(uint64 presetKey, float maximumMs, float delayMs) noexcept {
    BusEffectValue value;
    value.presetKey = presetKey;
    value.params = audio::MakeAudioEffectParams(audio::AudioEffectKind::Delay);
    value.params.delay.maximumDelayMs = maximumMs;
    value.params.delay.delayMs = delayMs;
    return value;
}

BusEffectChainRef Chain(Allocator& allocator, std::initializer_list<BusEffectValue> effects,
                        bool autoDisable = true,
                        float autoDisableTime = DefaultBusAutoDisableTime) noexcept {
    auto made = SharedPtr<BusEffectChainValue>::TryMake(allocator);
    if (!made) {
        return {};
    }

    BusEffectChainValue& chain = *made.Value().Get();
    chain.serial = NextMixBusSerial();
    chain.autoDisable = autoDisable;
    chain.autoDisableTime = autoDisableTime;
    for (const BusEffectValue& effect : effects) {
        chain.entries[chain.count++] = effect;
    }

    return BusEffectChainRef(made.Value());
}

MixBusLinkValue Link(uint64 key, BusEffectChainRef effects = {}) noexcept {
    MixBusLinkValue link;
    link.key = key;
    link.effects = Move(effects);
    return link;
}

// links[0]이 그 버스인 사슬이다(뒤가 부모 — 부모 값도 실린다).
MixBusRef LinkChain(Allocator& allocator, std::initializer_list<MixBusLinkValue> links) noexcept {
    auto made = SharedPtr<MixBusChain>::TryMake(allocator);
    if (!made) {
        return {};
    }

    MixBusChain& chain = *made.Value().Get();
    for (const MixBusLinkValue& link : links) {
        chain.links[chain.depth++] = link;
    }

    chain.serial = NextMixBusSerial();
    return made.Value();
}

// key 버스(부모 parentKey — 0이면 루트)의 사슬이다. 부르는 때마다 더 새 생성 번호다.
MixBusRef EffectBus(Allocator& allocator, uint64 key, BusEffectChainRef effects,
                    uint64 parentKey = 0) noexcept {
    auto made = SharedPtr<MixBusChain>::TryMake(allocator);
    if (!made) {
        return {};
    }

    MixBusChain& chain = *made.Value().Get();
    chain.links[0].key = key;
    chain.links[0].effects = Move(effects);
    chain.depth = 1;
    if (parentKey != 0) {
        chain.links[1].key = parentKey;
        chain.depth = 2;
    }

    chain.serial = NextMixBusSerial();
    return made.Value();
}

PlaybackHandle PlayTo(AudioEngine& fixture, const MixBusRef& bus,
                      float value = SourceValue) noexcept {
    SoundPlayable playable;
    playable.pcm = MakeConstantPcm(fixture.allocator, value, TestRate);
    playable.looping = true;
    playable.bus = bus;
    auto sound = SoundSourceRef::TryCreate(fixture.allocator, playable);
    if (!sound) {
        return {};
    }

    auto played = fixture.audio->Play2D(sound.Value());
    return played ? played.Value() : PlaybackHandle{};
}

float Peak(AudioEngine& fixture) noexcept {
    Array<float> chunk(fixture.allocator);
    if (!chunk.TryResize(static_cast<usize>(PumpFrames) * 2)) {
        return -1.0f;
    }

    return CapturePeak(fixture, chunk).left;
}

// 조건이 참이 될 때까지 프레임을 돈다(상한 안에 되지 않으면 false).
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

} // namespace

// 프리셋 넷의 값 스냅숏: 기본값은 UE 기본값, presetKey는 객체 키, 범위 밖은 InvalidArgument,
// key 원천이 Bus면 keyBus가 있어야 하고 그 키만 싣는다.
TEST(EngineAudio_BusEffectPresetSnapshots) {
    SystemAllocator allocator;
    AssetRig rig(allocator);
    REQUIRE(rig.registered);
    const ObjectAccessContext& access = rig.objects.OwnerAccess();
    const ObjectHandle eqHandle = rig.Make<BusEqPreset>();
    const ObjectHandle dynamicsHandle = rig.Make<BusDynamicsPreset>();
    const ObjectHandle reverbHandle = rig.Make<BusReverbPreset>();
    const ObjectHandle delayHandle = rig.Make<BusDelayPreset>();
    const ObjectHandle busHandle = rig.Make<MixBus>();
    REQUIRE(!eqHandle.IsNull() && !dynamicsHandle.IsNull() && !reverbHandle.IsNull() &&
            !delayHandle.IsNull() && !busHandle.IsNull());
    {
        auto borrow = rig.objects.Resolve<BusEqPreset>(access, eqHandle);
        REQUIRE(borrow);
        BusEqPreset& eq = *borrow.Value().Get().Value();
        BusEffectValue value;
        REQUIRE(eq.MakeEffectValue(value, rig.objects, access));
        CHECK(value.presetKey == AudioObjectKey(eqHandle));
        CHECK(value.params.kind == audio::AudioEffectKind::Eq);
        CHECK(value.params.eq.bandCount == 0);
        REQUIRE(eq.bands.TryPushBack(BusEqBand{}));
        eq.bands[0].enabled = true;
        eq.bands[0].gainDb = 6.0f;
        REQUIRE(eq.MakeEffectValue(value, rig.objects, access));
        CHECK(value.params.eq.bandCount == 1);
        CHECK(value.params.eq.bands[0].enabled && value.params.eq.bands[0].frequency == 500.0f &&
              value.params.eq.bands[0].bandwidth == 2.0f &&
              value.params.eq.bands[0].gainDb == 6.0f);
        for (uint32 index = 1; index <= audio::MaxEqBands; ++index) {
            REQUIRE(eq.bands.TryPushBack(BusEqBand{}));
        }

        CHECK(eq.MakeEffectValue(value, rig.objects, access).Error() == ErrorCode::InvalidArgument);
    }

    {
        auto borrow = rig.objects.Resolve<BusDynamicsPreset>(access, dynamicsHandle);
        REQUIRE(borrow);
        BusDynamicsPreset& dynamics = *borrow.Value().Get().Value();
        BusEffectValue value;
        REQUIRE(dynamics.MakeEffectValue(value, rig.objects, access));
        const audio::DynamicsSettings& settings = value.params.dynamics.settings;
        CHECK(settings.mode == audio::DynamicsMode::Compressor);
        CHECK(settings.peakMode == audio::EnvelopePeakMode::Peak);
        CHECK(settings.linkMode == audio::DynamicsLinkMode::Average);
        CHECK(settings.thresholdDb == -6.0f && settings.ratio == 1.5f &&
              settings.kneeBandwidthDb == 10.0f && settings.lookaheadMs == 3.0f &&
              settings.attackMs == 10.0f && settings.releaseMs == 100.0f && settings.analogMode);
        CHECK(!settings.keyLowShelf.enabled && settings.keyLowShelf.cutoffHz == 20000.0f);
        CHECK(!settings.keyHighShelf.enabled && settings.keyHighShelf.cutoffHz == 20.0f);
        CHECK(value.keyBusKey == 0 && !value.params.dynamics.bypass);
        dynamics.peakMode = BusDynamicsPeakMode::MeanSquared;
        REQUIRE(dynamics.MakeEffectValue(value, rig.objects, access));
        CHECK(value.params.dynamics.settings.peakMode == audio::EnvelopePeakMode::MeanSquared);
        dynamics.keySource = BusDynamicsKeySource::Bus;
        CHECK(dynamics.MakeEffectValue(value, rig.objects, access).Error() ==
              ErrorCode::InvalidArgument);
        REQUIRE(rig.objects.SetReference(access, dynamicsHandle, dynamics.keyBus, busHandle));
        REQUIRE(dynamics.MakeEffectValue(value, rig.objects, access));
        CHECK(value.keyBusKey == AudioObjectKey(busHandle));
        dynamics.thresholdDb = 1.0f;
        CHECK(dynamics.MakeEffectValue(value, rig.objects, access).Error() ==
              ErrorCode::InvalidArgument);
    }

    {
        auto borrow = rig.objects.Resolve<BusReverbPreset>(access, reverbHandle);
        REQUIRE(borrow);
        BusReverbPreset& reverb = *borrow.Value().Get().Value();
        BusEffectValue value;
        REQUIRE(reverb.MakeEffectValue(value, rig.objects, access));
        CHECK(value.params.kind == audio::AudioEffectKind::Reverb);
        CHECK(value.params.reverb.gain == 1.0f && value.params.reverb.decayTime == 1.49f &&
              value.params.reverb.wetLevel == 0.3f && value.params.reverb.dryLevel == 0.0f &&
              value.params.reverb.lateGain == 1.26f && value.params.reverb.density == 0.85f);
        reverb.decayTime = -1.0f;
        CHECK(reverb.MakeEffectValue(value, rig.objects, access).Error() ==
              ErrorCode::InvalidArgument);
    }

    auto borrow = rig.objects.Resolve<BusDelayPreset>(access, delayHandle);
    REQUIRE(borrow);
    BusDelayPreset& delay = *borrow.Value().Get().Value();
    BusEffectValue value;
    REQUIRE(delay.MakeEffectValue(value, rig.objects, access));
    CHECK(value.params.delay.maximumDelayMs == 2000.0f &&
          value.params.delay.interpolationMs == 400.0f && value.params.delay.delayMs == 1000.0f);
    delay.maximumDelayMs = 1.0f;
    CHECK(delay.MakeEffectValue(value, rig.objects, access).Error() == ErrorCode::InvalidArgument);
}

// MixBus 체인 스냅숏: 효과 값과 자동 비활성이 사슬에 실리고(효과 없고 기본이면 null), 9개는
// CapacityExceeded, 체인 값 검사(시간 범위·dynamics가 아닌 key)는 ValidateMixBusChain이 한다.
TEST(EngineAudio_BusEffectChainSnapshot) {
    SystemAllocator allocator;
    AssetRig rig(allocator);
    REQUIRE(rig.registered);
    const ObjectAccessContext& access = rig.objects.OwnerAccess();
    const ObjectHandle busHandle = rig.Make<MixBus>();
    const ObjectHandle delayHandle = rig.Make<BusDelayPreset>();
    const ObjectHandle dynamicsHandle = rig.Make<BusDynamicsPreset>();
    REQUIRE(!busHandle.IsNull() && !delayHandle.IsNull() && !dynamicsHandle.IsNull());
    auto busBorrow = rig.objects.Resolve<MixBus>(access, busHandle);
    REQUIRE(busBorrow);
    MixBus& bus = *busBorrow.Value().Get().Value();
    {
        auto plain = bus.MakeRef(allocator, rig.objects, access);
        REQUIRE(plain);
        CHECK(!plain.Value()->links[0].effects);
    }

    REQUIRE(rig.objects.AddReference(access, busHandle, bus.effects, delayHandle));
    REQUIRE(rig.objects.AddReference(access, busHandle, bus.effects, dynamicsHandle));
    // 빈 칸은 건너뛴다(UE — Warning).
    REQUIRE(rig.objects.AddReference(access, busHandle, bus.effects, ObjectHandle{}));
    bus.autoDisable = false;
    bus.autoDisableTime = 2.0f;
    auto withEffects = bus.MakeRef(allocator, rig.objects, access);
    REQUIRE(withEffects);
    const BusEffectChainRef& effects = withEffects.Value()->links[0].effects;
    REQUIRE(effects);
    CHECK(effects->count == 2);
    CHECK(effects->entries[0].presetKey == AudioObjectKey(delayHandle));
    CHECK(effects->entries[0].params.kind == audio::AudioEffectKind::Delay);
    CHECK(effects->entries[1].params.kind == audio::AudioEffectKind::Dynamics);
    CHECK(!effects->autoDisable && effects->autoDisableTime == 2.0f);
    CHECK(ValidateMixBusChain(*withEffects.Value().Get()).IsOk());

    bus.autoDisableTime = MaxBusAutoDisableTime + 1.0f;
    CHECK(bus.MakeRef(allocator, rig.objects, access).Error() == ErrorCode::InvalidArgument);
    bus.autoDisableTime = DefaultBusAutoDisableTime;
    for (uint32 index = 2; index <= audio::MaxBusEffects; ++index) {
        REQUIRE(rig.objects.AddReference(access, busHandle, bus.effects, delayHandle));
    }

    CHECK(bus.MakeRef(allocator, rig.objects, access).Error() == ErrorCode::CapacityExceeded);

    // 사슬 값 검사: dynamics가 아닌 효과의 key, 시간 범위 밖.
    BusEffectValue keyedDelay = Delay(DelayPresetKey, DelayMaximumMs, DelayMs);
    keyedDelay.keyBusKey = KeyBusKey;
    CHECK(ValidateBusEffectValue(keyedDelay).Error() == ErrorCode::InvalidArgument);
    const MixBusRef badKey = EffectBus(allocator, LimiterBusKey, Chain(allocator, {keyedDelay}));
    CHECK(ValidateMixBusChain(*badKey.Get()).Error() == ErrorCode::InvalidArgument);
    const MixBusRef badTime =
        EffectBus(allocator, LimiterBusKey,
                  Chain(allocator, {Limiter(LimiterPresetKey, LowThresholdDb)}, true, -1.0f));
    CHECK(ValidateMixBusChain(*badTime.Get()).Error() == ErrorCode::InvalidArgument);
}

// 효과 버스의 출력은 효과를 거친 값이다: limiter 버스는 문턱, delay 버스는 지연 동안 0이고 그
// 뒤 입력이다. 효과는 버스마다 하나씩 잡힌다.
TEST(EngineAudio_BusEffectProcessesBusOutput) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const MixBusRef limiterBus =
        EffectBus(fixture.allocator, LimiterBusKey,
                  Chain(fixture.allocator, {Limiter(LimiterPresetKey, LowThresholdDb)}));
    const PlaybackHandle limited = PlayTo(fixture, limiterBus);
    REQUIRE(limited.IsValid());
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Near(Peak(fixture), Linear(LowThresholdDb)));
    CHECK(fixture.audio->ControlStats().liveEffects == 1);
    REQUIRE(fixture.audio->Stop(limited, 0));
    REQUIRE(fixture.RunUntilIdle());

    const MixBusRef delayBus =
        EffectBus(fixture.allocator, DelayBusKey,
                  Chain(fixture.allocator, {Delay(DelayPresetKey, DelayMaximumMs, DelayMs)}));
    REQUIRE(PlayTo(fixture, delayBus).IsValid());
    REQUIRE(fixture.Frames(2));
    // 200 ms(9600 frame) 안이라 지연선 출력은 아직 0이다(limiter 버스는 꼬리를 마치고 빠졌다).
    CHECK(Peak(fixture) == 0.0f);
    REQUIRE(fixture.Frames(StartFrames * 4));
    CHECK(Near(Peak(fixture), DirectLevel));
}

// 프리셋 값 갱신은 같은 효과에 게시된다(재생성 없음). delay 최대 길이가 바뀌면 그 효과만 새로
// 만든다. 더 새 스냅숏의 프리셋 열이 바뀌면 체인을 다시 만든다.
TEST(EngineAudio_BusEffectPresetUpdate) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const MixBusRef first =
        EffectBus(fixture.allocator, LimiterBusKey,
                  Chain(fixture.allocator, {Limiter(LimiterPresetKey, LowThresholdDb)}));
    REQUIRE(PlayTo(fixture, first).IsValid());
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Near(Peak(fixture), Linear(LowThresholdDb)));
    REQUIRE(fixture.audio->UpdateBusEffectPreset(Limiter(LimiterPresetKey, RaisedThresholdDb)));
    REQUIRE(fixture.Frames(2));
    CHECK(Near(Peak(fixture), Linear(RaisedThresholdDb)));
    CHECK(fixture.audio->ControlStats().effectRebuilds == 0);
    CHECK(fixture.audio->ControlStats().liveEffects == 1);
    CHECK(fixture.audio->UpdateBusEffectPreset(Limiter(0, RaisedThresholdDb)).Error() ==
          ErrorCode::InvalidArgument);

    // 다른 프리셋 열의 더 새 스냅숏이 체인을 다시 만든다(둘째 재생도 같은 버스로 가 입력이 커져도
    // limiter 출력은 문턱이다). 옛 효과는 채택 ACK 뒤 놓인다.
    const MixBusRef second =
        EffectBus(fixture.allocator, LimiterBusKey,
                  Chain(fixture.allocator, {Limiter(OtherLimiterPresetKey, OverrideThresholdDb)}));
    REQUIRE(PlayTo(fixture, second).IsValid());
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Near(Peak(fixture), Linear(OverrideThresholdDb)));
    CHECK(fixture.audio->ControlStats().effectRebuilds == 1);
    REQUIRE(RunUntil(
        fixture, [](const AudioControlStats& stats) noexcept { return stats.liveEffects == 1; }));

    // delay 최대 길이 변경은 그 효과만 새로 만든다.
    const MixBusRef delayBus =
        EffectBus(fixture.allocator, DelayBusKey,
                  Chain(fixture.allocator, {Delay(DelayPresetKey, DelayMaximumMs, DelayMs)}));
    REQUIRE(PlayTo(fixture, delayBus).IsValid());
    REQUIRE(fixture.Frames(2));
    CHECK(fixture.audio->ControlStats().liveEffects == 2);
    REQUIRE(fixture.audio->UpdateBusEffectPreset(
        Delay(DelayPresetKey, ShorterDelayMaximumMs, DelayMs)));
    REQUIRE(fixture.Frames(1));
    CHECK(fixture.audio->ControlStats().effectRebuilds == 2);
    REQUIRE(RunUntil(
        fixture, [](const AudioControlStats& stats) noexcept { return stats.liveEffects == 2; }));
}

// 체인 재정의: 설정하면 fade 동안 기본 → 재정의가 섞이고 끝나면 재정의만, 해제하면 기본으로
// 돌아오고 다 줄어든 재정의 효과가 놓인다. 버스가 없을 때 건 재정의는 처음부터 적용된다.
TEST(EngineAudio_BusEffectChainOverride) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const MixBusRef bus =
        EffectBus(fixture.allocator, LimiterBusKey,
                  Chain(fixture.allocator, {Limiter(LimiterPresetKey, LowThresholdDb)}));
    const BusEffectChainRef overrideChain =
        Chain(fixture.allocator, {Limiter(OverridePresetKey, OverrideThresholdDb)});
    const PlaybackHandle handle = PlayTo(fixture, bus);
    REQUIRE(handle.IsValid());
    REQUIRE(fixture.Frames(StartFrames));
    const float base = Linear(LowThresholdDb);
    const float overridden = Linear(OverrideThresholdDb);
    CHECK(Near(Peak(fixture), base));

    REQUIRE(fixture.audio->SetBusEffectChainOverride(bus, overrideChain, FadeSeconds));
    REQUIRE(fixture.Frames(1));
    const float mixed = Peak(fixture);
    CHECK(mixed > base + LevelTolerance && mixed < overridden - LevelTolerance);
    REQUIRE(fixture.Frames(StartFrames * 2));
    CHECK(Near(Peak(fixture), overridden));
    CHECK(fixture.audio->ControlStats().liveEffects == 2);

    REQUIRE(fixture.audio->ClearBusEffectChainOverride(bus, FadeSeconds));
    REQUIRE(fixture.Frames(StartFrames * 2));
    CHECK(Near(Peak(fixture), base));
    REQUIRE(RunUntil(
        fixture, [](const AudioControlStats& stats) noexcept { return stats.liveEffects == 1; }));
    REQUIRE(fixture.audio->Stop(handle, 0));
    REQUIRE(fixture.RunUntilIdle());
    REQUIRE(RunUntil(fixture, [](const AudioControlStats& stats) noexcept {
        return stats.liveBuses == 0 && stats.liveEffects == 0;
    }));

    // 버스가 없을 때 건 재정의: 처음부터 재정의 출력이다.
    REQUIRE(fixture.audio->SetBusEffectChainOverride(bus, overrideChain, FadeSeconds));
    REQUIRE(fixture.Frames(1));
    REQUIRE(PlayTo(fixture, bus).IsValid());
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Near(Peak(fixture), overridden));
    CHECK(fixture.audio->SetBusEffectChainOverride(bus, BusEffectChainRef{}, FadeSeconds).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(fixture.audio->ClearBusEffectChainOverride(bus, -1.0f).Error() ==
          ErrorCode::InvalidArgument);
}

// key 버스: 다른 등록 버스 K의 출력이 limiter 이득을 정한다(U 출력 = 입력 × T / K). 조상을 key로
// 가리키면 무시하고 입력이 key다(출력 = T).
TEST(EngineAudio_BusEffectKeyBus) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const MixBusRef keyBus = EffectBus(fixture.allocator, KeyBusKey, BusEffectChainRef{});
    const MixBusRef keyedBus =
        EffectBus(fixture.allocator, KeyedBusKey,
                  Chain(fixture.allocator, {Limiter(LimiterPresetKey, LowThresholdDb, KeyBusKey)}));
    const PlaybackHandle keyPlayback = PlayTo(fixture, keyBus, KeySourceValue);
    const PlaybackHandle keyedPlayback = PlayTo(fixture, keyedBus);
    REQUIRE(keyPlayback.IsValid() && keyedPlayback.IsValid());
    REQUIRE(fixture.Frames(StartFrames));
    const float threshold = Linear(LowThresholdDb);
    CHECK(Near(Peak(fixture), KeyDirectLevel + DirectLevel * threshold / KeyDirectLevel));
    REQUIRE(fixture.audio->Stop(keyPlayback, 0));
    REQUIRE(fixture.audio->Stop(keyedPlayback, 0));
    REQUIRE(fixture.RunUntilIdle());

    const MixBusRef child = EffectBus(
        fixture.allocator, ChildBusKey,
        Chain(fixture.allocator, {Limiter(LimiterPresetKey, LowThresholdDb, ParentBusKey)}),
        ParentBusKey);
    REQUIRE(PlayTo(fixture, child).IsValid());
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Near(Peak(fixture), threshold));
}

// 꼬리 수명: 재생이 끝난 delay 버스는 echo 동안 plan에 남고(drainingBuses) 무음이 이어진 뒤
// 빠지며 효과가 놓인다.
TEST(EngineAudio_BusEffectTailLifetime) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const MixBusRef delayBus =
        EffectBus(fixture.allocator, DelayBusKey,
                  Chain(fixture.allocator, {Delay(DelayPresetKey, DelayMaximumMs, DelayMs)}));
    const PlaybackHandle handle = PlayTo(fixture, delayBus);
    REQUIRE(handle.IsValid());
    REQUIRE(fixture.Frames(StartFrames * 4));
    REQUIRE(fixture.audio->Stop(handle, 0));
    REQUIRE(RunUntil(
        fixture, [](const AudioControlStats& stats) noexcept { return stats.drainingBuses == 1; }));
    CHECK(fixture.audio->ControlStats().liveBuses == 1);
    CHECK(Near(Peak(fixture), DirectLevel));
    // 꼬리 동안 다시 쓰이면 그대로 쓴다.
    const PlaybackHandle again = PlayTo(fixture, delayBus);
    REQUIRE(again.IsValid());
    REQUIRE(RunUntil(fixture, [](const AudioControlStats& stats) noexcept {
        return stats.drainingBuses == 0 && stats.liveBuses == 1;
    }));
    CHECK(fixture.audio->ControlStats().liveEffects == 1);
    REQUIRE(fixture.audio->Stop(again, 0));
    REQUIRE(RunUntil(
        fixture, [](const AudioControlStats& stats) noexcept { return stats.drainingBuses == 1; }));
    REQUIRE(RunUntil(
        fixture, [](const AudioControlStats& stats) noexcept { return stats.drainingBuses == 0; }));
    REQUIRE(RunUntil(fixture, [](const AudioControlStats& stats) noexcept {
        return stats.liveBuses == 0 && stats.liveEffects == 0;
    }));
    CHECK(Peak(fixture) == 0.0f);
}

// 갱신 전에 만든 스냅숏으로 나중에 만드는 효과도 갱신 값을 쓴다(프리셋 갱신 표).
TEST(EngineAudio_BusEffectPresetUpdateBeforeBus) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const MixBusRef stale =
        EffectBus(fixture.allocator, LimiterBusKey,
                  Chain(fixture.allocator, {Limiter(LimiterPresetKey, LowThresholdDb)}));
    REQUIRE(fixture.Frames(1));
    REQUIRE(fixture.audio->UpdateBusEffectPreset(Limiter(LimiterPresetKey, RaisedThresholdDb)));
    REQUIRE(fixture.Frames(1));
    REQUIRE(PlayTo(fixture, stale).IsValid());
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Near(Peak(fixture), Linear(RaisedThresholdDb)));
}

// key 버스 상한: 서로 다른 key 버스가 audio::MaxKeyBuses를 넘으면 넘친 효과는 입력이 key다(plan은
// 거부되지 않는다).
TEST(EngineAudio_BusEffectKeyBusLimit) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    constexpr uint32 Pairs = audio::MaxKeyBuses + 1;
    constexpr uint64 KeyBase = 0xF000;
    constexpr uint64 UserBase = 0xF100;
    constexpr float LimitThresholdDb = -50.0f;
    constexpr float KeySource = 0.04f;
    constexpr float UserSource = 0.02f;
    for (uint32 index = 0; index < Pairs; ++index) {
        REQUIRE(PlayTo(fixture, EffectBus(fixture.allocator, KeyBase + index, BusEffectChainRef{}),
                       KeySource)
                    .IsValid());
    }

    REQUIRE(fixture.Frames(2));
    for (uint32 index = 0; index < Pairs; ++index) {
        const MixBusRef user =
            EffectBus(fixture.allocator, UserBase + index,
                      Chain(fixture.allocator,
                            {Limiter(LimiterPresetKey, LimitThresholdDb, KeyBase + index)}));
        REQUIRE(PlayTo(fixture, user, UserSource).IsValid());
    }

    // plan은 묶음마다 미채택 MaxPendingPlans개까지라 새 버스가 나눠 올라간다.
    REQUIRE(RunUntil(fixture, [](const AudioControlStats& current) noexcept {
        return current.liveBuses == Pairs * 2;
    }));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(fixture.audio->ControlStats().effectKeyFallbacks >= 1);
    // key 출력 합 + key를 쓴 limiter(입력 × T / key) 여덟 + 입력 key limiter(T) 하나.
    const float keyLevel = KeySource * 0.5f;
    const float userLevel = UserSource * 0.5f;
    const float threshold = Linear(LimitThresholdDb);
    const float expected = keyLevel * static_cast<float>(Pairs) +
                           userLevel * threshold / keyLevel * static_cast<float>(Pairs - 1) +
                           threshold;
    CHECK(Near(Peak(fixture), expected, 2.0e-4f));
}

// 부모 이동과 key 간선: (a) key 버스 밑으로 옮기면 순환이라 옛 부모를 둔다(plan은 계속 나간다).
// (b) key 버스를 사용 버스 밑으로 옮기면 그 key는 자손이 되어 참조를 놓는다(참조 순환 없이 둘 다
// 빠진다).
TEST(EngineAudio_BusEffectParentMoveWithKeys) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const BusEffectChainRef keyed =
        Chain(fixture.allocator, {Limiter(LimiterPresetKey, LowThresholdDb, KeyBusKey)});
    const PlaybackHandle keyPlayback = PlayTo(
        fixture, EffectBus(fixture.allocator, KeyBusKey, BusEffectChainRef{}), KeySourceValue);
    const PlaybackHandle userPlayback =
        PlayTo(fixture, EffectBus(fixture.allocator, KeyedBusKey, keyed));
    REQUIRE(keyPlayback.IsValid() && userPlayback.IsValid());
    REQUIRE(fixture.Frames(StartFrames));
    const uint64 cyclesBefore = fixture.audio->ControlStats().busParentCycles;

    // (a) 사용 버스를 key 버스 밑으로.
    const PlaybackHandle moved =
        PlayTo(fixture, LinkChain(fixture.allocator, {Link(KeyedBusKey, keyed), Link(KeyBusKey)}));
    REQUIRE(moved.IsValid());
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(fixture.audio->ControlStats().busParentCycles == cyclesBefore + 1);
    const PlaybackHandle extra =
        PlayTo(fixture, EffectBus(fixture.allocator, ExtraBusKey, BusEffectChainRef{}));
    REQUIRE(extra.IsValid());
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(fixture.audio->ControlStats().liveBuses == 3);
    for (const PlaybackHandle handle : {keyPlayback, userPlayback, moved, extra}) {
        REQUIRE(fixture.audio->Stop(handle, 0));
    }

    REQUIRE(fixture.RunUntilIdle());
    REQUIRE(RunUntil(fixture, [](const AudioControlStats& stats) noexcept {
        return stats.liveBuses == 0 && stats.liveEffects == 0;
    }));

    // (b) key 버스를 사용 버스 밑으로.
    const PlaybackHandle keyAgain = PlayTo(
        fixture, EffectBus(fixture.allocator, KeyBusKey, BusEffectChainRef{}), KeySourceValue);
    const PlaybackHandle userAgain =
        PlayTo(fixture, EffectBus(fixture.allocator, KeyedBusKey, keyed));
    REQUIRE(keyAgain.IsValid() && userAgain.IsValid());
    REQUIRE(fixture.Frames(StartFrames));
    const PlaybackHandle under =
        PlayTo(fixture, LinkChain(fixture.allocator, {Link(KeyBusKey), Link(KeyedBusKey, keyed)}),
               KeySourceValue);
    REQUIRE(under.IsValid());
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(fixture.audio->ControlStats().liveBuses == 2);
    for (const PlaybackHandle handle : {keyAgain, userAgain, under}) {
        REQUIRE(fixture.audio->Stop(handle, 0));
    }

    REQUIRE(fixture.RunUntilIdle());
    REQUIRE(RunUntil(fixture, [](const AudioControlStats& stats) noexcept {
        return stats.liveBuses == 0 && stats.liveEffects == 0;
    }));
}

// 자손 key: 부모가 자식 버스를 key로 쓰면 참조를 쥐지 않는다. 자식 재생이 끝나면 자식이 빠지고
// 부모는 입력을 key로 쓴다(출력 = 문턱).
TEST(EngineAudio_BusEffectDescendantKey) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const BusEffectChainRef keyedByChild =
        Chain(fixture.allocator, {Limiter(LimiterPresetKey, LowThresholdDb, ChildBusKey)});
    const PlaybackHandle child =
        PlayTo(fixture,
               LinkChain(fixture.allocator, {Link(ChildBusKey), Link(ParentBusKey, keyedByChild)}),
               KeySourceValue);
    const PlaybackHandle parent =
        PlayTo(fixture, LinkChain(fixture.allocator, {Link(ParentBusKey, keyedByChild)}));
    REQUIRE(child.IsValid() && parent.IsValid());
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(fixture.audio->ControlStats().liveBuses == 2);
    // 부모 입력(자식 출력 + 직접) × T / 자식 출력이다.
    const float threshold = Linear(LowThresholdDb);
    CHECK(Near(Peak(fixture), (KeyDirectLevel + DirectLevel) * threshold / KeyDirectLevel));
    REQUIRE(fixture.audio->Stop(child, 0));
    REQUIRE(RunUntil(fixture,
                     [](const AudioControlStats& stats) noexcept { return stats.liveBuses == 1; }));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Near(Peak(fixture), threshold));
    REQUIRE(fixture.audio->Stop(parent, 0));
    REQUIRE(RunUntil(fixture, [](const AudioControlStats& stats) noexcept {
        return stats.liveBuses == 0 && stats.liveEffects == 0;
    }));
}

// 재정의 표: 같은 묶음에 A 해제와 B 설정이 와도 A의 해제 fade가 지켜진다(해제 칸은 적용 뒤에만
// 다시 쓴다). 체인 칸이 다 차면 가장 오래된 재정의 체인을 바로 뺀다.
TEST(EngineAudio_BusEffectOverrideTable) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const MixBusRef bus =
        EffectBus(fixture.allocator, LimiterBusKey,
                  Chain(fixture.allocator, {Limiter(LimiterPresetKey, LowThresholdDb)}));
    const MixBusRef other = EffectBus(fixture.allocator, DelayBusKey, BusEffectChainRef{});
    const BusEffectChainRef overrideChain =
        Chain(fixture.allocator, {Limiter(OverridePresetKey, OverrideThresholdDb)});
    REQUIRE(PlayTo(fixture, bus).IsValid());
    REQUIRE(fixture.Frames(StartFrames));
    REQUIRE(fixture.audio->SetBusEffectChainOverride(bus, overrideChain, 0.0f));
    REQUIRE(fixture.Frames(StartFrames));
    const float base = Linear(LowThresholdDb);
    const float overridden = Linear(OverrideThresholdDb);
    CHECK(Near(Peak(fixture), overridden));
    REQUIRE(fixture.audio->ClearBusEffectChainOverride(bus, FadeSeconds));
    REQUIRE(fixture.audio->SetBusEffectChainOverride(other, overrideChain, 0.0f));
    // 줄어드는 fade라 창의 최댓값은 창 첫 표본이다(미리 렌더된 분량을 지나 fade 안을 잰다).
    REQUIRE(fixture.Frames(3));
    const float mixed = Peak(fixture);
    CHECK(mixed > base + LevelTolerance && mixed < overridden - LevelTolerance);
    REQUIRE(RunUntil(
        fixture, [](const AudioControlStats& stats) noexcept { return stats.liveEffects == 1; }));

    // 긴 fade의 재정의 넷: 기본 + 재정의 셋만 남는다.
    constexpr float LongFadeSeconds = 10.0f;
    for (uint32 index = 0; index < audio::MaxBusEffectChains; ++index) {
        REQUIRE(fixture.audio->SetBusEffectChainOverride(bus, overrideChain, LongFadeSeconds));
        REQUIRE(fixture.Frames(1));
    }

    REQUIRE(RunUntil(fixture, [](const AudioControlStats& stats) noexcept {
        return stats.liveEffects == audio::MaxBusEffectChains;
    }));
}

// CVar: audio.mixer.maxeffects가 믹서 효과 칸 수가 된다(칸이 모자란 체인은 효과 없이 간다 —
// effectCreateFailures). audio.reverb.quad는 시작 때 읽는다(출력 배치 영향은 surround 배치의
// AU9에서 시험한다).
TEST(EngineAudio_BusEffectSettings) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterEngineAudioSettings(context));
    REQUIRE(
        context.AddAssignment(config::ConfigLayer::Session, "test", "audio.mixer.maxeffects", "1"));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", "audio.reverb.quad", "2"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    AudioEngine fixture(DeterministicOptions(true), &context);
    REQUIRE(fixture.initialized);
    // 믹서 칸은 엔진 리버브 효과 몫으로 하나 더 잡는다(3.48.3절).
    CHECK(fixture.audio->Device()->Mixer().Config().maxEffects == 2);
    const MixBusRef bus =
        EffectBus(fixture.allocator, LimiterBusKey,
                  Chain(fixture.allocator, {Limiter(LimiterPresetKey, LowThresholdDb),
                                            Limiter(OtherLimiterPresetKey, LowThresholdDb)}));
    REQUIRE(PlayTo(fixture, bus).IsValid());
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(fixture.audio->ControlStats().effectCreateFailures >= 1);
    CHECK(fixture.audio->ControlStats().liveEffects == 0);
    CHECK(Near(Peak(fixture), DirectLevel));
}

} // namespace audio_bus_effect_tests_file
