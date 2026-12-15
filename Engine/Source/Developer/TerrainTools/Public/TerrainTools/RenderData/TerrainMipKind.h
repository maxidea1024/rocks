#pragma once

#include <Base/Types.h>

namespace rocks {

// mip을 만들 텍스처 종류다(Docs/Design/Terrain 2.4절 렌더 데이터 규칙 3).
//
// - Heightmap: G·R(높이 하위·상위 8 bit)은 16 bit 정수로 평균해 짝수 쪽 반올림, B·A(법선 X·Y)는
//   UE float 식(Σ(b / 255) / n → unorm 8 bit)이다.
// - Weightmap: channel 넷 모두 UE float 식이다.
enum class TerrainMipKind : uint8 {
    Heightmap,
    Weightmap,
};

} // namespace rocks
