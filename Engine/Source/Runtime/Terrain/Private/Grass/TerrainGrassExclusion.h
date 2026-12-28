#pragma once

#include <Core/Math/Shapes.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// grass를 놓지 않는 world 축 상자 하나와 그 주인이다.
struct TerrainGrassExclusion {
    ObjectHandle owner;
    Box<double> box;
};

} // namespace rocks
