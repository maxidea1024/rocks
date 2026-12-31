#include "VirtualShadowMaskExpectation.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/NoiseTextures.h>
#include <RenderData/MaterialEnums.h>
#include <Renderer/GBufferEncoding.h>
#include <Renderer/LightGrid.h>
#include <Renderer/RenderView.h>
#include <Shared/VirtualShadowPageLayout.h>

namespace sandbox {

using namespace rocks;

namespace virtual_shadow_mask_expectation {

// 셰이더의 상수다(VirtualShadowMaskPixel.rsh, VirtualShadowRays.rsh, VirtualShadowSampling.rsh).
constexpr uint32 NoisePerLight = 6;
constexpr uint32 NoiseStride = 1021;
constexpr uint32 ScreenSamples = 4;
constexpr double ScreenRetreat = 1.5;
constexpr double DensityScale = 0.05;
constexpr double MaxOpacity = 0.999;
constexpr double TransmissionRadius = 0.0436332313;
constexpr double MaskedSinRadius = 0.02;
constexpr double MinNormalBias = 0.02;
// 이보다 크게 다르면 다른 값이다. R16Float의 반올림과 식의 float 오차다.
constexpr double ValueTolerance = 0.004;
// 두께로 읽는 표면은 막은 거리의 오차가 더 실린다.
constexpr double ThicknessTolerance = 0.01;
// 법선과 빛의 내적이 이만큼 안에서 0이면 받는지 아닌지가 숫자의 오차로 정해진다.
constexpr double FacingTolerance = 1.0e-3;
// 셰이더가 광선의 깊이를 구할 때 반올림이 쌓이는 크기다. 1에 가까운 float의 간격 2^-24의 한 배
// 반이다.
constexpr double DepthError = 1.5 / 16777216.0;
// texel 자리의 오차다(16384 안의 float).
constexpr double TexelError = 0.004;
constexpr float NoValue = -1.0f;
constexpr usize PixelCount =
    usize{VirtualShadowMaskScene::ViewWidth} * VirtualShadowMaskScene::ViewHeight;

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

// 빛을 등지면 검은 모델인가다.
bool BackSideIsBlack(uint32 model, bool transmission) noexcept {
    return IsModel(model, ShadingModel::DefaultLit) || IsModel(model, ShadingModel::Cloth) ||
           (IsModel(model, ShadingModel::SubsurfaceProfile) && !transmission);
}

usize IndexOf(const IntVec2& pixel) noexcept {
    return static_cast<usize>(pixel.y * VirtualShadowMaskScene::ViewWidth + pixel.x);
}

} // namespace virtual_shadow_mask_expectation

VirtualShadowMaskExpectation::VirtualShadowMaskExpectation(
    Allocator& allocator, const VirtualShadowMaskScene& scene) noexcept
    : scene_(scene), full_(allocator), accepted_(allocator), states_(allocator) {
}

bool VirtualShadowMaskExpectation::Compute(uint32 light, uint32 layer,
                                           const Settings& settings) noexcept {
    using namespace virtual_shadow_mask_expectation;
    rays_ = settings.counts.rays;
    states_.Clear();
    if (!full_.TryResize(PixelCount) ||
        !accepted_.TryResize(PixelCount * Places * (usize{rays_} + 2)) ||
        !states_.TryResize(PixelCount)) {
        return false;
    }

    for (float& value : accepted_) {
        value = NoValue;
    }

    for (int32 y = 0; y < VirtualShadowMaskScene::ViewHeight; ++y) {
        for (int32 x = 0; x < VirtualShadowMaskScene::ViewWidth; ++x) {
            ComputePixel(light, layer, settings, IntVec2(x, y));
        }
    }

    return true;
}

float VirtualShadowMaskExpectation::DepthAt(const IntVec2& pixel) const noexcept {
    return scene_
        .Pixels()[static_cast<usize>((pixel.y + VirtualShadowMaskScene::ViewTop) *
                                         VirtualShadowMaskScene::SceneWidth +
                                     pixel.x + VirtualShadowMaskScene::ViewLeft)]
        .depth;
}

// 자리는 카메라에서 잰 것이다. 빛을 받는 표면이 아니면 거짓이다.
bool VirtualShadowMaskExpectation::LoadSurface(const IntVec2& pixel, Surface& out) const noexcept {
    using namespace virtual_shadow_mask_expectation;
    const VirtualShadowMaskScene::Texels& texels = scene_.Pixels()[static_cast<usize>(
        (pixel.y + VirtualShadowMaskScene::ViewTop) * VirtualShadowMaskScene::SceneWidth + pixel.x +
        VirtualShadowMaskScene::ViewLeft)];
    out.shadingModel = texels.b[3] & render::GBufferShadingModelMask;
    if (!(texels.depth > 0.0f) || IsModel(out.shadingModel, ShadingModel::Unlit)) {
        return false;
    }

    out.position = scene_.Unproject(
        (pixel.x + 0.5) / VirtualShadowMaskScene::ViewWidth * 2.0 - 1.0,
        1.0 - (pixel.y + 0.5) / VirtualShadowMaskScene::ViewHeight * 2.0, texels.depth);
    const auto channel = [&texels](uint32 shift) noexcept {
        return ((texels.a >> shift) & render::GBufferNormalMax) /
                   static_cast<double>(render::GBufferNormalMax) * 2.0 -
               1.0;
    };
    const Vec3d normal(channel(0), channel(10), channel(20));
    out.normal = normal * (1.0 / normal.Length());
    out.viewDepth = Dot(out.position, render::ViewForwardOf(scene_.View()));
    out.opacity = MeasuresThickness(out.shadingModel) ? texels.d[3] / 255.0 : -1.0;
    return true;
}

double VirtualShadowMaskExpectation::Noise(const IntVec2& pixel, uint32 layer, uint32 index,
                                           uint32 frame) const noexcept {
    using namespace virtual_shadow_mask_expectation;
    constexpr uint32 Log2Extent = 7;
    static_assert(render::BlueNoise2DExtent == 1u << Log2Extent, "the noise table is 128 wide");
    constexpr uint32 StepX = 3242174889u;
    constexpr uint32 StepY = 2447445414u;
    const uint32 turn = frame + (layer * NoisePerLight + index) * NoiseStride;
    const uint32 mask = render::BlueNoise2DExtent - 1;
    const uint32 x = (static_cast<uint32>(pixel.x) + ((turn * StepX) >> (32 - Log2Extent))) & mask;
    const uint32 y = (static_cast<uint32>(pixel.y) + ((turn * StepY) >> (32 - Log2Extent))) & mask;
    return (render::BlueNoise2DTexels()[usize{y} * render::BlueNoise2DExtent + x] + 0.5) / 256.0;
}

double VirtualShadowMaskExpectation::ScreenReach(const Vec3d& position, const Vec3d& direction,
                                                 double reach, double stepNoise) const noexcept {
    using namespace virtual_shadow_mask_expectation;
    constexpr int32 Width = VirtualShadowMaskScene::ViewWidth;
    constexpr int32 Height = VirtualShadowMaskScene::ViewHeight;
    const auto project = [this](const Vec3d& point) noexcept {
        const Vec4d clip = scene_.View().translatedWorldToClip.TransformVector4(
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

double VirtualShadowMaskExpectation::Finish(uint32 light, const Surface& surface, double visibility,
                                            double distance) const noexcept {
    using namespace virtual_shadow_mask_expectation;
    const shader::ShaderFloat4& cell =
        scene_.LightData()[usize{light} * render::ForwardLightFloat4Count +
                           render::ForwardLightShadowRow];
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

// 빛의 방향으로 깊이의 오차만큼, 맵의 두 축으로 texel 자리의 오차만큼 옮긴다.
void VirtualShadowMaskExpectation::FindPlaces(uint32 light, const Surface& surface,
                                              Vec3d (&out)[Places]) const noexcept {
    using namespace virtual_shadow_mask_expectation;
    namespace rays = render::virtual_shadow_rays;
    const VirtualShadowMaskScene::LightPages pages{scene_, light};
    const Span<const render::VirtualShadowClipmapLevel> levels = scene_.Levels(light);
    const rays::DirectionalRays<VirtualShadowMaskScene::LightPages> tracer(
        levels, scene_.Bias(light), scene_.Screen().orthographic, pages);
    uint32 step = tracer.StepAt(surface.position.Length());
    const Vec3d texel = tracer.Project(step, scene_.Screen().camera + surface.position);
    const IntVec2 page(static_cast<int32>(texel.x) / rays::PageTexels,
                       static_cast<int32>(texel.y) / rays::PageTexels);
    step += pages.FindPage(step, page).coarser;
    const render::VirtualShadowProjection& projection = levels[step].projection;
    const Vec3d along = projection.axisZ * (DepthError / tracer.DepthScale(step));
    const Vec3d aside = (projection.axisX + projection.axisY) *
                        (TexelError * render::VirtualShadowTexelSize(projection, 1.0));
    out[0] = surface.position;
    out[1] = surface.position + along;
    out[2] = surface.position - along;
    out[3] = surface.position + aside;
    out[4] = surface.position - aside;
}

void VirtualShadowMaskExpectation::ComputePixel(uint32 light, uint32 layer,
                                                const Settings& settings,
                                                const IntVec2& pixel) noexcept {
    using namespace virtual_shadow_mask_expectation;
    const usize index = IndexOf(pixel);
    PixelState& state = states_[index];
    full_[index] = 0.0f;
    Surface surface;
    if (!LoadSurface(pixel, surface)) {
        return;
    }

    const render::RenderLightDesc& desc = scene_.Light(light);
    if (BackSideIsBlack(surface.shadingModel, desc.transmission)) {
        const double facing =
            Dot(surface.normal, desc.direction) + static_cast<double>(desc.sourceRadius);
        state.uncertain = math::Abs(facing) < FacingTolerance;
        if (facing <= 0.0) {
            return;
        }
    }

    state.received = true;
    if (!scene_.HasMaps(light)) {
        full_[index] = 1.0f;
        return;
    }

    Vec3d places[Places];
    FindPlaces(light, surface, places);
    const usize stride = usize{rays_} + 2;
    for (uint32 place = 0; place < Places; ++place) {
        surface.position = places[place];
        float* const values = &accepted_[(index * Places + place) * stride];
        const uint32 blocked = TracePixel(light, layer, settings, pixel, surface, values);
        if (place == 0) {
            state.blocked = blocked;
            full_[index] = values[0];
        }
    }
}

uint32 VirtualShadowMaskExpectation::TracePixel(uint32 light, uint32 layer,
                                                const Settings& settings, const IntVec2& pixel,
                                                const Surface& surface, float* out) const noexcept {
    using namespace virtual_shadow_mask_expectation;
    namespace rays = render::virtual_shadow_rays;
    const render::RenderLightDesc& desc = scene_.Light(light);
    const render::VirtualShadowScreen& screen = scene_.Screen();
    const double reach = settings.screenRayLength * 0.5 * VirtualShadowMaskScene::ViewHeight *
                         screen.pixelSize * (screen.orthographic ? 1.0 : surface.viewDepth);
    const auto noise = [&](uint32 number) noexcept {
        return Noise(pixel, layer, number, settings.noiseFrame);
    };
    rays::Query query;
    query.lightNoise = Vec2d(noise(0), noise(1));
    query.texelNoise = Vec2d(noise(2), noise(3));
    query.stepNoise = noise(4);
    query.rays = settings.counts.rays;
    query.samples = settings.counts.samples;
    query.normal =
        IsModel(surface.shadingModel, ShadingModel::Hair) ? desc.direction : surface.normal;
    query.push = reach;
    Vec3d position = surface.position;
    if (!SkipsScreenRay(surface.shadingModel)) {
        const double bias =
            screen.normalBias * (screen.orthographic ? 1.0 : surface.position.Length());
        position = position + query.normal * math::Max(bias, MinNormalBias);
        query.push =
            reach > 0.0 ? ScreenReach(position, desc.direction, reach, query.stepNoise) : 0.0;
    }

    // 배율은 pass에 float로 간다.
    double sinRadius = static_cast<double>(desc.sourceRadius) * settings.sourceAngleScale;
    if (surface.opacity >= 0.0) {
        const double widened = math::Sin((1.0 - surface.opacity) * TransmissionRadius);
        sinRadius = math::Max(
            sinRadius, scene_.UsesMask(light) ? math::Min(widened, MaskedSinRadius) : widened);
    }

    query.camera = screen.camera;
    query.position = screen.camera + position;
    const VirtualShadowMaskScene::LightPages pages{scene_, light};
    const rays::DirectionalRays<VirtualShadowMaskScene::LightPages> tracer(
        scene_.Levels(light), scene_.Bias(light), screen.orthographic, pages);
    rays::RayOutcome outcomes[render::VirtualShadowMaxRays];
    const rays::Answer answer =
        tracer.Trace(desc.direction, sinRadius, query, Span<rays::RayOutcome>(outcomes, rays_));
    out[0] = static_cast<float>(Finish(light, surface, answer.visibility, answer.distance));
    uint32 blocked = 0;
    double distance = 0.0;
    bool allBlocked = true;
    if (!outcomes[0].blocked) {
        out[1] = static_cast<float>(Finish(light, surface, 1.0, 0.0));
    }

    for (uint32 ray = 0; ray < rays_; ++ray) {
        blocked += outcomes[ray].blocked ? 1u : 0u;
        allBlocked = allBlocked && outcomes[ray].blocked;
        distance += outcomes[ray].distance;
        // 둘째 광선부터 끝낼 수 있다.
        if (allBlocked && ray >= 1) {
            out[ray + 1] = static_cast<float>(Finish(light, surface, 0.0, distance / (ray + 1)));
        }
    }

    return blocked;
}

VirtualShadowMaskExpectation::Difference
VirtualShadowMaskExpectation::Compare(Span<const float> actual) const noexcept {
    using namespace virtual_shadow_mask_expectation;
    Difference result;
    double sum = 0.0;
    double worst = 0.0;
    for (int32 y = 0; y < VirtualShadowMaskScene::ViewHeight; ++y) {
        for (int32 x = 0; x < VirtualShadowMaskScene::ViewWidth; ++x) {
            const IntVec2 pixel(x, y);
            const usize index = IndexOf(pixel);
            const PixelState& state = states_[index];
            if (state.uncertain) {
                continue;
            }

            const double value = static_cast<double>(actual[index]);
            const double wanted = static_cast<double>(full_[index]);
            if (!state.received) {
                if (value != 0.0) {
                    ++result.unreceived;
                    ++result.different;
                }

                continue;
            }

            ++result.pixels;
            result.partial += state.blocked > 0 && state.blocked < rays_ ? 1u : 0u;
            sum += value - wanted;
            Surface surface;
            const bool measures = LoadSurface(pixel, surface) && surface.opacity >= 0.0;
            const double tolerance = measures ? ThicknessTolerance : ValueTolerance;
            double nearest = math::Abs(value - wanted);
            const usize stride = usize{rays_} + 2;
            const usize count = Places * stride;
            double low = wanted;
            double high = wanted;
            for (usize number = 0; number < count; ++number) {
                const float other = accepted_[index * count + number];
                // 끝까지 쏜 값은 옮긴 자리들의 값 사이면 된다. 광선마다 반올림이 달라 그 사이의
                // 값도 나온다.
                if (other != NoValue && number % stride == 0) {
                    low = math::Min(low, static_cast<double>(other));
                    high = math::Max(high, static_cast<double>(other));
                }

                if (other != NoValue) {
                    nearest = math::Min(nearest, math::Abs(value - static_cast<double>(other)));
                }
            }

            if (value >= low && value <= high) {
                nearest = 0.0;
            }

            // NaN도 다른 값이다.
            if (!(nearest <= tolerance)) {
                ++result.different;
                if (!(nearest <= worst)) {
                    worst = nearest;
                    result.worst = pixel;
                    result.worstActual = value;
                    result.worstExpected = wanted;
                }
            }
        }
    }

    result.meanDifference = math::Abs(sum) / math::Max(result.pixels, 1u);
    return result;
}

} // namespace sandbox
