#include <UiRender/UiRoundedBoxConstants.h>

namespace rocks::ui {

UiRoundedBoxConstants MakeUiRoundedBoxConstants(const Vec4& screen,
                                                const DrawCommand& command) noexcept {
    if (command.shadowSigma > 0) {
        return {screen,
                {command.shadowSigma, 0.0f, command.roundedSize.x, command.roundedSize.y},
                command.cornerRadius,
                {command.shadowOffset.x, command.shadowOffset.y, command.shadowSpread, 0.0f},
                command.shadowSourceRadius};
    }

    return {screen,
            {0.0f, command.outlineWidth, command.roundedSize.x, command.roundedSize.y},
            command.cornerRadius,
            command.outlineColor,
            {}};
}

} // namespace rocks::ui
