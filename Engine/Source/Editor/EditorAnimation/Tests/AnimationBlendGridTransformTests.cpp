#include "AnimationBlendGridTestBench.h"

// 축 값과 화면 자리의 변환이다(Docs/Design/AnimationBlend 10.5.3절).

namespace rocks::editor {

namespace animation_blend_grid_transform_tests {

using namespace animation_blend_grid_test_support;

constexpr AnimationBlendGridMargin Margin{10, 20, 30, 40};

AnimationBlendAxis Axis(float min, float max, uint32 divisions = 4) noexcept {
    AnimationBlendAxis axis;
    axis.min = min;
    axis.max = max;
    axis.gridDivisions = divisions;
    return axis;
}

TEST(EditorAnimation_BlendGridTransformMapsBothAxes) {
    const AnimationBlendAxis axes[] = {Axis(0, 100), Axis(-1, 1)};
    // 격자는 x 10–370, y 20–260이다.
    const AnimationBlendGridTransform transform(axes, {400, 300}, Margin, true);
    CHECK((transform.Area().min == Vec2{10, 20} && transform.Area().max == Vec2{370, 260}));
    CHECK(transform.IsVisible() && transform.AxisCount() == 2);
    // 세로축은 위로 커진다.
    CHECK((transform.ToLocal({0, -1}, transform.Area()) == Vec2{10, 260}));
    CHECK((transform.ToLocal({100, 1}, transform.Area()) == Vec2{370, 20}));
    CHECK((transform.ToLocal({50, 0}, transform.Area()) == Vec2{190, 140}));
    const Vec2d value = transform.ToValue({100, 80});
    CHECK(Near(value.x, 25) && Near(value.y, 0.5));

    // 범위 밖의 자리는 주는 상자에서 자른다. 값은 자르지 않는다.
    CHECK((transform.ToLocal({200, 0}, transform.Area()) == Vec2{370, 140}));
    CHECK((transform.ToLocal({200, 0}, {{0, 0}, {400, 300}}) == Vec2{400, 140}));
    CHECK(Near(transform.ToValue({400, 140}).x, 100 + 100.0 * 30 / 360));
}

TEST(EditorAnimation_BlendGridTransformKeepsSquare) {
    const AnimationBlendAxis axes[] = {Axis(0, 100), Axis(-1, 1)};
    // 360×240 안의 가장 큰 정사각형을 가운데에 놓는다.
    const AnimationBlendGridTransform square(axes, {400, 300}, Margin, false);
    CHECK((square.Area().min == Vec2{70, 20} && square.Area().max == Vec2{310, 260}));
    // 축이 하나면 맞출 비율이 없다.
    const AnimationBlendGridTransform line({axes, 1}, {400, 300}, Margin, false);
    CHECK((line.Area().min == Vec2{10, 20} && line.Area().max == Vec2{370, 260}));
    CHECK((line.ToLocal({50, 77}, line.Area()) == Vec2{190, 140}));
    CHECK(line.ToValue({190, 30}).y == 0);
    // 여백보다 작은 화면에는 그릴 곳이 없다.
    CHECK(!AnimationBlendGridTransform(axes, {30, 30}, Margin, true).IsVisible());
}

TEST(EditorAnimation_BlendGridTransformCentersUnusableAxis) {
    const float infinite = platform::PlatformMath::Infinity<float>();
    const AnimationBlendAxis axes[] = {Axis(0, 100), Axis(5, 5)};
    const AnimationBlendGridTransform transform(axes, {400, 300}, Margin, true);
    CHECK(transform.IsUsable(0) && !transform.IsUsable(1) && !transform.IsUsable(2));
    CHECK((transform.ToLocal({100, 5}, transform.Area()) == Vec2{370, 140}));
    CHECK(transform.ToValue({10, 20}).y == 0);
    // 비유한 값도 가운데다.
    CHECK(transform.ToLocal({static_cast<double>(infinite), 0}, transform.Area()).x == 190);
}

TEST(EditorAnimation_BlendGridSnapsToLines) {
    AnimationBlendAxis axis = Axis(-10, 10, 4);
    CHECK(Near(SnapAnimationBlendValue(axis, 2.4), 0) &&
          Near(SnapAnimationBlendValue(axis, 2.6), 5));
    // 범위 밖이면 가까운 끝이다.
    CHECK(SnapAnimationBlendValue(axis, 99) == 10 && SnapAnimationBlendValue(axis, -99) == -10);
    CHECK(PlaceAnimationBlendValue(axis, 2.6, false) == 2.6);
    CHECK(PlaceAnimationBlendValue(axis, 99, false) == 10);
    CHECK(Near(PlaceAnimationBlendValue(axis, 2.6, true), 5));
    axis.snapToGrid = true;
    CHECK(Near(PlaceAnimationBlendValue(axis, 2.6, false), 5));
    // 나눌 수 없는 축은 값을 그대로 둔다.
    axis.gridDivisions = 0;
    CHECK(SnapAnimationBlendValue(axis, 2.6) == 2.6);
    axis = Axis(3, 1);
    CHECK(PlaceAnimationBlendValue(axis, 2.6, true) == 2.6);
}

TEST(EditorAnimation_BlendGridStepsByLines) {
    AnimationBlendAxis axis = Axis(-10, 10, 4);
    CHECK(StepAnimationBlendValue(axis, 0, true) == 5 &&
          StepAnimationBlendValue(axis, 0, false) == -5);
    CHECK(StepAnimationBlendValue(axis, 2, true) == 5 &&
          StepAnimationBlendValue(axis, 2, false) == 0);
    // 끝을 넘지 않는다. 범위 밖이면 가까운 끝으로 온다.
    CHECK(StepAnimationBlendValue(axis, 10, true) == 10 &&
          StepAnimationBlendValue(axis, -10, false) == -10);
    CHECK(StepAnimationBlendValue(axis, 99, false) == 10);
    // float로 저장해 눈금에서 조금 벗어난 값도 옆 눈금으로 간다.
    axis = Axis(0, 1, 3);
    const double third = static_cast<double>(1.0f / 3.0f);
    CHECK(Near(StepAnimationBlendValue(axis, third, true), 2.0 / 3.0) &&
          Near(StepAnimationBlendValue(axis, third, false), 0));
    axis.gridDivisions = 0;
    CHECK(StepAnimationBlendValue(axis, 0.4, true) == 0.4);
}

} // namespace animation_blend_grid_transform_tests

} // namespace rocks::editor
