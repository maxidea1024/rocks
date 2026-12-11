#include <Renderer/Distortion.h>

#include <Core/Math/MathUtility.h>

// 굴절 offset CPU 참조다(Docs/Design/Renderer 28.4절 RS5c).
namespace rocks::render {

namespace {

// 공기의 굴절률이다(UE AirIOR).
constexpr double DistortionAirIor = 1.0;
// F0 → IOR 변환의 F0 상한이다(UE DielectricF0ToIor).
constexpr double DistortionMaxF0 = 0.99;
// 투과 rgb 평균의 채널 가중이다(UE Merge GreyScaleModulateColorBackgroundVisibility — 1/3).
constexpr double DistortionGreyTransmittanceWeight = 1.0 / 3.0;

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

bool StandardTranslucencySeparated(bool enabled, bool separationAllowed, bool hasDistortion,
                                   uint32 sampleCount) noexcept {
    return enabled && separationAllowed && hasDistortion && sampleCount == 1;
}

void AccumulateSeparatedTranslucency(SeparatedTranslucency& accumulated, BlendMode mode,
                                     const Vec3d& rgb, double alpha) noexcept {
    switch (mode) {
    case BlendMode::Translucent:
        accumulated.color = rgb * alpha + accumulated.color * (1.0 - alpha);
        accumulated.alpha *= 1.0 - alpha;
        break;
    case BlendMode::Additive:
        accumulated.color = accumulated.color + rgb;
        accumulated.alpha *= 1.0 - alpha;
        break;
    case BlendMode::AlphaComposite:
        accumulated.color = rgb + accumulated.color * (1.0 - alpha);
        accumulated.alpha *= 1.0 - alpha;
        break;
    case BlendMode::Modulate:
        accumulated.color = Vec3d(accumulated.color.x * rgb.x, accumulated.color.y * rgb.y,
                                  accumulated.color.z * rgb.z);
        accumulated.transmittance =
            Vec3d(accumulated.transmittance.x * rgb.x, accumulated.transmittance.y * rgb.y,
                  accumulated.transmittance.z * rgb.z);
        break;
    default:
        break;
    }
}

Vec3d BlendTranslucentDirect(const Vec3d& destination, BlendMode mode, const Vec3d& rgb,
                             double alpha) noexcept {
    switch (mode) {
    case BlendMode::Translucent:
        return rgb * alpha + destination * (1.0 - alpha);
    case BlendMode::Additive:
        return destination + rgb;
    case BlendMode::AlphaComposite:
        return rgb + destination * (1.0 - alpha);
    case BlendMode::Modulate:
        return Vec3d(destination.x * rgb.x, destination.y * rgb.y, destination.z * rgb.z);
    default:
        return destination;
    }
}

Vec4d CompositeSeparatedTranslucency(const Vec4d& scene,
                                     const SeparatedTranslucency& separated) noexcept {
    const double visible = separated.alpha;
    const Vec3d& transmittance = separated.transmittance;
    const double grey =
        (transmittance.x + transmittance.y + transmittance.z) * DistortionGreyTransmittanceWeight;
    return Vec4d(scene.x * visible * transmittance.x + separated.color.x,
                 scene.y * visible * transmittance.y + separated.color.y,
                 scene.z * visible * transmittance.z + separated.color.z, scene.w * visible * grey);
}

} // namespace rocks::render
