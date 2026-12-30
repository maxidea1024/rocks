#pragma once

namespace rocks {

// 붓 자리 하나를 모을 때의 키와 펜이다(Docs/Design/Terrain 8.10.3절).
struct TerrainBrushModifiers {
    // Shift다. 도구가 반대로 일한다(내리기, 지우기, 메우기).
    bool isShift = false;
    // Ctrl이다. 배타로 칠할지를 정한다.
    bool isControl = false;
    // 펜 압력(0–1)이다. 마우스는 1이다.
    float pressure = 1.0f;
};

} // namespace rocks
