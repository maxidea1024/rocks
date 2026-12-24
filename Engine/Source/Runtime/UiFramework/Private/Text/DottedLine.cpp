#include <UiFramework/Text/DottedLine.h>

#include <Core/Math/MathUtility.h>

namespace rocks::ui {

namespace {

// 점선 무늬의 칠·빔 길이(px)다(UE "Old/HyperlinkDotted").
constexpr float DottedDashLength = 1.0f;
constexpr float DottedGapLength = 1.0f;

} // namespace

Result<void> PaintDottedLine(PaintList& list, const Geometry& area, float left, float right,
                             float y, float thickness, float phaseOrigin, LinearColor color,
                             int32 layer) noexcept {
    const float period = DottedDashLength + DottedGapLength;
    for (float start = phaseOrigin + math::Floor((left - phaseOrigin) / period) * period;
         start < right; start += period) {
        const float from = math::Max(start, left);
        const float to = math::Min(start + DottedDashLength, right);
        if (to <= from) {
            continue;
        }

        const auto dash = area.MakeChild({to - from, thickness}, {1, 0, 0, 1, from, y}, {}, {});
        auto added = list.TryAddBox({dash, color, layer});
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
