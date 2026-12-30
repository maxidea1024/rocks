#include "BakeLightColor.h"

#include <Core/Math/MathUtility.h>

namespace rocks::ignis {

Vec3 AdjustBakeSaturation(const Vec3& color, float factor) noexcept {
    const float value = math::Max(math::Max(color.x, color.y), color.z);
    const float range = value - math::Min(math::Min(color.x, color.y), color.z);
    if (!(range > 0.0f) || !(value > 0.0f)) {
        return color;
    }

    // HSV에서 색상과 밝기를 두고 채도만 바꾸면 각 성분은 밝기에서 떨어진 거리가 채도에 비례한다.
    // 그래서 색상각을 거치지 않고 같은 결과를 얻는다.
    const float saturation = range / value;
    const float clamped = math::Min(math::Max(factor, 0.0f), 2.0f);
    const float adjusted =
        clamped < 1.0f ? saturation * clamped : saturation + (1.0f - saturation) * (clamped - 1.0f);
    const float ratio = adjusted / saturation;
    // 채도가 1이면 가장 작은 성분이 0이어야 하는데 반올림으로 조금 음수가 될 수 있다.
    return Vec3(math::Max(value - (value - color.x) * ratio, 0.0f),
                math::Max(value - (value - color.y) * ratio, 0.0f),
                math::Max(value - (value - color.z) * ratio, 0.0f));
}

} // namespace rocks::ignis
