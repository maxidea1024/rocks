#pragma once

#include <Base/Types.h>

namespace rocks::ignis {

// 후보를 거르는 규칙이 다른 광선 종류다(Docs/Design/Ignis 6.6·8.1.1절).
enum class BakeRayKind : uint8 {
    // 경로·하늘·볼륨 광선이다. 앞뒷면 모두에 닿는다.
    Indirect = 0,
    // 하늘이 아닌 광원으로 쏘는 그림자 광선이다. 앞면이 빛을 등진 한면 표면과 ShadowIndirectOnly를
    // 지나가고, castShadowAsMasked인 반투명을 alpha test한다.
    DirectShadow = 1,
};

} // namespace rocks::ignis
