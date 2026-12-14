#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>

// 단계 스크립트 번역기(PlumeScriptTranslator)의 번호 자리 없음 표시다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// 없음 표시(값·맵·출력 번호 자리)다.
inline constexpr uint32 FrontNone = NumericLimits<uint32>::Max();

} // namespace rocks::plume_compiler_detail
