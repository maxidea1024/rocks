#pragma once

#include <Base/Types.h>

namespace rocks::ignis {

// 표본 진단(IGN020·IGN022)의 표본이 어디 것인지다. BakeRunDiagnostic의 values[1]에 담는다.
enum class BakeSampleSource : uint64 {
    // 할당의 라이트맵이나 하늘 capture다.
    Lightmap = 0,
    Volume = 1,
};

} // namespace rocks::ignis
