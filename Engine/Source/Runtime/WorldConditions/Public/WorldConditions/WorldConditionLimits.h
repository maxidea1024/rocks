#pragma once

#include <Base/Types.h>

namespace rocks {

// 식 하나의 조건 수 상한이다(UE WorldConditionQuery의 uint8 번호). 넘으면 만들기 Error다.
inline constexpr usize WorldConditionMaxConditions = 255;

// 괄호 깊이 상한이다(UE UE::WorldCondition::MaxExpressionDepth). 넘으면 만들기 Error다.
inline constexpr uint8 WorldConditionMaxDepth = 4;

// 문맥 data 수 상한이다. 문맥이 고정 칸으로 가져 평가에 할당이 없다.
inline constexpr usize WorldConditionMaxContextData = 32;

// 문맥 하나가 받는 서비스 수 상한이다(Docs/Design/SmartObject 2.4절).
inline constexpr usize WorldConditionMaxServices = 4;

} // namespace rocks
