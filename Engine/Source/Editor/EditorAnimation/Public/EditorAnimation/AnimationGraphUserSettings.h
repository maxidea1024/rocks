#pragma once

#include <Meta/Annotations.h>

namespace rocks::editor {

// 애니메이션 그래프 편집기의 사용자 설정이다(Docs/Design/AnimationGraph 28.3절). Editor
// Preferences의 Animation Graph Editor 절에 서고, 바꾼 값은 사용자 층
// (`<UserData>/<Project>/Config/Editor.json`)에 저장된다. Pose Watch 탭의 스위치도 바꾼다.
// EditorAnimation 모듈이 RegisterSettings로 등록하고 AnimationGraphPreferences가 읽고 쓴다.
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "AnimationGraph"),
             DisplayName = "Animation Graph Editor",
             Help = "How the animation graph editor shows running graphs.")
struct AnimationGraphUserSettings {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, UserConfig, Category = "Pose Watch", DisplayName = "Watch Selected Nodes",
                   Help = "Watches the poses of the selected nodes while they are selected.")
    bool watchSelectedNodes = false;
};

} // namespace rocks::editor
