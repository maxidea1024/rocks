#include "AnimationPreviewSpeed.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/String.h>
#include <Localization/CultureRules.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace animation_preview_speed {

constexpr TextLiteral SpeedText = Loc("AnimationPreview.Speed.Value", "x{Speed}",
                                      {.note = "A playback speed such as x0.5 or x2.0."});
constexpr TextLiteral CustomText = Loc("AnimationPreview.Speed.Custom", "xCustom");

// Custom의 앞까지 메뉴의 차례다.
constexpr double Speeds[] = {0.1, 0.25, 0.5, 0.75, 1.0, 2.0, 5.0, 10.0};
constexpr usize SpeedCount = sizeof(Speeds) / sizeof(Speeds[0]);
static_assert(SpeedCount == static_cast<usize>(AnimationPreviewSpeedChoice::Custom));

double SpeedOf(AnimationPreviewSpeedChoice choice) noexcept {
    const usize index = static_cast<usize>(choice);
    ROCKS_ASSERT(index < SpeedCount);
    return Speeds[index];
}

Text LabelOf(double speed, uint8 digits, Allocator& allocator) noexcept {
    TextNumber number = TextNumber::Real(speed);
    number.minFractionDigits = digits;
    number.maxFractionDigits = digits;
    String shown(allocator);
    CultureRules::Root().FormatNumber(number, true, shown);
    return SpeedText.Format({{"Speed", Text::FromValue(shown.View())}});
}

uint8 DigitsOf(AnimationPreviewSpeedChoice choice) noexcept {
    return choice == AnimationPreviewSpeedChoice::Quarter ||
                   choice == AnimationPreviewSpeedChoice::ThreeQuarters
               ? uint8{2}
               : uint8{1};
}

} // namespace animation_preview_speed

Result<void> AnimationPreviewSpeed::SetCustom(double speed) noexcept {
    if (!math::IsFinite(speed) || speed < MinCustom) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    custom_ = speed;
    choice_ = AnimationPreviewSpeedChoice::Custom;
    return Result<void>::Success();
}

double AnimationPreviewSpeed::Value() const noexcept {
    return choice_ == AnimationPreviewSpeedChoice::Custom
               ? custom_
               : animation_preview_speed::SpeedOf(choice_);
}

Text AnimationPreviewSpeed::Label(Allocator& allocator) const noexcept {
    using namespace animation_preview_speed;
    return LabelOf(Value(), DigitsOf(choice_), allocator);
}

Text AnimationPreviewSpeed::ChoiceLabel(AnimationPreviewSpeedChoice choice,
                                        Allocator& allocator) noexcept {
    using namespace animation_preview_speed;
    return choice == AnimationPreviewSpeedChoice::Custom
               ? Text(CustomText)
               : LabelOf(SpeedOf(choice), DigitsOf(choice), allocator);
}

} // namespace rocks::editor
