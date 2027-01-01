#pragma once

#include <Base/Types.h>

namespace rocks {

// HLOD 단계 수의 상한이다(Docs/Design/Hlod 2.1절). 단계 번호는 0부터이고 클수록 멀다.
inline constexpr uint32 MaxHlodStages = 8;

} // namespace rocks
