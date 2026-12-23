#pragma once

#include <Base/Types.h>

namespace rocks::ignis {

// 할당의 LQ 계수를 어떻게 만드는지다.
enum class LightmapLowQuality : uint8 {
    // 프로젝트가 LQ를 쓰지 않는다.
    None,
    // Stationary 하늘이 없어 HQ와 값이 같다. HQ를 처리한 뒤 복사한다.
    SameAsHigh,
    // HQ와 따로 처리한다.
    Separate
};

// 후처리할 층이다(Docs/Design/Ignis 14.15.4·14.15.6절). HQ는 늘 있다.
struct LightmapLayers {
    LightmapLowQuality lowQuality = LightmapLowQuality::None;
    bool skyOcclusion = false;
};

} // namespace rocks::ignis
