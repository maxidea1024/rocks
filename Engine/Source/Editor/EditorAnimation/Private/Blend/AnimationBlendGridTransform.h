#pragma once

#include <Animation/Blend/AnimationBlendAxis.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Vector2.h>

namespace rocks::editor {

// 화면이 축 하나로 다루는 수의 상한이다. 이보다 많은 축은 문제(AxisCount)이고 그리지 않는다.
inline constexpr uint32 AnimationBlendGridAxes = 2;

// 격자와 요소 끝 사이다(픽셀 — 축의 이름과 값이 들어간다).
struct AnimationBlendGridMargin {
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;
};

// 축에 붙는 눈금의 값이다: min + 번호 × 폭 ÷ 칸 수(Docs/Design/AnimationBlend 10.3.3절). 범위
// 밖이면 가까운 끝이고, 범위나 칸 수를 쓸 수 없는 축이면 value 그대로다.
double SnapAnimationBlendValue(const AnimationBlendAxis& axis, double value) noexcept;

// 사용자가 준 값을 표본을 놓을 값으로 바꾼다: 범위로 자르고, snaps거나 축이 snapToGrid면 눈금에
// 붙인다. 범위를 쓸 수 없는 축이면 value 그대로다.
double PlaceAnimationBlendValue(const AnimationBlendAxis& axis, double value, bool snaps) noexcept;

// value에서 up이면 바로 위, 아니면 바로 아래 눈금의 값이다. 눈금 위에 있으면 그 옆 눈금이고, 끝을
// 넘지 않는다. 범위나 칸 수를 쓸 수 없는 축이면 value 그대로다.
double StepAnimationBlendValue(const AnimationBlendAxis& axis, double value, bool up) noexcept;

// 축 값과 요소 로컬 픽셀을 바꾼다(Docs/Design/AnimationBlend 10.5절). 가로축은 오른쪽으로, 세로축은
// 위로 커진다. 축이 하나면 모든 값이 격자의 가운데 높이에 놓인다. 범위를 쓸 수 없는 축은 늘 격자의
// 가운데이고 값은 0이다.
//
// 사용 예:
//   const AnimationBlendGridTransform transform(source.Axes(), size, margin, options.stretches);
//   const Vec2 center = transform.ToLocal(value, transform.Area());
//   const Vec2d value = transform.ToValue(pointer);
class AnimationBlendGridTransform final {
public:
    AnimationBlendGridTransform() noexcept = default;
    // size에서 margin을 뺀 곳에 격자를 놓는다. stretches가 거짓이고 축이 둘이면 그 안의 가장 큰
    // 정사각형을 가운데에 놓는다.
    AnimationBlendGridTransform(Span<const AnimationBlendAxis> axes, Vec2 size,
                                const AnimationBlendGridMargin& margin, bool stretches) noexcept;

    const Box2<float>& Area() const noexcept {
        return area_;
    }

    // 그릴 넓이가 있는지다.
    bool IsVisible() const noexcept {
        return area_.max.x > area_.min.x && area_.max.y > area_.min.y;
    }

    uint32 AxisCount() const noexcept {
        return axisCount_;
    }

    // 범위를 쓸 수 있는 축인지다.
    bool IsUsable(uint32 axis) const noexcept {
        return axis < axisCount_ && axes_[axis].usable;
    }

    // value의 자리를 bounds 안으로 자른 것이다. 비유한 값은 그 축의 가운데다.
    Vec2 ToLocal(Vec2d value, const Box2<float>& bounds) const noexcept;
    // 로컬 픽셀의 축 값이다. 범위 밖도 그대로 준다.
    Vec2d ToValue(Vec2 local) const noexcept;

private:
    struct Range {
        double min = 0.0;
        double max = 0.0;
        bool usable = false;
    };

    Box2<float> area_{{0, 0}, {0, 0}};
    Range axes_[AnimationBlendGridAxes];
    uint32 axisCount_ = 0;
};

} // namespace rocks::editor
