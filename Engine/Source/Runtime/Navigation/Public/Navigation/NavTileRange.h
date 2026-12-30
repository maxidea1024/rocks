#pragma once

#include <Navigation/NavTileCoord.h>

namespace rocks {

// tile 좌표의 직사각형 범위다(양 끝 포함 — Docs/Design/Navigation 4.10절 NV4c).
//
// 사용 예:
//   NavTileRange range;
//   if (context.BoundsTileRange(range)) {
//       // range.first.x..range.last.x, range.first.y..range.last.y를 돈다.
//   }
struct NavTileRange {
    NavTileCoord first;
    NavTileCoord last;
};

} // namespace rocks
