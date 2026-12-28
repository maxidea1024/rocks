#pragma once

#include <Base/Types.h>

namespace rocks::ignis {

// 작업 단위의 종류다(Docs/Design/Ignis 14.11.4절). 값은 단위 파일에 적히므로 바꾸지 않는다.
enum class BakeWorkUnitKind : uint8 {
    // 할당의 64 × 64 tile 하나의 경로 표본이다.
    Lightmap = 0,
    // 할당 하나가 받는 Stationary 광원의 정적 그림자다.
    StaticShadow = 1,
    // Stationary 광원 하나의 정적 그림자 깊이 맵이다.
    ShadowDepthMap = 2,
    // 볼륨 라이트맵의 이어진 벽돌들이다.
    VolumeBricks = 3,
};

} // namespace rocks::ignis
