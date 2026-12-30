#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 이미터·데이터셋이 도는 곳이다(UE ENiagaraSimTarget).
ROCKS_ENUM()
enum class PlumeSimTarget : uint8 {
    Cpu = 0,
    Gpu = 1,
};

} // namespace rocks
