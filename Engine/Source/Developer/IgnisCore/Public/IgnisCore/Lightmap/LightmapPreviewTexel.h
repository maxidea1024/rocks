#pragma once

#include <Core/Math/Vector4.h>

namespace rocks::ignis {

// 양자화하지 않은 HQ 라이트맵 texel 하나다(Docs/Design/Ignis 14.20.4절). 런타임의 디코딩은 최종
// 라이트맵과 같고 되돌리기 값만 고정이다(LightmapPreviewQuantization).
struct LightmapPreviewTexel {
    // √UVW와 LogL이다.
    Vec4 color;
    // 방향 SH 세 항과, 셰이더의 LogL 나머지가 0이 되는 0.5다.
    Vec4 direction;
};

} // namespace rocks::ignis
