#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Optional.h>
#include <Core/Text/Name.h>

namespace rocks {

// 이번 프레임의 원본 커브 하나다(Docs/Design/PoseRetarget 2.8절).
struct RetargetCurve {
    Name name;
    float value = 0.0f;
};

// name의 값이다. 같은 이름이 둘이면 앞의 것이다. 없거나 유한하지 않으면 비어 있다.
inline Optional<float> FindRetargetCurve(Span<const RetargetCurve> curves, Name name) noexcept {
    for (const RetargetCurve& curve : curves) {
        if (curve.name == name) {
            return math::IsFinite(curve.value) ? Optional<float>(curve.value) : Optional<float>();
        }
    }

    return {};
}

} // namespace rocks
