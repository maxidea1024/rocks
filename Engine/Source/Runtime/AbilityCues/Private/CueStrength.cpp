#include <AbilityCues/CueStrength.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

float CueStrength::At(float magnitude) const noexcept {
    // 반올림으로 끝 값을 조금이라도 넘으면 받는 쪽의 범위 검사에 걸린다.
    const float between = minimum + (maximum - minimum) * magnitude;
    return math::Clamp(between, math::Min(minimum, maximum), math::Max(minimum, maximum));
}

} // namespace rocks
