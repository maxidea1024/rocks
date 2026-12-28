#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <GraphicsTypes/PixelFormat.h>

namespace rocks {

// 볼륨 라이트맵 벽돌 층 하나의 읽은 byte다(VolumeLightmapLayer의 bulk를 적재한 것). 빌린 메모리라
// 표본하는 동안 살아 있어야 한다. 비면 없는 층이다.
struct VolumeLightmapLayerView {
    graphics::PixelFormat format = graphics::PixelFormat::Unknown;
    Span<const uint8> texels;
};

} // namespace rocks
