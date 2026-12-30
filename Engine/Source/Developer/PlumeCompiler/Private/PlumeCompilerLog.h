#pragma once

#include <Core/Diagnostics/Log.h>

namespace rocks {

// PlumeCompiler 모듈의 로그 범주다: IR 조립기 거부(앞단 결함), 백엔드 상한 초과, 시스템 자산 요청
// 만들기 실패.
inline constexpr LogCategory LogPlumeCompiler{"PlumeCompiler"};

} // namespace rocks
