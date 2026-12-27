#pragma once

namespace rocks {

// Splines 도구의 자동 회전 옵션이다(Docs/Design/Terrain 8.12.5절). 사용자 설정에 저장하고 undo에는
// 남지 않는다. 둘은 서로 상관없다.
struct TerrainSplineOptions {
    // 점을 잇거나 복제한 뒤에 돌린다("Use Auto Rotate Point"). 새로 더한 점은 꺼져 있어도 돌린다.
    bool autoRotates = true;
    // 돌릴 때마다 segment 둘의 가운데 방향으로 맞춘다("Auto-Rotate Always Forward").
    bool rotatesForward = false;

    friend bool operator==(const TerrainSplineOptions&,
                           const TerrainSplineOptions&) noexcept = default;
};

} // namespace rocks
