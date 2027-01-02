#pragma once

#include <Base/Types.h>

namespace rocks {

// 광선이 맞히는 면이다(MeshBrushSurface::Trace).
enum class MeshFaceSide : uint8 {
    // 광선을 마주 보는 면만이다.
    Front,
    Both
};

} // namespace rocks
