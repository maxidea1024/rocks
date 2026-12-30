#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::ui {

// 저장하는 둥근 상자 반경 방식이다(UE ESlateBrushRoundingType — 값 번호도 UE와 같다).
ROCKS_ENUM(ScriptType)
enum class WidgetBrushRounding : uint8 {
    // cornerRadii를 그대로 쓴다.
    FixedRadius = 0,
    // 네 반경 모두 높이의 절반이다(알약·원).
    HalfHeightRadius = 1,
};

} // namespace rocks::ui
