#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <TerrainTools/Brush/TerrainBrushPosition.h>

namespace rocks {

struct TerrainPaintValues;
struct TerrainSculptValues;
struct TerrainStrokeBrush;

// 붓 한 번의 적용이 쓰는 것이다. 부르는 동안만 산다.
struct TerrainBrushInput {
    // 두 탭이 함께 쓰는 값이다. 세기, 크기, 감쇠는 지금 탭의 것이다.
    const TerrainSculptValues& values;
    const TerrainPaintValues& paint;
    const TerrainStrokeBrush& brush;
    // 앞 적용 뒤에 모은 자리다. 누름이면 비어 있지 않다. Paste 명령은 자리를 보지 않는 Region
    // 붓으로 비워 준다.
    Span<const TerrainBrushPosition> positions;
    // 앞 적용에서 지난 시간(초)이다.
    double seconds;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
