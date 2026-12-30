#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 접근성 체크 상태다(체크 상자·라디오·토글 버튼).
enum class AccessibleCheck : uint8 {
    Unchecked,
    Checked,
    Mixed
};

} // namespace rocks::ui
