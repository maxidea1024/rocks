#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 한 장면의 런타임 가상 텍스처가 자리 잡는 일이 어디까지
// 갔는지다(Docs/Design/VirtualTexture 4.6절).
struct RuntimeVirtualTextureProgress {
    // 만든 가상 텍스처의 수다. 0이면 나머지는 뜻이 없다.
    uint32 textures = 0;
    // 피드백 한 바퀴 동안 없는 페이지가 나오지 않았고 그릴 것도 없다.
    bool isSettled = true;
    // 지금까지 그린 페이지의 수다.
    uint64 drawnPages = 0;
    // 피드백이 화면의 모든 픽셀을 한 번 보는 데 걸리는 프레임 수다.
    uint32 feedbackLap = 1;
};

} // namespace rocks::render
