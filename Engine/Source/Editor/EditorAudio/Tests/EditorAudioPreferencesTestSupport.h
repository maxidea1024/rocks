#pragma once

#include <Base/Compiler.h>
#include <Config/ConfigContext.h>
#include <Config/ConfigLoader.h>
#include <Core/FileRead.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <EditorAudio/AudioInspectorUserSettings.generated.h>
#include <EditorAudio/SoundGraphEditorUserSettings.generated.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <TestSupport/Test.h>

#if ROCKS_WITH_EDITOR_DATA

// EditorAudio의 사용자 설정 시험이 함께 쓰는 설정 문맥이다.
namespace rocks::editor_audio_preferences_test {

inline constexpr uint32 PreferencesRegistryTag = 0x53475056;
inline constexpr StringView PreferencesProjectName = "Game";

// EditorAudio 모듈의 타입을 등록한다.
Result<void> RegisterEditorAudioTypes(ModuleRegistration& modules) noexcept;

// EditorAudio의 설정을 등록한 config 문맥이다. 사용자 폴더는 현재 폴더 아래고 끝나면 지운다.
struct PreferencesConfig {
    explicit PreferencesConfig(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          objects(allocator, types, {PreferencesRegistryTag, 1}, OptionsOf(names)),
          root(allocator) {
        made = root.TryAppendFormat("rocks-editor-audio-preferences-{}",
                                    static_cast<uint64>(platform::CurrentProcessId())) &&
               platform::MakeDirectoryTree(platform::PhysicalFileSystem(), root.View().Data(),
                                           root.View().ByteCount());
        REQUIRE(made && names.Initialize());
        REQUIRE(RegisterEditorAudioTypes(registration));
        Reopen();
    }

    // 문맥을 새로 만들어 저장한 사용자 파일을 다시 읽는다.
    void Reopen() noexcept {
        config = nullptr;
        config::ConfigContextOptions options;
        options.mode = config::ConfigMode::Standard;
        options.projectName = PreferencesProjectName;
        options.userDataDir = root.View();
        Allocator& allocator = objects.ObjectAllocator();
        auto context =
            UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects, options);
        REQUIRE(context);
        config = Move(context.Value());
        REQUIRE(config->Initialize());
        REQUIRE(config->RegisterSettings<editor::SoundGraphEditorUserSettings>());
        REQUIRE(config->RegisterSettings<editor::AudioInspectorUserSettings>());
        REQUIRE(config::LoadConfigFiles(*config, platform::PhysicalFileSystem()));
        REQUIRE(config->Sync());
    }

    ~PreferencesConfig() noexcept {
        config = nullptr;
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(registration.Unregister());
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
        if (made) {
            CHECK(platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root.View().Data(),
                                                root.View().ByteCount()));
        }
    }

    // 저장한 Editor.json에 text가 있는지다.
    bool IsSaved(StringView text) noexcept {
        Allocator& allocator = objects.ObjectAllocator();
        StringBuilder<> path(allocator);
        Array<uint8> bytes(allocator);
        bool existed = false;
        return path.TryAppendFormat("{}/{}/Config/Editor.json", root.View(),
                                    PreferencesProjectName) &&
               ReadWholeFile(platform::PhysicalFileSystem(), path.View(), uint64{1} << 20, bytes,
                             existed) &&
               existed &&
               StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()).Contains(text);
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
    StringBuilder<> root;
    UniquePtr<config::ConfigContext> config;
    bool made = false;
};

} // namespace rocks::editor_audio_preferences_test

#endif // ROCKS_WITH_EDITOR_DATA
