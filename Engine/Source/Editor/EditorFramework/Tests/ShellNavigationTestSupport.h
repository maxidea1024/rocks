#pragma once

#include "../../EditorBackend/Tests/EditorLevelSessionTestSupport.h"
#include "../../EditorBackend/Tests/EditorNavigationTestSupport.h"
#include "../Private/Shell/ShellNavigationBuild.h"
#include "../Private/Shell/ShellNavigationPreferences.h"
#include "ShellLightingTestSupport.h"

// 셸 navmesh 짓기 시험의 장면이다(Docs/Design/Navigation 15.7절): 편집 World의 navigation system은
// RecordingNavigation이라 짓기의 진행과 끝을 시험이 정한다.
namespace rocks::shell_navigation_test {

using namespace rocks::editor;
using editor_level_session_test::LevelScene;
using editor_level_session_test::MainLevelId;
using editor_level_session_test::OtherLevelId;
using editor_navigation_test::RecordingNavigationCatalog;
using editor_session_test::AssetEnv;
using editor_session_test::FixedId;
using level_navigation_test::RecordingNavigation;
using shell_lighting_test::LightingNotices;
using shell_lighting_test::LightingProgressHub;
using shell_lighting_test::LightingTryout;

inline constexpr uint8 NavigationBytes[] = {1, 2, 3};

// 예:
//   NavigationScene scene;
//   REQUIRE((scene.ready && scene.OpenLevel()));
//   scene.build->Build();
//   scene.navigation->status.building = false;
//   scene.build->Tick(0.0);
struct NavigationScene {
    // settings가 있으면 짓기 설정을 거기서 읽는다. 장면보다 오래 산다.
    explicit NavigationScene(const config::ConfigContext* settings = nullptr) noexcept
        : catalog(env.allocator), levels(env), notices(env.allocator, notifications),
          preferences(settings) {
        if (!env.Ready() || !catalog.ready || !notices.ready ||
            !levels.Start(env, &catalog.catalog)) {
            return;
        }

        const ShellNavigationBuildDesc desc{.levels = levels.levels.Get(),
                                            .tryout = &tryout,
                                            .preferences = &preferences,
                                            .notifications = &notifications};
        auto made = UniquePtr<ShellNavigationBuild>::TryMake(env.allocator, env.allocator, desc);
        if (made) {
            build = Move(made.Value());
            ready = true;
        }
    }

    ~NavigationScene() {
        build.Reset();
    }

    EditorLevelSession& Session() noexcept {
        return *levels.levels;
    }

    bool OpenLevel(uint64 id = MainLevelId) noexcept {
        navigation = nullptr;
        if (!Session().Open(FixedId(id))) {
            return false;
        }

        navigation = catalog.In(*Session().GetWorld());
        return navigation != nullptr &&
               navigation->exportBytes.TryAppend(Span<const uint8>(NavigationBytes)).IsOk();
    }

    AssetEnv env;
    RecordingNavigationCatalog catalog;
    LevelScene levels;
    EditorNotifications notifications;
    LightingNotices notices;
    LightingTryout tryout;
    ShellNavigationPreferences preferences;
    UniquePtr<ShellNavigationBuild> build;
    // 열린 World의 navigation이다. 레벨을 닫거나 바꾸면 쓸 수 없다.
    RecordingNavigation* navigation = nullptr;
    bool ready = false;
};

} // namespace rocks::shell_navigation_test
