#pragma once

#include <Base/Types.h>

namespace rocks {

// 볼륨 라이트맵이 주 Level의 것과 맞지 않는 까닭이다(IGN043의 detail, Docs/Design/Ignis 14.18.8절).
enum class BakeVolumeMismatch : uint8 {
    None = 0,
    // 범위나 칸 크기가 다르다. 이 Level의 볼륨을 게시하지 않는다.
    Grid = 1,
    // 맞닿는 주 Level의 벽돌이 이번 결과와 다르다. 게시하지만 이음매가 보일 수 있다.
    NeighborBricks = 2,
    // 주 Level의 격자가 바뀌어 이 Level에 남은 옛 조각이 쓰이지 않는다.
    StalePart = 3,
};

} // namespace rocks
