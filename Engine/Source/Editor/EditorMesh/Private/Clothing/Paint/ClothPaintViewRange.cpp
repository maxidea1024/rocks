#include "ClothPaintViewRange.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <EditorMesh/ClothPaintSettings.h>

namespace rocks::editor {

namespace {

// UE SMALL_NUMBER다.
constexpr float ClothPaintSmallestViewMin = 1.0e-8f;

struct ClothValueRange {
    void Add(float value) noexcept {
        min = math::Min(min, value);
        max = math::Max(max, value);
    }

    bool IsEmpty() const noexcept {
        return min > max;
    }

    float min = NumericLimits<float>::Max();
    float max = -NumericLimits<float>::Max();
};

} // namespace

ClothPaintViewRange ClothPaintViewRangeOf(const ClothPaintSettings& settings, ClothPaintTool tool,
                                          Span<const float> values) noexcept {
    if (!settings.autoViewRange) {
        return {.min = math::Max(settings.viewMin, ClothPaintSmallestViewMin),
                .max = settings.viewMax};
    }

    ClothValueRange range;
    for (const float value : values) {
        range.Add(value);
    }

    switch (tool) {
    case ClothPaintTool::Brush:
        range.Add(settings.paintValue);
        break;
    case ClothPaintTool::Gradient:
        range.Add(settings.gradientStartValue);
        range.Add(settings.gradientEndValue);
        break;
    case ClothPaintTool::Smooth:
        break;
    case ClothPaintTool::Fill:
        range.Add(settings.fillValue);
        break;
    }

    if (range.IsEmpty()) {
        return {.min = ClothPaintSmallestViewMin, .max = 0.0f};
    }

    return {.min = math::Max(range.min, ClothPaintSmallestViewMin), .max = range.max};
}

} // namespace rocks::editor
