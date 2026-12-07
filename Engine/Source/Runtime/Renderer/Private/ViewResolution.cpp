#include <Renderer/ViewResolution.h>

#include <Core/Math/MathUtility.h>

// view 화면 비율 사각형이다(Docs/Design/Renderer 29.8절 RS6c).
namespace rocks::render {

namespace {

int32 ViewScaleCeil(int32 value, float fraction) noexcept {
    return math::CeilToInt32(static_cast<float>(value) * fraction);
}

int32 ViewAlignUp(int32 value, int32 alignment) noexcept {
    return (value + alignment - 1) / alignment * alignment;
}

bool ViewAxisValid(int32 render, int32 output) noexcept {
    return render >= 1 && output >= 1 &&
           static_cast<int64>(render) * ViewMinResolutionDivisor >= output &&
           static_cast<int64>(render) <= static_cast<int64>(output) * ViewMaxResolutionMultiple;
}

double ViewPixelCount(double height) noexcept {
    return height * height * ViewAutoAspect;
}

} // namespace

float AutoResolutionFraction(int64 displayPixelCount) noexcept {
    const double display = static_cast<double>(displayPixelCount > 1 ? displayPixelCount : 1);
    const double minDisplay = ViewPixelCount(ViewAutoMinDisplayHeight);
    const double midDisplay = ViewPixelCount(ViewAutoMidDisplayHeight);
    const double maxDisplay = ViewPixelCount(ViewAutoMaxDisplayHeight);
    double rendering = 0.0;
    if (display < minDisplay) {
        rendering = display * ViewPixelCount(ViewAutoMinRenderingHeight) / minDisplay;
    } else if (display > maxDisplay) {
        rendering = display * ViewPixelCount(ViewAutoMaxRenderingHeight) / maxDisplay;
    } else {
        const bool upper = display > midDisplay;
        const double lowDisplay = upper ? midDisplay : minDisplay;
        const double highDisplay = upper ? maxDisplay : midDisplay;
        const double lowRendering =
            ViewPixelCount(upper ? ViewAutoMidRenderingHeight : ViewAutoMinRenderingHeight);
        const double highRendering =
            ViewPixelCount(upper ? ViewAutoMaxRenderingHeight : ViewAutoMidRenderingHeight);
        const double t = math::Clamp((display - lowDisplay) / (highDisplay - lowDisplay), 0.0, 1.0);
        rendering = lowRendering + (highRendering - lowRendering) * t;
    }

    return static_cast<float>(math::Sqrt(rendering / display));
}

bool ScaleViewRect(IntVec2 outputMin, IntVec2 outputSize, float fraction,
                   ScaledViewRect& out) noexcept {
    if (outputSize.x < 1 || outputSize.y < 1 || outputMin.x < 0 || outputMin.y < 0 ||
        !(fraction >= ViewMinResolutionFraction) || !(fraction <= ViewMaxResolutionFraction)) {
        return false;
    }

    const IntVec2 size(ViewScaleCeil(outputSize.x, fraction),
                       ViewScaleCeil(outputSize.y, fraction));
    out.size = IntVec2(size.x > 1 ? size.x : 1, size.y > 1 ? size.y : 1);
    out.min = IntVec2(ViewAlignUp(ViewScaleCeil(outputMin.x, fraction), ViewRectMinAlignment),
                      ViewAlignUp(ViewScaleCeil(outputMin.y, fraction), ViewRectMinAlignment));
    return true;
}

bool IsViewResolutionValid(IntVec2 renderSize, IntVec2 outputSize) noexcept {
    return ViewAxisValid(renderSize.x, outputSize.x) && ViewAxisValid(renderSize.y, outputSize.y);
}

} // namespace rocks::render
