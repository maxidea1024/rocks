#pragma once

#include <PropertyBinding/PropertyBindingSegment.h>

namespace rocks {

// property binding 경로의 한 단계와 그 "원소 아님" 값이다(Docs/Design/StateTree 7.4절). 다른 모듈의
// binding과 같은 형식을 쓴다.
using StateTreeBindingSegment = PropertyBindingSegment;
inline constexpr int32 StateTreeBindingNoIndex = PropertyBindingNoIndex;

} // namespace rocks
