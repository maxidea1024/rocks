#pragma once

#include <Core/Math/Color.h>
#include <Localization/Text.h>
#include <RenderData/ViewDesc.h>

namespace rocks::editor {

// 보기 모드 범례의 한 줄이다. 색은 선형이다.
struct LevelViewportLegendRow {
    LinearColor color;
    Text label;
};

// 범례 하나의 최대 줄 수다.
inline constexpr usize LevelViewportLegendMaxRows = 7;

// mode의 범례를 out에 채우고 줄 수를 돌려준다(Docs/Design/Ignis 14.19.7절). 범례가 없는 모드는
// 0이다.
//
// 사용 예:
//   LevelViewportLegendRow rows[LevelViewportLegendMaxRows];
//   const usize count = MakeLevelViewportLegend(viewport.ViewMode(), rows);
usize MakeLevelViewportLegend(render::RenderViewMode mode,
                              LevelViewportLegendRow (&out)[LevelViewportLegendMaxRows]) noexcept;

} // namespace rocks::editor
