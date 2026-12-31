#pragma once

#include <Core/Containers/Span.h>
#include <FoliageTools/Placement/FoliageTraceSegment.h>
#include <FoliageTools/Surface/FoliageSurfaceFilter.h>
#include <FoliageTools/Surface/FoliageSurfaceItem.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 놓을 면을 찾는 질의 하나다. 가리키는 값은 질의 동안 살아 있어야 한다.
struct FoliageSurfaceQuery {
    FoliageTraceSegment segment;
    // 0보다 크면 선이 아니라 이 반지름(cm)의 구를 쓴다.
    double radius = 0.0;
    // null이면 종류를 가리지 않는다.
    const FoliageSurfaceFilter* filter = nullptr;
    // 지금 다루는 식생 자신이다.
    FoliageSurfaceItem self;
    // 보지 않을 Actor다. 이미 놓은 액터 식생을 다시 볼 때 그 Actor를 준다.
    Span<const ObjectHandle> ignoredActors;
};

} // namespace rocks
