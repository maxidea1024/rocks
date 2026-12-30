#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 프레임 안 생성 처리다(UE ENiagaraInterpolatedSpawnMode, 8.5절).
ROCKS_ENUM()
enum class PlumeInterpolatedSpawnMode : uint8 {
    // 새 입자는 첫 프레임 갱신 스크립트를 건너뛴다.
    NoInterpolation = 0,
    // 생성 뒤 갱신도 실행하되 값 보간은 없다.
    RunUpdateScript = 1,
    // 생성 시점에 맞춰 부분 갱신한다.
    Interpolation = 2,
};

} // namespace rocks
