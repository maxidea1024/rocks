#pragma once

#include <Meta/Annotations.h>

namespace rocks::editor {

// 레벨 viewport 하나의 저장 값이다(Docs/Design/RocksStrata 37.12절 7 — UE
// FLevelEditorViewportInstanceSettings의 bIsRealtime). 첫 판은 Realtime만 둔다(37.7절 5).
// LevelViewportUserSettings의 viewports 맵 값이다.
ROCKS_STRUCT()
struct LevelViewportInstanceSettings {
    ROCKS_GENERATED_BODY()

    // 매 프레임 다시 그리는가다(STD203 — 저장값이 없을 때의 초깃값은 패널이 정한다).
    ROCKS_PROPERTY() bool realtime = true;
};

} // namespace rocks::editor
