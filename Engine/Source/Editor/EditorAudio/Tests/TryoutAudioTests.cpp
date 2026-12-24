#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../../Runtime/EngineAudio/Tests/AudioEngineTestSupport.h"
#include "../Private/TryoutAudio.h"

#include <Config/ConfigContext.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/EditorBackend.module.generated.h>
#include <EditorBackend/Tryout/TryoutPlaySettings.generated.h>
#include <EditorBackend/Tryout/TryoutPlaySettings.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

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

} // namespace tryout_audio_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
