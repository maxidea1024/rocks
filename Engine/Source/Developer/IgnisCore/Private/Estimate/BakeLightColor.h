#pragma once

#include <Core/Math/Vector3.h>

namespace rocks::ignis {

// HSV 채도를 바꾼 색이다(UE FLinearColorUtils::AdjustSaturation — LMMath.cpp:116). factor는 [0,
// 2]로 자른다: 0이면 무채색, 1이면 그대로, 2면 채도 1이다. 밝기(가장 큰 성분)는 바뀌지 않는다.
Vec3 AdjustBakeSaturation(const Vec3& color, float factor) noexcept;

} // namespace rocks::ignis
