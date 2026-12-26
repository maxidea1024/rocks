#pragma once

#include <Core/Math/Vector3.h>

namespace rocks {

// 구간의 이동에 축마다 곱하는 배율이다. 목표가 없다(Docs/Design/MotionWarping 3.5절 — UE
// URootMotionModifier_Scale).
struct RootMotionScaleEventSettings {
    // 메시 컴포넌트의 축이다.
    Vec3 scale = Vec3(1.0f, 1.0f, 1.0f);
};

} // namespace rocks
