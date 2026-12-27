#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 다층 표면의 화소 하나가 가질 수 있는 closure 수다(Docs/Design/LayeredSurface 8.7절). 셰이더의
// LayeredMaxClosures(Shared/LayeredSurfaceLayout.h)와 같다. 공개 헤더는 셰이더의 배치를 include하지
// 않으므로 여기에 따로 두고, LayeredRadiaSurfaceGpu.cpp가 같은 값인지 확인한다.
inline constexpr uint32 LayeredClosureLimit = 8;

} // namespace rocks::render
