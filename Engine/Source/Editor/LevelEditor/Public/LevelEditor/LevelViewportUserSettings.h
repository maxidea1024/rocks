#pragma once

#include <Core/Containers/OrderedMap.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// 레벨 viewport 하나의 저장 값이다(Docs/Design/RocksStrata 37.12절 7 — UE
// FLevelEditorViewportInstanceSettings의 bIsRealtime). 첫 판은 Realtime만 둔다(37.7절 5).
ROCKS_STRUCT()
struct LevelViewportInstanceSettings {
    ROCKS_GENERATED_BODY()

    // 매 프레임 다시 그리는가다(STD203 — 저장값이 없을 때의 초깃값은 패널이 정한다).
    ROCKS_PROPERTY() bool realtime = true;
};

// 레벨 viewport 사용자 설정이다(37.12절 7 — UE ULevelEditorViewportSettings PerInstanceSettings,
// EditorPerProjectUserSettings). Editor branch의 설정 struct이고 바꾼 값은 사용자 층
// (`<UserData>/<Project>/Config/Editor.json`)에 저장된다. 설정 화면에는 나오지 않는다(Edit 아님 —
// UE도 viewport별 값을 화면에서 고치지 않는다). LevelEditor 모듈이 RegisterSettings로 등록하고
// LevelViewportPreferences가 읽고 쓴다.
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "LevelViewport"), DisplayName = "Level Viewport",
             Help = "Per-viewport level editor viewport state.")
struct LevelViewportUserSettings {
    ROCKS_GENERATED_BODY()

    explicit LevelViewportUserSettings(Allocator& allocator) noexcept : viewports(allocator) {
    }

    // viewport 키(첫 판 `LevelViewport0`) → 그 viewport 값이다.
    ROCKS_PROPERTY(UserConfig) OrderedMap<String, LevelViewportInstanceSettings> viewports;
};

} // namespace rocks::editor
