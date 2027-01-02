#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 한 프레임의 가상 그림자 광원을 센 것이다(Docs/Design/VirtualShadows 13.6절).
struct VirtualShadowLightStats {
    // 맵을 가진 광원이다. 방향광은 화면마다 센다. 화면을 벗어나 쉬는 광원(9.5절)도 든다.
    uint32 lights = 0;
    // 표의 상한에 맞추려고 성기게 한 지역 광원이다.
    uint32 loweredLights = 0;
    // 화면에서 아주 작아 물체의 변화를 미루는 광원과, 그 가운데 아직 그리지 않은 변화가 있는 광원의
    // 수다(13.4절).
    uint32 smallLights = 0;
    uint32 deferredLights = 0;

    bool operator==(const VirtualShadowLightStats&) const noexcept = default;
};

} // namespace rocks::render
