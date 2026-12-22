#pragma once

#include <Base/Types.h>

namespace rocks::ignis {

// 광원 색을 어느 정점에서 쓰는지다(Docs/Design/Ignis 14.10.3절). 두 번째 정점부터는 간접광 채도와
// 배율을 곱한 색이다(CPU Lightmass IndirectColor).
enum class BakeLightUse : uint8 {
    Direct = 0,
    Indirect = 1,
};

} // namespace rocks::ignis
