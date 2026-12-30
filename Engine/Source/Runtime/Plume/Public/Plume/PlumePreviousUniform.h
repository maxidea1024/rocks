#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

// 보간 생성 스크립트의 이전 프레임 값 uniform 규칙이다(Docs/Design/Plume/08-Simulation/
// 08.18-Pu5dSpawnDetails.ko.md 8.18.3절 — UE INTERPOLATED_PARAMETER_PREFIX).
// - PlumePreviousUniformPrefix: 이전 값 uniform 이름은 짝 uniform 이름 앞에 이것을 붙인다.
// - PlumeUniformSourcePreviousFlag: 결과 형식 uniform 근원 표지의 previous bit다(형식 판 5).
//
// 사용 예:
//   if (source.previous) { /* 이름은 PlumePreviousUniformPrefix + 짝 이름 */ }
namespace rocks {

inline constexpr StringView PlumePreviousUniformPrefix = "PREV_";
inline constexpr uint32 PlumeUniformSourcePreviousFlag = 1;

} // namespace rocks
