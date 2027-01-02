#pragma once

#include <Config/ConfigContext.h>
#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Navigation/NavigationBuildUserSettings.generated.h>
#include <EditorBackend/Tryout/TryoutPlaySettings.generated.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// 셸 사용자 설정의 읽고 쓰기 시험이 함께 쓰는 설정 문맥이다.
namespace rocks::shell_preferences_test {

inline constexpr StringView PreferencesProjectName = "Game";
inline constexpr uint64 PreferencesFileBytes = uint64{1} << 20;
inline constexpr uint32 PreferencesRegistryTag = 0x54505246;

inline RegistryOptions PreferencesRegistryOptions(NamePool& pool) noexcept {
    RegistryOptions options;
    options.names = &pool;
    return options;
}

// EditorBackend의 리플렉션 타입을 등록한다.
Result<void> RegisterPreferencesTypes(ModuleRegistration& modules) noexcept;

// 현재 폴더 아래 임시 폴더에 엔진·프로젝트·사용자 폴더를 둔 설정 문맥이다. 끝나면 지운다.
struct PreferencesFixture {
    // tag는 폴더 이름에 든다. 함께 도는 시험과 겹치지 않게 시험마다 다르게 준다.
    explicit PreferencesFixture(const char* tag) noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          objects(allocator, types, {PreferencesRegistryTag, 1}, PreferencesRegistryOptions(names)),
          engine(allocator), project(allocator), user(allocator) {
        const int count = snprintf(root, sizeof(root), "rocks-shell-preferences-%s-%u", tag,
                                   static_cast<unsigned>(platform::CurrentProcessId()));
        rootBytes = count > 0 ? static_cast<usize>(count) : 0;
        made = rootBytes != 0 && rootBytes < sizeof(root) &&
               platform::MakeDirectoryTree(platform::PhysicalFileSystem(), root, rootBytes);
        REQUIRE(made);
        REQUIRE(engine.TryAppendFormat("{}/Engine", Root()));
        REQUIRE(project.TryAppendFormat("{}/Game", Root()));
        REQUIRE(user.TryAppendFormat("{}/User", Root()));
        REQUIRE(names.Initialize());
        REQUIRE(RegisterPreferencesTypes(registration));
        config::ConfigContextOptions options;
        options.mode = config::ConfigMode::Standard;
        options.engineDir = engine.View();
        options.projectDir = project.View();
        options.projectName = PreferencesProjectName;
        options.userDataDir = user.View();
        auto context =
            UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects, options);
        REQUIRE(context);
        config = Move(context.Value());
        REQUIRE(config->Initialize());
        REQUIRE(config->RegisterConsoleRegion(editor::TryoutSettingRegion));
        REQUIRE(config->RegisterSettings<editor::TryoutPlaySettings>());
        REQUIRE(config->RegisterSettings<editor::NavigationBuildUserSettings>());
        REQUIRE(config->Sync());
    }

    ~PreferencesFixture() noexcept {
        config = nullptr;
        REQUIRE(objects.Shutdown(objects.OwnerAccess()));
        CHECK(registration.Unregister());
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
        if (made) {
            CHECK(platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root, rootBytes));
        }
    }

    StringView Root() const noexcept {
        return StringView(root, rootBytes);
    }

    // 사용자 층 Editor 파일에 fragment가 있는지다(파일이 없으면 거짓).
    bool SavedContains(StringView fragment) noexcept {
        StringBuilder<> path(allocator);
        Array<uint8> bytes(allocator);
        bool existed = false;
        if (!path.TryAppendFormat("{}/{}/Config/Editor.json", user.View(),
                                  PreferencesProjectName) ||
            !ReadWholeFile(platform::PhysicalFileSystem(), path.View(), PreferencesFileBytes, bytes,
                           existed)) {
            return false;
        }

        return existed && StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size())
                              .Contains(fragment);
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    ObjectRegistry objects;
    char root[96] = {};
    usize rootBytes = 0;
    bool made = false;
    StringBuilder<> engine;
    StringBuilder<> project;
    StringBuilder<> user;
    UniquePtr<config::ConfigContext> config;
};

} // namespace rocks::shell_preferences_test
