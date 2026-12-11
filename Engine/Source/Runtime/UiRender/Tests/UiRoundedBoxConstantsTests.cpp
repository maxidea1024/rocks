#include <TestSupport/Test.h>
#include <UiRender/UiRoundedBoxConstants.h>

// 둥근 상자 셰이더 상수 배치 시험이다(Docs/Design/UiToolkit 45.3절 3항). 채움 모드는 외곽선 두께·
// 색을, 그림자 모드는 params.x = σ와 outline 자리의 (offset, spread), 원래 반경을 싣는다.

namespace rocks::ui {

TEST(UiRender_RoundedBoxConstantsCarryFillOrShadowValues) {
    const Vec4 screen{0.5f, -0.25f, -1, 1};
    DrawCommand fill;
    fill.roundedBox = true;
    fill.roundedSize = {40, 20};
    fill.cornerRadius = {1, 2, 3, 4};
    fill.outlineWidth = 2;
    fill.outlineColor = {1, 0, 0, 1};
    const UiRoundedBoxConstants filled = MakeUiRoundedBoxConstants(screen, fill);
    CHECK((filled.screen == screen));
    CHECK((filled.params == Vec4{0, 2, 40, 20}));
    CHECK((filled.radii == Vec4{1, 2, 3, 4}));
    CHECK((filled.outline == LinearColor{1, 0, 0, 1}));
    CHECK((filled.shadowSource == Vec4{}));

    DrawCommand shadow = fill;
    shadow.shadowSigma = 3;
    shadow.shadowOffset = {2, -5};
    shadow.shadowSpread = -1;
    shadow.shadowSourceRadius = {6, 6, 0, 0};
    const UiRoundedBoxConstants shadowed = MakeUiRoundedBoxConstants(screen, shadow);
    // 그림자 모드는 외곽선을 그리지 않는다(두께 0, outline 자리는 그림자 값).
    CHECK((shadowed.params == Vec4{3, 0, 40, 20}));
    CHECK((shadowed.outline == LinearColor{2, -5, -1, 0}));
    CHECK((shadowed.shadowSource == Vec4{6, 6, 0, 0}));
    CHECK(sizeof(UiRoundedBoxConstants) == UiRoundedBoxConstantBytes);
}

} // namespace rocks::ui
