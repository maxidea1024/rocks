#pragma once

#include <Base/Compiler.h>

namespace rocks {

// 실행 사건을 내는 빌드인지다(UE WITH_STATETREE_DEBUG — Docs/Design/StateTree 14.2절).
// Release에서는 실행기가 사건을 만드는 자리를 컴파일하지 않으므로 관찰자를 걸어도 불리지 않는다.
inline constexpr bool StateTreeDebugEnabled = ROCKS_BUILD_RELEASE == 0;

} // namespace rocks
