#pragma once

#include <Core/Result.h>
#include <Core/Text/String.h>

namespace rocks::ui {

// AppendFixed가 쓰는 소수 자리의 상한이다.
inline constexpr int32 MaxFixedDecimals = 9;

// value를 소수 decimals자리로 반올림해 out 끝에 쓴다. 정수부가 uint64 범위를 넘으면 지수 표기다.
// 오류: 비유한 값 InvalidArgument, 메모리 부족 OutOfMemory.
Result<void> AppendFixed(String& out, double value, int32 decimals) noexcept;
// 지수 표기("-1.23e+15")로 쓴다. 가수는 유효 숫자 3자리다. 오류는 AppendFixed와 같다.
Result<void> AppendScientific(String& out, double value) noexcept;

} // namespace rocks::ui
