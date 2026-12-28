#include "AnimationCurveColor.h"

#include <Core/Hash/Fnv1a.h>
#include <UiCore/ThemeColors.h>

namespace rocks::editor {

namespace animation_curve_color {

// 줄의 바탕 위에서 읽히는 채도와 밝기(HSV)다. 밝은 테마에서는 어두운 선이어야 보인다.
constexpr float Saturation = 0.7f;
constexpr float ValueOnDark = 0.85f;
constexpr float ValueOnLight = 0.35f;
// 바탕의 밝기가 이보다 크면 밝은 테마로 본다. 선형 값이다.
constexpr float LightBackground = 0.2f;
constexpr uint32 FullHue = 360;

} // namespace animation_curve_color

LinearColor AnimationCurveColor(StringView name, const ui::ThemeColors& theme) noexcept {
    using namespace animation_curve_color;
    uint32 hash = Fnv1a32OffsetBasis;
    for (usize index = 0; index < name.ByteCount(); ++index) {
        const char byte = name.Data()[index];
        const char folded = byte >= 'A' && byte <= 'Z' ? static_cast<char>(byte - 'A' + 'a') : byte;
        hash = (hash ^ static_cast<uint8>(folded)) * Fnv1a32Prime;
    }

    // 짧은 이름은 아래 비트가 비슷하다. 위의 비트를 섞는다.
    hash ^= hash >> 15;
    const LinearColor background = theme.Get(ui::ThemeSlot::Recessed);
    const bool isLight = background.LinearRGBToHSV().b > LightBackground;
    return LinearColor(static_cast<float>(hash % FullHue), Saturation,
                       isLight ? ValueOnLight : ValueOnDark, 1.0f)
        .HSVToLinearRGB();
}

} // namespace rocks::editor
