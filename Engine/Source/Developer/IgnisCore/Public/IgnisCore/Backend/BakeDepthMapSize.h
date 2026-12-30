#pragma once

#include <Base/Types.h>

namespace rocks::ignis {

// 정적 그림자 깊이 맵의 크기 범위(texel)다(Docs/Design/Ignis 14.11.10절).
inline constexpr uint32 BakeMinDepthMapSide = 4;
inline constexpr uint32 BakeMaxDepthMapSide = 16384;
inline constexpr uint32 BakeMaxDepthMapTexels = 16777216;

} // namespace rocks::ignis
