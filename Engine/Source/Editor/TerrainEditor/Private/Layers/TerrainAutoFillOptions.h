#pragma once

namespace rocks {

// 칠 layer의 layer info를 자동으로 채우는 방식이다(Docs/Design/Terrain 8.10.4절 — UE Auto-Fill
// Target Layer Assets 창).
struct TerrainAutoFillOptions {
    // 참이면 이미 layer info가 있는 layer도 폴더에서 찾은 것으로 바꾼다. 거짓이면 빈 layer만
    // 채운다.
    bool includesAssigned = false;
    // 참이면 폴더에 없는 layer info를 새로 만든다.
    bool createsMissing = false;
};

} // namespace rocks
