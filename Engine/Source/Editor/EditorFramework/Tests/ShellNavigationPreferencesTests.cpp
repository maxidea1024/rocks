#include "../Private/Shell/ShellNavigationPreferences.h"
#include "ShellPreferencesTestSupport.h"

// navmesh 짓기 설정의 읽고 쓰기 시험이다(Docs/Design/Navigation 15.7절).
namespace rocks::shell_navigation_preferences_tests_file {

using editor::NavigationBuildUserSettings;
using editor::ShellNavigationPreferences;
using shell_preferences_test::PreferencesFixture;

// 저장할 곳을 달지 않으면(사람 없는 실행) 바꾼 값을 이 객체만 쥔다.
TEST(ShellNavigationPreferences_KeepsValuesInMemoryWithoutAFile) {
    ShellNavigationPreferences alone(nullptr);
    CHECK((alone.UpdatesAutomatically() && alone.ShowsUnbuiltMessage()));
    alone.SetUpdatesAutomatically(false);
    CHECK((!alone.UpdatesAutomatically() && alone.ShowsUnbuiltMessage()));

    PreferencesFixture fixture("navigation-memory");
    ShellNavigationPreferences unsaved(fixture.config.Get());
    unsaved.SetUpdatesAutomatically(false);
    CHECK(!unsaved.UpdatesAutomatically());
    CHECK(fixture.config->Get<NavigationBuildUserSettings>().updateAutomatically);
    CHECK(!fixture.SavedContains("updateAutomatically"));
}

TEST(ShellNavigationPreferences_SavesTheAutomaticUpdate) {
    PreferencesFixture fixture("navigation-save");
    ShellNavigationPreferences preferences(fixture.config.Get());
    preferences.Attach(*fixture.config, platform::PhysicalFileSystem());
    preferences.SetUpdatesAutomatically(false);
    CHECK(!preferences.UpdatesAutomatically());
    CHECK(!fixture.config->Get<NavigationBuildUserSettings>().updateAutomatically);
    CHECK(fixture.SavedContains("\"updateAutomatically\": false"));

    // 설정 창에서 바꾼 값을 바로 읽는다.
    REQUIRE(fixture.config->AddAssignment(config::ConfigLayer::User, "test",
                                          "Editor.NavigationBuild.updateAutomatically", "true"));
    REQUIRE(fixture.config->AddAssignment(config::ConfigLayer::User, "test",
                                          "Editor.NavigationBuild.showUnbuiltMessage", "false"));
    REQUIRE(fixture.config->Sync());
    CHECK(preferences.UpdatesAutomatically());
    CHECK(!preferences.ShowsUnbuiltMessage());
}

} // namespace rocks::shell_navigation_preferences_tests_file
