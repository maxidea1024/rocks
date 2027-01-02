#pragma once

#include <Base/Types.h>

namespace rocks::detail {

// HlodActor 하나가 화면에 닿는 정도다(Docs/Design/Hlod 6.2절).
enum class HlodStandInState : uint8 {
    // 렌더 장면에 없다. 메시와 텍스처를 쥐지 않는다.
    Hidden,
    // 장면에 들어 메시와 텍스처를 쥐지만 어느 화면에도 그리지 않는다.
    Preparing,
    // 보이기로 했다. 아직 준비되지 않아 몇 프레임 그려지지 않을 수 있다.
    Shown,
};

} // namespace rocks::detail
