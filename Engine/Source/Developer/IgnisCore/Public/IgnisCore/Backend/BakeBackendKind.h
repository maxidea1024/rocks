#pragma once

#include <Base/Types.h>

namespace rocks::ignis {

// 굽기를 계산하는 장치다. 값은 단위 파일에 남으므로 바꾸지 않는다.
enum class BakeBackendKind : uint8 {
    Cpu = 0,
    Gpu = 1,
};

} // namespace rocks::ignis
