#pragma once

#include <Meta/Annotations.h>

namespace rocks::editor {

// 메시 도구의 사용자 설정이다(Docs/Design/MeshModeling 4.2절). 사용자 층
// (`<UserData>/<Project>/Config/Editor.json`)에 저장되고 설정 화면에는 나오지 않는다. 스킨 메시
// 편집기의 "Editing Tools" 단추가 바꾼다.
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "MeshModeling"), DisplayName = "Mesh Modeling",
             Help = "How the mesh editors show the mesh editing tools.")
struct MeshModelingUserSettings {
    ROCKS_GENERATED_BODY()

    // 새로 여는 창에서 도구를 켜 두는지다.
    ROCKS_PROPERTY(UserConfig) bool editingTools = true;
};

} // namespace rocks::editor
