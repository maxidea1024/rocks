#pragma once

#include <Base/Types.h>

namespace rocks {

// navmesh 다각형 식별자다(Docs/Design/Navigation 3.1절 — Detour dtPolyRef, 64 bit: salt 16·tile 28·
// poly 20 bit). 0은 다각형 없음이다. navmesh 판이 바뀌면(tile 다시 짓기) 무효일 수 있다(salt가
// 잡는다).
using NavPolyRef = uint64;

inline constexpr NavPolyRef InvalidNavPolyRef = 0;

} // namespace rocks
