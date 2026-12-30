#include "CookedAudioSceneTestSupport.h"

#include <AudioAssets/Modulation/ControlBus.generated.h>
#include <AudioAssets/Modulation/ControlBus.h>
#include <AudioAssets/Modulation/ModulationRouting.generated.h>
#include <Base/Compiler.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <EngineAudio/AudioComponent.generated.h>
#include <EngineAudio/AudioComponent.h>
#include <EngineAudio/ComponentModulationSettings.generated.h>
#include <EngineAudio/ComponentModulationSettings.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <World/Actor.generated.h>

// AU11g3 컴포넌트에 저장된 모듈레이션 시험이다(Docs/Design/AudioSystem 3.63.15·3.63.16절 3).
// 라우팅은 음량 대상의 기본값(−6 dB)이 들리는지로, 모듈레이터는 엔진이 도는 수로 본다.
using namespace rocks;

namespace audio_component_modulation_tests_file {

using namespace rocks::asset_test;
using namespace rocks::engine_audio_test;

namespace {

constexpr uint64 BusAsset = 1;
constexpr uint64 BrokenBusAsset = 2;
constexpr uint64 PitchBusAsset = 3;
constexpr uint64 HighPassBusAsset = 4;
constexpr uint64 LowPassBusAsset = 5;
constexpr uint64 LastAsset = LowPassBusAsset;
// 쿠킹하지 않은 에셋이다.
constexpr uint64 MissingAsset = LastAsset + 1;
constexpr float SoundLevel = 0.5f;
// 크기를 절반으로 줄이는 dB 값이다.
constexpr float HalfDecibels = -6.0206f;

struct ModulationScene : CookedAudioScene {
    explicit ModulationScene(AssetEnv& sceneEnv) noexcept
        : CookedAudioScene(sceneEnv), settings(sceneEnv.allocator) {
    }

    bool Prepare() noexcept {
        if (!PrepareTypes() || !AddAsset<ControlBus>(BusAsset, [](ControlBus&) noexcept {}) ||
            !AddAsset<ControlBus>(
                BrokenBusAsset,
                [](ControlBus& bus) noexcept { CHECK(bus.address.TryAssign("not/allowed")); }) ||
            !AddAsset<ControlBus>(PitchBusAsset, [](ControlBus&) noexcept {}) ||
            !AddAsset<ControlBus>(HighPassBusAsset, [](ControlBus&) noexcept {}) ||
            !AddAsset<ControlBus>(LowPassBusAsset, [](ControlBus&) noexcept {}) ||
            !StartWorld("AudioComponentModulation", LastAsset)) {
            return false;
        }

        auto actor = world->SpawnActorDeferred<Actor>();
        auto added = actor ? world->AddComponent<AudioComponent>(actor.Value())
                           : Result<ObjectHandle>::Failure(ErrorCode::NotFound);
        if (!added) {
            return false;
        }

        component = added.Value();
        return On([&](AudioComponent& value) noexcept {
                   value.autoActivate = false;
                   value.allowSpatialization = false;
                   return value
                       .SetSound(MakeSound(env.allocator,
                                           MakeConstantPcm(env.allocator, SoundLevel, TestRate),
                                           true))
                       .IsOk();
               }) &&
               world->FinishSpawning(actor.Value()).IsOk();
    }

    template <class Function>
    bool On(Function&& function) noexcept {
        return Ask<AudioComponent>(component, Forward<Function>(function));
    }

    // 음량 대상을 정한다(id가 0이면 모듈레이터 없음).
    void Volume(float decibels, ModulationRouting routing, uint64 id = 0) noexcept {
        settings.volume.value = decibels;
        settings.volumeRouting = routing;
        settings.volume.modulators.Clear();
        if (id != 0) {
            CHECK(settings.volume.modulators.TryPushBack(Ref<ControlModulator>(id)));
        }
    }

    void Save() noexcept {
        CHECK(On([&](AudioComponent& value) noexcept {
            return value.SetModulationSettings(settings).IsOk();
        }));
    }

    bool Play() noexcept {
        return On([](AudioComponent& value) noexcept { return value.Play().IsOk(); });
    }

    // 대상 destination의 entry번째 모듈레이터 slot이다.
    static uint32 Slot(audio::ControlDestination destination, uint32 entry = 0) noexcept {
        return ComponentSoundModulatorAssetSlotFirst +
               static_cast<uint32>(destination) * MaxDestinationModulators + entry;
    }

    // slot이 id 에셋을 잡고 있으면 그 버스의 값을 바로 정한다(정규화 값).
    bool SetBus(uint32 slot, uint64 id, float value) noexcept {
        const AssetLease* lease = Loader().FindLease(component, slot);
        if (lease == nullptr || lease->Asset() != FixedId(id)) {
            return false;
        }

        auto bus = audio.audio->MakeLoadedModulator(*rig.manager, *lease);
        return bus && audio.audio->SetGlobalControlBusValue(bus.Value(), value, 0.0f).IsOk();
    }

    // 컴포넌트가 내는 재생의 스냅숏이다(없으면 null, BeginInspection 뒤에만).
    const AudioPlaybackSnapshot* Snapshot() const noexcept {
        for (const AudioPlaybackSnapshot& playback : audio.audio->PlaybackSnapshots()) {
            if (playback.component == component) {
                return &playback;
            }
        }

        return nullptr;
    }

    bool Pending() noexcept {
        return On([](AudioComponent& value) noexcept { return value.IsAssetLoadPending(); });
    }

    uint32 Modulators() noexcept {
        return static_cast<uint32>(audio.audio->ControlStats().controlModulators);
    }

    ComponentModulationSettings settings;
    ObjectHandle component;
};

} // namespace

// 저장된 라우팅으로 재생한다. 모듈레이터를 로드해야 시작한다. Inherit이면 쓰지 않는다.
TEST(EngineAudioComponentModulation_SavedSettingsApply) {
    AssetEnv env;
    ModulationScene scene(env);
    REQUIRE(scene.Prepare());
    scene.Volume(HalfDecibels, ModulationRouting::Override, BusAsset);
    scene.Save();
    REQUIRE(scene.Play());
    CHECK(scene.Hears(0.0f));
    CHECK(scene.On([](AudioComponent& value) noexcept { return value.IsAssetLoadPending(); }));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.Hears(SoundLevel * 0.5f));
    CHECK(scene.Modulators() == 1);

    scene.Volume(HalfDecibels, ModulationRouting::Inherit);
    scene.Save();
    REQUIRE(scene.Play());
    CHECK(scene.Hears(SoundLevel));
    CHECK(scene.Loader().Stats().held == 0);
}

// 코드 값이 저장된 값보다 먼저다. 비우면 저장된 값으로 돌아온다.
TEST(EngineAudioComponentModulation_CodeValueWins) {
    AssetEnv env;
    ModulationScene scene(env);
    REQUIRE(scene.Prepare());
    scene.Volume(HalfDecibels, ModulationRouting::Override);
    scene.Save();
    CHECK(scene.On([](AudioComponent& value) noexcept {
        SoundModulationValue code;
        code[audio::ControlDestination::Volume].routing = ModulationRouting::Override;
        return value.SetModulation(Optional<SoundModulationValue>(code)).IsOk();
    }));
    REQUIRE(scene.Play());
    CHECK(scene.Hears(SoundLevel));
    CHECK(scene.On([](AudioComponent& value) noexcept { return value.SetModulation({}).IsOk(); }));
    REQUIRE(scene.Play());
    CHECK(scene.Hears(SoundLevel * 0.5f));
    // 코드로 한 대상만 고치면 나머지는 저장된 값이다.
    CHECK(scene.On([](AudioComponent& value) noexcept {
        return value
            .SetModulationRouting(audio::ControlDestination::Pitch, {}, ModulationRouting::Override)
            .IsOk();
    }));
    REQUIRE(scene.Play());
    CHECK(scene.Hears(SoundLevel * 0.5f));
}

// 대상마다 자기 모듈레이터를 자기 slot에서 받는다.
TEST(EngineAudioComponentModulation_EveryDestination) {
    using audio::ControlDestination;
    constexpr float HighPassValue = 0.25f;
    constexpr float LowPassValue = 0.5f;
    constexpr float FilterTolerance = 1.0f;
    AssetEnv env;
    ModulationScene scene(env);
    REQUIRE(scene.Prepare());
    REQUIRE(scene.audio.audio->BeginInspection());
    CHECK(scene.settings.pitch.modulators.TryPushBack(scene.Ref<ControlModulator>(PitchBusAsset)));
    CHECK(scene.settings.highPass.modulators.TryPushBack(
        scene.Ref<ControlModulator>(HighPassBusAsset)));
    // 두 번째 자리도 자기 slot을 쓴다.
    CHECK(scene.settings.lowPass.modulators.TryPushBack(scene.Ref<ControlModulator>(BusAsset)));
    CHECK(scene.settings.lowPass.modulators.TryPushBack(
        scene.Ref<ControlModulator>(LowPassBusAsset)));
    scene.settings.pitchRouting = ModulationRouting::Override;
    scene.settings.highPassRouting = ModulationRouting::Override;
    scene.settings.lowPassRouting = ModulationRouting::Override;
    scene.Save();
    REQUIRE(scene.rig.Settle());
    REQUIRE(
        scene.SetBus(scene.Slot(ControlDestination::HighPass), HighPassBusAsset, HighPassValue));
    REQUIRE(
        scene.SetBus(scene.Slot(ControlDestination::LowPass, 1), LowPassBusAsset, LowPassValue));
    CHECK(scene.Loader().FindLease(scene.component, scene.Slot(ControlDestination::Pitch)) !=
          nullptr);
    CHECK(scene.Loader().FindLease(scene.component, scene.Slot(ControlDestination::Volume)) ==
          nullptr);
    REQUIRE(scene.audio.Frames(2));
    REQUIRE(scene.Play());
    REQUIRE(scene.audio.Frames(CookedSceneStartFrames));
    const AudioPlaybackSnapshot* playback = scene.Snapshot();
    REQUIRE(playback != nullptr);
    // 기본값 1인 버스는 Pitch를 12반음 올린다.
    CHECK(math::Abs(playback->pitch - 2.0f) < CookedSceneLevelTolerance);
    CHECK(math::Abs(playback->highPassHz -
                    audio::ControlNormalizedToUnit(
                        audio::EngineDestinationParameter(ControlDestination::HighPass),
                        HighPassValue)) < FilterTolerance);
    CHECK(math::Abs(playback->lowPassHz -
                    audio::ControlNormalizedToUnit(
                        audio::EngineDestinationParameter(ControlDestination::LowPass),
                        LowPassValue)) < FilterTolerance);
    CHECK(scene.Modulators() == 4);
    scene.audio.audio->EndInspection();
}

// Union은 사운드 모듈레이터와 함께, Disable은 둘 다 없이 재생한다.
TEST(EngineAudioComponentModulation_UnionAndDisable) {
    constexpr uint64 SoundBusKey = 77;
    constexpr float Half = 0.5f;
    AssetEnv env;
    ModulationScene scene(env);
    REQUIRE(scene.Prepare());
    auto data = SharedPtr<ControlModulatorData>::TryMake(env.allocator);
    REQUIRE(data);
    data.Value()->key = SoundBusKey;
    data.Value()->serial = NextControlModulationSerial();
    data.Value()->kind = ControlModulatorKind::Bus;
    data.Value()->parameter = audio::DefaultControlParameter(audio::ControlParameterKind::Linear);
    const ControlModulatorRef soundBus(Move(data.Value()));
    REQUIRE(scene.audio.audio->SetGlobalControlBusValue(soundBus, Half, 0.0f));
    SoundPlayable playable;
    playable.pcm = MakeConstantPcm(env.allocator, SoundLevel, TestRate);
    playable.looping = true;
    SoundModulationDestinationValue& layer = playable.modulation[audio::ControlDestination::Volume];
    layer.routing = ModulationRouting::Override;
    CHECK(layer.modulators.AddUnique(soundBus));
    auto sound = SoundSourceRef::TryCreate(env.allocator, playable);
    REQUIRE(sound);
    CHECK(scene.On(
        [&](AudioComponent& value) noexcept { return value.SetSound(sound.Value()).IsOk(); }));
    REQUIRE(scene.Play());
    CHECK(scene.Hears(SoundLevel * Half));

    scene.Volume(0.0f, ModulationRouting::Union, BusAsset);
    scene.Save();
    REQUIRE(scene.rig.Settle());
    REQUIRE(scene.SetBus(scene.Slot(audio::ControlDestination::Volume), BusAsset, Half));
    REQUIRE(scene.Play());
    CHECK(scene.Hears(SoundLevel * Half * Half));
    CHECK(scene.Modulators() == 2);

    scene.Volume(HalfDecibels, ModulationRouting::Disable, BusAsset);
    scene.Save();
    REQUIRE(scene.Play());
    CHECK(scene.Hears(SoundLevel));
}

// 재생 중에 바꾸면 로드 뒤 그 재생에도 건다. 참조가 그대로면 다시 로드하지 않는다. 기본값은 다음
// Play부터다.
TEST(EngineAudioComponentModulation_ChangeWhilePlaying) {
    AssetEnv env;
    ModulationScene scene(env);
    REQUIRE(scene.Prepare());
    REQUIRE(scene.Play());
    CHECK(scene.Hears(SoundLevel));
    CHECK(scene.Modulators() == 0);
    scene.Volume(0.0f, ModulationRouting::Override, BusAsset);
    scene.Save();
    REQUIRE(scene.rig.Settle());
    REQUIRE(scene.SetBus(scene.Slot(audio::ControlDestination::Volume), BusAsset, 0.5f));
    CHECK(scene.Hears(SoundLevel * 0.5f));
    CHECK(scene.Modulators() == 1);

    const auto requests = scene.Loader().Stats().requests;
    CHECK(requests == 1);
    scene.Volume(HalfDecibels, ModulationRouting::Override, BusAsset);
    scene.Save();
    CHECK(!scene.Pending());
    CHECK(scene.Hears(SoundLevel * 0.5f));
    REQUIRE(scene.Play());
    CHECK(scene.Hears(SoundLevel * 0.25f));
    scene.Volume(HalfDecibels, ModulationRouting::Disable, BusAsset);
    scene.Save();
    CHECK(!scene.Pending());
    CHECK(scene.Hears(SoundLevel));
    CHECK(scene.Loader().Stats().requests == requests);

    // 참조를 빼면 놓는다.
    scene.Volume(0.0f, ModulationRouting::Override);
    scene.Save();
    REQUIRE(scene.rig.Settle());
    CHECK(scene.Loader().Stats().held == 0);
}

// 레벨에 저장한 설정은 맵을 열 때 로드되고 그대로 재생에 쓰인다.
TEST(EngineAudioComponentModulation_LoadedFromLevel) {
    AssetEnv env;
    ModulationScene scene(env);
    REQUIRE(scene.Prepare());
    scene.Volume(HalfDecibels, ModulationRouting::Override, BusAsset);
    scene.settings.pitch.value = 12.0f;
    scene.settings.pitchRouting = ModulationRouting::Union;
    const ObjectHandle level = scene.OpenMainLevel([&](World& author, ObjectHandle map) noexcept {
        SpawnParams params;
        params.level = map;
        auto actor = author.SpawnActor<Actor>(params);
        auto added = actor ? author.AddComponent<AudioComponent>(actor.Value())
                           : Result<ObjectHandle>::Failure(ErrorCode::NotFound);
        bool saved = false;
        return added &&
               author
                   .With<AudioComponent>(added.Value(),
                                         [&](AudioComponent& value) noexcept {
                                             value.autoActivate = false;
                                             value.allowSpatialization = false;
                                             saved =
                                                 value.SetModulationSettings(scene.settings).IsOk();
                                         })
                   .IsOk() &&
               saved;
    });
    REQUIRE(!level.IsNull());
    scene.component = scene.world->FindComponent<AudioComponent>(scene.FirstActor(level));
    REQUIRE(!scene.component.IsNull());
    CHECK(scene.On([](AudioComponent& value) noexcept {
        const ComponentModulationSettings& loaded = value.ModulationSettings();
        return value.IsAssetLoadPending() && loaded.volume.value == HalfDecibels &&
               loaded.volumeRouting == ModulationRouting::Override &&
               loaded.volume.modulators.Size() == 1 &&
               loaded.volume.modulators[0].asset == FixedId(BusAsset) &&
               loaded.pitch.value == 12.0f && loaded.pitchRouting == ModulationRouting::Union &&
               loaded.lowPassRouting == ModulationRouting::Inherit;
    }));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.On([&](AudioComponent& value) noexcept {
        return value
                   .SetSound(MakeSound(env.allocator,
                                       MakeConstantPcm(env.allocator, SoundLevel, TestRate), true))
                   .IsOk() &&
               value.Play().IsOk();
    }));
    CHECK(scene.Hears(SoundLevel * 0.5f));
    CHECK(scene.Modulators() == 1);
}

// 만들지 못한 모듈레이터는 빼고 재생한다. 너무 긴 목록은 거부한다.
TEST(EngineAudioComponentModulation_BrokenModulatorIsSkipped) {
    AssetEnv env;
    ModulationScene scene(env);
    REQUIRE(scene.Prepare());
    scene.Volume(HalfDecibels, ModulationRouting::Override, BrokenBusAsset);
    scene.Save();
    REQUIRE(scene.Play());
    REQUIRE(scene.rig.Settle());
    CHECK(scene.Hears(SoundLevel * 0.5f));
    CHECK(scene.Modulators() == 0);

    // 없는 에셋도 같다.
    scene.Volume(HalfDecibels, ModulationRouting::Override, MissingAsset);
    scene.Save();
    REQUIRE(scene.Play());
    REQUIRE(scene.rig.Settle());
    CHECK(!scene.Pending());
    CHECK(scene.Hears(SoundLevel * 0.5f));
    CHECK(scene.Modulators() == 0);

    ComponentModulationSettings many(env.allocator);
    for (uint32 index = 0; index <= MaxDestinationModulators; ++index) {
        CHECK(many.pitch.modulators.TryPushBack(scene.Ref<ControlModulator>(BusAsset)));
    }

    CHECK(scene.On([&](AudioComponent& value) noexcept {
        return value.SetModulationSettings(many).Error() == ErrorCode::CapacityExceeded;
    }));
    // 앞 설정이 그대로다.
    REQUIRE(scene.Play());
    CHECK(scene.Hears(SoundLevel * 0.5f));
}

#if ROCKS_WITH_EDITOR_DATA
// Inspector에서 멤버 하나를 고치면 재생 중인 소리에 바로 걸리고, 다시 로드하지 않는다.
TEST(EngineAudioComponentModulation_MemberEditReachesPlayingSound) {
    AssetEnv env;
    ModulationScene scene(env);
    REQUIRE(scene.Prepare());
    scene.Volume(0.0f, ModulationRouting::Inherit, BusAsset);
    scene.Save();
    REQUIRE(scene.rig.Settle());
    REQUIRE(scene.SetBus(scene.Slot(audio::ControlDestination::Volume), BusAsset, 0.5f));
    REQUIRE(scene.Play());
    CHECK(scene.Hears(SoundLevel));

    World& world = *scene.world;
    auto type = world.Objects().Types().Acquire(ObjectTypeIdOf<AudioComponent>());
    REQUIRE(type);
    PropertyPathBuffer path;
    REQUIRE(ParsePropertyPath(type.Value(), StringView("modulation.volumeRouting"), path));
    FieldValue routing(env.allocator);
    routing.kind = ValueKind::Enum;
    routing.type = GeneratedType<ModulationRouting>::Id();
    routing.signedInteger = static_cast<int64>(ModulationRouting::Override);
    const ObjectHandle targets[] = {scene.component};
    const auto requests = scene.Loader().Stats().requests;
    REQUIRE(EditField(world.Objects(), world.Access(), targets, path.View(), routing,
                      EditChangeKind::Committed, EditOrigin::Tool));
    CHECK(!scene.Pending());
    CHECK(scene.Loader().Stats().requests == requests);
    CHECK(scene.Hears(SoundLevel * 0.5f));
}

// 편집을 되돌리면 옛 설정을 다시 로드한다.
TEST(EngineAudioComponentModulation_UndoReloads) {
    AssetEnv env;
    ModulationScene scene(env);
    REQUIRE(scene.Prepare());
    scene.Volume(HalfDecibels, ModulationRouting::Override, BusAsset);
    scene.Save();
    REQUIRE(scene.rig.Settle());

    World& world = *scene.world;
    auto type = world.Objects().Types().Acquire(ObjectTypeIdOf<AudioComponent>());
    REQUIRE(type);
    PropertyPathBuffer path;
    REQUIRE(ParsePropertyPath(type.Value(), StringView("modulation"), path));
    const Guid field = path.View().steps[0].fieldId;
    DetachedValue before(world.Objects().ObjectAllocator());
    REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), scene.component, field, before));
    scene.Volume(0.0f, ModulationRouting::Inherit);
    scene.Save();
    REQUIRE(scene.Play());
    CHECK(scene.Hears(SoundLevel));
    CHECK(scene.Loader().Stats().held == 0);

    const Guid fields[] = {field};
    DetachedValue* const boxes[] = {&before};
    const UndoTarget undo[] = {
        {scene.component, Span<const Guid>(fields, 1), Span<DetachedValue* const>(boxes, 1)}};
    REQUIRE(ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(undo, 1)));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.Loader().Stats().held == 1);
    REQUIRE(scene.Play());
    CHECK(scene.Hears(SoundLevel * 0.5f));
}
#endif

} // namespace audio_component_modulation_tests_file
