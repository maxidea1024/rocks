#pragma once

#include "PlumeCodeToken.h"

#include <Core/Containers/Array.h>
#include <Core/Result.h>

// Plume 코드 어휘 분석이다(6.12.9절 PU4d3 어휘). code 전체를 낱말로 잘라 out 뒤에 붙이고 끝에 End
// 낱말 하나를 둔다. 어휘 결함은 Error 낱말로 남기고 이어 자른다(닫히지 않은 주석은 거기서
// 끝난다). 오류는 out의 할당 실패뿐이다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

Result<void> LexPlumeCode(StringView code, Array<PlumeCodeToken>& out) noexcept;

} // namespace rocks::plume_compiler_detail
