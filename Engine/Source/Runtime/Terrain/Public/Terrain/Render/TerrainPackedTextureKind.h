#pragma once

#include <Base/Types.h>

namespace rocks {

// 압축한 지형 텍스처의 종류다(Docs/Design/Terrain 9.7.2절). 종류가 압축 전 전처리를 정한다. 값은
// 쿠킹 byte에 적히므로 바꾸지 않는다.
enum class TerrainPackedTextureKind : uint8 {
    // 높이 16 bit와 법선 X, Y다(2.4절 heightmap texel). 이웃 texel로 예측한 차이만 적는다.
    Heightmap = 1,
    // Weight channel 넷이다. 전처리 없이 압축한다.
    Weightmap = 2,
};

} // namespace rocks
