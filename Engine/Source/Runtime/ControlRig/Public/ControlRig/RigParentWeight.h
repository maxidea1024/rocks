#pragma once

#include <Core/Math/MathUtility.h>

namespace rocks {

// 부모 하나를 따르는 정도다. 성분마다 따로다: 이동은 손을, 회전은 월드를 따르는 칼(UE
// FRigElementWeight). 부모들의 합으로 나눠 쓰므로 합이 1일 필요는 없다.
struct RigParentWeight {
    double translation = 1.0;
    double rotation = 1.0;
    double scale = 1.0;

    constexpr RigParentWeight() noexcept = default;

    constexpr explicit RigParentWeight(double weight) noexcept
        : translation(weight), rotation(weight), scale(weight) {
    }

    constexpr RigParentWeight(double translationWeight, double rotationWeight,
                              double scaleWeight) noexcept
        : translation(translationWeight), rotation(rotationWeight), scale(scaleWeight) {
    }

    // 아주 작은 가중과 음수는 0과 같다.
    static constexpr bool Affects(double weight) noexcept {
        return weight > math::SmallNumber<double>;
    }

    constexpr bool AffectsAny() const noexcept {
        return Affects(translation) || Affects(rotation) || Affects(scale);
    }

    bool IsFinite() const noexcept {
        return math::IsFinite(translation) && math::IsFinite(rotation) && math::IsFinite(scale);
    }

    friend constexpr bool operator==(const RigParentWeight&,
                                     const RigParentWeight&) noexcept = default;
};

} // namespace rocks
