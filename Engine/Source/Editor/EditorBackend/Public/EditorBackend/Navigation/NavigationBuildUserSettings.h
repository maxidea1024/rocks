#pragma once

#include <Meta/Annotations.h>

namespace rocks::editor {

// navmesh 짓기의 편집기 사용자 설정이다(Docs/Design/Navigation 15.7절 — UE
// LevelEditorMiscSettings의 bNavigationAutoUpdate). Editor branch의 설정 struct이고 값은 사용자
// 층에 저장된다. EditorFramework 모듈이 등록한다. 셸의 Build 메뉴가 updateAutomatically를 읽고
// 쓰고, 레벨 viewport의 알림이 showUnbuiltMessage를 따른다.
//
// 예:
//   const auto* navigation = static_cast<const NavigationBuildUserSettings*>(
//       config.FindSettings(GeneratedType<NavigationBuildUserSettings>::Id()));
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "NavigationBuild"),
             DisplayName = "Navigation Build", Help = "How the editor builds navigation.")
struct NavigationBuildUserSettings {
    ROCKS_GENERATED_BODY()

    // 편집을 따라 바뀐 자리의 navmesh를 짓는다. 끄면 바뀐 자리를 적어만 두고 Build Paths나 다시 켤
    // 때 짓는다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Build",
                   DisplayName = "Update Navigation Automatically",
                   Help = "Whether the navmesh is rebuilt where the level changes. If this is off, "
                          "use Build Paths to update it.")
    bool updateAutomatically = true;

    // navmesh가 레벨과 맞지 않으면 viewport 왼쪽 위에 알린다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Viewport",
                   DisplayName = "Show Unbuilt Navigation Message",
                   Help = "Whether the level viewport shows a message when the navmesh needs to be "
                          "rebuilt.")
    bool showUnbuiltMessage = true;
};

} // namespace rocks::editor
