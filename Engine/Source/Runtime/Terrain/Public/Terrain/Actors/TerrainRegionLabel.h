#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 도구가 만든 region의 표시 이름이다(Docs/Design/Terrain 9.8.2절).
class ROCKS_TERRAIN_API TerrainRegionLabel {
public:
    TerrainRegionLabel() = delete;

    // "<지형 이름>_Region_X<칸 x>_Y<칸 y>"를 out에 쓴다. 지형에 이름이 없거나 합친 이름이 상한
    // (Actor::MaxLabelBytes)을 넘으면 "Region_X<칸 x>_Y<칸 y>"다. 오류: 할당 실패.
    //
    // 사용 예:
    //   String label(allocator);
    //   if (auto made = TerrainRegionLabel::Make(terrain.Label(), cell, label); made) {
    //       (void)region.SetLabel(label.View());
    //   }
    static Result<void> Make(StringView terrainLabel, IntVec2 cell, String& out) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
