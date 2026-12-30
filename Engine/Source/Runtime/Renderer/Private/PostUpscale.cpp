#include <Renderer/PostUpscale.h>

#include <Core/Math/MathUtility.h>

// spatial upscale·양자화 dither CPU 참조다(Docs/Design/Renderer 29.8절 RS6c).
namespace rocks::render {

namespace {

// UE GetBicubic2DCatmullRomSamples 상수다.
constexpr double CatmullRomCenterScale = 1.25;
constexpr double CatmullRomCenterBias = 0.5;
constexpr double CatmullRomEdgeScale = 0.25;
constexpr double CatmullRomEdgeBias = 0.0625;
constexpr double CatmullRomCrossBase = 1.125;
constexpr double CatmullRomCrossScale = 0.5;

struct CatmullRomAxisTerms {
    double fraction = 0.0;
    double base = 0.0;
};

CatmullRomAxisTerms CatmullRomAxis(double coordinate, int32 size) noexcept {
    const double pixel = coordinate * static_cast<double>(size);
    const double integer = math::Floor(pixel - 0.5) + 1.0;
    return CatmullRomAxisTerms{pixel - integer, integer};
}

} // namespace

void ComputeCatmullRomSamples(double u, double v, IntVec2 extent, CatmullRomSamples& out) noexcept {
    const CatmullRomAxisTerms x = CatmullRomAxis(u, extent.x);
    const CatmullRomAxisTerms y = CatmullRomAxis(v, extent.y);
    const double inverseX = 1.0 / static_cast<double>(extent.x);
    const double inverseY = 1.0 / static_cast<double>(extent.y);
    const double fx2 = x.fraction * x.fraction;
    const double fy2 = y.fraction * y.fraction;
    // t0 = (0.25 f² − 0.0625)(1.125 − 0.5 f².yx), w0 = t0 − 2f t0, w3 = t0 + 2f t0.
    const double t0x = (CatmullRomEdgeScale * fx2 - CatmullRomEdgeBias) *
                       (CatmullRomCrossBase - CatmullRomCrossScale * fy2);
    const double t0y = (CatmullRomEdgeScale * fy2 - CatmullRomEdgeBias) *
                       (CatmullRomCrossBase - CatmullRomCrossScale * fx2);
    const double w0x = t0x - 2.0 * x.fraction * t0x;
    const double w3x = t0x + 2.0 * x.fraction * t0x;
    const double w0y = t0y - 2.0 * y.fraction * t0y;
    const double w3y = t0y + 2.0 * y.fraction * t0y;
    const double centerU = (x.base - 0.5) * inverseX;
    const double centerV = (y.base - 0.5) * inverseY;
    const double shiftU =
        ((CatmullRomCenterScale - fx2) * x.fraction + CatmullRomCenterBias) * inverseX;
    const double shiftV =
        ((CatmullRomCenterScale - fy2) * y.fraction + CatmullRomCenterBias) * inverseY;

    out.u[0] = centerU - inverseX;
    out.v[0] = centerV + shiftV;
    out.u[1] = centerU + 2.0 * inverseX;
    out.v[1] = centerV + shiftV;
    out.u[2] = centerU + shiftU;
    out.v[2] = centerV + shiftV;
    out.u[3] = centerU + shiftU;
    out.v[3] = centerV - inverseY;
    out.u[4] = centerU + shiftU;
    out.v[4] = centerV + 2.0 * inverseY;
    out.weights[0] = w0x;
    out.weights[1] = w3x;
    out.weights[2] = 1.0 - w0x - w3x - w0y - w3y;
    out.weights[3] = w0y;
    out.weights[4] = w3y;
}

double PostHalton(uint32 index, uint32 base) noexcept {
    double result = 0.0;
    const double inverse = 1.0 / static_cast<double>(base);
    double fraction = inverse;
    while (index > 0) {
        result += static_cast<double>(index % base) * fraction;
        index /= base;
        fraction *= inverse;
    }

    return result;
}

void PostGrainOffset(uint32 frameIndex, double& x, double& y) noexcept {
    const uint32 index = frameIndex % PostGrainFramePeriod;
    x = PostHalton(index, PostGrainHaltonBaseX);
    y = PostHalton(index, PostGrainHaltonBaseY);
}

} // namespace rocks::render
