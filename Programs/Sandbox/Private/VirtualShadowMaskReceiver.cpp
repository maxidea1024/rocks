#include "VirtualShadowMaskReceiver.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/NoiseTextures.h>
#include <RenderData/MaterialEnums.h>
#include <Renderer/GBufferEncoding.h>
#include <Renderer/RenderView.h>

namespace sandbox {

using namespace rocks;

namespace virtual_shadow_mask_receiver {

// 셰이더의 상수다(VirtualShadowMaskPixel.rsh, VirtualShadowSampling.rsh).
constexpr uint32 NoisePerLight = 6;
constexpr uint32 NoiseStride = 1021;
constexpr uint32 ScreenSamples = 4;
constexpr double ScreenRetreat = 1.5;
constexpr double DensityScale = 0.05;
constexpr double MaxOpacity = 0.999;
constexpr double MinNormalBias = 0.02;
// 반경, 원뿔, 등진 쪽의 판정이 이만큼 안이면 숫자의 오차로 갈린다.
constexpr double ReachTolerance = 1.0e-3;

bool IsModel(uint32 model, ShadingModel wanted) noexcept {
    return model == static_cast<uint32>(wanted);
}

bool MeasuresThickness(uint32 model) noexcept {
    return IsModel(model, ShadingModel::Subsurface) ||
           IsModel(model, ShadingModel::TwoSidedFoliage);
}

bool SkipsScreenRay(uint32 model) noexcept {
    return MeasuresThickness(model) || IsModel(model, ShadingModel::SubsurfaceProfile) ||
           IsModel(model, ShadingModel::Hair) || IsModel(model, ShadingModel::Eye);
}

} // namespace virtual_shadow_mask_receiver

bool VirtualShadowMaskReceiver::BackSideIsBlack(uint32 shadingModel, bool transmission) noexcept {
    using namespace virtual_shadow_mask_receiver;
    return IsModel(shadingModel, ShadingModel::DefaultLit) ||
           IsModel(shadingModel, ShadingModel::Cloth) ||
           (IsModel(shadingModel, ShadingModel::SubsurfaceProfile) && !transmission);
}

bool VirtualShadowMaskReceiver::LoadSurface(const IntVec2& pixel, Surface& out) const noexcept {
    using namespace virtual_shadow_mask_receiver;
    const VirtualShadowMaskWorld::Texels& texels = world_.PixelAt(pixel);
    out.shadingModel = texels.b[3] & render::GBufferShadingModelMask;
    if (!(texels.depth > 0.0f)) {
        return false;
    }

    out.position = world_.PositionOf(pixel);
    const auto channel = [&texels](uint32 shift) noexcept {
        return ((texels.a >> shift) & render::GBufferNormalMax) /
                   static_cast<double>(render::GBufferNormalMax) * 2.0 -
               1.0;
    };
    const Vec3d normal(channel(0), channel(10), channel(20));
    out.normal = normal * (1.0 / normal.Length());
    out.viewDepth = Dot(out.position, render::ViewForwardOf(world_.View()));
    out.opacity = MeasuresThickness(out.shadingModel) ? texels.d[3] / 255.0 : -1.0;
    return !IsModel(out.shadingModel, ShadingModel::Unlit);
}

VirtualShadowMaskReceiver::Reach
VirtualShadowMaskReceiver::Receives(const render::RenderLightDesc& light,
                                    const Surface& surface) const noexcept {
    using namespace virtual_shadow_mask_receiver;
    if ((light.lightingChannels & 1u) == 0) {
        return Reach::No;
    }

    // 모두 양수여야 비춘다.
    double least = 1.0;
    Vec3d toLight = light.direction;
    double distance = 1.0;
    if (light.kind != render::RenderLightKind::Directional) {
        toLight = light.position - (world_.View().cameraLocation + surface.position);
        distance = toLight.Length();
        least = 1.0 - distance / light.attenuationRadius;
        if (light.kind == render::RenderLightKind::Spot) {
            least = math::Min(least, Dot(toLight, light.direction) / distance -
                                         static_cast<double>(light.cosOuterCone));
        } else if (light.kind == render::RenderLightKind::Rect) {
            least = math::Min(least, Dot(toLight, light.direction) / distance);
        }
    }

    if (BackSideIsBlack(surface.shadingModel, light.transmission)) {
        const double extent = static_cast<double>(light.sourceRadius) +
                              static_cast<double>(light.softSourceRadius) +
                              static_cast<double>(light.sourceLength);
        least = math::Min(least, (Dot(surface.normal, toLight) + extent) / distance);
    }

    if (math::Abs(least) < ReachTolerance) {
        return Reach::Uncertain;
    }

    return least > 0.0 ? Reach::Yes : Reach::No;
}

double VirtualShadowMaskReceiver::Noise(const IntVec2& pixel, uint32 slot, uint32 index,
                                        uint32 frame) const noexcept {
    using namespace virtual_shadow_mask_receiver;
    constexpr uint32 Log2Extent = 7;
    static_assert(render::BlueNoise2DExtent == 1u << Log2Extent, "the noise table is 128 wide");
    constexpr uint32 StepX = 3242174889u;
    constexpr uint32 StepY = 2447445414u;
    const uint32 turn = frame + (slot * NoisePerLight + index) * NoiseStride;
    const uint32 mask = render::BlueNoise2DExtent - 1;
    const uint32 x = (static_cast<uint32>(pixel.x) + ((turn * StepX) >> (32 - Log2Extent))) & mask;
    const uint32 y = (static_cast<uint32>(pixel.y) + ((turn * StepY) >> (32 - Log2Extent))) & mask;
    return (render::BlueNoise2DTexels()[usize{y} * render::BlueNoise2DExtent + x] + 0.5) / 256.0;
}

double VirtualShadowMaskReceiver::ScreenReach(const Vec3d& position, const Vec3d& direction,
                                              double reach, double stepNoise) const noexcept {
    using namespace virtual_shadow_mask_receiver;
    constexpr int32 Width = VirtualShadowMaskWorld::ViewWidth;
    constexpr int32 Height = VirtualShadowMaskWorld::ViewHeight;
    const auto project = [this](const Vec3d& point) noexcept {
        const Vec4d clip = world_.View().translatedWorldToClip.TransformVector4(
            Vec4d(point.x, point.y, point.z, 1.0));
        return Vec3d(clip.x, clip.y, clip.z) * (1.0 / clip.w);
    };
    const Vec3d start = project(position);
    const Vec3d across = project(position + direction * reach) - start;
    const Vec2d startPixel((start.x * 0.5 + 0.5) * Width, (0.5 - start.y * 0.5) * Height);
    const IntVec2 first(math::Clamp(static_cast<int32>(startPixel.x), 0, Width - 1),
                        math::Clamp(static_cast<int32>(startPixel.y), 0, Height - 1));
    const float startDepth = DepthAt(first);
    for (uint32 index = 0; index < ScreenSamples; ++index) {
        const double time = (index + 0.5 + stepNoise) / ScreenSamples;
        const IntVec2 place(math::FloorToInt32(startPixel.x + across.x * 0.5 * Width * time),
                            math::FloorToInt32(startPixel.y - across.y * 0.5 * Height * time));
        if (place.x >= 0 && place.y >= 0 && place.x < Width && place.y < Height) {
            const float depth = DepthAt(place);
            if (depth != startDepth && start.z + across.z * time < static_cast<double>(depth)) {
                return reach * math::Max(time - ScreenRetreat / ScreenSamples, 0.0);
            }
        }
    }

    return reach;
}

render::virtual_shadow_rays::Query
VirtualShadowMaskReceiver::Start(const IntVec2& pixel, uint32 slot, const Surface& surface,
                                 const Vec3d& toLight, const render::VirtualShadowRayCounts& counts,
                                 double screenRayLength, uint32 noiseFrame) const noexcept {
    using namespace virtual_shadow_mask_receiver;
    const render::VirtualShadowScreen& screen = world_.Screen();
    const auto noise = [&](uint32 index) noexcept { return Noise(pixel, slot, index, noiseFrame); };
    render::virtual_shadow_rays::Query query;
    query.pixelSize = screen.pixelSize * (screen.orthographic ? 1.0 : surface.viewDepth);
    const double reach =
        screenRayLength * 0.5 * VirtualShadowMaskWorld::ViewHeight * query.pixelSize;
    query.lightNoise = Vec2d(noise(0), noise(1));
    query.texelNoise = Vec2d(noise(2), noise(3));
    query.stepNoise = noise(4);
    query.rays = counts.rays;
    query.samples = counts.samples;
    query.normal = IsModel(surface.shadingModel, ShadingModel::Hair) ? toLight : surface.normal;
    query.push = reach;
    Vec3d position = surface.position;
    if (!SkipsScreenRay(surface.shadingModel)) {
        const double bias =
            screen.normalBias * (screen.orthographic ? 1.0 : surface.position.Length());
        position = position + query.normal * math::Max(bias, MinNormalBias);
        query.push = reach > 0.0 ? ScreenReach(position, toLight, reach, query.stepNoise) : 0.0;
    }

    query.surfaceDistance = surface.position.Length();
    query.position = screen.camera + position;
    return query;
}

double VirtualShadowMaskReceiver::Finish(const shader::ShaderFloat4& cell, const Surface& surface,
                                         double visibility, double distance) noexcept {
    using namespace virtual_shadow_mask_receiver;
    double shadow = math::Clamp((visibility - 0.5) * static_cast<double>(cell.w) + 0.5, 0.0, 1.0);
    if (surface.opacity >= 0.0) {
        const double density = -DensityScale * platform::PlatformMath::Log(
                                                   1.0 - math::Min(surface.opacity, MaxOpacity));
        const double through = platform::PlatformMath::Exp(-density * distance);
        shadow = through + (1.0 - through) * shadow;
        shadow *= shadow;
    }

    return 1.0 + (shadow - 1.0) * static_cast<double>(cell.z);
}

} // namespace sandbox
