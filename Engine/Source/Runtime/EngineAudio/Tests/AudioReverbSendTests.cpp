#include "AudioEngineTestSupport.h"

#include <Audio/AudioMixerTypes.h>
#include <AudioAssets/AttenuationSettings.generated.h>
#include <AudioAssets/AudioAssetsTypes.h>
#include <AudioAssets/AudioObjectKey.h>
#include <AudioAssets/ReverbPreset.generated.h>
#include <AudioAssets/SoundCategory.generated.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Math/MathUtility.h>
#include <Core/Module/ModuleEntry.h>
#include <EngineAudio/AudioEngineSettings.h>
#include <Object/ObjectRegistry.h>
#include <TestSupport/Test.h>

// AU7h1 장치 리버브 시험이다(Docs/Design/AudioSystem 3.48.4절).
// - 에셋: ReverbPreset 값(UE 기본값·범위·Convolution), 감쇠·분류 리버브 필드, 예약 키.
// - send 양 식(EvaluateReverbSendLevel).
// - 엔진(Inline 제어 + Manual 렌더): 비활성 기본, 켬·꼬리, 선택·전환·fade만 바뀜, bypass 지연,
//   짧은 소리의 꼬리(믹서 무음 계산), 음악 제외, CVar 상한.
// 재생은 mono 상수 0.2의 Direct(0.5배) = 0.1이고, 분류 사슬의 2D send 양으로 리버브에 보낸다.
using namespace rocks;
namespace audio_reverb_send_tests_file {

using namespace rocks::engine_audio_test;

namespace {

constexpr float Tolerance = 1.0e-5f;
constexpr float LevelTolerance = 1.0e-4f;
constexpr uint32 StartFrames = 6;
// 전환·bypass 기한을 기다리는 프레임 상한이다(late 기한 약 3 s = 281 프레임).
constexpr uint32 MaxWaitFrames = 400;
// ReverbReturn이 쉬는 동안 무음 frame이 자동 비활성 기준(0.5 s)을 넘도록 도는 프레임 수다.
constexpr uint32 RestFrames = 60;
constexpr float SourceValue = 0.2f;
constexpr float DirectLevel = 0.1f;
constexpr uint32 ShortSoundFrames = 256;
constexpr float TailThreshold = 1.0e-6f;
constexpr float FadeSeconds = 1.0f;
constexpr uint64 CategoryKey = 0xC101;
constexpr uint64 RoomPresetKey = 0xA101;
constexpr uint64 HallPresetKey = 0xA102;
constexpr uint64 DryPresetKey = 0xA103;
constexpr uint64 FirstTag = 1;
constexpr uint64 SecondTag = 2;

bool Near(float actual, float expected, float tolerance = Tolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

struct AssetRig {
    explicit AssetRig(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator),
          registered(static_cast<bool>(RegisterAudioAssetsTypes(registration))),
          objects(allocator, types, {0x5245564254535431ull, 1}) {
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

ReverbPresetValue Preset(uint64 key, bool bypassLate = false) noexcept {
    ReverbPresetValue value;
    value.presetKey = key;
    value.params = DefaultReverbPresetParams();
    value.params.bypassLateReflections = bypassLate;
    return value;
}

// 2D send 양 amount인 분류 사슬이다(잎 하나).
SoundCategoryChainRef Category(Allocator& allocator, float amount, bool isMusic = false) noexcept {
    auto made = SharedPtr<SoundCategoryChain>::TryMake(allocator);
    if (!made) {
        return {};
    }

    SoundCategoryChain& chain = *made.Value().Get();
    chain.links[0].key = CategoryKey;
    chain.links[0].properties.default2DReverbSendAmount = amount;
    chain.links[0].properties.isMusic = isMusic;
    chain.depth = 1;
    return made.Value();
}

PlaybackHandle Play(AudioEngine& fixture, const SoundCategoryChainRef& category,
                    bool looping = true, uint32 frames = TestRate) noexcept {
    SoundPlayable playable;
    playable.pcm = MakeConstantPcm(fixture.allocator, SourceValue, frames);
    playable.looping = looping;
    playable.category = category;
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

// ReverbPreset 값: UE UReverbEffect 기본값, 범위 밖 InvalidArgument, Convolution은 IR 없는 값(분할
// 256 — 3.56.6절). 감쇠·
// 분류의 리버브 기본값(거리 400·4000, wet 0.3·0.95, 분류 reverb 참). 예약 키는 에셋이 쓸 수 없다.
TEST(EngineAudio_ReverbPresetSnapshot) {
    SystemAllocator allocator;
    AssetRig rig(allocator);
    REQUIRE(rig.registered);
    const ObjectAccessContext& access = rig.objects.OwnerAccess();
    const ObjectHandle presetHandle = rig.Make<ReverbPreset>();
    const ObjectHandle settingsHandle = rig.Make<AttenuationSettings>();
    const ObjectHandle categoryHandle = rig.Make<SoundCategory>();
    REQUIRE(!presetHandle.IsNull() && !settingsHandle.IsNull() && !categoryHandle.IsNull());
    {
        auto borrow = rig.objects.Resolve<ReverbPreset>(access, presetHandle);
        REQUIRE(borrow);
        ReverbPreset& preset = *borrow.Value().Get().Value();
        ReverbPresetValue value;
        REQUIRE(preset.MakeValue(value, rig.objects, access));
        CHECK(value.presetKey == AudioObjectKey(presetHandle));
        CHECK(!IsReservedAudioObjectKey(value.presetKey));
        const audio::ReverbEffectParams& params = value.params;
        CHECK(params.bypassEarlyReflections && !params.bypassLateReflections);
        CHECK(params.reflectionsDelay == 0.007f && params.gainHf == 0.89f &&
              params.reflectionsGain == 0.05f && params.lateDelay == 0.011f &&
              params.decayTime == 1.49f && params.density == 1.0f && params.diffusion == 1.0f &&
              params.airAbsorptionGainHf == 0.994f && params.decayHfRatio == 0.83f &&
              params.lateGain == 1.26f && params.gain == 0.32f);
        preset.decayTime = 30.0f;
        CHECK(preset.MakeValue(value, rig.objects, access).Error() == ErrorCode::InvalidArgument);
        preset.decayTime = 1.49f;
        preset.kind = ReverbPresetKind::Convolution;
        REQUIRE(preset.MakeValue(value, rig.objects, access));
        CHECK(value.kind == ReverbPresetKind::Convolution && !value.impulse &&
              value.convolutionBlockFrames == 256);
    }

    {
        auto borrow = rig.objects.Resolve<AttenuationSettings>(access, settingsHandle);
        REQUIRE(borrow);
        AttenuationSettings& settings = *borrow.Value().Get().Value();
        auto snapshot = settings.ToSnapshot(allocator, rig.objects, access);
        REQUIRE(snapshot);
        CHECK(snapshot.Value().enableReverbSend);
        CHECK(snapshot.Value().reverbSendMethod == ReverbSendMethod::Linear);
        CHECK(snapshot.Value().reverbWetLevelMin == 0.3f &&
              snapshot.Value().reverbWetLevelMax == 0.95f);
        CHECK(snapshot.Value().reverbDistanceMin == 400.0f &&
              snapshot.Value().reverbDistanceMax == 4000.0f);
        // CustomCurve면 곡선을 싣는다(빈 곡선도 평탄화된다).
        settings.reverbSendMethod = ReverbSendMethod::CustomCurve;
        auto curved = settings.ToSnapshot(allocator, rig.objects, access);
        REQUIRE(curved);
        CHECK(static_cast<bool>(curved.Value().customReverbSendCurve));
        settings.reverbSendMethod = ReverbSendMethod::Linear;
        settings.reverbWetLevelMax = 1.5f;
        CHECK(settings.ToSnapshot(allocator, rig.objects, access).Error() ==
              ErrorCode::InvalidArgument);
    }

    auto categoryBorrow = rig.objects.Resolve<SoundCategory>(access, categoryHandle);
    REQUIRE(categoryBorrow);
    auto chain = categoryBorrow.Value().Get().Value()->MakeChain(allocator, rig.objects, access);
    REQUIRE(chain);
    CHECK(chain.Value()->links[0].properties.reverb);
    CHECK(chain.Value()->links[0].properties.default2DReverbSendAmount == 0.0f);

    // 예약 키는 에셋 버스·프리셋에 올 수 없다.
    CHECK(IsReservedAudioObjectKey(ReverbReturnBusKey) &&
          IsReservedAudioObjectKey(ReverbReturnPresetKey));
    CHECK(ValidateReverbPresetValue(Preset(ReverbReturnPresetKey)).Error() ==
          ErrorCode::InvalidArgument);
}

// send 양(UE SoundWave.cpp 3897–3921): 감쇠 없음 → 2D 양, enableReverbSend 거짓 → 0, Manual 자르기,
// Linear α(분모 하한 1).
TEST(EngineAudio_ReverbSendLevel) {
    CHECK(Near(EvaluateReverbSendLevel(nullptr, 0.4f, 1000.0f), 0.4f));
    CHECK(Near(EvaluateReverbSendLevel(nullptr, 2.0f, 0.0f), 1.0f));
    SoundAttenuation attenuation;
    CHECK(Near(EvaluateReverbSendLevel(&attenuation, 1.0f, 0.0f), 0.3f));
    CHECK(Near(EvaluateReverbSendLevel(&attenuation, 1.0f, 2200.0f), 0.3f + 0.65f * 0.5f));
    CHECK(Near(EvaluateReverbSendLevel(&attenuation, 1.0f, 9000.0f), 0.95f));
    attenuation.reverbDistanceMax = attenuation.reverbDistanceMin;
    CHECK(Near(EvaluateReverbSendLevel(&attenuation, 1.0f, 400.5f), 0.3f + 0.65f * 0.5f));
    attenuation.reverbSendMethod = ReverbSendMethod::Manual;
    attenuation.manualReverbSendLevel = 0.7f;
    CHECK(Near(EvaluateReverbSendLevel(&attenuation, 0.0f, 9000.0f), 0.7f));
    attenuation.enableReverbSend = false;
    CHECK(EvaluateReverbSendLevel(&attenuation, 1.0f, 0.0f) == 0.0f);
}

// 비활성 기본: 리버브를 켜지 않으면 send가 없고 출력은 직접음 그대로다. ReverbReturn은 liveBuses에
// 없다.
TEST(EngineAudio_ReverbInactiveByDefault) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    REQUIRE(Play(fixture, Category(fixture.allocator, 1.0f)).IsValid());
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Near(Peak(fixture), DirectLevel, LevelTolerance));
    CHECK(fixture.audio->ControlStats().reverbSends == 0);
    CHECK(fixture.audio->ControlStats().liveBuses == 0);
    CHECK(fixture.audio->ControlStats().reverbWet == 0.0f);
}

// 켬: 켠 리버브(fade 0)는 바로 wet이 되고 분류 2D 양으로 send가 실린다. 직접음을 멈춘 뒤에도 꼬리가
// 남고, 끄면 send가 빠진다. 음악 분류는 send가 없다.
TEST(EngineAudio_ReverbActivateAndTail) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.audio->ActivateReverb(FirstTag, Preset(RoomPresetKey), 0.0f, 1.0f, 0.0f));
    const PlaybackHandle handle = Play(fixture, Category(fixture.allocator, 1.0f));
    REQUIRE(handle.IsValid());
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(fixture.audio->ControlStats().reverbWet == 1.0f);
    CHECK(fixture.audio->ControlStats().reverbSends == 1);
    CHECK(fixture.audio->ControlStats().reverbPresetKey == RoomPresetKey);
    REQUIRE(fixture.audio->Stop(handle, 0));
    REQUIRE(fixture.RunUntilIdle());
    CHECK(Peak(fixture) > TailThreshold);

    const PlaybackHandle music = Play(fixture, Category(fixture.allocator, 1.0f, true));
    REQUIRE(music.IsValid());
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(fixture.audio->ControlStats().reverbSends == 0);
    REQUIRE(fixture.audio->Stop(music, 0));
    REQUIRE(fixture.RunUntilIdle());

    // 끄면 기본 리버브(프리셋 없음 — UE 기본 fade 2 s)로 wet이 0이 되고 send가 빠진다.
    REQUIRE(fixture.audio->DeactivateReverb(FirstTag));
    REQUIRE(Play(fixture, Category(fixture.allocator, 1.0f)).IsValid());
    REQUIRE(RunUntil(fixture, [](const AudioControlStats& stats) noexcept {
        return stats.reverbWet == 0.0f && stats.reverbSends == 0;
    }));
    CHECK(fixture.audio->ActivateReverb(0, Preset(RoomPresetKey), 0.0f, 1.0f, 0.0f).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(
        fixture.audio->ActivateReverb(FirstTag, Preset(RoomPresetKey), 0.0f, 1.5f, 0.0f).Error() ==
        ErrorCode::InvalidArgument);
}

// 짧은 소리: ReverbReturn이 오래 쉰 뒤 한 블록짜리 소리를 보내도 리버브 꼬리가 나온다(입력이 든
// 블록은 무음 frame을 0으로 돌린다 — 3.48.3절).
TEST(EngineAudio_ReverbShortSoundTail) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.audio->ActivateReverb(FirstTag, Preset(RoomPresetKey), 0.0f, 1.0f, 0.0f));
    REQUIRE(fixture.Frames(RestFrames));
    REQUIRE(Play(fixture, Category(fixture.allocator, 1.0f), false, ShortSoundFrames).IsValid());
    REQUIRE(fixture.RunUntilIdle());
    float tail = 0.0f;
    for (uint32 frame = 0; frame < StartFrames; ++frame) {
        tail = math::Max(tail, Peak(fixture));
    }

    CHECK(tail > TailThreshold);
}

// 선택: priority가 높은 켠 리버브가 이기고, 끄면 다음 것, 모두 끄면 기본 리버브(프리셋 없음 → wet
// 0, 끝 프리셋은 직전 것). fade만 바뀌면 새 전환이 아니다.
TEST(EngineAudio_ReverbSelection) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.audio->ActivateReverb(FirstTag, Preset(RoomPresetKey), 1.0f, 0.5f, 0.0f));
    REQUIRE(fixture.audio->ActivateReverb(SecondTag, Preset(HallPresetKey), 2.0f, 0.25f, 0.0f));
    REQUIRE(fixture.Frames(2));
    CHECK(fixture.audio->ControlStats().reverbPresetKey == HallPresetKey);
    CHECK(fixture.audio->ControlStats().reverbWet == 0.25f);
    REQUIRE(fixture.audio->DeactivateReverb(SecondTag));
    REQUIRE(fixture.Frames(2));
    CHECK(fixture.audio->ControlStats().reverbPresetKey == RoomPresetKey);
    CHECK(fixture.audio->ControlStats().reverbWet == 0.5f);
    const uint64 transitions = fixture.audio->ControlStats().reverbTransitions;
    REQUIRE(fixture.audio->ActivateReverb(FirstTag, Preset(RoomPresetKey), 1.0f, 0.5f, 3.0f));
    REQUIRE(fixture.Frames(2));
    CHECK(fixture.audio->ControlStats().reverbTransitions == transitions);
    REQUIRE(fixture.audio->DeactivateReverb(FirstTag));
    REQUIRE(RunUntil(
        fixture, [](const AudioControlStats& stats) noexcept { return stats.reverbWet == 0.0f; }));
    CHECK(fixture.audio->ControlStats().reverbPresetKey == RoomPresetKey);
}

// 전환: fade 동안 wet이 mix clock 진행률로 오른다(중간값은 0과 1 사이), 끝나면 1이다.
TEST(EngineAudio_ReverbTransition) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    REQUIRE(
        fixture.audio->ActivateReverb(FirstTag, Preset(RoomPresetKey), 0.0f, 1.0f, FadeSeconds));
    REQUIRE(RunUntil(
        fixture, [](const AudioControlStats& stats) noexcept { return stats.reverbWet >= 0.4f; }));
    CHECK(fixture.audio->ControlStats().reverbWet < 0.6f);
    REQUIRE(RunUntil(
        fixture, [](const AudioControlStats& stats) noexcept { return stats.reverbWet == 1.0f; }));
}

// bypass 지연: late bypass 프리셋으로 바꾸면(fade 0) 입력이 이어지는 동안 late 단계를 기한까지 켜
// 둔다(값 게시는 거부되지 않는다 — 보간 값은 검사 범위로 자름). 기한 뒤 bypass를 낸다.
TEST(EngineAudio_ReverbBypassHold) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.audio->ActivateReverb(FirstTag, Preset(RoomPresetKey), 0.0f, 1.0f, 0.0f));
    REQUIRE(Play(fixture, Category(fixture.allocator, 1.0f)).IsValid());
    REQUIRE(fixture.Frames(StartFrames));
    REQUIRE(fixture.audio->ActivateReverb(SecondTag, Preset(DryPresetKey, true), 1.0f, 1.0f, 0.0f));
    REQUIRE(fixture.Frames(1));
    CHECK(fixture.audio->ControlStats().reverbBypassHolds == 1);
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(fixture.audio->ControlStats().reverbBypassHolds == 1);
    REQUIRE(RunUntil(fixture, [](const AudioControlStats& stats) noexcept {
        return stats.reverbBypassHolds == 0;
    }));

    // 전환(fade) 중 late bypass 쪽 보간도 게시된다(wet은 1 그대로).
    REQUIRE(fixture.audio->DeactivateReverb(SecondTag));
    REQUIRE(fixture.audio->ActivateReverb(SecondTag, Preset(DryPresetKey, true), 1.0f, 1.0f,
                                          FadeSeconds));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(fixture.audio->ControlStats().reverbWet == 1.0f);
}

// 감쇠 있는 사운드를 2D로 재생하면 감쇠 방법이 아니라 분류 2D 양이다(UE PlaySound2D). 위치 재생은
// 거리 방법이고, 가까우면 0이어도 멀어지면 send가 생긴다(묶음마다 다시 본다). 3채널 이상 원본의
// audio.reverb.multichannel 판정은 믹서 clip이 다채널을 받는 AU9에서 시험한다(지금 clip은 2채널).
TEST(EngineAudio_ReverbSendPaths) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterEngineAudioSettings(context));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", "audio.reverb.multichannel",
                                  "0"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    AudioEngine fixture(DeterministicOptions(true), &context);
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.audio->ActivateReverb(FirstTag, Preset(RoomPresetKey), 0.0f, 1.0f, 0.0f));
    constexpr float NearDistance = 100.0f;
    constexpr float FarDistance = 3000.0f;
    SoundAttenuation attenuation;
    attenuation.reverbWetLevelMin = 0.0f;
    SoundPlayable playable;
    playable.pcm = MakeConstantPcm(fixture.allocator, SourceValue, TestRate);
    playable.looping = true;
    playable.attenuation = attenuation;
    // 분류(reverb 참, 2D 양 0)가 리버브를 켠다(분류가 없으면 재생 reverb 값 — 거짓).
    playable.category = Category(fixture.allocator, 0.0f);
    auto sound = SoundSourceRef::TryCreate(fixture.allocator, playable);
    REQUIRE(sound);
    const PlaybackHandle flat = fixture.audio->Play2D(sound.Value()).Value();
    REQUIRE(flat.IsValid());
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(fixture.audio->ControlStats().reverbSends == 0);
    REQUIRE(fixture.audio->Stop(flat, 0));
    REQUIRE(fixture.RunUntilIdle());

    const AudioSceneId scene = fixture.audio->RegisterScene();
    fixture.audio->SetSceneListener(scene, Vec3d(), Quatd::Identity());
    auto placed = fixture.audio->PlayAtInScene(scene, sound.Value(), Vec3d(NearDistance, 0.0, 0.0));
    REQUIRE(placed);
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(fixture.audio->ControlStats().reverbSends == 0);
    const auto sends = [](const AudioControlStats& stats) noexcept {
        return stats.reverbSends == 1;
    };
    const auto silent = [](const AudioControlStats& stats) noexcept {
        return stats.reverbSends == 0;
    };
    fixture.audio->SetSceneListener(scene, Vec3d(-FarDistance, 0.0, 0.0), Quatd::Identity());
    REQUIRE(RunUntil(fixture, sends));
    // 거리를 재는 자리를 따로 정하면 그 자리의 거리로 정한다(3.64.5절).
    fixture.audio->SetSceneListenerAttenuation(scene, Vec3d());
    REQUIRE(RunUntil(fixture, silent));
    fixture.audio->SetSceneListener(scene, Vec3d(), Quatd::Identity());
    fixture.audio->SetSceneListenerAttenuation(scene, Vec3d(-FarDistance, 0.0, 0.0));
    REQUIRE(RunUntil(fixture, sends));
}

// CVar 상한: audio.mixer.maxbuses·maxeffects를 최대로 두어도 장치가 열린다(ReverbReturn 칸은 따로).
TEST(EngineAudio_ReverbSlotLimits) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterEngineAudioSettings(context));
    REQUIRE(
        context.AddAssignment(config::ConfigLayer::Session, "test", "audio.mixer.maxbuses", "255"));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", "audio.mixer.maxeffects",
                                  "1023"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    AudioEngine fixture(DeterministicOptions(true), &context);
    REQUIRE(fixture.initialized);
    CHECK(fixture.audio->Device()->Mixer().Config().maxBuses == audio::MaxMixerBuses);
    CHECK(fixture.audio->Device()->Mixer().Config().maxEffects == audio::MaxMixerEffects);
}

} // namespace audio_reverb_send_tests_file
