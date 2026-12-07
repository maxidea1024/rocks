#include <Renderer/Distortion.h>

#include <Core/Math/MathUtility.h>

// 굴절 offset CPU 참조다(Docs/Design/Renderer 28.4절 RS5c).
namespace rocks::render {

namespace {

// 공기의 굴절률이다(UE AirIOR).
constexpr double DistortionAirIor = 1.0;
// F0 → IOR 변환의 F0 상한이다(UE DielectricF0ToIor).
constexpr double DistortionMaxF0 = 0.99;

double DistortionSaturate(double value) noexcept {
    return math::Clamp(value, 0.0, 1.0);
}

} // namespace

DistortionOffset ComputeDistortionOffset(const DistortionSurface& surface,
                                         const DistortionView& view) noexcept {
    Vec2d viewport(0.0, 0.0);
    const Vec2d normal(surface.viewNormal.x, surface.viewNormal.y);
    switch (surface.method) {
    case material::RefractionMethod::IndexOfRefraction:
        viewport = normal * (surface.data.x - DistortionAirIor);
        break;
    case material::RefractionMethod::PixelNormalOffset:
        viewport = (Vec2d(surface.vertexViewNormal.x, surface.vertexViewNormal.y) - normal) *
                   (surface.data.x - DistortionAirIor);
        break;
    case material::RefractionMethod::Offset2D:
        viewport = surface.data;
        break;
    case material::RefractionMethod::IndexOfRefractionFromF0: {
        const double f0 = math::Min(math::Max(surface.f0.x, math::Max(surface.f0.y, surface.f0.z)),
                                    DistortionMaxF0);
        const double ior = 2.0 / (1.0 - math::Sqrt(f0)) - 1.0;
        viewport = normal * (ior - DistortionAirIor);
        break;
    }
    default:
        break;
    }

    DistortionOffset out;
    Vec2d buffer(viewport.x * view.renderWidth / view.bufferWidth,
                 viewport.y * view.renderHeight / view.bufferHeight);
    out.clipped = math::Abs(buffer.x) < 1.0 / view.bufferWidth &&
                  math::Abs(buffer.y) < 1.0 / view.bufferHeight;
    const double ratio = view.renderWidth / view.renderHeight;
    buffer.x *= view.renderWidth * DistortionOffsetFudge * view.viewToClip00;
    buffer.y *= view.renderHeight * -DistortionOffsetFudge * ratio * view.viewToClip00;
    out.offset = buffer;
    return out;
}

double DistortionDepthWeight(double sceneDepth, double pixelDepth, double depthBias) noexcept {
    const double bias = -depthBias;
    const double range = math::Clamp(math::Abs(bias * 0.5), 0.0, DistortionMaxDepthRange);
    return DistortionSaturate((sceneDepth - pixelDepth) / math::Max(1.0, range) + bias);
}

} // namespace rocks::render
