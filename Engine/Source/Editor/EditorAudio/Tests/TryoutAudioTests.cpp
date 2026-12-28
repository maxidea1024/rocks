#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../../Runtime/EngineAudio/Tests/AudioEngineTestSupport.h"
#include "../../EditorBackend/Tests/TryoutSessionTestSupport.h"
#include "../Private/TryoutAudio.h"
#include "EditorControlMixesTestSupport.h"

#include <AudioAssets/SoundSubtitles.h>
#include <Config/ConfigContext.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/EditorBackend.module.generated.h>
#include <EditorBackend/Tryout/TryoutPlaySettings.generated.h>
#include <EditorBackend/Tryout/TryoutPlaySettings.h>
#include <EditorBackend/Tryout/TryoutSession.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <EngineAudio/SubtitleWorldSubsystem.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/World.h>

// Tryout 게임 소리 시험이다(Docs/Design/AudioSystem 3.60c.3절): 등록하면 오디오 Subsystem이 확장에
// 있고, 세션 시작 알림에서 enableGameSound와 앞 앱 상태를 그 엔진에 걸고, 끝 알림에서 포인터를
// 버린다. 장치는 Null Manual이라 시간을 기다리지 않는다.
namespace tryout_audio_tests_file {

using namespace rocks;
using namespace rocks::engine_audio_test;
using editor::ShellExtensions;
using editor::TryoutAudio;

constexpr ContextId PreferencesContext{0x5452594f5554ull, 1};

// TryoutPlaySettings를 등록한 설정 문맥이다. 소멸 순서: 문맥 → Registry → 등록 → pool → 형식.
struct PreferencesConfig {
    explicit PreferencesConfig(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          objects(allocator, types, PreferencesContext, OptionsOf(names)) {
        REQUIRE(names.Initialize());
        REQUIRE(generated::EditorBackend::RegisterModuleTypes(registration));
        auto made = UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects,
                                                              config::ConfigContextOptions{});
        REQUIRE(made);
        config = Move(made.Value());
        REQUIRE(config->Initialize());
        REQUIRE(config->RegisterConsoleRegion(editor::TryoutSettingRegion));
        REQUIRE(config->RegisterSettings<editor::TryoutPlaySettings>());
        REQUIRE(config->Sync());
    }

    ~PreferencesConfig() noexcept {
        config = nullptr;
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(registration.Unregister());
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
    }

    static RegistryOptions OptionsOf(NamePool& pool) noexcept {
        RegistryOptions options;
        options.names = &pool;
        return options;
    }

    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    ObjectRegistry objects;
    UniquePtr<config::ConfigContext> config;
};

// 셸 대신 등록부의 확장 알림을 부른다.
void Notify(const ShellExtensions& extensions, Engine& engine, bool started) noexcept {
    REQUIRE(extensions.TryoutExtensionCount() == 1);
    const SharedPtr<const editor::TryoutExtension> extension =
        extensions.FindTryoutExtension(extensions.TryoutExtensionHandleAt(0));
    REQUIRE(extension);
    (started ? extension->started : extension->ending).Execute(engine);
}

TEST(EditorAudio_TryoutAudioRegisters) {
    SystemAllocator allocator;
    ShellExtensions extensions(allocator);
    TryoutAudio tryout;
    REQUIRE(tryout.Register(extensions, {}));
    const SharedPtr<const editor::TryoutExtension> extension =
        extensions.FindTryoutExtension(extensions.TryoutExtensionHandleAt(0));
    REQUIRE(extension);
    CHECK(extension->subsystem.key == AudioEngineSubsystemType().key);
    CHECK(tryout.Register(extensions, {}).Error() == ErrorCode::AlreadyExists);
    TryoutAudio other;
    CHECK(other.Register(extensions, {}).Error() == ErrorCode::AlreadyExists);
    other.Release();
    CHECK(extensions.TryoutExtensionCount() == 1);

    tryout.Release();
    tryout.Release();
    CHECK(extensions.TryoutExtensionCount() == 0);
    REQUIRE(other.Register(extensions, {}));
}

// 설정이 없으면 소리가 나고, 끄면 다음 세션부터 나지 않는다. 앞 앱 상태는 세션 앞에서 정한 것도
// 걸린다.
TEST(EditorAudio_TryoutAudioAppliesPreferences) {
    SystemAllocator allocator;
    PreferencesConfig settings(allocator);
    config::ConfigContext& context = *settings.config;
    AudioEngine session(DeterministicOptions(true));
    REQUIRE(session.initialized);
    ShellExtensions extensions(session.allocator);
    TryoutAudio tryout;
    REQUIRE(tryout.Register(extensions, {}));

    Notify(extensions, session.engine, true);
    CHECK(tryout.Audio() == session.audio);
    CHECK(session.audio->TransientMasterVolume() == 1.0f);
    Notify(extensions, session.engine, false);
    CHECK(tryout.Audio() == nullptr);
    tryout.SetForeground(false);

    extensions.AttachEngineContext({.settings = &context});
    Notify(extensions, session.engine, true);
    CHECK(session.audio->TransientMasterVolume() == 1.0f);
    const SharedPtr<const SoundPcm> pcm = MakeConstantPcm(session.allocator, 0.5f, 480);
    REQUIRE(session.audio->Play2D(MakeSound(session.allocator, pcm, true)));
    Array<float> chunk(session.allocator);
    REQUIRE(chunk.TryResize(PumpFrames * 2 * 4));
    const auto peak = [&]() noexcept {
        session.audio->Device()->NullOutput()->CaptureTo(Span<float>(chunk.Data(), chunk.Size()));
        CHECK(session.Frames(4));
        return MaxAbs(Span<const float>(chunk.Data(), chunk.Size()));
    };
    CHECK(peak() == 0.0f);
    tryout.SetForeground(true);
    CHECK(peak() > 0.0f);
    Notify(extensions, session.engine, false);

    REQUIRE(context.AddAssignment(config::ConfigLayer::Console, "test",
                                  "Editor.Tryout.enableGameSound", "false"));
    REQUIRE(context.Sync());
    CHECK(session.audio->TransientMasterVolume() == 1.0f);
    Notify(extensions, session.engine, true);
    CHECK(session.audio->TransientMasterVolume() == 0.0f);
    extensions.AttachEngineContext({});
}

// Solo Audio in First Player를 켜면 둘째 게임부터는 소리가 나지 않는다. 음량을 바꿔도 그렇다.
TEST(EditorAudio_TryoutAudioSolosTheFirstPlayer) {
    SystemAllocator allocator;
    PreferencesConfig settings(allocator);
    const HostOptionsScope host(DeterministicOptions(true));
    REQUIRE(host.Registered());
    ShellExtensions extensions(allocator);
    extensions.AttachEngineContext({.settings = settings.config.Get()});
    TryoutAudio tryout;
    REQUIRE(tryout.Register(extensions, {}));
    control_mix_test::TestTryout games(allocator);
    extensions.AttachTryout(&games);

    REQUIRE(settings.config->AddAssignment(config::ConfigLayer::Console, "test",
                                           "Editor.Tryout.soloAudioInFirstPlayer", "true"));
    REQUIRE(settings.config->Sync());
    CHECK(tryout.AnyAudio() == nullptr);
    REQUIRE(games.Start(extensions) && games.StartSecond(extensions));
    CHECK(tryout.AnyAudio() == games.Audio());
    CHECK(games.Audio()->TransientMasterVolume() == 1.0f);
    CHECK(games.SecondAudio()->TransientMasterVolume() == 0.0f);
    REQUIRE(tryout.SetVolume(0.5f, false));
    CHECK(games.Audio()->TransientMasterVolume() == 0.5f);
    CHECK(games.SecondAudio()->TransientMasterVolume() == 0.0f);
    REQUIRE(games.Stop(extensions));
    extensions.AttachTryout(nullptr);
    extensions.AttachEngineContext({});
}

// 대사 하나다. 반복하면 멈출 때까지 자막이 보인다.
SoundSourceRef SpokenLine(Allocator& allocator, StringView text, uint32 frames,
                          bool looping) noexcept {
    auto subtitles = SharedPtr<SoundSubtitles>::TryMake(allocator, allocator);
    SubtitleValue value;
    value.text = Text::FromValue(text);
    if (!subtitles || !subtitles.Value()->entries.TryPushBack(Move(value))) {
        return {};
    }

    SoundPlayable playable;
    playable.pcm = MakeConstantPcm(allocator, 0.2f, frames);
    playable.looping = looping;
    playable.subtitles = SharedPtr<const SoundSubtitles>(Move(subtitles.Value()));
    auto made = SoundSourceRef::TryCreate(allocator, playable);
    return made ? made.Value() : SoundSourceRef{};
}

// 실제 Tryout 세션의 World에는 오디오 모듈이 올린 자막 Subsystem이 있다. enableGameSound를 꺼서
// 아무 소리도 나지 않아도 대사의 자막은 제때 뜨고 지고, 자막이 떠 있을 때 멈춰도 세션이 끝난다.
TEST(EditorAudio_TryoutSessionShowsSubtitles) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    tryout_session_test::EditScene scene(env);
    REQUIRE(scene.ready);
    PreferencesConfig settings(env.allocator);
    REQUIRE(settings.config->AddAssignment(config::ConfigLayer::Console, "test",
                                           "Editor.Tryout.enableGameSound", "false"));
    REQUIRE(settings.config->Sync());
    const HostOptionsScope host(DeterministicOptions(true));
    REQUIRE(host.Registered());
    tryout_session_test::EngineGroupHold group;
    REQUIRE(group.held);
    ShellExtensions extensions(env.allocator);
    extensions.AttachEngineContext({.settings = settings.config.Get()});
    TryoutAudio tryout;
    REQUIRE(tryout.Register(extensions, {}));

    const EngineSubsystemType subsystems[] = {
        extensions.FindTryoutExtension(extensions.TryoutExtensionHandleAt(0))->subsystem};
    editor::TryoutStartArgs args = tryout_session_test::SessionArgs(1);
    args.subsystems = Span<const EngineSubsystemType>(subsystems);
    // 셸의 게임 시작 설정처럼 모듈이 올린 World Subsystem을 만든다.
    args.game.moduleSubsystems = true;
    TryoutLevelBody body(env.allocator);
    REQUIRE(scene.Copy(body));
    editor::TryoutSession session(env.allocator);
    REQUIRE(session.Start(Move(args), Move(body)));
    REQUIRE(session.GetEngine()->WorldCount() == 1);
    Notify(extensions, *session.GetEngine(), true);
    AudioEngineSubsystem* audio = tryout.Audio();
    World& world = *session.GetEngine()->WorldAt(0);
    auto* sounds = world.GetSubsystem<AudioWorldSubsystem>();
    const auto* subtitles = world.GetSubsystem<SubtitleWorldSubsystem>();
    REQUIRE(audio != nullptr && sounds != nullptr && subtitles != nullptr);
    const auto shows = [&](StringView text) noexcept {
        const ActiveSubtitle* visible = subtitles->Visible(SubtitleType::Subtitle);
        return visible != nullptr && visible->text.IsIdentical(Text::FromValue(text));
    };

    // 소리는 0.1초고, 뜨기에 넉넉한 프레임과 지기에 넉넉한 프레임을 돌린다.
    constexpr uint32 AppearFrames = 4;
    constexpr uint32 DisappearFrames = 40;
    Array<float> chunk(env.allocator);
    REQUIRE(chunk.TryResize(PumpFrames * 2 * AppearFrames));
    const auto frames = [&](uint32 count) noexcept {
        for (uint32 frame = 0; frame < count; ++frame) {
            CHECK(session.Step());
            PumpDevice(audio, PumpFrames);
        }
    };
    REQUIRE(sounds->Play2D(SpokenLine(env.allocator, "Who goes there?", TestRate / 10, false)));
    audio->Device()->NullOutput()->CaptureTo(Span<float>(chunk.Data(), chunk.Size()));
    frames(AppearFrames);
    CHECK(shows("Who goes there?"));
    // 장치가 실제로 다 받은 뒤의 0이다.
    CHECK(audio->Device()->NullOutput()->CapturedSamples() == chunk.Size());
    CHECK(MaxAbs(Span<const float>(chunk.Data(), chunk.Size())) == 0.0f);
    frames(DisappearFrames);
    CHECK(subtitles->Visible(SubtitleType::Subtitle) == nullptr);

    REQUIRE(sounds->Play2D(SpokenLine(env.allocator, "Still here", TestRate / 10, true)));
    frames(DisappearFrames);
    CHECK(shows("Still here"));

    Notify(extensions, *session.GetEngine(), false);
    session.RequestStop();
    REQUIRE(session.Step());
    CHECK(session.State() == editor::TryoutState::Stopped);
    extensions.AttachEngineContext({});
}

} // namespace tryout_audio_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
