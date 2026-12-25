#include "../Private/Outliner/OutlinerPreferences.h"

#include <Config/ConfigContext.h>
#include <Config/UserConfig.h>
#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <LevelEditor/LevelEditor.module.generated.h>
#include <LevelEditor/OutlinerUserSettings.generated.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// Outliner 사용자 설정 시험이다(Docs/Design/RocksStrata 46.6절): 붙지 않으면 자기 값, 붙으면 사용자
// 층에 써서 저장하고, 떼면 마지막 값을 자기 값으로 갖는다.
namespace outliner_preferences_tests_file {

using namespace rocks;
using editor::OutlinerPreferences;
using editor::OutlinerUserSettings;

namespace {

// 시험 프로젝트 이름이다(사용자 층 폴더 `<User>/<이름>/Config`).
constexpr StringView PreferencesProjectName = "Game";
// 시험 파일 읽기 상한이다.
constexpr uint64 PreferencesFileBytes = uint64{1} << 20;
// 시험 Registry 식별자다.
constexpr uint32 PreferencesRegistryTag = 0x4F4C5052;

RegistryOptions PreferencesRegistryOptions(NamePool& pool) noexcept {
    RegistryOptions options;
    options.names = &pool;
    return options;
}

// 시험 문맥이다(현재 폴더 아래 `rocks-outliner-preferences-<tag>-<pid>`에 엔진·프로젝트·사용자
// 폴더를 두고 끝나면 지운다). 소멸 순서: 문맥 → Registry → 등록 → pool → 형식.
struct PreferencesFixture {
    explicit PreferencesFixture(const char* tag) noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          objects(allocator, types, {PreferencesRegistryTag, 1}, PreferencesRegistryOptions(names)),
          engine(allocator), project(allocator), user(allocator) {
        const int count = snprintf(root, sizeof(root), "rocks-outliner-preferences-%s-%u", tag,
                                   static_cast<unsigned>(platform::CurrentProcessId()));
        rootBytes = count > 0 ? static_cast<usize>(count) : 0;
        made = rootBytes != 0 && rootBytes < sizeof(root) &&
               platform::MakeDirectoryTree(platform::PhysicalFileSystem(), root, rootBytes);
        REQUIRE(made);
        REQUIRE(engine.TryAppendFormat("{}/Engine", Root()));
        REQUIRE(project.TryAppendFormat("{}/Game", Root()));
        REQUIRE(user.TryAppendFormat("{}/User", Root()));

        REQUIRE(names.Initialize());
        REQUIRE(generated::LevelEditor::RegisterModuleTypes(registration));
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
        REQUIRE(config->RegisterSettings<OutlinerUserSettings>());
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

    // 사용자 층 Editor 파일 글자다(없으면 빈 글자, existed는 거짓).
    String UserEditorFile(bool& existed) noexcept {
        StringBuilder<> path(allocator);
        String text(allocator);
        Array<uint8> bytes(allocator);
        existed = false;
        if (!path.TryAppendFormat("{}/{}/Config/Editor.json", user.View(),
                                  PreferencesProjectName) ||
            !ReadWholeFile(platform::PhysicalFileSystem(), path.View(), PreferencesFileBytes, bytes,
                           existed)) {
            return text;
        }

        CHECK(
            text.TryAssign(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size())));
        return text;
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

} // namespace

TEST(OutlinerPreferences_Detached) {
    OutlinerPreferences preferences;
    CHECK(!preferences.Values().hideEmptyFolders);
    REQUIRE(preferences.SetHideEmptyFolders(true));
    CHECK(preferences.Values().hideEmptyFolders);
}

TEST(OutlinerPreferences_SavesToTheUserLayer) {
    PreferencesFixture fixture("save");
    OutlinerPreferences preferences;
    REQUIRE(preferences.Attach(*fixture.config, platform::PhysicalFileSystem()));

    // 같은 값은 쓰지 않는다.
    bool existed = false;
    REQUIRE(preferences.SetHideEmptyFolders(false));
    (void)fixture.UserEditorFile(existed);
    CHECK(!existed);

    REQUIRE(preferences.SetHideEmptyFolders(true));
    CHECK(fixture.config->Get<OutlinerUserSettings>().hideEmptyFolders);
    const String saved = fixture.UserEditorFile(existed);
    CHECK(existed);
    CHECK(saved.View().Contains("\"Outliner\""));
    CHECK(saved.View().Contains("hideEmptyFolders"));

    preferences.Detach();
    CHECK(preferences.Values().hideEmptyFolders);
}

} // namespace outliner_preferences_tests_file
