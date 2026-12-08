#pragma once

#include <Base/Types.h>

namespace rocks {

// 여러 커브 묶음을 합치는 방식이다(Docs/Design/AnimationRuntime 7.9.5절, UE ECurveBlendOption).
enum class CurveBlendOption : uint8 {
    // 뒤 묶음에 있는 값이 덮는다(UE Combine).
    Override,
    // 앞 묶음에 없는 이름만 뒤 묶음 값을 쓴다(UE CombinePreserved).
    DoNotOverride,
    // 가중 합으로 나눈 가중으로 섞는다.
    NormalizeByWeight,
    // 가중으로 섞는다(나누지 않는다).
    BlendByWeight,
    // 첫 묶음만 쓴다.
    UseBasePose,
    // 가장 큰 값을 쓴다.
    UseMaxValue,
    // 가장 작은 값을 쓴다.
    UseMinValue
};

} // namespace rocks
