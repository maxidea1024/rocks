#pragma once

#include <Base/Types.h>

// 프로그램의 번호가 없다는 뜻인 값이다(Docs/Design/AnimationGraph 17.5절).
namespace rocks {

// 상태 기계의 번호가 없다.
inline constexpr uint32 NoAnimationMachine = 0xffffffffu;

// 전이의 번호가 없다.
inline constexpr uint32 NoAnimationTransition = 0xffffffffu;

// pose 입력의 번호가 없다.
inline constexpr uint32 NoAnimationInput = 0xffffffffu;

} // namespace rocks
