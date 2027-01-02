#include "PlantValueText.h"

#include <Core/Text/StringBuilder.h>

namespace rocks::plant {

uint32 PlantValueDigits(PlantPreviewValue value) noexcept {
    switch (value) {
    case PlantPreviewValue::LengthFromRoot:
        return 1;
    case PlantPreviewValue::Radius:
        return 2;
    case PlantPreviewValue::Light:
    case PlantPreviewValue::Ethylene:
        return 3;
    case PlantPreviewValue::None:
    case PlantPreviewValue::Generation:
    case PlantPreviewValue::Age:
        break;
    }

    return 0;
}

Text PlantValueText(float value, uint32 digits) noexcept {
    char storage[64];
    FixedStringBuilder text{Span<char>(storage)};
    Result<void> written = Result<void>::Success();
    switch (digits) {
    case 0:
        written = text.TryAppendFormat("{:.0f}", value);
        break;
    case 1:
        written = text.TryAppendFormat("{:.1f}", value);
        break;
    case 2:
        written = text.TryAppendFormat("{:.2f}", value);
        break;
    default:
        written = text.TryAppendFormat("{:.3f}", value);
        break;
    }

    return written ? Text::FromValue(text.View()) : Text();
}

} // namespace rocks::plant
