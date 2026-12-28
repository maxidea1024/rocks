#pragma once

#include <Base/Types.h>

namespace rocks {

// 굽기 하나가 만든 볼륨 라이트맵의 통계다(Docs/Design/Ignis 14.18.8절). 볼륨을 굽지 않았으면 모두
// 0이다. Level마다의 벽돌 수와 크기는 LightBakeLevelStatistics에 있다.
struct LightBakeVolumeStatistics {
    friend constexpr bool operator==(const LightBakeVolumeStatistics&,
                                     const LightBakeVolumeStatistics&) noexcept = default;

    // 남은 벽돌의 수다. 고른 Level만 구웠으면 곁에서 계산한 다른 Level의 벽돌도 든다.
    uint32 bricks = 0;
    // 다른 물체 속에 있어 값을 쓸 수 없는 표본의 수다. 이웃의 값으로 채운다.
    uint32 invalidSamples = 0;
    // 모두 묻혀 뺀 벽돌과, 더 거친 벽돌과 값이 같아 거둔 벽돌의 수다.
    uint32 buriedBricks = 0;
    uint32 trimmedBricks = 0;
};

} // namespace rocks
