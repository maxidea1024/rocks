#pragma once

#include <Base/Types.h>
#include <IgnisCore/Scene/BakeSurfaceSampling.h>

namespace rocks::bake_surface {

struct BakeSurfacePlan;

} // namespace rocks::bake_surface

namespace rocks::bake_extract {

// 너겟에서 읽은 채널이 맞아야 하는 모양이다(ReadSurfaceNugget).
struct SurfaceNuggetShape {
    const bake_surface::BakeSurfacePlan* plan = nullptr;
    BakeSurfaceSampling sampling = BakeSurfaceSampling::Grid;
    // 인스턴스 공간의 격자 한 변 또는 정점 수다. 0이면 재질 공간(계획의 pass 크기)이다.
    uint32 instanceSize = 0;
};

} // namespace rocks::bake_extract
