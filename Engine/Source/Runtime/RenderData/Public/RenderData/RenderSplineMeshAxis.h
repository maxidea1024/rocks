#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 스플라인 메시가 곡선을 따라가는 메시 축이다(UE ESplineMeshAxis). 값은 셰이더가 읽는 수와 같다.
enum class RenderSplineMeshAxis : uint8 {
    X = 0,
    Y = 1,
    Z = 2
};

} // namespace rocks::render
