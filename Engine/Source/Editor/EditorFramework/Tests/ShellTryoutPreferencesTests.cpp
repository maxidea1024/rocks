#include "../Private/Shell/ShellTryoutPreferences.h"

#include <Config/ConfigContext.h>
#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/EditorBackend.module.generated.h>
#include <EditorBackend/Tryout/TryoutPlaySettings.generated.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// 셸 Play 설정의 읽고 쓰기 시험이다(Docs/Design/RocksStrata 53.5c절): 저장할 곳이 없으면 메모리에
// 쥐고, 있으면 사용자 층 파일에 쓰며, 늘 가운데에 여는 설정이면 창의 크기와 자리를 적지 않는다.

namespace shell_tryout_preferences_tests_file {

using namespace rocks;
using editor::ShellTryoutPreferences;
using editor::TryoutPlayMode;
using editor::TryoutPlaySettings;
using editor::TryoutWindowPlacement;

namespace {

constexpr StringView TryoutProjectName = "Game";
constexpr uint64 TryoutFileBytes = uint64{1} << 20;
constexpr uint32 TryoutRegistryTag = 0x54505246;

RegistryOptions TryoutRegistryOptions(NamePool& pool) noexcept {
    RegistryOptions options;
    options.names = &pool;
    return options;
}

// 현재 폴더 아래 임시 폴더에 엔진·프로젝트·사용자 폴더를 둔 설정 문맥이다. 끝나면 지운다.
struct TryoutPreferencesFixture {
    explicit TryoutPreferencesFixture(const char* tag) noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          objects(allocator, types, {TryoutRegistryTag, 1}, TryoutRegistryOptions(names)),
          engine(allocator), project(allocator), user(allocator) {
        const int count = snprintf(root, sizeof(root), "rocks-tryout-preferences-%s-%u", tag,
                                   static_cast<unsigned>(platform::CurrentProcessId()));
        rootBytes = count > 0 ? static_cast<usize>(count) : 0;
        made = rootBytes != 0 && rootBytes < sizeof(root) &&
               platform::MakeDirectoryTree(platform::PhysicalFileSystem(), root, rootBytes);
        REQUIRE(made);
        REQUIRE(engine.TryAppendFormat("{}/Engine", Root()));
        REQUIRE(project.TryAppendFormat("{}/Game", Root()));
        REQUIRE(user.TryAppendFormat("{}/User", Root()));
        REQUIRE(names.Initialize());
        REQUIRE(generated::EditorBackend::RegisterModuleTypes(registration));
        config::ConfigContextOptions options;
        options.mode = config::ConfigMode::Standard;
        options.engineDir = engine.View();
        options.projectDir = project.View();
        options.projectName = TryoutProjectName;
        options.userDataDir = user.View();
        auto context =
            UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects, options);
        REQUIRE(context);
        config = Move(context.Value());
        REQUIRE(config->Initialize());
        REQUIRE(config->RegisterConsoleRegion(editor::TryoutSettingRegion));
        REQUIRE(config->RegisterSettings<TryoutPlaySettings>());
        REQUIRE(config->Sync());
    }

    ~TryoutPreferencesFixture() noexcept {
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
        if (!path.TryAppendFormat("{}/{}/Config/Editor.json", user.View(), TryoutProjectName) ||
            !ReadWholeFile(platform::PhysicalFileSystem(), path.View(), TryoutFileBytes, bytes,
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

constexpr TryoutWindowPlacement MovedWindow{.size = {800, 600}, .position = {-30, 45}};

} // namespace

TEST(ShellTryoutPreferences_KeepsValuesInMemoryWithoutAFile) {
    ShellTryoutPreferences preferences(nullptr);
    CHECK(preferences.Read().lastPlayMode == TryoutPlayMode::SelectedViewport);
    CHECK(preferences.Read().newWindowWidth == 1280 && preferences.Read().newWindowHeight == 720);
    preferences.SetPlayMode(TryoutPlayMode::NewWindow);
    preferences.StoreWindow(MovedWindow);
    const TryoutPlaySettings now = preferences.Read();
    CHECK(now.lastPlayMode == TryoutPlayMode::NewWindow);
    CHECK(now.newWindowWidth == 800 && now.newWindowHeight == 600);
    CHECK(now.newWindowPosition == IntVec2(-30, 45));
    CHECK(preferences.Read().numberOfPlayers == 1);
    preferences.SetNumberOfPlayers(3);
    CHECK(preferences.Read().numberOfPlayers == 3);
    // 빈 크기는 적지 않는다.
    preferences.StoreWindow({.size = {0, 600}, .position = {1, 1}});
    CHECK(preferences.Read().newWindowWidth == 800);

    // 설정 문맥이 있어도 저장할 곳을 달지 않으면(사람 없는 실행) 문맥은 그대로다.
    TryoutPreferencesFixture fixture("memory");
    ShellTryoutPreferences unsaved(fixture.config.Get());
    unsaved.SetPlayMode(TryoutPlayMode::NewWindow);
    CHECK(unsaved.Read().lastPlayMode == TryoutPlayMode::NewWindow);
    CHECK(fixture.config->Get<TryoutPlaySettings>().lastPlayMode ==
          TryoutPlayMode::SelectedViewport);
    CHECK(!fixture.SavedContains("lastPlayMode"));
}

TEST(ShellTryoutPreferences_SavesTheModeAndTheWindow) {
    TryoutPreferencesFixture fixture("save");
    ShellTryoutPreferences preferences(fixture.config.Get());
    preferences.Attach(*fixture.config, platform::PhysicalFileSystem());
    preferences.SetPlayMode(TryoutPlayMode::NewWindow);
    CHECK(fixture.config->Get<TryoutPlaySettings>().lastPlayMode == TryoutPlayMode::NewWindow);
    CHECK(fixture.SavedContains("\"lastPlayMode\": \"NewWindow\""));

    // 범위 밖의 수는 맞춘다.
    preferences.SetNumberOfPlayers(99);
    CHECK(preferences.Read().numberOfPlayers == editor::TryoutMaxPlayers);
    CHECK(fixture.SavedContains("\"numberOfPlayers\": 10"));
    preferences.SetNumberOfPlayers(0);
    CHECK(preferences.Read().numberOfPlayers == 1);

    preferences.StoreWindow(MovedWindow);
    const TryoutPlaySettings& saved = fixture.config->Get<TryoutPlaySettings>();
    CHECK(saved.newWindowWidth == 800 && saved.newWindowHeight == 600);
    CHECK(saved.newWindowPosition == IntVec2(-30, 45));
    CHECK(fixture.SavedContains("\"newWindowWidth\": 800"));
    CHECK(fixture.SavedContains("newWindowPosition"));

    // 설정 화면에서 바꾼 값을 바로 읽는다.
    REQUIRE(fixture.config->AddAssignment(config::ConfigLayer::User, "test",
                                          "Editor.Tryout.centerNewWindow", "true"));
    REQUIRE(fixture.config->Sync());
    CHECK(preferences.Read().centerNewWindow);
    preferences.StoreWindow({.size = {640, 480}, .position = {5, 5}});
    CHECK(preferences.Read().newWindowWidth == 800);
    CHECK(preferences.Read().newWindowPosition == IntVec2(-30, 45));

    // 손으로 적은 범위 밖의 수도 맞춰 읽는다.
    REQUIRE(fixture.config->AddAssignment(config::ConfigLayer::User, "test",
                                          "Editor.Tryout.numberOfPlayers", "50"));
    REQUIRE(fixture.config->Sync());
    CHECK(preferences.Read().numberOfPlayers == editor::TryoutMaxPlayers);
}

// 파일에 적지 못해도 문맥의 값은 바뀐다. 따로 쥐지 않아야 뒤의 설정 창 편집이 보인다.
TEST(ShellTryoutPreferences_FollowsTheSettingsWhenTheFileCannotBeSaved) {
    TryoutPreferencesFixture fixture("blocked");
    StringBuilder<> blocked(fixture.allocator);
    REQUIRE(blocked.TryAppendFormat("{}/{}/Config/Editor.json", fixture.user.View(),
                                    TryoutProjectName));
    // 파일 자리를 폴더가 막는다.
    REQUIRE(platform::MakeDirectoryTree(platform::PhysicalFileSystem(), blocked.View().Data(),
                                        blocked.View().ByteCount()));
    ShellTryoutPreferences preferences(fixture.config.Get());
    preferences.Attach(*fixture.config, platform::PhysicalFileSystem());
    preferences.SetPlayMode(TryoutPlayMode::NewWindow);
    preferences.StoreWindow(MovedWindow);
    CHECK(preferences.Read().lastPlayMode == TryoutPlayMode::NewWindow);
    CHECK(preferences.Read().newWindowWidth == 800);
    CHECK(!fixture.SavedContains("NewWindow"));

    REQUIRE(fixture.config->AddAssignment(config::ConfigLayer::User, "test",
                                          "Editor.Tryout.lastPlayMode", "SelectedViewport"));
    REQUIRE(fixture.config->AddAssignment(config::ConfigLayer::User, "test",
                                          "Editor.Tryout.newWindowWidth", "1000"));
    REQUIRE(fixture.config->Sync());
    CHECK(preferences.Read().lastPlayMode == TryoutPlayMode::SelectedViewport);
    CHECK(preferences.Read().newWindowWidth == 1000);
}

} // namespace shell_tryout_preferences_tests_file
