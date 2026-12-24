#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// cutout을 계산할 때 불투명도를 읽는 채널이다(UE EOpacitySourceMode — Docs/Design/Plume 10.3절).
ROCKS_ENUM()
enum class PlumeCutoutOpacitySource : uint8 {
    // 알파 채널이다.
    Alpha = 0,
    // 색 밝기다.
    ColorBrightness = 1,
    // 빨강 채널이다.
    RedChannel = 2,
    // 초록 채널이다.
    GreenChannel = 3,
    // 파랑 채널이다.
    BlueChannel = 4,
};

} // namespace rocks
