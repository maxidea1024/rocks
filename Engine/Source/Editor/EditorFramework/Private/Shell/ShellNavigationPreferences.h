#pragma once

#include <EditorBackend/Navigation/NavigationBuildUserSettings.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Settings/UserSettingsWriter.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::platform {

class FileSystem;

} // namespace rocks::platform

namespace rocks::editor {

// navmesh 짓기의 사용자 설정을 읽고 쓴다(Docs/Design/Navigation 15.7절). 값은 설정 문맥에서
// 그때그때 읽으므로 설정 창에서 바꾼 것도 바로 보인다. 저장할 곳을 달지 않았으면(시험, 사람 없는
// 실행) 바꾼 값을 이 객체가 쥔다.
//
// 예:
//   ShellNavigationPreferences preferences(args.settings);
//   preferences.Attach(*args.settings, platform::PhysicalFileSystem());   // 사람이 쓰는 셸만
//   preferences.SetUpdatesAutomatically(false);
//
// 수명: settings와 files는 이 객체보다 오래 산다. UI 스레드 전용이다.
class ShellNavigationPreferences final {
public:
    // settings가 null이면 기본값에서 시작한다.
    explicit ShellNavigationPreferences(const config::ConfigContext* settings) noexcept
        : settings_(settings) {
    }

    ShellNavigationPreferences(const ShellNavigationPreferences&) = delete;
    ShellNavigationPreferences& operator=(const ShellNavigationPreferences&) = delete;

    // 바꾼 값을 저장할 곳을 단다. 달지 못하면 값은 셸이 끝날 때까지만 남는다(원인은 로그에 있다).
    void Attach(config::ConfigContext& settings, platform::FileSystem& files) noexcept;

    // 편집을 따라 navmesh를 짓는지다.
    bool UpdatesAutomatically() const noexcept {
        return Values().updateAutomatically;
    }

    void SetUpdatesAutomatically(bool updates) noexcept;

    bool ShowsUnbuiltMessage() const noexcept {
        return Values().showUnbuiltMessage;
    }

private:
    const NavigationBuildUserSettings& Values() const noexcept;

    const config::ConfigContext* settings_;
    UserSettingsWriter writer_{LogEditorFramework, "navigation build"};
    // 저장할 곳이 없을 때 바꾼 값이다. 바꾸기 전에는 문맥의 값을 쓴다.
    NavigationBuildUserSettings own_;
    bool usesOwn_ = false;
};

} // namespace rocks::editor
