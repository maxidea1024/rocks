#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// Outliner 바닥 줄에 쓰는 Actor 수다(UE ActorBrowsingMode 354–383행). total은 거르기 전 전체,
// shown은 거르기에 든 Actor다.
struct OutlinerActorCounts {
    uint32 total = 0;
    uint32 shown = 0;
};

} // namespace rocks::editor
