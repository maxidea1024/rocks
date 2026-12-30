#include <UiWidget/Controls/WidgetProgressBarStyle.generated.h>

namespace rocks::ui {

Result<ProgressBarStyle> ToProgressBarStyle(const WidgetProgressBarStyle& style) noexcept {
    auto background = ToStyleBrush(style.backgroundImage);
    auto fill = ToStyleBrush(style.fillImage);
    auto marquee = ToStyleBrush(style.marqueeImage);
    if (!background || !fill || !marquee) {
        return Result<ProgressBarStyle>::Failure(ErrorCode::InvalidArgument);
    }

    ProgressBarStyle converted;
    converted.background = background.Value();
    converted.fill = fill.Value();
    converted.marquee = marquee.Value();
    converted.marqueeImageSize = style.marqueeImage.imageSize;
    return Result<ProgressBarStyle>::Success(converted);
}

} // namespace rocks::ui
