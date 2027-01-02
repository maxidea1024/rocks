#include "AnimationPreviewPositionText.h"

#include <Base/Types.h>
#include <Core/Text/String.h>
#include <Localization/CultureRules.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace animation_preview_position_text {

constexpr TextLiteral PositionFormat =
    Loc("AnimationPreview.Position.Seconds", "{Position} / {Length} s",
        {.note = "The current time and the length of the preview animation, in seconds."});

Text SecondsText(double seconds, Allocator& allocator) noexcept {
    constexpr uint8 Digits = 2;
    TextNumber number = TextNumber::Real(seconds);
    number.minFractionDigits = Digits;
    number.maxFractionDigits = Digits;
    String shown(allocator);
    CultureRules::Root().FormatNumber(number, true, shown);
    return Text::FromValue(shown.View());
}

} // namespace animation_preview_position_text

Text AnimationPreviewPositionText(double position, double length, Allocator& allocator) noexcept {
    using namespace animation_preview_position_text;
    return PositionFormat.Format({{"Position", SecondsText(position, allocator)},
                                  {"Length", SecondsText(length, allocator)}});
}

} // namespace rocks::editor
