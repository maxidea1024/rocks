#include <UiRender/UiDistanceFieldConstants.h>

namespace rocks::ui {

namespace {

// UE는 spread의 절반을 화면 spread 계산에 쓴다(ElementBatcher 3591행 .5f * InvTextureSize *
// PixelSpread).
constexpr float DistanceFieldHalfSpread = 0.5f;

} // namespace

UiDistanceFieldConstants MakeUiDistanceFieldConstants(const Vec4& screen,
                                                      const DrawCommand& command) noexcept {
    const PaintDistanceField& field = command.distanceField;
    const float halfSpread = DistanceFieldHalfSpread * field.pixelSpread;
    return {screen,
            {halfSpread, halfSpread, field.bias, field.emSpread},
            {field.multichannel ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f}};
}

} // namespace rocks::ui
