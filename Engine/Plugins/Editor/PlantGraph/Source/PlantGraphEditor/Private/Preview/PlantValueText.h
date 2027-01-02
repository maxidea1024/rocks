#pragma once

#include "PlantPreviewValue.h"

#include <Localization/Text.h>

namespace rocks::plant {

// 값마다 적는 소수점 아래 자릿수다. 자료 표의 같은 값과 같다.
uint32 PlantValueDigits(PlantPreviewValue value) noexcept;

// 자릿수가 늘 같은 수의 글이다. digits는 3까지다. 글로 만들 수 없으면 빈 글이다.
//
// 사용 예:
//   PlantValueText(1.5f, PlantValueDigits(PlantPreviewValue::Radius));   // "1.50"
Text PlantValueText(float value, uint32 digits) noexcept;

} // namespace rocks::plant
