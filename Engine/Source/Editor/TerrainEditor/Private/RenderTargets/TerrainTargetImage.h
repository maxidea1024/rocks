#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <GraphicsTypes/PixelFormat.h>
#include <TerrainTools/Files/TerrainFileSize.h>

namespace rocks {

// render target에서 읽어 온 그림을 빌려 본 것이다(Docs/Design/Terrain 17.4절). 위 행부터이고 행
// 사이에 빈 곳이 없다.
struct TerrainTargetImage {
    graphics::PixelFormat format = graphics::PixelFormat::Unknown;
    TerrainFileSize size;
    Span<const uint8> bytes;
};

} // namespace rocks
