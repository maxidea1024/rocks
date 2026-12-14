#pragma once

#include <Base/Types.h>

namespace rocks {

// 이미터·데이터셋이 도는 곳이다(UE ENiagaraSimTarget).
enum class PlumeSimTarget : uint8 {
    Cpu,
    Gpu
};

} // namespace rocks
