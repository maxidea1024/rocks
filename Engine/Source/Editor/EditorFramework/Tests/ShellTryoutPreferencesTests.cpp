#include "../Private/Shell/ShellTryoutPreferences.h"
#include "ShellPreferencesTestSupport.h"

#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Tryout/TryoutPlaySettings.generated.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>

// 셸 Play 설정의 읽고 쓰기 시험이다(Docs/Design/RocksStrata 53.5c절): 저장할 곳이 없으면 메모리에
// 쥐고, 있으면 사용자 층 파일에 쓰며, 늘 가운데에 여는 설정이면 창의 크기와 자리를 적지 않는다.

namespace shell_tryout_preferences_tests_file {

using namespace rocks;
using editor::ShellTryoutPreferences;
using editor::TryoutPlayMode;
using editor::TryoutPlaySettings;
using editor::TryoutWindowPlacement;
using shell_preferences_test::PreferencesFixture;
using shell_preferences_test::PreferencesProjectName;

namespace {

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
    PreferencesFixture fixture("memory");
    ShellTryoutPreferences unsaved(fixture.config.Get());
    unsaved.SetPlayMode(TryoutPlayMode::NewWindow);
    CHECK(unsaved.Read().lastPlayMode == TryoutPlayMode::NewWindow);
    CHECK(fixture.config->Get<TryoutPlaySettings>().lastPlayMode ==
          TryoutPlayMode::SelectedViewport);
    CHECK(!fixture.SavedContains("lastPlayMode"));
}

TEST(ShellTryoutPreferences_SavesTheModeAndTheWindow) {
    PreferencesFixture fixture("save");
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
    PreferencesFixture fixture("blocked");
    StringBuilder<> blocked(fixture.allocator);
    REQUIRE(blocked.TryAppendFormat("{}/{}/Config/Editor.json", fixture.user.View(),
                                    PreferencesProjectName));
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
