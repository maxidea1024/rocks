#pragma once

#include "FoliageBaseStart.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// Transaction을 열 때의 칸 하나와 그 바닥들이다.
struct FoliageBaseCell {
    // FoliageCellComponent다.
    ObjectHandle component;
    ObjectHandle level;
    // 바닥 표를 읽은 때의 FoliageCellComponent::BasesRevision이다.
    uint64 revision = 0;
    // 칸의 월드 변환이다.
    Transform place;
    // 비운 줄은 들지 않는다.
    Array<FoliageBaseStart> bases{FoliageAllocator()};
};

} // namespace rocks
