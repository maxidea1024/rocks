#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 커브 바꾸기 노드가 값을 쓰는 방법이다(Docs/Design/AnimationGraph 17.8절, UE
// EModifyCurveApplyMode). 번호를 문서에 저장하므로 바꾸지 않는다.
ROCKS_ENUM()
enum class AnimationCurveModifyMode : uint8 {
    // 지금 값에 더한다.
    Add = 0,
    // 지금 값에 곱한다.
    Scale = 1,
    // 값으로 바꾼다. Alpha가 섞는 비율이다.
    Blend = 2,
    // 값부터 1까지를 0부터 1까지로 늘인다. 값보다 작으면 0이다.
    Remap = 3
};

inline constexpr uint32 AnimationCurveModifyModeCount = 4;

} // namespace rocks
