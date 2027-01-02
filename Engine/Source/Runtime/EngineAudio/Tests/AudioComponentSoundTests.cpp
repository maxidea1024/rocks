#include "CookedAudioSceneTestSupport.h"

#include <Audio/Panner.h>
#include <AudioAssets/AudioAssetsTypes.h>
#include <AudioAssets/AttenuationSettings.generated.h>
#include <AudioAssets/AttenuationSettings.h>
#include <AudioAssets/ConcurrencyGroup.generated.h>
#include <AudioAssets/ConcurrencyGroup.h>
#include <AudioAssets/SignalBus/SignalBus.generated.h>
#include <AudioAssets/SoundCategory.generated.h>
#include <AudioAssets/SoundCategory.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SoundClip.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Engine/Engine.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAudio/AudioComponent.generated.h>
#include <Audio/Decibels.h>
#include <AudioAssets/SoundDynamicsPreset.generated.h>
#include <AudioAssets/SoundDynamicsPreset.h>
#include <AudioAssets/SoundEffectChain.generated.h>
#include <AudioAssets/SoundEffectChain.h>
#include <AudioAssets/SoundEffectPreset.generated.h>
#include <EngineAudio/AudioComponent.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <World/Actor.generated.h>
#include <World/Debug/DebugTextSubsystem.h>

// AU11a·AU11b 시험이다(Docs/Design/AudioSystem 3.63.4·3.63.6절): 쿠킹한 clip을 실제 AssetManager와
// ComponentAssetLoader로 읽어, 컴포넌트의 사운드 에셋 참조가 로드 뒤 시작·재생되는지, 로드 전
// Play와 Stop, 바꾸기, 로드 실패, 스냅숏 나누기, 코드 소리와의 관계, 편집과 되돌리기, 소리 없는
// 실행을 본다. 감쇠·분류·동시 발음 그룹 에셋도 같은 길로 본다. 로더 IO와 worker는 Settle이 손으로
// 돌리므로 시간 대기가 없다.
using namespace rocks;

namespace audio_component_sound_tests_file {

using namespace rocks::asset_test;
using engine_audio_test::AudioEngine;
using engine_audio_test::DeterministicOptions;

namespace {

// 긴 clip 둘(크기가 다르다), 손상된 clip, 짧은 clip이다.
constexpr uint64 LoudAsset = 1;
constexpr uint64 QuietAsset = 2;
constexpr uint64 BrokenAsset = 3;
constexpr uint64 ShortAsset = 4;
// 소리 자리(SourceDistance)에서 절반과 4분의 1로 줄이는 감쇠, 값이 잘못된 감쇠다.
constexpr uint64 HalfAttenuationAsset = 5;
constexpr uint64 QuarterAttenuationAsset = 6;
constexpr uint64 BrokenAttenuationAsset = 7;
// 음량이 절반인 분류와 하나만 받는 동시 발음 그룹이다.
constexpr uint64 HalfCategoryAsset = 8;
constexpr uint64 SingleGroupAsset = 9;
// 둘까지 받는 그룹, 값이 잘못된 분류와 그룹, 스스로 하나만 받는 사운드다.
constexpr uint64 PairGroupAsset = 10;
constexpr uint64 BrokenCategoryAsset = 11;
constexpr uint64 BrokenGroupAsset = 12;
constexpr uint64 SoloAsset = 13;
// 문턱이 -24 dB인 dynamics 프리셋, 그것을 거는 체인, 칸이 너무 많은 체인, -24 dB 체인을 단
// 사운드다.
constexpr uint64 LimiterPresetAsset = 14;
constexpr uint64 LimiterChainAsset = 15;
constexpr uint64 BrokenChainAsset = 16;
constexpr uint64 ChainedSoundAsset = 17;
constexpr uint64 LastAsset = ChainedSoundAsset;
constexpr float ChainThresholdDb = -24.0f;
constexpr float InnerRadius = 100.0f;
constexpr double SourceDistance = 300.0;
constexpr float HalfFalloff = 400.0f;
constexpr float QuarterFalloff = 800.0f / 3.0f;
constexpr float LoudLevel = 0.5f;
constexpr float QuietLevel = 0.125f;
constexpr uint32 LongFrames = 96000;
constexpr uint32 ShortFrames = 480;
// 재생 명령이 소리로 나오기까지 넉넉한 frame 수다.
constexpr uint32 StartFrames = 6;
// 끝나거나 사라지기를 기다리는 frame 상한이다.
constexpr uint32 EndFrames = 64;

struct SoundScene : engine_audio_test::CookedAudioScene {
    using CookedAudioScene::CookedAudioScene;

    bool Prepare() noexcept {
        if (!PrepareTypes()) {
            return false;
        }

        const Array<uint8> loud =
            engine_audio_test::ConstantPlatformData(env.allocator, LoudLevel, LongFrames);
        const Array<uint8> quiet =
            engine_audio_test::ConstantPlatformData(env.allocator, QuietLevel, LongFrames);
        const Array<uint8> brief =
            engine_audio_test::ConstantPlatformData(env.allocator, LoudLevel, ShortFrames);
        const uint8 garbage[64] = {1, 2, 3};
        if (!AddClip(LoudAsset, loud.View(), LongFrames) ||
            !AddClip(QuietAsset, quiet.View(), LongFrames) ||
            !AddClip(BrokenAsset, Span<const uint8>(garbage, sizeof(garbage)), LongFrames) ||
            !AddClip(ShortAsset, brief.View(), ShortFrames) ||
            !AddAttenuation(HalfAttenuationAsset, HalfFalloff) ||
            !AddAttenuation(QuarterAttenuationAsset, QuarterFalloff) ||
            !AddAttenuation(BrokenAttenuationAsset, -1.0f) ||
            !AddAsset<SoundCategory>(
                HalfCategoryAsset,
                [](SoundCategory& category) noexcept { category.volume = 0.5f; }) ||
            !AddAsset<ConcurrencyGroup>(SingleGroupAsset,
                                        [](ConcurrencyGroup& group) noexcept {
                                            group.settings.maxCount = 1;
                                            group.settings.resolutionRule =
                                                SoundConcurrencyRule::PreventNew;
                                        }) ||
            !AddAsset<ConcurrencyGroup>(PairGroupAsset,
                                        [](ConcurrencyGroup& group) noexcept {
                                            group.settings.maxCount = 2;
                                            group.settings.resolutionRule =
                                                SoundConcurrencyRule::PreventNew;
                                        }) ||
            !AddAsset<SoundCategory>(
                BrokenCategoryAsset,
                [](SoundCategory& category) noexcept { category.volume = -1.0f; }) ||
            !AddAsset<ConcurrencyGroup>(
                BrokenGroupAsset,
                [](ConcurrencyGroup& group) noexcept { group.settings.maxCount = 0; }) ||
            !AddClip(SoloAsset, quiet.View(), LongFrames, [](SoundClip& clip) noexcept {
                clip.overrideConcurrency = true;
                clip.concurrencyOverrides.maxCount = 1;
                clip.concurrencyOverrides.resolutionRule = SoundConcurrencyRule::PreventNew;
            })) {
            return false;
        }

        bool chained = false;
        if (!AddAsset<SoundDynamicsPreset>(LimiterPresetAsset,
                                           [](SoundDynamicsPreset& preset) noexcept {
                                               preset.type = BusDynamicsType::Limiter;
                                               preset.peakMode = BusDynamicsPeakMode::Peak;
                                               preset.thresholdDb = ChainThresholdDb;
                                               preset.kneeBandwidthDb = 0.0f;
                                               preset.lookAheadMs = 0.0f;
                                               preset.attackMs = audio::MinDynamicsAttackMs;
                                               preset.releaseMs = audio::MinDynamicsReleaseMs;
                                           }) ||
            !AddChain(LimiterChainAsset, 1) ||
            !AddChain(BrokenChainAsset, audio::MaxVoiceEffects + 1) ||
            !AddClip(ChainedSoundAsset, loud.View(), LongFrames,
                     [&](SoundClip& clip) noexcept {
                         chained = env.source
                                       ->SetReference(
                                           env.source->OwnerAccess(), assets[ChainedSoundAsset - 1],
                                           clip.effectChain, assets[LimiterChainAsset - 1])
                                       .IsOk();
                     }) ||
            !chained) {
            return false;
        }

        return StartWorld("AudioComponentSound", LastAsset);
    }

    // 같은 limiter 프리셋을 count번 거는 체인이다.
    bool AddChain(uint64 id, uint32 count) noexcept {
        ObjectRegistry& source = *env.source;
        bool linked = true;
        return AddAsset<SoundEffectChain>(
                   id,
                   [&](SoundEffectChain& chain) noexcept {
                       const ObjectHandle owner = assets[id - 1];
                       for (uint32 entry = 0; entry < count && linked; ++entry) {
                           auto index =
                               source.AddElement(source.OwnerAccess(), owner, chain.entries);
                           linked = index &&
                                    source
                                        .SetElementReference(source.OwnerAccess(), owner,
                                                             chain.entries, index.Value(),
                                                             chain.entries[index.Value()].preset,
                                                             assets[LimiterPresetAsset - 1])
                                        .IsOk();
                       }
                   }) &&
               linked;
    }

    // 방향 없는(2D 출력) 선형 감쇠다.
    bool AddAttenuation(uint64 id, float falloff) noexcept {
        return AddAsset<AttenuationSettings>(id, [&](AttenuationSettings& settings) noexcept {
            settings.spatialize = false;
            settings.shapeExtents.x = InnerRadius;
            settings.falloffDistance = falloff;
        });
    }

    // id의 사운드를 리스너에서 SourceDistance 떨어진 곳에 둔다(0이면 사운드 없음).
    template <class Setup>
    ObjectHandle SpawnAway(uint64 id, Setup&& setup) noexcept {
        const ObjectHandle component = Spawn(id, setup);
        return With(component,
                    [](AudioComponent& value) noexcept {
                        return value.SetRelativeLocation(Vec3d(SourceDistance, 0.0, 0.0)).IsOk();
                    })
                   ? component
                   : ObjectHandle{};
    }

    // id의 사운드를 가리키는 component를 root로 둔 Actor를 만든다(0이면 참조 없음).
    template <class Setup>
    ObjectHandle Spawn(uint64 id, Setup&& setup) noexcept {
        auto actor = world->SpawnActorDeferred<Actor>();
        auto component = actor ? world->AddComponent<AudioComponent>(actor.Value())
                               : Result<ObjectHandle>::Failure(ErrorCode::NotFound);
        if (!component) {
            return ObjectHandle{};
        }

        const bool ready = world
                               ->With<Actor>(actor.Value(),
                                             [&](Actor& owner) noexcept {
                                                 return owner.SetRootComponent(component.Value());
                                             })
                               .IsOk() &&
                           With(component.Value(), [&](AudioComponent& audioComponent) noexcept {
                               setup(audioComponent);
                               return id == 0 || SetAsset(audioComponent, id);
                           });
        return ready && world->FinishSpawning(actor.Value()) ? component.Value() : ObjectHandle{};
    }

    ObjectHandle Spawn(uint64 id, bool autoActivate = true) noexcept {
        return Spawn(
            id, [&](AudioComponent& component) noexcept { component.autoActivate = autoActivate; });
    }

    bool SetAsset(AudioComponent& component, uint64 id) noexcept {
        SoftObjectRef<SoundSource> asset(env.allocator);
        return (id == 0 || asset.TryAssign(FixedId(id), StringView()).IsOk()) &&
               component.SetSoundAsset(asset).IsOk();
    }

    // component에 function을 부른 결과다(없으면 거짓).
    template <class Function>
    bool With(ObjectHandle component, Function&& function) noexcept {
        return Ask<AudioComponent>(component, Forward<Function>(function));
    }

    bool Alive(ObjectHandle component) noexcept {
        return With(component, [](AudioComponent&) noexcept { return true; });
    }

    bool Playing(ObjectHandle component) noexcept {
        return With(component, [](AudioComponent& value) noexcept { return value.IsPlaying(); });
    }

    // component가 사라질 때까지 frame을 돌린다(상한이면 거짓).
    bool RunUntilGone(ObjectHandle component) noexcept {
        for (uint32 frame = 0; frame < EndFrames && Alive(component); ++frame) {
            if (!audio.Frame()) {
                return false;
            }
        }

        return !Alive(component);
    }
};

} // namespace

// 로드 전에는 시작하지 않고, 로드 뒤 시작해 소리가 난다. 파괴하면 lease를 놓는다.
TEST(EngineAudioComponentSound_StartsAndPlaysAfterLoad) {
    AssetEnv env;
    SoundScene scene(env);
    REQUIRE(scene.Prepare());
    const ObjectHandle component = scene.Spawn(LoudAsset);
    REQUIRE(!component.IsNull());
    CHECK(scene.Hears(0.0f));
    CHECK(scene.With(component, [](AudioComponent& value) noexcept {
        return value.IsAssetLoadPending() && !value.IsReadyToStart() && !value.IsPlaying() &&
               !value.Sound().IsValid();
    }));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.With(component, [](AudioComponent& value) noexcept {
        return !value.IsAssetLoadPending() && value.IsReadyToStart() && value.Sound().IsValid();
    }));
    CHECK(scene.Hears(LoudLevel));
    CHECK(scene.Playing(component));
    CHECK(scene.Loader().Stats().held == 1);
    CHECK(scene.With(component,
                     [](AudioComponent& value) noexcept { return value.Destroy().IsOk(); }));
    REQUIRE(scene.audio.Frames(StartFrames));
    CHECK(scene.Loader().Stats().held == 0);
    CHECK(scene.Hears(0.0f));
}

#if ROCKS_DEBUG_DRAWING

// 월드 표시의 글자는 에셋 경로의 마지막 마디로 소리를 부른다(3.61.8절).
TEST(EngineAudioComponentSound_DebugTextNamesAsset) {
    AssetEnv env;
    SoundScene scene(env);
    REQUIRE(scene.Prepare());
    REQUIRE(!scene.Spawn(LoudAsset).IsNull());
    REQUIRE(scene.rig.Settle());
    scene.audio.audio->RequestVisualization(true);
    REQUIRE(scene.audio.Frames(StartFrames));
    auto* texts = scene.world->GetSubsystem<DebugTextSubsystem>();
    REQUIRE(texts != nullptr);
    const DebugDrawView view;
    texts->DrawSources(&view);
    const DebugTextBatch& batch = texts->SourceBatch();
    REQUIRE(batch.Labels().Size() == 1);
    CHECK(batch.TextOf(batch.Labels()[0]).StartsWith("P1 (Vol: "));
    scene.audio.audio->RequestVisualization(false);
}

#endif

// autoActivate가 꺼져 있으면 로드해도 재생하지 않고, Play하면 바로 난다.
TEST(EngineAudioComponentSound_DoesNotPlayWithoutAutoActivate) {
    AssetEnv env;
    SoundScene scene(env);
    REQUIRE(scene.Prepare());
    const ObjectHandle component = scene.Spawn(LoudAsset, false);
    REQUIRE(!component.IsNull() && scene.rig.Settle());
    CHECK(scene.Hears(0.0f));
    CHECK(!scene.Playing(component));
    CHECK(
        scene.With(component, [](AudioComponent& value) noexcept { return value.Play().IsOk(); }));
    CHECK(scene.Hears(LoudLevel));
}

// 로드 전 Play는 로드 뒤 지정한 위치에서 재생하고, 그 사이 정한 값이 실린다.
TEST(EngineAudioComponentSound_PlayBeforeLoadWaits) {
    AssetEnv env;
    SoundScene scene(env);
    REQUIRE(scene.Prepare());
    constexpr float HalfVolume = 0.5f;
    const ObjectHandle component = scene.Spawn(LoudAsset, false);
    REQUIRE(!component.IsNull());
    CHECK(scene.With(component, [](AudioComponent& value) noexcept {
        return value.Play().IsOk() && value.IsPlaying() && !value.Playback().IsValid() &&
               value.SetVolumeMultiplier(HalfVolume).IsOk() && value.SetPaused(true).IsOk();
    }));
    REQUIRE(scene.rig.Settle());
    // 일시정지로 시작한다.
    CHECK(scene.Hears(0.0f));
    CHECK(scene.With(component, [](AudioComponent& value) noexcept {
        return value.Playback().IsValid() && value.IsPlaying() && value.SetPaused(false).IsOk();
    }));
    CHECK(scene.Hears(LoudLevel * HalfVolume));

    // 끝에서 가까운 자리에서 시작하면 곧 끝난다(처음부터면 EndFrames 안에 끝나지 않는다).
    const ObjectHandle tail = scene.Spawn(QuietAsset, [](AudioComponent& value) noexcept {
        value.autoActivate = false;
        value.autoDestroy = true;
    });
    REQUIRE(!tail.IsNull());
    CHECK(scene.With(tail, [](AudioComponent& value) noexcept {
        return value.Play(LongFrames - ShortFrames).IsOk();
    }));
    REQUIRE(scene.rig.Settle());
    static_assert(LongFrames > EndFrames * engine_audio_test::PumpFrames,
                  "a play from the start must outlast the wait");
    CHECK(scene.RunUntilGone(tail));
}

// 로드 전에 건 신호 버스 send는 지금 재생이 아니라 기다리는 재생에 실린다.
TEST(EngineAudioComponentSound_SendsSetWhileWaitingAreKept) {
    AssetEnv env;
    SoundScene scene(env);
    REQUIRE(scene.Prepare());
    const ObjectHandle component = scene.Spawn(LoudAsset, false);
    REQUIRE(!component.IsNull());
    CHECK(scene.With(component, [](AudioComponent& value) noexcept {
        SignalBusTarget bus;
        bus.key = 1;
        bus.channels = 2;
        // 재생 중으로 보고 빈 handle에 보냈다면 성공해도 값이 사라진다.
        return value.Play().IsOk() &&
               value.SetSignalBusSend(audio::AudioSignalStage::PostEffect, bus, 1.0f).IsOk();
    }));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.Hears(LoudLevel));
    CHECK(scene.audio.audio->ControlStats().signalBuses == 1);
}

// 로드 전 Stop은 기다리는 재생을 취소한다. autoDestroy면 사라진다.
TEST(EngineAudioComponentSound_StopCancelsWaitingPlay) {
    AssetEnv env;
    SoundScene scene(env);
    REQUIRE(scene.Prepare());
    const ObjectHandle kept = scene.Spawn(LoudAsset, false);
    const ObjectHandle destroyed = scene.Spawn(LoudAsset, [](AudioComponent& value) noexcept {
        value.autoActivate = false;
        value.autoDestroy = true;
    });
    REQUIRE(!kept.IsNull() && !destroyed.IsNull());
    for (const ObjectHandle component : {kept, destroyed}) {
        CHECK(scene.With(component, [](AudioComponent& value) noexcept {
            const bool played = value.Play().IsOk();
            value.Stop();
            return played && !value.IsPlaying();
        }));
    }

    REQUIRE(scene.rig.Settle());
    CHECK(scene.Hears(0.0f));
    CHECK(scene.Alive(kept));
    CHECK(!scene.Alive(destroyed));
}

// 로드 전 FadeIn은 로드 뒤 페이드로 시작하고, AdjustVolume은 시작할 크기를 바꾼다(AU11c — 3.63.8절
// 8).
TEST(EngineAudioComponentSound_FadesBeforeLoad) {
    AssetEnv env;
    SoundScene scene(env);
    REQUIRE(scene.Prepare());
    constexpr float FadeSeconds = 1.0f;
    constexpr float HalfLevel = 0.5f;
    const ObjectHandle faded = scene.Spawn(LoudAsset, false);
    REQUIRE(!faded.IsNull());
    CHECK(scene.With(faded, [](AudioComponent& value) noexcept {
        return value.FadeIn(FadeSeconds).IsOk() && value.PlayState() == AudioPlayState::FadingIn;
    }));
    REQUIRE(scene.rig.Settle());
    const float early = scene.Level();
    CHECK(early >= 0.0f && early < LoudLevel * 0.25f);
    CHECK(scene.With(faded, [](AudioComponent& value) noexcept {
        return value.PlayState() == AudioPlayState::FadingIn;
    }));
    CHECK(scene.Hears(LoudLevel, 110));
    CHECK(scene.With(faded, [](AudioComponent& value) noexcept {
        const bool playing = value.PlayState() == AudioPlayState::Playing;
        value.Stop();
        return playing;
    }));

    const ObjectHandle quiet = scene.Spawn(QuietAsset, false);
    REQUIRE(!quiet.IsNull());
    CHECK(scene.With(quiet, [](AudioComponent& value) noexcept {
        return value.Play().IsOk() && value.AdjustVolume(FadeSeconds, HalfLevel).IsOk() &&
               value.PlayState() == AudioPlayState::Playing;
    }));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.Hears(QuietLevel * HalfLevel));
}

// 로드 전 FadeOut과 0으로 내리는 AdjustVolume은 기다리는 재생을 취소한다.
TEST(EngineAudioComponentSound_FadeOutCancelsWaitingPlay) {
    AssetEnv env;
    SoundScene scene(env);
    REQUIRE(scene.Prepare());
    const ObjectHandle first = scene.Spawn(LoudAsset, false);
    const ObjectHandle second = scene.Spawn(LoudAsset, false);
    REQUIRE(!first.IsNull() && !second.IsNull());
    CHECK(scene.With(first, [](AudioComponent& value) noexcept {
        return value.Play().IsOk() && value.FadeOut(1.0f).IsOk() && !value.IsPlaying();
    }));
    CHECK(scene.With(second, [](AudioComponent& value) noexcept {
        return value.Play().IsOk() && value.AdjustVolume(1.0f, 0.0f).IsOk() && !value.IsPlaying();
    }));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.Hears(0.0f));
}

// 재생 중 참조를 바꾸면 새 소리로 다시 재생하고, autoDestroy여도 남는다. 빈 참조면 멈춘다.
TEST(EngineAudioComponentSound_ChangingAssetReplays) {
    AssetEnv env;
    SoundScene scene(env);
    REQUIRE(scene.Prepare());
    const ObjectHandle component =
        scene.Spawn(LoudAsset, [](AudioComponent& value) noexcept { value.autoDestroy = true; });
    REQUIRE(!component.IsNull() && scene.rig.Settle());
    CHECK(scene.Hears(LoudLevel));
    CHECK(scene.With(component, [&](AudioComponent& value) noexcept {
        return scene.SetAsset(value, QuietAsset) && value.IsPlaying() && !value.Sound().IsValid();
    }));
    // 옛 재생은 로드를 기다리지 않고 끝난다.
    CHECK(scene.Hears(0.0f));
    CHECK(scene.Alive(component));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.Hears(QuietLevel));
    // 같은 참조는 할 일이 없다(재생이 이어진다).
    PlaybackHandle playback;
    CHECK(scene.With(component, [&](AudioComponent& value) noexcept {
        playback = value.Playback();
        return scene.SetAsset(value, QuietAsset) && value.Playback() == playback;
    }));
    CHECK(scene.With(component, [&](AudioComponent& value) noexcept {
        return scene.SetAsset(value, 0) && !value.IsPlaying() &&
               value.Play().Error() == ErrorCode::InvalidArgument;
    }));
    CHECK(scene.Hears(0.0f));
    CHECK(scene.Alive(component));
    CHECK(scene.Loader().Stats().held == 0);
}

// 로드 중에 바꾸면 옛 에셋의 소리는 쓰지 않는다.
TEST(EngineAudioComponentSound_ChangeWhileLoadingUsesLastAsset) {
    AssetEnv env;
    SoundScene scene(env);
    REQUIRE(scene.Prepare());
    const ObjectHandle component = scene.Spawn(LoudAsset);
    REQUIRE(!component.IsNull());
    CHECK(scene.With(component, [&](AudioComponent& value) noexcept {
        return scene.SetAsset(value, QuietAsset);
    }));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.Hears(QuietLevel));
    CHECK(scene.Loader().Stats().held == 1);
}

// 로드 실패도 준비로 친다: 시작은 하고, Play는 NotReady다. 기다리던 autoDestroy 컴포넌트는
// 사라진다.
TEST(EngineAudioComponentSound_FailedLoadStartsSilently) {
    AssetEnv env;
    SoundScene scene(env);
    REQUIRE(scene.Prepare());
    const ObjectHandle component = scene.Spawn(BrokenAsset);
    const ObjectHandle waiting = scene.Spawn(BrokenAsset, [](AudioComponent& value) noexcept {
        value.autoActivate = false;
        value.autoDestroy = true;
    });
    REQUIRE(!component.IsNull() && !waiting.IsNull());
    CHECK(scene.With(waiting, [](AudioComponent& value) noexcept { return value.Play().IsOk(); }));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.Hears(0.0f));
    CHECK(scene.With(component, [](AudioComponent& value) noexcept {
        return value.IsReadyToStart() && !value.IsPlaying() &&
               value.Play().Error() == ErrorCode::NotReady;
    }));
    CHECK(!scene.Alive(waiting));
    // 다른 에셋으로 바꾸면 살아난다.
    CHECK(scene.With(component, [&](AudioComponent& value) noexcept {
        return scene.SetAsset(value, LoudAsset) && value.Play().IsOk();
    }));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.Hears(LoudLevel));
}

// 같은 에셋을 쓰는 컴포넌트는 스냅숏 하나를 나눈다.
TEST(EngineAudioComponentSound_ComponentsShareSnapshot) {
    AssetEnv env;
    SoundScene scene(env);
    REQUIRE(scene.Prepare());
    const ObjectHandle first = scene.Spawn(LoudAsset, false);
    const ObjectHandle second = scene.Spawn(LoudAsset, false);
    REQUIRE(!first.IsNull() && !second.IsNull() && scene.rig.Settle());
    const SoundPlayable* shared = nullptr;
    CHECK(scene.With(first, [&](AudioComponent& value) noexcept {
        shared = value.Sound().Get();
        return shared != nullptr;
    }));
    CHECK(scene.With(
        second, [&](AudioComponent& value) noexcept { return value.Sound().Get() == shared; }));
    CHECK(scene.Loader().Stats().sharedValues == 1);
}

// 코드 소리는 에셋 참조를 대신하고, 늦은 로드가 덮지 않는다. 재생 중 바꾸면 다시 재생한다.
TEST(EngineAudioComponentSound_CodeSoundReplacesAsset) {
    AssetEnv env;
    SoundScene scene(env);
    REQUIRE(scene.Prepare());
    constexpr float CodeLevel = 0.25f;
    const SoundSourceRef code = engine_audio_test::MakeSound(
        env.allocator, engine_audio_test::MakeConstantPcm(env.allocator, CodeLevel, ShortFrames),
        true);
    const ObjectHandle component = scene.Spawn(LoudAsset);
    REQUIRE(!component.IsNull());
    CHECK(scene.With(component, [&](AudioComponent& value) noexcept {
        return value.SetSound(code).IsOk() && value.SoundAsset().IsNull() && value.IsReadyToStart();
    }));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.Hears(CodeLevel));
    // 코드 소리 → 에셋 → 코드 소리로 재생 중에 바꾼다.
    CHECK(scene.With(component, [&](AudioComponent& value) noexcept {
        return scene.SetAsset(value, QuietAsset);
    }));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.Hears(QuietLevel));
    CHECK(scene.With(component,
                     [&](AudioComponent& value) noexcept { return value.SetSound(code).IsOk(); }));
    CHECK(scene.Hears(CodeLevel));
    CHECK(scene.Loader().Stats().held == 0);
}

#if ROCKS_WITH_EDITOR_DATA
// 리플렉션 편집은 재생 중인 소리를 바꾸고, 되돌리면 옛 소리를 다시 로드한다.
TEST(EngineAudioComponentSound_EditAndUndoReload) {
    AssetEnv env;
    SoundScene scene(env);
    REQUIRE(scene.Prepare());
    const ObjectHandle component = scene.Spawn(LoudAsset);
    REQUIRE(!component.IsNull() && scene.rig.Settle());
    CHECK(scene.Hears(LoudLevel));

    World& world = *scene.world;
    auto type = world.Objects().Types().Acquire(ObjectTypeIdOf<AudioComponent>());
    REQUIRE(type);
    PropertyPathBuffer path;
    REQUIRE(ParsePropertyPath(type.Value(), StringView("sound"), path));
    const Guid field = path.View().steps[0].fieldId;
    DetachedValue before(world.Objects().ObjectAllocator());
    REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), component, field, before));
    const ObjectHandle targets[] = {component};
    FieldValue quiet(env.allocator);
    quiet.kind = ValueKind::SoftObjectReference;
    quiet.guid = FixedId(QuietAsset).value;
    auto edited = EditField(world.Objects(), world.Access(), targets, path.View(), quiet,
                            EditChangeKind::Committed, EditOrigin::Tool);
    REQUIRE(edited);
    CHECK(edited.Value().written == 1);
    REQUIRE(scene.rig.Settle());
    CHECK(scene.Hears(QuietLevel));

    const Guid fields[] = {field};
    DetachedValue* const boxes[] = {&before};
    const UndoTarget undo[] = {
        {component, Span<const Guid>(fields, 1), Span<DetachedValue* const>(boxes, 1)}};
    REQUIRE(ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(undo, 1)));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.Hears(LoudLevel));
}

// 감쇠·분류·동시 발음 필드를 편집하고 되돌려도 다시 로드한다.
TEST(EngineAudioComponentSound_EditAndUndoReloadOverrides) {
    AssetEnv env;
    SoundScene scene(env);
    REQUIRE(scene.Prepare());
    const ObjectHandle component = scene.SpawnAway(LoudAsset, [&](AudioComponent& value) noexcept {
        (void)value.SetAttenuationAsset(scene.Ref<AttenuationSettings>(HalfAttenuationAsset));
        const SoftObjectRef<ConcurrencyGroup> groups[] = {
            scene.Ref<ConcurrencyGroup>(SingleGroupAsset)};
        (void)value.SetConcurrencyAssets(groups);
    });
    REQUIRE(!component.IsNull() && scene.rig.Settle());
    CHECK(scene.Hears(LoudLevel * 0.5f));

    World& world = *scene.world;
    auto type = world.Objects().Types().Acquire(ObjectTypeIdOf<AudioComponent>());
    REQUIRE(type);
    const char* const names[] = {"attenuation", "category", "concurrency"};
    const uint64 assets[] = {QuarterAttenuationAsset, HalfCategoryAsset, 0};
    DetachedValue before[] = {DetachedValue(world.Objects().ObjectAllocator()),
                              DetachedValue(world.Objects().ObjectAllocator()),
                              DetachedValue(world.Objects().ObjectAllocator())};
    DetachedValue* const boxes[] = {&before[0], &before[1], &before[2]};
    Guid fields[3];
    const ObjectHandle targets[] = {component};
    for (uint32 index = 0; index < 3; ++index) {
        PropertyPathBuffer path;
        REQUIRE(ParsePropertyPath(type.Value(), StringView(names[index]), path));
        fields[index] = path.View().steps[0].fieldId;
        REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), component, fields[index],
                                 before[index]));
        if (assets[index] != 0) {
            FieldValue value(env.allocator);
            value.kind = ValueKind::SoftObjectReference;
            value.guid = FixedId(assets[index]).value;
            REQUIRE(EditField(world.Objects(), world.Access(), targets, path.View(), value,
                              EditChangeKind::Committed, EditOrigin::Tool));
        }
    }

    REQUIRE(scene.With(
        component, [](AudioComponent& value) noexcept { return value.SetConcurrency({}).IsOk(); }));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.Loader().Stats().held == 3);
    // 감쇠는 바로, 분류는 다음 재생부터 쓴다.
    CHECK(scene.Hears(LoudLevel * 0.25f));
    REQUIRE(
        scene.With(component, [](AudioComponent& value) noexcept { return value.Play().IsOk(); }));
    CHECK(scene.Hears(LoudLevel * 0.125f));

    const UndoTarget undo[] = {
        {component, Span<const Guid>(fields, 3), Span<DetachedValue* const>(boxes, 3)}};
    REQUIRE(ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(undo, 1)));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.Loader().Stats().held == 3);
    CHECK(scene.With(component, [](AudioComponent& value) noexcept {
        return value.CategoryAsset().IsNull() && value.ConcurrencyAssets().Size() == 1 &&
               value.Play().IsOk();
    }));
    CHECK(scene.Hears(LoudLevel * 0.5f));
}
#endif

// 감쇠 에셋은 로드 뒤 쓰이고, 재생 중에 바꾸면 이어지는 재생의 크기가 바뀐다. 해제하면 놓는다.
TEST(EngineAudioComponentSound_AttenuationAsset) {
    AssetEnv env;
    SoundScene scene(env);
    REQUIRE(scene.Prepare());
    const ObjectHandle component = scene.SpawnAway(LoudAsset, [&](AudioComponent& value) noexcept {
        (void)value.SetAttenuationAsset(scene.Ref<AttenuationSettings>(HalfAttenuationAsset));
    });
    REQUIRE(!component.IsNull() && scene.rig.Settle());
    CHECK(scene.Hears(LoudLevel * 0.5f));
    CHECK(scene.Loader().Stats().held == 2);
    PlaybackHandle playback;
    const auto change = [&](uint64 id) noexcept {
        return scene.With(component, [&](AudioComponent& value) noexcept {
            playback = value.Playback();
            return value
                .SetAttenuationAsset(id == 0 ? SoftObjectRef<AttenuationSettings>(env.allocator)
                                             : scene.Ref<AttenuationSettings>(id))
                .IsOk();
        });
    };
    const auto samePlayback = [&]() noexcept {
        return scene.With(component, [&](AudioComponent& value) noexcept {
            return value.IsPlaying() && value.Playback() == playback;
        });
    };
    CHECK(change(QuarterAttenuationAsset));
    // 로드하는 동안은 옛 감쇠다.
    CHECK(scene.Hears(LoudLevel * 0.5f));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.Hears(LoudLevel * 0.25f));
    CHECK(samePlayback());
    CHECK(scene.With(component,
                     [](AudioComponent& value) noexcept { return value.Destroy().IsOk(); }));
    REQUIRE(scene.audio.Frames(StartFrames));
    CHECK(scene.Loader().Stats().held == 0);
}

// allowSpatialization이 거짓이면 감쇠를 쓰지 않고 2D로 난다.
TEST(EngineAudioComponentSound_SpatializationOffPlaysIn2D) {
    AssetEnv env;
    SoundScene scene(env);
    REQUIRE(scene.Prepare());
    const ObjectHandle component = scene.SpawnAway(LoudAsset, [&](AudioComponent& value) noexcept {
        value.allowSpatialization = false;
        (void)value.SetAttenuationAsset(scene.Ref<AttenuationSettings>(QuarterAttenuationAsset));
    });
    REQUIRE(!component.IsNull() && scene.rig.Settle());
    CHECK(scene.Hears(LoudLevel));
}

// 분류 에셋의 음량이 실린다. 코드 분류가 참조를 비우고, 늦은 로드가 덮지 않는다.
TEST(EngineAudioComponentSound_CategoryAsset) {
    AssetEnv env;
    SoundScene scene(env);
    REQUIRE(scene.Prepare());
    const auto useCategory = [&](AudioComponent& value) noexcept {
        (void)value.SetCategoryAsset(scene.Ref<SoundCategory>(HalfCategoryAsset));
    };
    const ObjectHandle component = scene.Spawn(LoudAsset, useCategory);
    REQUIRE(!component.IsNull() && scene.rig.Settle());
    CHECK(scene.Hears(LoudLevel * 0.5f));
    CHECK(scene.With(component, [](AudioComponent& value) noexcept {
        value.SetCategory(SoundCategoryChainRef{});
        return value.CategoryAsset().IsNull() && value.Play().IsOk();
    }));
    CHECK(scene.Hears(LoudLevel));

    const ObjectHandle late = scene.Spawn(QuietAsset, useCategory);
    REQUIRE(!late.IsNull());
    CHECK(scene.With(component, [](AudioComponent& value) noexcept {
        value.Stop();
        return true;
    }));
    CHECK(scene.With(late, [](AudioComponent& value) noexcept {
        value.SetCategory(SoundCategoryChainRef{});
        return true;
    }));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.Hears(QuietLevel));
}

// 효과 체인 에셋: 컴포넌트 것이 걸리고, 코드 체인이 참조를 비우며, 비우면 사운드의 것이 걸린다.
// 늦은 로드는 코드 체인을 덮지 않고, 읽지 못한 체인은 사운드의 것으로 재생한다.
TEST(EngineAudioComponentSound_EffectChainAsset) {
    AssetEnv env;
    SoundScene scene(env);
    REQUIRE(scene.Prepare());
    const float limited = audio::DecibelsToLinear(ChainThresholdDb);
    const auto useChain = [&](AudioComponent& value) noexcept {
        (void)value.SetEffectChainAsset(scene.Ref<SoundEffectChain>(LimiterChainAsset));
    };
    const auto stop = [&](ObjectHandle handle) noexcept {
        return scene.With(handle, [](AudioComponent& value) noexcept {
            value.Stop();
            return true;
        });
    };
    const ObjectHandle component = scene.Spawn(LoudAsset, useChain);
    REQUIRE(!component.IsNull() && scene.rig.Settle());
    CHECK(scene.Hears(limited));
    CHECK(scene.With(component, [](AudioComponent& value) noexcept {
        value.SetEffectChain(SoundEffectChainRef{});
        return value.EffectChainAsset().IsNull() && value.Play().IsOk();
    }));
    CHECK(scene.Hears(LoudLevel));

    // 재생 중에 넣은 체인은 다음 재생부터 걸린다.
    CHECK(scene.With(component, [&](AudioComponent& value) noexcept {
        return value.SetEffectChainAsset(scene.Ref<SoundEffectChain>(LimiterChainAsset)).IsOk();
    }));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.Hears(LoudLevel));
    CHECK(
        scene.With(component, [](AudioComponent& value) noexcept { return value.Play().IsOk(); }));
    CHECK(scene.Hears(limited));

    // 로드가 끝나기 전에 코드 체인으로 바꾼다.
    const ObjectHandle late = scene.Spawn(QuietAsset, useChain);
    REQUIRE(!late.IsNull());
    CHECK(stop(component));
    CHECK(scene.With(late, [](AudioComponent& value) noexcept {
        value.SetEffectChain(SoundEffectChainRef{});
        return true;
    }));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.Hears(QuietLevel));
    CHECK(stop(late));

    // 사운드가 가리키는 체인은 사운드와 함께 읽힌다. 컴포넌트의 체인을 읽지 못해도 그것이 걸린다.
    const ObjectHandle broken = scene.Spawn(ChainedSoundAsset, [&](AudioComponent& value) noexcept {
        (void)value.SetEffectChainAsset(scene.Ref<SoundEffectChain>(BrokenChainAsset));
    });
    REQUIRE(!broken.IsNull() && scene.rig.Settle());
    CHECK(scene.Hears(limited));
}

// 동시 발음 그룹 에셋이 재생 수를 제한한다. 빈 참조와 되풀이는 세지 않는다.
TEST(EngineAudioComponentSound_ConcurrencyAssets) {
    AssetEnv env;
    SoundScene scene(env);
    REQUIRE(scene.Prepare());
    const auto useGroup = [&](AudioComponent& value) noexcept {
        const SoftObjectRef<ConcurrencyGroup> groups[] = {
            SoftObjectRef<ConcurrencyGroup>(env.allocator),
            scene.Ref<ConcurrencyGroup>(SingleGroupAsset),
            scene.Ref<ConcurrencyGroup>(SingleGroupAsset)};
        (void)value.SetConcurrencyAssets(groups);
    };
    const ObjectHandle first = scene.Spawn(LoudAsset, useGroup);
    REQUIRE(!first.IsNull() && scene.rig.Settle());
    CHECK(scene.Hears(LoudLevel));
    const ObjectHandle second = scene.Spawn(LoudAsset, useGroup);
    REQUIRE(!second.IsNull() && scene.rig.Settle());
    CHECK(scene.Hears(LoudLevel));
    CHECK(scene.Playing(first));
    CHECK(!scene.Playing(second));
    CHECK(scene.audio.audio->ControlStats().concurrencyRejects == 1);
    // 코드로 비우면 제한이 없다(사운드에는 그룹이 없다).
    CHECK(scene.With(second, [](AudioComponent& value) noexcept {
        return value.SetConcurrency({}).IsOk() && value.ConcurrencyAssets().IsEmpty() &&
               value.Play().IsOk();
    }));
    REQUIRE(scene.audio.Frames(StartFrames));
    CHECK(scene.Playing(second));
}

// 컴포넌트의 그룹은 사운드의 제한(하나)을 대신한다. 목록에 두 번 넣은 그룹은 한 번만 센다(두 번
// 세면 상한이 2라 둘째가 거부된다). 해제하면 놓는다.
TEST(EngineAudioComponentSound_ConcurrencyAssetsReplaceSoundLimit) {
    AssetEnv env;
    SoundScene scene(env);
    REQUIRE(scene.Prepare());
    const auto useGroup = [&](AudioComponent& value) noexcept {
        const SoftObjectRef<ConcurrencyGroup> groups[] = {
            scene.Ref<ConcurrencyGroup>(PairGroupAsset),
            scene.Ref<ConcurrencyGroup>(PairGroupAsset)};
        (void)value.SetConcurrencyAssets(groups);
    };
    // 그룹이 없으면 사운드의 제한을 받는다.
    const ObjectHandle plain[] = {scene.Spawn(SoloAsset), scene.Spawn(SoloAsset)};
    REQUIRE(scene.rig.Settle() && scene.audio.Frames(StartFrames));
    CHECK(static_cast<int>(scene.Playing(plain[0])) + static_cast<int>(scene.Playing(plain[1])) ==
          1);
    for (const ObjectHandle component : plain) {
        REQUIRE(scene.With(component,
                           [](AudioComponent& value) noexcept { return value.Destroy().IsOk(); }));
    }

    REQUIRE(scene.audio.Frames(StartFrames));
    REQUIRE(scene.Loader().Stats().held == 0);
    const ObjectHandle grouped[] = {scene.Spawn(SoloAsset, useGroup),
                                    scene.Spawn(SoloAsset, useGroup),
                                    scene.Spawn(SoloAsset, useGroup)};
    REQUIRE(scene.rig.Settle() && scene.audio.Frames(StartFrames));
    // 컴포넌트마다 사운드와 그룹 하나씩이다.
    CHECK(scene.Loader().Stats().held == 6);
    uint32 playing = 0;
    for (const ObjectHandle component : grouped) {
        playing += scene.Playing(component) ? 1u : 0u;
        CHECK(scene.With(component,
                         [](AudioComponent& value) noexcept { return value.Destroy().IsOk(); }));
    }

    CHECK(playing == 2);
    REQUIRE(scene.audio.Frames(StartFrames));
    CHECK(scene.Loader().Stats().held == 0);
}

// 목록은 8개까지다. 넘으면 거부하고 있던 목록을 둔다.
TEST(EngineAudioComponentSound_ConcurrencyAssetLimit) {
    AssetEnv env;
    SoundScene scene(env);
    REQUIRE(scene.Prepare());
    const ObjectHandle component = scene.Spawn(LoudAsset);
    REQUIRE(!component.IsNull());
    Array<SoftObjectRef<ConcurrencyGroup>> groups(env.allocator);
    for (uint32 index = 0; index <= MaxConcurrencyGroups; ++index) {
        REQUIRE(groups.TryPushBack(scene.Ref<ConcurrencyGroup>(SingleGroupAsset)));
    }

    CHECK(scene.With(component, [&](AudioComponent& value) noexcept {
        return value.SetConcurrencyAssets(groups.View().Slice(0, MaxConcurrencyGroups)).IsOk() &&
               value.SetConcurrencyAssets(groups.View()).Error() == ErrorCode::CapacityExceeded &&
               value.ConcurrencyAssets().Size() == MaxConcurrencyGroups;
    }));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.Hears(LoudLevel));
}

// 분류와 그룹의 로드가 실패하면 사운드의 값으로 난다.
TEST(EngineAudioComponentSound_FailedCategoryAndConcurrencyUseSoundValues) {
    AssetEnv env;
    SoundScene scene(env);
    REQUIRE(scene.Prepare());
    const auto useBroken = [&](AudioComponent& value) noexcept {
        (void)value.SetCategoryAsset(scene.Ref<SoundCategory>(BrokenCategoryAsset));
        const SoftObjectRef<ConcurrencyGroup> groups[] = {
            scene.Ref<ConcurrencyGroup>(BrokenGroupAsset)};
        (void)value.SetConcurrencyAssets(groups);
    };
    const ObjectHandle first = scene.Spawn(SoloAsset, useBroken);
    REQUIRE(!first.IsNull() && scene.rig.Settle());
    CHECK(scene.Hears(QuietLevel));
    const ObjectHandle second = scene.Spawn(SoloAsset, useBroken);
    REQUIRE(!second.IsNull() && scene.rig.Settle());
    REQUIRE(scene.audio.Frames(StartFrames));
    CHECK(scene.Playing(first));
    CHECK(!scene.Playing(second));
}

// 하나라도 로드 중이면 모두 준비된 뒤 시작한다. 감쇠 로드가 실패하면 사운드의 감쇠(없음 — 2D)로
// 난다.
TEST(EngineAudioComponentSound_WaitsForEveryAsset) {
    AssetEnv env;
    SoundScene scene(env);
    REQUIRE(scene.Prepare());
    // 사운드를 먼저 올려 둔다.
    const ObjectHandle holder = scene.Spawn(LoudAsset, false);
    REQUIRE(!holder.IsNull() && scene.rig.Settle());
    const ObjectHandle component = scene.SpawnAway(LoudAsset, [&](AudioComponent& value) noexcept {
        (void)value.SetAttenuationAsset(scene.Ref<AttenuationSettings>(HalfAttenuationAsset));
    });
    REQUIRE(!component.IsNull());
    CHECK(scene.With(component, [](AudioComponent& value) noexcept {
        return value.IsAssetLoadPending() && !value.IsReadyToStart();
    }));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.Hears(LoudLevel * 0.5f));
    CHECK(scene.With(component, [&](AudioComponent& value) noexcept {
        value.Stop();
        return value.SetAttenuationAsset(scene.Ref<AttenuationSettings>(BrokenAttenuationAsset))
                   .IsOk() &&
               value.Play().IsOk() && !value.Playback().IsValid();
    }));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.Hears(LoudLevel));
}

// 코드 감쇠는 참조를 비우고, 늦은 로드가 덮지 않는다. 범위 밖 값은 거부하고 그대로 둔다.
TEST(EngineAudioComponentSound_CodeAttenuationReplacesAsset) {
    AssetEnv env;
    SoundScene scene(env);
    REQUIRE(scene.Prepare());
    const ObjectHandle component = scene.SpawnAway(LoudAsset, [&](AudioComponent& value) noexcept {
        (void)value.SetAttenuationAsset(scene.Ref<AttenuationSettings>(QuarterAttenuationAsset));
    });
    REQUIRE(!component.IsNull());
    const auto code = [&](float falloff) noexcept {
        SoundAttenuation value;
        value.spatialize = false;
        value.shapeExtents.x = InnerRadius;
        value.distance.falloffDistance = falloff;
        auto made = SharedPtr<SoundAttenuation>::TryMake(env.allocator, value);
        return made ? SoundAttenuationRef(Move(made.Value())) : SoundAttenuationRef{};
    };
    CHECK(scene.With(component, [&](AudioComponent& value) noexcept {
        return value.SetAttenuation(code(HalfFalloff)).IsOk() && value.AttenuationAsset().IsNull();
    }));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.Hears(LoudLevel * 0.5f));
    CHECK(scene.With(component, [&](AudioComponent& value) noexcept {
        return value.SetAttenuation(code(-1.0f)).Error() == ErrorCode::InvalidArgument;
    }));
    CHECK(scene.Hears(LoudLevel * 0.5f));
}

// 소리를 내지 않는 실행은 로드하지 않고 바로 시작한다. Play는 성공한다.
TEST(EngineAudioComponentSound_SilentRunDoesNotLoad) {
    AssetEnv env;
    SoundScene scene(env, false);
    REQUIRE(scene.Prepare());
    const ObjectHandle component = scene.Spawn(LoudAsset);
    REQUIRE(!component.IsNull());
    CHECK(scene.Loader().Stats().requests == 0);
    CHECK(scene.With(component, [](AudioComponent& value) noexcept {
        return value.IsReadyToStart() && value.Play().IsOk() && !value.IsPlaying();
    }));
}

} // namespace audio_component_sound_tests_file
