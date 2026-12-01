#pragma once

#include <Base/Types.h>

namespace rocks::ui::gallery {

// Outliner 바닥 줄에 쓰는 액터 수다(World·폴더 제외 — UE ActorBrowsingMode 354–383행).
// total은 거르기 전 전체, shown은 거르기에 든 액터다.
struct OutlinerActorCounts {
    uint32 total = 0;
    uint32 shown = 0;
};

} // namespace rocks::ui::gallery
