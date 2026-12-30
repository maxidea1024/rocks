#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 화면에서 World를 가리킨 입력 장치다(PointerHit).
ROCKS_ENUM(ScriptType)
enum class PointerHitSource : uint8 {
    Mouse,
    Touch
};

} // namespace rocks
