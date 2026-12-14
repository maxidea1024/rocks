#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 시스템 안 이미터 자리가 담는 이미터 종류다(4.3절).
ROCKS_ENUM()
enum class PlumeEmitterMode : uint8 {
    // 스크립트·VM으로 도는 일반 이미터다.
    Standard = 0,
    // 상태 없는 해석 이미터다(14장 — 참조 필드는 PU14).
    Analytic = 1,
};

} // namespace rocks
