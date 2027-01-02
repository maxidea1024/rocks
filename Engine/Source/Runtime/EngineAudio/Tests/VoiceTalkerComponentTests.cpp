#include "VoiceChatTestSupport.h"

#include <Config/Tests/ConfigTestSupport.h>
#include <EngineAudio/AudioComponent.generated.h>
#include <EngineAudio/AudioEngineSettings.h>
#include <EngineAudio/AudioComponent.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <EngineAudio/VoiceTalkerComponent.generated.h>
#include <EngineAudio/VoiceTalkerComponent.h>
#include <World/Actor.generated.h>
#include <World/World.h>

#include <Core/Text/StringBuilder.h>

// 말하는 사람의 자리에서 나는 목소리의 시험이다(Docs/Design/AudioSystem 3.70.7절).
using namespace rocks;
namespace voice_talker_component_tests_file {

using namespace rocks::voice_chat_test;

namespace {

// 정면 equal-power 패닝의 한쪽 크기다.
constexpr float FrontLevel = InputLevel * 0.70710678f;
constexpr float FlatLevel = InputLevel * 0.5f;
constexpr float Tolerance = 0.02f;
// 기본 감쇠는 400 cm까지 그대로고 그 뒤 3600 cm에 걸쳐 0이 된다.
constexpr Vec3d Near{100.0, 0.0, 0.0};
constexpr Vec3d Half{2200.0, 0.0, 0.0};

struct Character {
    ObjectHandle actor;
    ObjectHandle audio;
    ObjectHandle voice;
};

// World가 끝날 때 남는 Actor를 만들어 목소리의 자리를 올린다.
class LateSpawner final : public WorldSubsystem {
public:
    void OnWorldEndPlay(World& world) noexcept override {
        const auto actor = world.SpawnActor<Actor>();
        REQUIRE(actor);
        const auto voice = world.AddComponent<VoiceTalkerComponent>(actor.Value());
        REQUIRE(voice);
        CHECK(world.With<VoiceTalkerComponent>(
            voice.Value(),
            [](VoiceTalkerComponent& component) noexcept { component.SetTalker(Friend); }));
    }
};

struct Scene {
    explicit Scene(Rig& owner, bool lateSpawner = false) noexcept : rig(owner) {
        subsystems[0] = AudioWorldSubsystem::Type();
        WorldCreateDesc desc;
        desc.name = "VoiceTest";
        subsystems[1] = MakeSubsystemType<WorldSubsystem, LateSpawner>("LateVoiceSpawner");
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, lateSpawner ? 2u : 1u);
        auto created = rig.engine.CreateWorld(desc);
        world = created ? created.Value() : nullptr;
        if (world != nullptr) {
            world->GetSubsystem<AudioWorldSubsystem>()->SetListener(Vec3d(), Quatd::Identity());
        }
    }

    Character Spawn(const Vec3d& location, VoiceTalkerId talker, bool withAudio = true) noexcept {
        Character made;
        auto actor = world->SpawnActorDeferred<Actor>();
        CHECK(actor);
        if (!actor) {
            return made;
        }

        made.actor = actor.Value();
        if (withAudio) {
            auto audio = world->AddComponent<AudioComponent>(made.actor);
            CHECK(audio);
            if (!audio) {
                return made;
            }

            made.audio = audio.Value();
            CHECK(world->With<Actor>(made.actor, [&](Actor& owner) noexcept {
                return owner.SetRootComponent(made.audio);
            }));
            CHECK(On(made.audio, [&](AudioComponent& component) noexcept {
                component.SetMobility(ComponentMobility::Movable);
                CHECK(component.SetRelativeLocation(location));
            }));
        }

        auto voice = world->AddComponent<VoiceTalkerComponent>(made.actor);
        CHECK(voice);
        if (!voice) {
            return made;
        }

        made.voice = voice.Value();
        CHECK(world->FinishSpawning(made.actor));
        SetTalker(made, talker);
        return made;
    }

    template <class Function>
    bool On(ObjectHandle component, Function&& function) noexcept {
        return world->With<AudioComponent>(component, Forward<Function>(function)).IsOk();
    }

    void SetTalker(const Character& character, VoiceTalkerId talker) noexcept {
        CHECK(world->With<VoiceTalkerComponent>(
            character.voice,
            [talker](VoiceTalkerComponent& component) noexcept { component.SetTalker(talker); }));
    }

    void SetEnabled(const Character& character, bool enabled) noexcept {
        CHECK(world->With<VoiceTalkerComponent>(
            character.voice, [enabled](VoiceTalkerComponent& component) noexcept {
                return component.SetEnabled(enabled);
            }));
    }

    Rig& rig;
    WorldSubsystemType subsystems[2];
    World* world = nullptr;
};

} // namespace

TEST(EngineVoiceTalker_VoiceFadesWithDistance) {
    Rig rig;
    REQUIRE(rig.ready);
    Scene scene(rig);
    REQUIRE(scene.world != nullptr);
    const Character character = scene.Spawn(Near, Friend);
    CHECK(math::IsNearlyEqual(rig.Speak(Friend, 0, 12, 1), FrontLevel, Tolerance));
    (void)rig.Frames(130);
    CHECK(scene.On(character.audio,
                   [](AudioComponent& audio) noexcept { CHECK(audio.SetRelativeLocation(Half)); }));
    CHECK(math::IsNearlyEqual(rig.Speak(Friend, 200, 12, 2), FrontLevel * 0.5f, Tolerance));

    // 들리지 않는 거리에서도 흐르고, 말하는 중에 다가오면 들린다.
    (void)rig.Frames(130);
    CHECK(scene.On(character.audio, [](AudioComponent& audio) noexcept {
        CHECK(audio.SetRelativeLocation(Vec3d(50000.0, 0.0, 0.0)));
    }));
    for (uint16 frame = 0; frame < 12; ++frame) {
        CHECK(rig.Submit(Friend, static_cast<uint16>(400 + frame), 3));
        CHECK(rig.Frames(2) < 0.01f);
    }

    CHECK(scene.On(character.audio,
                   [](AudioComponent& audio) noexcept { CHECK(audio.SetRelativeLocation(Near)); }));
    float peak = 0.0f;
    for (uint16 frame = 12; frame < 24; ++frame) {
        CHECK(rig.Submit(Friend, static_cast<uint16>(400 + frame), 3));
        peak = math::Max(peak, rig.Frames(2));
    }

    CHECK(math::IsNearlyEqual(peak, FrontLevel, Tolerance));

    // 2D로 내는 설정은 자리를 쓰지 않는다.
    (void)rig.Frames(130);
    CHECK(scene.On(character.audio, [](AudioComponent& audio) noexcept {
        audio.allowSpatialization = false;
        CHECK(audio.SetRelativeLocation(Half));
    }));
    CHECK(math::IsNearlyEqual(rig.Speak(Friend, 600, 12, 4), FlatLevel, Tolerance));
}

TEST(EngineVoiceTalker_LosingThePlaceEndsTheTalk) {
    Rig rig;
    REQUIRE(rig.ready);
    Scene scene(rig);
    REQUIRE(scene.world != nullptr);
    const Character character = scene.Spawn(Half, Friend);
    uint16 frame = 0;
    for (; frame < 12; ++frame) {
        CHECK(rig.Submit(Friend, frame, 1));
        (void)rig.Frames(2);
    }

    CHECK(scene.world->DestroyActor(character.actor));
    (void)rig.Frames(4);
    // 같은 말은 2D로 바뀌지 않는다.
    float peak = 0.0f;
    for (; frame < 30; ++frame) {
        CHECK(rig.Submit(Friend, frame, 1, frame == 29));
        peak = math::Max(peak, rig.Frames(2));
    }

    CHECK(peak < 0.01f);
    CHECK(rig.voice->Stats().unheard > 0);
    // 다음 말은 voice.unplaced의 기본대로 2D다.
    CHECK(math::IsNearlyEqual(rig.Speak(Friend, 40, 12, 2), FlatLevel, Tolerance));
}

TEST(EngineVoiceTalker_NewPlaceContinuesTheTalk) {
    Rig rig;
    REQUIRE(rig.ready);
    Scene scene(rig);
    REQUIRE(scene.world != nullptr);
    const Character first = scene.Spawn(Half, Friend);
    uint16 frame = 0;
    for (; frame < 12; ++frame) {
        CHECK(rig.Submit(Friend, frame, 1));
        (void)rig.Frames(2);
    }

    // 리스폰: 새 캐릭터가 이어받고, 옛 캐릭터가 나중에 사라져도 그대로다.
    const Character second = scene.Spawn(Near, Friend);
    (void)second;
    (void)rig.Frames(4);
    CHECK(scene.world->DestroyActor(first.actor));
    float peak = 0.0f;
    for (; frame < 36; ++frame) {
        CHECK(rig.Submit(Friend, frame, 1, frame == 35));
        peak = math::Max(peak, rig.Frames(2));
    }

    CHECK(math::IsNearlyEqual(peak, FrontLevel, Tolerance));
    (void)rig.Frames(130);
    CHECK(math::IsNearlyEqual(rig.Speak(Friend, 100, 12, 2), FrontLevel, Tolerance));
}

TEST(EngineVoiceTalker_PlacesOnlyWhileEnabled) {
    Rig rig;
    REQUIRE(rig.ready);
    Scene scene(rig);
    REQUIRE(scene.world != nullptr);
    const Character character = scene.Spawn(Near, 0);
    scene.SetEnabled(character, false);
    (void)rig.Frame();
    scene.SetTalker(character, Friend);
    CHECK(math::IsNearlyEqual(rig.Speak(Friend, 0, 12, 1), FlatLevel, Tolerance));
    (void)rig.Frames(130);

    scene.SetEnabled(character, true);
    (void)rig.Frame();
    CHECK(math::IsNearlyEqual(rig.Speak(Friend, 100, 12, 2), FrontLevel, Tolerance));
    (void)rig.Frames(130);

    // 끄면 자리를 내린다. 꺼진 채 정하고 파괴해도 남는 것이 없다.
    scene.SetEnabled(character, false);
    (void)rig.Frame();
    CHECK(math::IsNearlyEqual(rig.Speak(Friend, 200, 12, 3), FlatLevel, Tolerance));
    (void)rig.Frames(130);
    scene.SetTalker(character, Stranger);
    CHECK(scene.world->DestroyActor(character.actor));
    (void)rig.Frames(2);
    CHECK(math::IsNearlyEqual(rig.Speak(Stranger, 0, 12, 1), FlatLevel, Tolerance));
}

TEST(EngineVoiceTalker_OutlivesTheWorld) {
    Rig rig;
    REQUIRE(rig.ready);
    {
        Scene scene(rig);
        REQUIRE(scene.world != nullptr);
        (void)scene.Spawn(Near, Friend);
        for (uint16 frame = 0; frame < 8; ++frame) {
            CHECK(rig.Submit(Friend, frame, 1));
            (void)rig.Frames(2);
        }

        CHECK(rig.engine.DestroyWorld(scene.world));
    }

    CHECK(rig.Submit(Friend, 8, 1, true));
    (void)rig.Frames(130);
    CHECK(math::IsNearlyEqual(rig.Speak(Friend, 100, 12, 2), FlatLevel, Tolerance));
}

TEST(EngineVoiceTalker_KeepsApartFromTheComponentSound) {
    Rig rig;
    REQUIRE(rig.ready);
    Scene scene(rig);
    REQUIRE(scene.world != nullptr);
    const Character character = scene.Spawn(Near, Friend);
    // 컴포넌트 볼륨과 사람 볼륨이 함께 곱해진다.
    CHECK(scene.On(character.audio, [&](AudioComponent& audio) noexcept {
        audio.volumeMultiplier = 0.5f;
        CHECK(audio.SetSound(
            MakeSound(rig.allocator, MakeConstantPcm(rig.allocator, 0.0f, TestRate), true)));
        CHECK(audio.Play());
    }));
    CHECK(rig.voice->SetTalkerVolume(Friend, 1.5f));
    uint16 frame = 0;
    for (; frame < 12; ++frame) {
        CHECK(rig.Submit(Friend, frame, 1));
        (void)rig.Frames(2);
    }

    CHECK(scene.On(character.audio, [](AudioComponent& audio) noexcept { audio.Stop(); }));
    (void)rig.Frames(4);
    float peak = 0.0f;
    for (; frame < 24; ++frame) {
        CHECK(rig.Submit(Friend, frame, 1));
        peak = math::Max(peak, rig.Frames(2));
    }

    CHECK(math::IsNearlyEqual(peak, FrontLevel * 0.75f, Tolerance));
    CHECK(rig.voice->SetTalkerVolume(Friend, 0.5f));
    (void)rig.Frames(6);
    peak = 0.0f;
    for (; frame < 32; ++frame) {
        CHECK(rig.Submit(Friend, frame, 1));
        peak = math::Max(peak, rig.Frames(2));
    }

    CHECK(math::IsNearlyEqual(peak, FrontLevel * 0.25f, Tolerance));
}

TEST(EngineVoiceTalker_MissingAudioComponentIsUnplaced) {
    Rig rig;
    REQUIRE(rig.ready);
    Scene scene(rig);
    REQUIRE(scene.world != nullptr);
    (void)scene.Spawn(Near, Friend, false);
    CHECK(math::IsNearlyEqual(rig.Speak(Friend, 0, 12, 1), FlatLevel, Tolerance));
}

TEST(EngineVoiceTalker_TalksWhileTheGameIsPaused) {
    Rig rig;
    REQUIRE(rig.ready);
    Scene scene(rig);
    REQUIRE(scene.world != nullptr);
    (void)scene.Spawn(Near, Friend);
    scene.world->SetPaused(true);
    (void)rig.Frames(2);
    CHECK(math::IsNearlyEqual(rig.Speak(Friend, 0, 12, 1), FrontLevel, Tolerance));
}

TEST(EngineVoiceTalker_MovingAMutedTalkerStaysSilent) {
    Rig rig;
    REQUIRE(rig.ready);
    Scene scene(rig);
    REQUIRE(scene.world != nullptr);
    CHECK(rig.Submit(Friend, 0, 1));
    (void)rig.Frames(2);
    CHECK(rig.voice->SetTalkerMuted(Friend, true));
    (void)scene.Spawn(Near, Friend);
    CHECK(rig.Speak(Friend, 1, 8, 1) < 0.01f);
    (void)rig.Frames(20);
    CHECK(rig.audio->ControlStats().activeVoices == 0);
}

TEST(EngineVoiceTalker_EventsComeInPairs) {
    Rig rig;
    REQUIRE(rig.ready);
    Scene scene(rig);
    REQUIRE(scene.world != nullptr);
    uint32 started = 0;
    uint32 ended = 0;
    const auto listen = [&](const Character& character) noexcept {
        CHECK(scene.world->With<VoiceTalkerComponent>(
            character.voice, [&](VoiceTalkerComponent& voice) noexcept {
                CHECK(voice.talkingStarted.TryAddLambda([&started]() noexcept { ++started; }));
                CHECK(voice.talkingEnded.TryAddLambda([&ended]() noexcept { ++ended; }));
            }));
    };
    const Character first = scene.Spawn(Near, Friend);
    listen(first);
    CHECK(rig.Submit(Friend, 0, 1));
    (void)rig.Frames(2);
    CHECK(started == 1);
    CHECK(ended == 0);
    // 다른 컴포넌트가 가져가면 앞의 것이 끝난다. 나중에 들은 것은 시작을 받는다.
    const Character second = scene.Spawn(Near, 0);
    listen(second);
    scene.SetTalker(second, Friend);
    CHECK(started == 2);
    CHECK(ended == 1);
    // 말하는 중에 대상을 비우면 끝난다.
    scene.SetTalker(second, 0);
    CHECK(ended == 2);
    (void)rig.Frames(60);
    CHECK(started == 2);
    CHECK(ended == 2);
}

TEST(EngineVoiceTalker_SilentSettingHidesUnplacedVoices) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterEngineAudioSettings(context));
    REQUIRE(
        context.AddAssignment(config::ConfigLayer::Session, "test", "voice.unplaced", "silent"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    Rig rig(audio::AudioCapturePermission::Granted, true, &context);
    REQUIRE(rig.ready);
    Scene scene(rig);
    REQUIRE(scene.world != nullptr);
    CHECK(rig.Speak(Friend, 0, 12, 1) == 0.0f);
    CHECK(rig.voice->IsTalkerTalking(Friend) || rig.voice->Stats().unheard > 0);
    (void)rig.Frames(130);
    (void)scene.Spawn(Near, Friend);
    CHECK(math::IsNearlyEqual(rig.Speak(Friend, 100, 12, 2), FrontLevel, Tolerance));
    // 자리를 빌릴 AudioComponent가 없는 캐릭터도 자리가 없는 사람이다.
    (void)rig.Frames(130);
    (void)scene.Spawn(Near, Stranger, false);
    CHECK(rig.Speak(Stranger, 0, 12, 1) == 0.0f);
}

// 끝 알림을 받은 쪽이 컴포넌트를 끄면 새 대상의 자리를 올리지 않는다.
TEST(EngineVoiceTalker_ListenerMayDisableTheComponent) {
    Rig rig;
    REQUIRE(rig.ready);
    Scene scene(rig);
    REQUIRE(scene.world != nullptr);
    const Character character = scene.Spawn(Near, Friend);
    CHECK(scene.world->With<VoiceTalkerComponent>(
        character.voice, [&](VoiceTalkerComponent& voice) noexcept {
            CHECK(voice.talkingEnded.TryAddLambda(
                [&]() noexcept { scene.SetEnabled(character, false); }));
        }));
    CHECK(rig.Submit(Friend, 0, 1));
    (void)rig.Frames(2);
    scene.SetTalker(character, Stranger);
    (void)rig.Frames(2);
    CHECK(math::IsNearlyEqual(rig.Speak(Stranger, 0, 12, 1), FlatLevel, Tolerance));
}

TEST(EngineVoiceTalker_TagPicksTheAudioComponent) {
    Rig rig;
    REQUIRE(rig.ready);
    Scene scene(rig);
    REQUIRE(scene.world != nullptr);
    const auto mouth = rig.engine.Names().TryIntern("Mouth");
    REQUIRE(mouth);
    const Character character = scene.Spawn(Near, 0);
    const auto tagged = scene.world->AddComponent<AudioComponent>(character.actor);
    REQUIRE(tagged);
    CHECK(scene.On(tagged.Value(), [&](AudioComponent& audio) noexcept {
        audio.volumeMultiplier = 0.5f;
        audio.SetMobility(ComponentMobility::Movable);
        CHECK(audio.SetRelativeLocation(Near));
        CHECK(audio.AddTag(mouth.Value()));
    }));
    CHECK(scene.world->With<VoiceTalkerComponent>(character.voice,
                                                  [&](VoiceTalkerComponent& voice) noexcept {
                                                      voice.audioComponentTag = mouth.Value();
                                                      voice.SetTalker(Friend);
                                                  }));
    (void)rig.Frames(2);
    // 같은 자리에서 볼륨이 절반인 것을 골랐다.
    CHECK(math::IsNearlyEqual(rig.Speak(Friend, 0, 12, 1), FrontLevel * 0.5f, Tolerance));
    (void)rig.Frames(130);

    // 그것만 사라지면 자리가 없는 사람이다.
    CHECK(scene.world->DestroyComponent(tagged.Value()));
    (void)rig.Frames(2);
    CHECK(math::IsNearlyEqual(rig.Speak(Friend, 100, 12, 2), FlatLevel, Tolerance));
}

TEST(EngineVoiceTalker_ListenerMayDestroyTheCharacter) {
    Rig rig;
    REQUIRE(rig.ready);
    Scene scene(rig);
    REQUIRE(scene.world != nullptr);
    const Character character = scene.Spawn(Near, Friend);
    uint32 started = 0;
    CHECK(scene.world->With<VoiceTalkerComponent>(
        character.voice, [&](VoiceTalkerComponent& voice) noexcept {
            CHECK(voice.talkingStarted.TryAddLambda([&]() noexcept {
                ++started;
                CHECK(scene.world->DestroyActor(character.actor));
                rig.voice->ForgetTalker(Friend);
            }));
        }));
    for (uint16 frame = 0; frame < 8; ++frame) {
        CHECK(rig.Submit(Friend, frame, 1));
        (void)rig.Frames(2);
    }

    CHECK(started == 1);
    (void)rig.Frames(130);
    CHECK(math::IsNearlyEqual(rig.Speak(Friend, 100, 12, 2), FlatLevel, Tolerance));
}

TEST(EngineVoiceTalker_StolenVoiceStaysSilentUntilTheNextTalk) {
    Rig rig;
    REQUIRE(rig.ready);
    Scene scene(rig);
    REQUIRE(scene.world != nullptr);
    const Character first = scene.Spawn(Near, Friend);
    const Character second = scene.Spawn(Near, Stranger);
    SoundConcurrencyEntry entry;
    entry.key = 77;
    entry.settings.maxCount = 1;
    entry.settings.resolutionRule = SoundConcurrencyRule::StopOldest;
    const ObjectHandle places[] = {first.audio, second.audio};
    for (const ObjectHandle component : places) {
        CHECK(scene.On(component, [&](AudioComponent& audio) noexcept {
            CHECK(audio.SetConcurrency(Span<const SoundConcurrencyEntry>(&entry, 1)));
        }));
    }

    uint16 frame = 0;
    for (; frame < 10; ++frame) {
        CHECK(rig.Submit(Friend, frame, 1));
        (void)rig.Frames(2);
    }

    // 뒤에 말한 사람이 자리를 빼앗는다. 앞의 사람은 1초가 지나도 되찾지 않는다.
    for (; frame < 90; ++frame) {
        CHECK(rig.Submit(Friend, frame, 1));
        CHECK(rig.Submit(Stranger, frame, 1));
        (void)rig.Frames(2);
    }

    CHECK(rig.audio->ControlStats().activeVoices == 1);
    CHECK(rig.voice->Stats().unheard > 60);
}

// 앞 말의 재생을 빼앗겼어도 다음 말은 들린다.
TEST(EngineVoiceTalker_StolenBetweenTalksDoesNotSilenceTheNextTalk) {
    Rig rig;
    REQUIRE(rig.ready);
    Scene scene(rig);
    REQUIRE(scene.world != nullptr);
    const Character first = scene.Spawn(Near, Friend);
    const Character second = scene.Spawn(Near, Stranger);
    SoundConcurrencyEntry entry;
    entry.key = 77;
    entry.settings.maxCount = 1;
    entry.settings.resolutionRule = SoundConcurrencyRule::StopOldest;
    const ObjectHandle places[] = {first.audio, second.audio};
    for (const ObjectHandle component : places) {
        CHECK(scene.On(component, [&](AudioComponent& audio) noexcept {
            CHECK(audio.SetConcurrency(Span<const SoundConcurrencyEntry>(&entry, 1)));
        }));
    }

    CHECK(rig.Speak(Friend, 0, 10, 1) > 0.1f);
    (void)rig.Frames(20);
    // 소리가 없는 말이 재생 자리만 빼앗는다.
    for (uint16 frame = 0; frame < 6; ++frame) {
        CHECK(rig.Submit(Stranger, frame, 1, frame == 5, 0.0f));
        (void)rig.Frames(2);
    }

    CHECK(math::IsNearlyEqual(rig.Speak(Friend, 60, 12, 2), FrontLevel, Tolerance));
}

TEST(EngineVoiceTalker_UnheardTalkersDoNotUseTheDecodingLimit) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterEngineAudioSettings(context));
    REQUIRE(
        context.AddAssignment(config::ConfigLayer::Session, "test", "voice.unplaced", "silent"));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", "voice.max_decoding", "1"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    Rig rig(audio::AudioCapturePermission::Granted, true, &context);
    REQUIRE(rig.ready);
    Scene scene(rig);
    REQUIRE(scene.world != nullptr);
    const Character character = scene.Spawn(Near, Friend);
    float peak = 0.0f;
    for (uint16 frame = 0; frame < 12; ++frame) {
        CHECK(rig.Submit(Stranger, frame, 1));
        CHECK(rig.Submit(Friend, frame, 1));
        peak = math::Max(peak, rig.Frames(2));
    }

    CHECK(math::IsNearlyEqual(peak, FrontLevel, Tolerance));
    // 말하는 중에 자리를 잃은 사람도 푸는 자리를 내놓는다.
    CHECK(scene.world->DestroyActor(character.actor));
    (void)rig.Frames(2);
    (void)rig.Submit(Friend, 12, 1);
    (void)scene.Spawn(Near, Stranger);
    peak = 0.0f;
    for (uint16 frame = 13; frame < 25; ++frame) {
        CHECK(rig.Submit(Friend, frame, 1));
        CHECK(rig.Submit(Stranger, frame, 1));
        peak = math::Max(peak, rig.Frames(2));
    }

    CHECK(math::IsNearlyEqual(peak, FrontLevel, Tolerance));
    CHECK(rig.voice->Stats().refused == 0);
}

// 사람이 지워진 바로 뒤에 자리를 빼앗겨도 앞의 컴포넌트는 끝을 받는다.
TEST(EngineVoiceTalker_ForgottenTalkerStillEndsForTheLoser) {
    Rig rig;
    REQUIRE(rig.ready);
    Scene scene(rig);
    REQUIRE(scene.world != nullptr);
    const Character first = scene.Spawn(Near, Friend);
    uint32 ended = 0;
    CHECK(scene.world->With<VoiceTalkerComponent>(
        first.voice, [&](VoiceTalkerComponent& voice) noexcept {
            CHECK(voice.talkingEnded.TryAddLambda([&ended]() noexcept { ++ended; }));
        }));
    CHECK(rig.Submit(Friend, 0, 1));
    (void)rig.Frames(2);
    rig.voice->ForgetTalker(Friend);
    (void)scene.Spawn(Near, Friend);
    (void)rig.Frames(2);
    CHECK(ended == 1);
}

// 자리를 잃은 말의 늦은 묶음은 끝 묶음 뒤에 와도 들리지 않는다.
TEST(EngineVoiceTalker_LatePacketDoesNotReviveTheLostTalk) {
    Rig rig;
    REQUIRE(rig.ready);
    Scene scene(rig);
    REQUIRE(scene.world != nullptr);
    const Character character = scene.Spawn(Near, Friend);
    for (uint16 frame = 0; frame < 10; ++frame) {
        CHECK(rig.Submit(Friend, frame, 1));
        (void)rig.Frames(2);
    }

    CHECK(scene.world->DestroyActor(character.actor));
    (void)rig.Frames(60);
    CHECK(rig.Submit(Friend, 20, 1, true));
    CHECK(rig.Submit(Friend, 19, 1));
    CHECK(rig.Frames(40) < 0.01f);
}

// World가 끝나며 만든 Actor의 자리도 World와 함께 사라진다.
TEST(EngineVoiceTalker_PlaceMadeWhileTheWorldEndsIsRemoved) {
    Rig rig;
    REQUIRE(rig.ready);
    Scene scene(rig, true);
    REQUIRE(scene.world != nullptr);
    CHECK(rig.engine.DestroyWorld(scene.world));
    StringBuilder<> text(rig.allocator);
    CHECK(rig.voice->Describe(text));
    CHECK(text.View().Contains("placed=0"));
    CHECK(math::IsNearlyEqual(rig.Speak(Friend, 0, 12, 1), FlatLevel, Tolerance));
}

} // namespace voice_talker_component_tests_file
