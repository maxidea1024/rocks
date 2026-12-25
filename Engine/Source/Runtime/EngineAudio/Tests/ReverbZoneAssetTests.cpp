#include "CookedAudioSceneTestSupport.h"

#include <Audio/Decibels.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <AudioAssets/BusDynamicsPreset.generated.h>
#include <AudioAssets/BusDynamicsPreset.h>
#include <AudioAssets/MixBus.generated.h>
#include <AudioAssets/MixBus.h>
#include <AudioAssets/ReverbPreset.generated.h>
#include <AudioAssets/ReverbPreset.h>
#include <CurveAssets/CurveAssetsModule.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <EngineAudio/ReverbZoneComponent.generated.h>
#include <EngineAudio/ReverbZoneComponent.h>
#include <EngineAudio/ZoneBusOverride.generated.h>
#include <EngineAudio/ZoneBusSend.generated.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <World/Actor.generated.h>
#include <World/Primitives/BoxComponent.generated.h>

// AU11d 시험이다(Docs/Design/AudioSystem 3.63.10절): 리버브 존의 프리셋·버스 효과 교체·버스 send
// 에셋이 모두 로드된 뒤 영역이 등록되는지, 바꾸기·실패·상한·코드 값·편집과 되돌리기·소리 없는
// 실행을 본다. 리스너와 소리는 영역 안팎으로 손으로 옮긴다.
using namespace rocks;

namespace audio_reverb_zone_asset_tests_file {

using namespace rocks::asset_test;

namespace {

constexpr uint64 RoomAsset = 1;
constexpr uint64 HallAsset = 2;
constexpr uint64 BrokenPresetAsset = 3;
constexpr uint64 BusAsset = 4;
constexpr uint64 LimiterAsset = 5;
constexpr uint64 BrokenLimiterAsset = 6;
// 어디서나 1인 곡선이다.
constexpr uint64 CurveAsset1 = 7;
// LimiterAsset보다 문턱이 낮다.
constexpr uint64 LowLimiterAsset = 8;
constexpr uint64 LastAsset = LowLimiterAsset;
constexpr double ZoneHalfExtent = 500.0;
constexpr double FarAway = 2000.0;
constexpr float WideInnerRadius = 100000.0f;
constexpr float SourceLevel = 0.2f;
constexpr float LimiterThresholdDb = -30.0f;
constexpr float LowLimiterThresholdDb = -40.0f;
constexpr float SendFactor = 2.0f;
constexpr uint64 CategoryKey = 0xC302;
// 영역 slot 범위에서 첫 효과 교체 버스와 첫 send 버스의 자리다.
constexpr uint32 OverrideBusSlot = ComponentReverbZoneAssetSlotFirst + 1;

struct ZoneScene : engine_audio_test::CookedAudioScene {
    using CookedAudioScene::CookedAudioScene;

    bool Prepare() noexcept {
        return PrepareTypes() && RegisterCurveAssetsTypes(env.modules).IsOk() &&
               AddAsset<ReverbPreset>(RoomAsset, [](ReverbPreset&) noexcept {}) &&
               AddAsset<ReverbPreset>(
                   HallAsset, [](ReverbPreset& preset) noexcept { preset.decayTime = 4.0f; }) &&
               AddAsset<ReverbPreset>(BrokenPresetAsset,
                                      [](ReverbPreset& preset) noexcept { preset.gain = -5.0f; }) &&
               AddAsset<MixBus>(BusAsset, [](MixBus&) noexcept {}) &&
               AddAsset<BusDynamicsPreset>(LimiterAsset, &MakeLimiter) &&
               AddAsset<BusDynamicsPreset>(
                   BrokenLimiterAsset,
                   [](BusDynamicsPreset& preset) noexcept { preset.thresholdDb = 100.0f; }) &&
               AddAsset<FloatCurveAsset>(CurveAsset1,
                                         [](FloatCurveAsset& asset) noexcept {
                                             (void)asset.curve.TryAddKey(0.0f, 1.0f);
                                         }) &&
               AddAsset<BusDynamicsPreset>(LowLimiterAsset,
                                           [](BusDynamicsPreset& preset) noexcept {
                                               MakeLimiter(preset);
                                               preset.thresholdDb = LowLimiterThresholdDb;
                                           }) &&
               StartWorld("ReverbZoneAssets", LastAsset) && MuteDefaultReverb();
    }

    // 문턱 위를 모두 누르는 즉시 limiter다.
    static void MakeLimiter(BusDynamicsPreset& preset) noexcept {
        preset.type = BusDynamicsType::Limiter;
        preset.peakMode = BusDynamicsPeakMode::Peak;
        preset.linkMode = BusDynamicsLinkMode::Disabled;
        preset.thresholdDb = LimiterThresholdDb;
        preset.kneeBandwidthDb = 0.0f;
        preset.lookAheadMs = 0.0f;
        preset.attackMs = 1.0f;
        preset.releaseMs = 20.0f;
        preset.analogMode = false;
    }

    bool MuteDefaultReverb() noexcept {
        ReverbSettingsValue none;
        none.fadeSeconds = 0.0f;
        return world->GetSubsystem<AudioWorldSubsystem>()->SetDefaultReverb(none).IsOk();
    }

    // 원점의 상자에 붙은 영역이다.
    template <class Setup>
    ObjectHandle SpawnZone(Setup&& setup) noexcept {
        auto actor = world->SpawnActorDeferred<Actor>();
        auto box = actor ? world->AddComponent<BoxComponent>(actor.Value())
                         : Result<ObjectHandle>::Failure(ErrorCode::NotFound);
        auto zone = box ? world->AddComponent<ReverbZoneComponent>(actor.Value())
                        : Result<ObjectHandle>::Failure(ErrorCode::NotFound);
        const bool ready =
            zone &&
            world
                ->With<Actor>(
                    actor.Value(),
                    [&](Actor& owner) noexcept { return owner.SetRootComponent(box.Value()); })
                .IsOk() &&
            Ask<BoxComponent>(
                box.Value(),
                [](BoxComponent& shape) noexcept {
                    return shape.SetBoxExtent(Vec3d(ZoneHalfExtent, ZoneHalfExtent, ZoneHalfExtent))
                        .IsOk();
                }) &&
            Zone(zone.Value(), [&](ReverbZoneComponent& value) noexcept {
                value.priority = 1.0f;
                value.reverbFadeTime = 0.0f;
                setup(value);
                return value.AttachTo(box.Value()).IsOk();
            });
        return ready && world->FinishSpawning(actor.Value()) ? zone.Value() : ObjectHandle{};
    }

    template <class Function>
    bool Zone(ObjectHandle component, Function&& function) noexcept {
        return Ask<ReverbZoneComponent>(component, Forward<Function>(function));
    }

    uint64 ZoneId(ObjectHandle component) noexcept {
        uint64 id = 0;
        (void)Zone(component, [&](ReverbZoneComponent& value) noexcept {
            id = value.ZoneId();
            return true;
        });
        return id;
    }

    // 리스너를 영역 안이나 밖에 두고 몇 frame 돌린다.
    bool Listen(bool inside) noexcept {
        world->GetSubsystem<AudioWorldSubsystem>()->SetListener(
            Vec3d(inside ? -ZoneHalfExtent * 0.5 : -FarAway, 0.0, 0.0), Quatd::Identity());
        return audio.Frames(engine_audio_test::CookedSceneStartFrames);
    }

    uint64 PresetKey() noexcept {
        return audio.audio->ControlStats().reverbPresetKey;
    }

    // 원점에서 도는 소리를 낸다(영역 안, 분류의 applyAmbientVolumes가 켜짐).
    bool PlayAmbient(const MixBusRef& bus) noexcept {
        auto category = SharedPtr<SoundCategoryChain>::TryMake(env.allocator);
        if (!category) {
            return false;
        }

        category.Value()->links[0].key = CategoryKey;
        category.Value()->links[0].properties.applyAmbientVolumes = true;
        category.Value()->links[0].properties.reverb = false;
        category.Value()->depth = 1;
        SoundAttenuation attenuation;
        attenuation.shapeExtents.x = WideInnerRadius;
        SoundPlayable playable;
        playable.pcm = engine_audio_test::MakeConstantPcm(env.allocator, SourceLevel,
                                                          engine_audio_test::TestRate);
        playable.looping = true;
        playable.attenuation = attenuation;
        playable.category = category.Value();
        playable.bus = bus;
        auto sound = SoundSourceRef::TryCreate(env.allocator, playable);
        return sound &&
               world->GetSubsystem<AudioWorldSubsystem>()->PlayAt(sound.Value(), Vec3d()).IsOk();
    }

    float Peak() noexcept {
        const float peak = engine_audio_test::CapturePeak(audio, chunk).left;
        audio.audio->Device()->NullOutput()->CaptureTo(Span<float>());
        return peak;
    }

    // slot에 로드한 버스의 값이다.
    MixBusRef LoadedBus(ObjectHandle component, uint32 slot) noexcept {
        const AssetLease* lease = Loader().FindLease(component, slot);
        if (lease == nullptr) {
            return MixBusRef{};
        }

        auto made = audio.audio->MakeLoadedBus(*rig.manager, *lease);
        return made ? made.Value() : MixBusRef{};
    }

    ZoneBusSend Send(uint64 bus) noexcept {
        ZoneBusSend send(env.allocator);
        (void)send.bus.TryAssign(FixedId(bus), StringView());
        return send;
    }

    ZoneBusOverride Override(uint64 bus, std::initializer_list<uint64> effects) noexcept {
        ZoneBusOverride entry(env.allocator);
        (void)entry.bus.TryAssign(FixedId(bus), StringView());
        for (const uint64 effect : effects) {
            SoftObjectRef<BusEffectPreset> reference(env.allocator);
            if (effect != 0) {
                (void)reference.TryAssign(FixedId(effect), StringView());
            }

            (void)entry.effects.TryPushBack(Move(reference));
        }

        return entry;
    }
};

bool SamePeak(float actual, float expected) noexcept {
    constexpr float Tolerance = 1.0e-3f;
    return math::Abs(actual - expected) < Tolerance;
}

} // namespace

// 프리셋이 로드된 뒤 영역을 등록한다. 등록한 영역의 프리셋을 바꾸면 로드하는 동안 옛 것을 쓰고,
// 같은 영역이 새 프리셋을 받는다. 코드 값은 참조를 비운다. 파괴하면 놓는다.
TEST(EngineAudioReverbZoneAsset_Preset) {
    AssetEnv env;
    ZoneScene scene(env);
    REQUIRE(scene.Prepare());
    const ObjectHandle zone = scene.SpawnZone([&](ReverbZoneComponent& value) noexcept {
        (void)value.SetPresetAsset(scene.Ref<ReverbPreset>(RoomAsset));
    });
    REQUIRE(!zone.IsNull());
    CHECK(scene.ZoneId(zone) == 0);
    CHECK(scene.Zone(zone, [](ReverbZoneComponent& value) noexcept {
        return value.IsAssetLoadPending() && value.RefreshZone().IsOk() && value.ZoneId() == 0;
    }));
    REQUIRE(scene.rig.Settle());
    const uint64 id = scene.ZoneId(zone);
    CHECK(id != 0);
    REQUIRE(scene.Listen(true));
    const uint64 room = scene.PresetKey();
    CHECK(room != 0);
    CHECK(scene.audio.audio->ControlStats().reverbZoneId == id);

    CHECK(scene.Zone(zone, [&](ReverbZoneComponent& value) noexcept {
        return value.SetPresetAsset(scene.Ref<ReverbPreset>(HallAsset)).IsOk() &&
               value.IsAssetLoadPending();
    }));
    REQUIRE(scene.Listen(true));
    CHECK(scene.PresetKey() == room);
    REQUIRE(scene.rig.Settle());
    REQUIRE(scene.Listen(true));
    CHECK(scene.ZoneId(zone) == id);
    CHECK(scene.PresetKey() != room && scene.PresetKey() != 0);

    CHECK(scene.Zone(zone, [](ReverbZoneComponent& value) noexcept {
        ReverbPresetValue preset;
        preset.presetKey = CategoryKey;
        preset.params = DefaultReverbPresetParams();
        value.SetReverbPreset(preset);
        return value.PresetAsset().IsNull() && value.RefreshZone().IsOk();
    }));
    REQUIRE(scene.Listen(true));
    CHECK(scene.PresetKey() == CategoryKey);
    CHECK(scene.Loader().Stats().held == 0);

    CHECK(scene.Zone(zone, [&](ReverbZoneComponent& value) noexcept {
        return value.SetPresetAsset(scene.Ref<ReverbPreset>(RoomAsset)).IsOk();
    }));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.Loader().Stats().held == 1);
    CHECK(scene.Zone(zone,
                     [](ReverbZoneComponent& value) noexcept { return value.Destroy().IsOk(); }));
    REQUIRE(scene.Listen(true));
    CHECK(scene.Loader().Stats().held == 0);
    CHECK(scene.audio.audio->ControlStats().reverbZoneId == 0);
}

// 프리셋 로드가 실패하면 리버브 없이 영역만 등록한다.
TEST(EngineAudioReverbZoneAsset_FailedPresetRegistersWithoutReverb) {
    AssetEnv env;
    ZoneScene scene(env);
    REQUIRE(scene.Prepare());
    const ObjectHandle zone = scene.SpawnZone([&](ReverbZoneComponent& value) noexcept {
        (void)value.SetPresetAsset(scene.Ref<ReverbPreset>(BrokenPresetAsset));
    });
    REQUIRE(!zone.IsNull() && scene.rig.Settle());
    REQUIRE(scene.Listen(true));
    CHECK(scene.ZoneId(zone) != 0);
    CHECK(scene.audio.audio->ControlStats().reverbZoneId == scene.ZoneId(zone));
    CHECK(scene.PresetKey() == 0);
}

// 리스너가 안에 있는 동안 버스의 효과를 바꾼다. 빈 칸과 실패한 효과는 건너뛰고, 버스나 효과가 없는
// 항목은 쓰지 않는다.
TEST(EngineAudioReverbZoneAsset_BusOverrides) {
    AssetEnv env;
    ZoneScene scene(env);
    REQUIRE(scene.Prepare());
    const ObjectHandle zone = scene.SpawnZone([&](ReverbZoneComponent& value) noexcept {
        value.applyReverb = false;
        const ZoneBusOverride overrides[] = {
            scene.Override(BusAsset, {0, BrokenLimiterAsset, LimiterAsset}),
            scene.Override(BusAsset, {})};
        (void)value.SetBusOverrideAssets(overrides);
    });
    REQUIRE(!zone.IsNull() && scene.rig.Settle());
    CHECK(scene.ZoneId(zone) != 0);
    const MixBusRef bus = scene.LoadedBus(zone, OverrideBusSlot);
    REQUIRE(static_cast<bool>(bus));
    REQUIRE(scene.PlayAmbient(bus));
    REQUIRE(scene.Listen(false));
    const float outside = scene.Peak();
    const float limited = audio::DecibelsToLinear(LimiterThresholdDb);
    REQUIRE(outside > limited * 1.5f);
    REQUIRE(scene.Listen(true));
    CHECK(SamePeak(scene.Peak(), limited));

    // 목록을 비우면 원래 효과로 돌아온다.
    CHECK(scene.Zone(zone, [](ReverbZoneComponent& value) noexcept {
        return value.SetBusOverrideAssets({}).IsOk() && value.BusOverrideAssets().IsEmpty();
    }));
    REQUIRE(scene.Listen(true));
    CHECK(SamePeak(scene.Peak(), outside));
    CHECK(scene.Loader().Stats().held == 0);
}

// 영역 안의 소리에 버스 send를 더한다. 거리 곡선 send는 곡선도 로드하고, 곡선이 없으면 그 send만
// 건너뛴다.
TEST(EngineAudioReverbZoneAsset_BusSends) {
    AssetEnv env;
    ZoneScene scene(env);
    REQUIRE(scene.Prepare());
    const ObjectHandle zone = scene.SpawnZone([&](ReverbZoneComponent& value) noexcept {
        value.applyReverb = false;
        const ZoneBusSend sends[] = {scene.Send(BusAsset)};
        (void)value.SetBusSendAssets(sends);
    });
    REQUIRE(!zone.IsNull() && scene.rig.Settle());
    REQUIRE(scene.PlayAmbient(MixBusRef{}));
    REQUIRE(scene.Listen(false));
    const float outside = scene.Peak();
    REQUIRE(outside > 0.0f);
    REQUIRE(scene.Listen(true));
    CHECK(SamePeak(scene.Peak(), outside * SendFactor));

    const auto change = [&](auto&& edit) noexcept {
        return scene.Zone(zone,
                          [&](ReverbZoneComponent& value) noexcept {
                              ZoneBusSend sends[] = {scene.Send(BusAsset)};
                              edit(sends[0]);
                              return value.SetBusSendAssets(sends).IsOk();
                          }) &&
               scene.rig.Settle() && scene.Listen(true);
    };
    REQUIRE(change([](ZoneBusSend& send) noexcept { send.listenerInside = false; }));
    CHECK(SamePeak(scene.Peak(), outside));
    REQUIRE(change([](ZoneBusSend& send) noexcept { send.level = 0.5f; }));
    CHECK(SamePeak(scene.Peak(), outside * 1.5f));
    REQUIRE(change([](ZoneBusSend& send) noexcept {
        send.levelMethod = MixBusSendLevelMethod::DistanceCurve;
    }));
    CHECK(SamePeak(scene.Peak(), outside));
    REQUIRE(change([](ZoneBusSend& send) noexcept {
        send.levelMethod = MixBusSendLevelMethod::DistanceCurve;
        (void)send.levelCurve.TryAssign(FixedId(CurveAsset1), StringView());
    }));
    CHECK(scene.Loader().Stats().held == 2);
    CHECK(SamePeak(scene.Peak(), outside * SendFactor));
}

// 나고 있는 소리도 고친 안팎 설정을 바로 받는다. 소리도 리스너도 움직이지 않는다.
TEST(EngineAudioReverbZoneAsset_InteriorEditReachesPlayingSound) {
    // 기본 0.5초 전환이 끝나고도 남는 frame 수다.
    constexpr uint32 InteriorFrames = 80;
    AssetEnv env;
    ZoneScene scene(env);
    REQUIRE(scene.Prepare());
    const ObjectHandle zone =
        scene.SpawnZone([](ReverbZoneComponent& value) noexcept { value.applyReverb = false; });
    REQUIRE(!zone.IsNull());
    REQUIRE(scene.PlayAmbient(MixBusRef{}));
    REQUIRE(scene.Listen(false));
    const float plain = scene.Level(InteriorFrames);
    REQUIRE(plain > 0.0f);
    REQUIRE(scene.Zone(zone, [](ReverbZoneComponent& value) noexcept {
        ZoneInteriorSettings interior;
        interior.interiorVolume = 0.5f;
        return value.SetInterior(interior).IsOk();
    }));
    CHECK(SamePeak(scene.Level(), plain * 0.5f));
}

// 효과 교체와 send만 있는 영역도 첫 로드를 기다린다. 로드하는 중에 파괴하면 요청을 놓는다.
TEST(EngineAudioReverbZoneAsset_FirstLoadWaitsForLists) {
    AssetEnv env;
    ZoneScene scene(env);
    REQUIRE(scene.Prepare());
    const auto fill = [&](ReverbZoneComponent& value) noexcept {
        const ZoneBusOverride overrides[] = {scene.Override(BusAsset, {LimiterAsset})};
        const ZoneBusSend sends[] = {scene.Send(BusAsset)};
        (void)value.SetBusOverrideAssets(overrides);
        (void)value.SetBusSendAssets(sends);
    };
    const ObjectHandle dropped = scene.SpawnZone(fill);
    REQUIRE(!dropped.IsNull());
    CHECK(scene.Zone(dropped,
                     [](ReverbZoneComponent& value) noexcept { return value.Destroy().IsOk(); }));
    // 파괴는 다음 프레임에 끝난다.
    REQUIRE(scene.audio.Frames(1));
    CHECK(scene.Loader().Stats().pending == 0);
    REQUIRE(scene.rig.Settle());
    CHECK(scene.Loader().Stats().held == 0);

    const ObjectHandle zone = scene.SpawnZone(fill);
    REQUIRE(!zone.IsNull());
    CHECK(scene.ZoneId(zone) == 0);
    REQUIRE(scene.rig.Settle());
    CHECK(scene.ZoneId(zone) != 0);
    CHECK(scene.Loader().Stats().held == 3);
}

// 첫 로드가 끝난 영역은 참조를 다시 로드하는 동안 꺼졌다 켜져도 옛 값으로 바로 돌아온다.
TEST(EngineAudioReverbZoneAsset_ReregistersWhileReloading) {
    AssetEnv env;
    ZoneScene scene(env);
    REQUIRE(scene.Prepare());
    const ObjectHandle zone = scene.SpawnZone([&](ReverbZoneComponent& value) noexcept {
        (void)value.SetPresetAsset(scene.Ref<ReverbPreset>(RoomAsset));
    });
    REQUIRE(!zone.IsNull() && scene.rig.Settle());
    REQUIRE(scene.Listen(true));
    const uint64 room = scene.PresetKey();
    REQUIRE(room != 0);
    CHECK(scene.Zone(zone, [&](ReverbZoneComponent& value) noexcept {
        const bool changed = value.SetPresetAsset(scene.Ref<ReverbPreset>(HallAsset)).IsOk();
        value.zoneEnabled = false;
        const bool removed = value.RefreshZone().IsOk() && value.ZoneId() == 0;
        value.zoneEnabled = true;
        return changed && removed && value.RefreshZone().IsOk() && value.IsAssetLoadPending() &&
               value.ZoneId() != 0;
    }));
    REQUIRE(scene.Listen(true));
    CHECK(scene.PresetKey() == room);
}

// 같은 목록을 다시 넣으면 다시 로드하지 않는다(효과 사슬이 바뀌면 crossfade가 다시 들린다).
TEST(EngineAudioReverbZoneAsset_SameListsKeepAssets) {
    AssetEnv env;
    ZoneScene scene(env);
    REQUIRE(scene.Prepare());
    const auto fill = [&](ReverbZoneComponent& value, float crossfade) noexcept {
        ZoneBusOverride overrides[] = {scene.Override(BusAsset, {LimiterAsset})};
        overrides[0].crossfadeTime = crossfade;
        const ZoneBusSend sends[] = {scene.Send(BusAsset)};
        return value.SetPresetAsset(scene.Ref<ReverbPreset>(RoomAsset)).IsOk() &&
               value.SetBusOverrideAssets(overrides).IsOk() && value.SetBusSendAssets(sends).IsOk();
    };
    const ObjectHandle zone =
        scene.SpawnZone([&](ReverbZoneComponent& value) noexcept { (void)fill(value, 0.0f); });
    REQUIRE(!zone.IsNull());
    const uint64 first = scene.Loader().Stats().requests;
    CHECK(first == 4);
    // 로드하는 동안에도 같다.
    CHECK(scene.Zone(zone, [&](ReverbZoneComponent& value) noexcept { return fill(value, 0.0f); }));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.Zone(zone, [&](ReverbZoneComponent& value) noexcept { return fill(value, 0.0f); }));
    CHECK(scene.Loader().Stats().requests == first);
    CHECK(scene.Zone(zone, [&](ReverbZoneComponent& value) noexcept { return fill(value, 0.5f); }));
    CHECK(scene.Loader().Stats().requests == first + 2);
}

// 버스를 읽지 못한 항목만 빠진다. 같은 버스를 두 번 적으면 뒤의 것을 쓴다.
TEST(EngineAudioReverbZoneAsset_FailedAndRepeatedBuses) {
    AssetEnv env;
    ZoneScene scene(env);
    REQUIRE(scene.Prepare());
    const ObjectHandle zone = scene.SpawnZone([&](ReverbZoneComponent& value) noexcept {
        value.applyReverb = false;
        // 프리셋 에셋은 버스가 아니다.
        const ZoneBusOverride overrides[] = {scene.Override(RoomAsset, {LimiterAsset}),
                                             scene.Override(BusAsset, {LimiterAsset}),
                                             scene.Override(BusAsset, {LowLimiterAsset})};
        const ZoneBusSend sends[] = {scene.Send(RoomAsset)};
        (void)value.SetBusOverrideAssets(overrides);
        (void)value.SetBusSendAssets(sends);
    });
    REQUIRE(!zone.IsNull() && scene.rig.Settle());
    CHECK(scene.ZoneId(zone) != 0);
    const MixBusRef bus = scene.LoadedBus(zone, OverrideBusSlot + 1);
    REQUIRE(static_cast<bool>(bus));
    REQUIRE(scene.PlayAmbient(bus));
    REQUIRE(scene.Listen(true));
    CHECK(SamePeak(scene.Peak(), audio::DecibelsToLinear(LowLimiterThresholdDb)));
}

// 목록 상한을 넘으면 거부하고 있던 목록을 둔다. 코드 값은 목록을 비운다.
TEST(EngineAudioReverbZoneAsset_LimitsAndCodeValues) {
    AssetEnv env;
    ZoneScene scene(env);
    REQUIRE(scene.Prepare());
    const ObjectHandle zone = scene.SpawnZone([&](ReverbZoneComponent& value) noexcept {
        const ZoneBusOverride overrides[] = {scene.Override(BusAsset, {LimiterAsset})};
        const ZoneBusSend sends[] = {scene.Send(BusAsset)};
        (void)value.SetBusOverrideAssets(overrides);
        (void)value.SetBusSendAssets(sends);
    });
    REQUIRE(!zone.IsNull() && scene.rig.Settle());
    CHECK(scene.Loader().Stats().held == 3);
    CHECK(scene.Zone(zone, [&](ReverbZoneComponent& value) noexcept {
        Array<ZoneBusSend> sends(env.allocator);
        Array<ZoneBusOverride> overrides(env.allocator);
        for (uint32 index = 0; index <= MaxZoneBusSends; ++index) {
            (void)sends.TryPushBack(scene.Send(BusAsset));
            (void)overrides.TryPushBack(scene.Override(BusAsset, {}));
        }

        const ZoneBusOverride crowded[] = {
            scene.Override(BusAsset, {LimiterAsset, 0, 0, 0, 0, 0, 0, 0, 0})};
        return value.SetBusSendAssets(sends.View()).Error() == ErrorCode::CapacityExceeded &&
               value.SetBusOverrideAssets(overrides.View()).Error() ==
                   ErrorCode::CapacityExceeded &&
               value.SetBusOverrideAssets(crowded).Error() == ErrorCode::CapacityExceeded &&
               value.BusSendAssets().Size() == 1 && value.BusOverrideAssets().Size() == 1;
    }));
    CHECK(scene.Zone(zone, [](ReverbZoneComponent& value) noexcept {
        return value.SetBusOverrides({}).IsOk() && value.SetBusSends({}).IsOk() &&
               value.BusSendAssets().IsEmpty() && value.BusOverrideAssets().IsEmpty() &&
               value.RefreshZone().IsOk();
    }));
    CHECK(scene.Loader().Stats().held == 0);
}

#if ROCKS_WITH_EDITOR_DATA
// 편집은 바로 반영된다: 값 필드는 영역을 다시 등록하고, 프리셋 필드는 다시 로드한다. 되돌리기도
// 같다.
TEST(EngineAudioReverbZoneAsset_EditAndUndo) {
    AssetEnv env;
    ZoneScene scene(env);
    REQUIRE(scene.Prepare());
    const ObjectHandle zone = scene.SpawnZone([&](ReverbZoneComponent& value) noexcept {
        (void)value.SetPresetAsset(scene.Ref<ReverbPreset>(RoomAsset));
    });
    REQUIRE(!zone.IsNull() && scene.rig.Settle());
    REQUIRE(scene.Listen(true));
    const uint64 room = scene.PresetKey();
    REQUIRE(room != 0);

    World& world = *scene.world;
    auto type = world.Objects().Types().Acquire(ObjectTypeIdOf<ReverbZoneComponent>());
    REQUIRE(type);
    const ObjectHandle targets[] = {zone};
    const auto edit = [&](const char* name, const FieldValue& value) noexcept {
        PropertyPathBuffer path;
        return ParsePropertyPath(type.Value(), StringView(name), path) &&
               EditField(world.Objects(), world.Access(), targets, path.View(), value,
                         EditChangeKind::Committed, EditOrigin::Tool)
                   .IsOk();
    };
    PropertyPathBuffer path;
    REQUIRE(ParsePropertyPath(type.Value(), StringView("preset"), path));
    const Guid field = path.View().steps[0].fieldId;
    DetachedValue before(world.Objects().ObjectAllocator());
    REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), zone, field, before));
    FieldValue hall(env.allocator);
    hall.kind = ValueKind::SoftObjectReference;
    hall.guid = FixedId(HallAsset).value;
    REQUIRE(edit("preset", hall));
    REQUIRE(scene.rig.Settle());
    REQUIRE(scene.Listen(true));
    const uint64 edited = scene.PresetKey();
    CHECK(edited != room && edited != 0);
    CHECK(edited == scene.HeldKey(zone, ComponentReverbZoneAssetSlotFirst, HallAsset));

    const Guid fields[] = {field};
    DetachedValue* const boxes[] = {&before};
    const UndoTarget undo[] = {
        {zone, Span<const Guid>(fields, 1), Span<DetachedValue* const>(boxes, 1)}};
    REQUIRE(ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(undo, 1)));
    REQUIRE(scene.rig.Settle());
    REQUIRE(scene.Listen(true));
    // 다시 읽은 에셋은 새 객체라 키는 처음과 다르다.
    const uint64 restored = scene.HeldKey(zone, ComponentReverbZoneAssetSlotFirst, RoomAsset);
    CHECK(restored != 0 && scene.PresetKey() == restored);

    // send 목록도 같다: 원소의 값을 고치고, 되돌리면 옛 목록으로 돌아온다.
    REQUIRE(scene.Zone(zone, [&](ReverbZoneComponent& value) noexcept {
        const ZoneBusSend sends[] = {scene.Send(BusAsset)};
        return value.SetBusSendAssets(sends).IsOk();
    }));
    REQUIRE(scene.rig.Settle());
    REQUIRE(scene.PlayAmbient(MixBusRef{}));
    REQUIRE(scene.Listen(true));
    const float full = scene.Peak();
    REQUIRE(ParsePropertyPath(type.Value(), StringView("busSends"), path));
    const Guid sendsField = path.View().steps[0].fieldId;
    DetachedValue beforeSends(world.Objects().ObjectAllocator());
    REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), zone, sendsField, beforeSends));
    FieldValue half(env.allocator);
    half.kind = ValueKind::Float32;
    half.float32 = 0.5f;
    REQUIRE(edit("busSends[0].level", half));
    REQUIRE(scene.rig.Settle());
    REQUIRE(scene.Listen(true));
    CHECK(SamePeak(scene.Peak(), full * 1.5f / SendFactor));
    const Guid sendsFields[] = {sendsField};
    DetachedValue* const sendsBoxes[] = {&beforeSends};
    const UndoTarget sendsUndo[] = {
        {zone, Span<const Guid>(sendsFields, 1), Span<DetachedValue* const>(sendsBoxes, 1)}};
    REQUIRE(ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(sendsUndo, 1)));
    REQUIRE(scene.rig.Settle());
    REQUIRE(scene.Listen(true));
    CHECK(SamePeak(scene.Peak(), full));

    FieldValue off(env.allocator);
    off.kind = ValueKind::Bool;
    off.boolean = false;
    CHECK(!SamePeak(scene.audio.audio->ControlStats().reverbWet, 0.0f));
    REQUIRE(edit("zoneEnabled", off));
    REQUIRE(scene.Listen(true));
    CHECK(scene.ZoneId(zone) == 0);
    CHECK(SamePeak(scene.audio.audio->ControlStats().reverbWet, 0.0f));
}
#endif

// 소리를 내지 않는 실행은 로드하지 않는다.
TEST(EngineAudioReverbZoneAsset_SilentRunDoesNotLoad) {
    AssetEnv env;
    ZoneScene scene(env, false);
    REQUIRE(scene.Prepare());
    const ObjectHandle zone = scene.SpawnZone([&](ReverbZoneComponent& value) noexcept {
        (void)value.SetPresetAsset(scene.Ref<ReverbPreset>(RoomAsset));
    });
    REQUIRE(!zone.IsNull());
    CHECK(scene.Zone(
        zone, [](ReverbZoneComponent& value) noexcept { return !value.IsAssetLoadPending(); }));
    CHECK(scene.Loader().Stats().requests == 0);
}

} // namespace audio_reverb_zone_asset_tests_file
