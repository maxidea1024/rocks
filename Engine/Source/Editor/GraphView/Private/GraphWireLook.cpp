#include <Core/Math/MathUtility.h>
#include <GraphView/GraphDomainVisuals.h>
#include <GraphView/GraphWireLook.h>

namespace rocks::editor {

namespace {

LinearColor LerpColor(LinearColor from, LinearColor to, float alpha) noexcept {
    return {from.r + (to.r - from.r) * alpha, from.g + (to.g - from.g) * alpha,
            from.b + (to.b - from.b) * alpha, from.a + (to.a - from.a) * alpha};
}

} // namespace

GraphWireLook ComputeWireLook(LinearColor baseColor, nodegraph::PinKind kind, bool orphan,
                              bool disabledEnd, bool inactiveEnd) noexcept {
    GraphWireLook look;
    look.color = orphan ? GraphErrorColor : inactiveEnd ? GraphInactiveWireColor : baseColor;
    look.thickness =
        kind == nodegraph::PinKind::Flow ? GraphFlowWireThickness : GraphDataWireThickness;
    if (disabledEnd) {
        look.color = look.color * GraphDisabledWireColorScale;
        look.thickness = GraphDisabledWireThickness;
    }

    return look;
}

float ComputeWireHoverFraction(double secondsSinceHover) noexcept {
    const double x = secondsSinceHover - GraphWireHoverFadeDelay;
    if (x <= 0.0) {
        return 0.0f;
    }

    if (x >= GraphWireHoverFadePeriod) {
        return 1.0f;
    }

    const float t = static_cast<float>(x / GraphWireHoverFadePeriod);
    return t * t * (3.0f - 2.0f * t);
}

GraphWireLook ApplyWireEmphasis(const GraphWireLook& look, bool emphasize, float darkFraction,
                                float fraction) noexcept {
    GraphWireLook out = look;
    if (emphasize) {
        const float scale = look.thickness < GraphWireEmphasisThinLimit
                                ? GraphWireEmphasisThinScale
                                : GraphWireEmphasisThickScale;
        out.thickness = look.thickness + (look.thickness * scale - look.thickness) * fraction;
        out.color = LerpColor(look.color, GraphWireLightenedColor,
                              GraphWireEmphasisLightFraction * fraction);
        return out;
    }

    out.color = LerpColor(look.color, GraphWireDarkenedColor, darkFraction * fraction);
    return out;
}

} // namespace rocks::editor
