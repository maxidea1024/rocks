#pragma once

#include <Meta/Annotations.h>

namespace rocks::editor {

// 레벨 viewport 조작 사용자 설정이다(Docs/Design/RocksStrata 37.15절 2 — STD233, UE
// ULevelEditorViewportSettings의 Controls 묶음). Editor branch의 설정 struct라 Editor Preferences의
// Viewports 절에 서고, 바꾼 값은 사용자 층(`<UserData>/<Project>/Config/Editor.json`)에 저장된다.
// LevelEditor 모듈이 RegisterSettings로 등록하고, 레벨 viewport 패널이 이 값을 읽어 조작에 넣는다
// (바뀌면 Sync 알림으로 다시 읽는다).
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "LevelViewportControls"),
             DisplayName = "Viewports",
             Help = "How the mouse and keyboard move level editor viewport cameras.")
struct LevelViewportControlSettings {
    ROCKS_GENERATED_BODY()

    // 가운데 끌기 반전이다(UE bInvertMiddleMousePan — 기본 꺼짐). 켜면 원근 가운데 끌기(Alt 없음)의
    // 평행 이동이 반대 방향이다(Alt + 가운데 orbit 평행 이동은 그대로).
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Controls", DisplayName = "Invert Middle Mouse Pan",
                   Help = "Invert the direction of middle mouse panning in viewports.")
    bool invertMiddleMousePan = false;
};

} // namespace rocks::editor
