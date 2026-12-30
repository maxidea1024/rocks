#pragma once

#include <UiCore/UiAssetKey.h>

namespace rocks::ui {

// 컨트롤 하나의 그림이다(TouchControl의 backgroundImage·thumbImage). 빈 키는 그리지 않는다.
struct VirtualJoystickImages {
    UiAssetKey background;
    UiAssetKey thumb;
};

} // namespace rocks::ui
