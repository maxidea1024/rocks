#pragma once

#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

// 패널을 창 오른쪽의 옆 칸에 여는 자리다(Docs/Design/RocksStrata 20.13절). 폭은 논리 픽셀이다.
//
// 사용 예:
//   panel.side = {.width = 480, .minWidth = 320};
struct PanelSidePlace {
    // 처음 열 때의 폭이다. 0이면 옆 칸에 열지 않는 패널이다.
    float width = 0;
    // 사용자가 이보다 좁히지 못한다.
    float minWidth = 320;
    // 옆 칸의 머리 줄 왼쪽에 보일 그림이다. 비면 없다.
    ui::VectorImageKey icon{};

    bool IsUsed() const noexcept {
        return width > 0;
    }
};

} // namespace rocks::editor
