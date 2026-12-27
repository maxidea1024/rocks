#pragma once

#include <Animation/ClipEventSettings.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 구간의 이동에 축마다 곱하는 배율이다. 목표가 없다(Docs/Design/MotionWarping 3.5절 — UE
// URootMotionModifier_Scale).
ROCKS_STRUCT()
struct RootMotionScaleEventSettings : ClipEventSettings {
    ROCKS_GENERATED_BODY()

    // 메시 컴포넌트의 축이다. 음수면 그 축의 이동을 뒤집는다.
    ROCKS_PROPERTY(Edit, Category = "Scale") Vec3 scale = Vec3(1.0f, 1.0f, 1.0f);
};

} // namespace rocks
