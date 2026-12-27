#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 인스턴스 묶음 하나의 값이다(Docs/Design/Renderer 55.2절). 거리는 cm이고 인스턴스 경계 중심과
// 카메라 사이다. view 거리 배율을 곱하지 않은 값이다.
struct RenderInstanceGroupValues {
    // 자리 수다(빈 자리 포함). 모든 자리 번호는 이보다 작다.
    uint32 slotCount = 0;
    // 자리마다의 custom float 수다.
    uint32 customDataCount = 0;
    // fade가 시작하는 거리다. 이 값이나 끝 거리가 0 이하면 fade하지 않는다.
    float fadeStartDistance = 0.0f;
    // 이보다 멀면 그리지 않는다. 0 이하면 거리로 자르지 않는다(최소 거리도 보지 않는다).
    float fadeEndDistance = 0.0f;
    // 이보다 가까우면 그리지 않는다. 끝 거리가 있을 때만 본다. 0 이하면 자르지 않는다.
    float minDrawDistance = 0.0f;

    friend bool operator==(const RenderInstanceGroupValues&,
                           const RenderInstanceGroupValues&) = default;
};

} // namespace rocks::render
