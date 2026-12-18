#pragma once

#include <Meta/Annotations.h>

namespace rocks::ui {

// 결합 방향이다(53.5.2절 1항 — UE EMVVMBindingMode). OneTime은 Construct 때 한 번 소스 → 대상,
// OneWay는 소스 통지마다 소스 → 대상, TwoWay는 첫 실행이 소스 → 대상이고 그 뒤 양쪽 통지를 서로
// 옮긴다. OneWayToSource는 Construct 때 실행하지 않고 대상 필드 통지마다 대상 → 소스로 쓴다.
ROCKS_ENUM(ScriptType)
enum class ViewModelBindingMode : uint8 {
    OneTime = 0,
    OneWay = 1,
    TwoWay = 2,
    OneWayToSource = 3,
};

} // namespace rocks::ui
