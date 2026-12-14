#pragma once

#include <Core/Diagnostics/Log.h>

namespace rocks {

// PlumeVm 모듈의 로그 범주다: NaN 검사 경고, 부동소수점 환경 경고.
inline constexpr LogCategory LogPlumeVm{"PlumeVm"};

} // namespace rocks
