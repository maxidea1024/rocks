#include "VirtualShadowMaskExpectation.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Renderer/LightGrid.h>
#include <Shared/VirtualShadowPageLayout.h>

namespace sandbox {

using namespace rocks;

namespace virtual_shadow_mask_expectation {

// 셰이더의 상수다(VirtualShadowMaskPixel.rsh, VirtualShadowRays.rsh).
constexpr double TransmissionRadius = 0.0436332313;
constexpr double MaskedSinRadius = 0.02;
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
constexpr usize PixelCount = VirtualShadowMaskWorld::ViewPixels;

usize IndexOf(const IntVec2& pixel) noexcept {
    return static_cast<usize>(pixel.y * VirtualShadowMaskWorld::ViewWidth + pixel.x);
}

} // namespace virtual_shadow_mask_expectation

VirtualShadowMaskExpectation::VirtualShadowMaskExpectation(
    Allocator& allocator, const VirtualShadowMaskScene& scene) noexcept
    : scene_(scene), receiver_(scene.World()), full_(allocator), accepted_(allocator),
      states_(allocator) {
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

    for (int32 y = 0; y < VirtualShadowMaskWorld::ViewHeight; ++y) {
        for (int32 x = 0; x < VirtualShadowMaskWorld::ViewWidth; ++x) {
            ComputePixel(light, layer, settings, IntVec2(x, y));
        }
    }

    return true;
}

// 빛의 방향으로 깊이의 오차만큼, 맵의 두 축으로 texel 자리의 오차만큼 옮긴다.
void VirtualShadowMaskExpectation::FindPlaces(uint32 light, const Surface& surface,
                                              Vec3d (&out)[Places]) const noexcept {
    using namespace virtual_shadow_mask_expectation;
    namespace rays = render::virtual_shadow_rays;
    const VirtualShadowMaskScene::LightPages pages = scene_.PagesOf(light);
    const Span<const render::VirtualShadowClipmapLevel> levels = scene_.Levels(light);
    const rays::DirectionalRays<VirtualShadowMaskScene::LightPages> tracer(
        levels, scene_.Bias(light), scene_.World().Screen().orthographic, pages);
    uint32 step = tracer.StepAt(surface.position.Length());
    const Vec3d texel = tracer.Project(step, scene_.World().Screen().camera + surface.position);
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
    if (!receiver_.LoadSurface(pixel, surface)) {
        return;
    }

    const render::RenderLightDesc& desc = scene_.Light(light);
    if (VirtualShadowMaskReceiver::BackSideIsBlack(surface.shadingModel, desc.transmission)) {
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
    rays::Query query = receiver_.Start(pixel, layer, surface, desc.direction, settings.counts,
                                        settings.screenRayLength, settings.noiseFrame);
    // 배율은 pass에 float로 간다.
    double sinRadius = static_cast<double>(desc.sourceRadius) * settings.sourceAngleScale;
    if (surface.opacity >= 0.0) {
        const double widened = math::Sin((1.0 - surface.opacity) * TransmissionRadius);
        sinRadius = math::Max(
            sinRadius, scene_.UsesMask(light) ? math::Min(widened, MaskedSinRadius) : widened);
    }

    const VirtualShadowMaskScene::LightPages pages = scene_.PagesOf(light);
    const rays::DirectionalRays<VirtualShadowMaskScene::LightPages> tracer(
        scene_.Levels(light), scene_.Bias(light), scene_.World().Screen().orthographic, pages);
    const shader::ShaderFloat4& cell =
        scene_.LightData()[usize{light} * render::ForwardLightFloat4Count +
                           render::ForwardLightShadowRow];
    const auto finish = [&](double visibility, double distance) noexcept {
        return static_cast<float>(
            VirtualShadowMaskReceiver::Finish(cell, surface, visibility, distance));
    };
    rays::RayOutcome outcomes[render::VirtualShadowMaxRays];
    const rays::Answer answer =
        tracer.Trace(desc.direction, sinRadius, query, Span<rays::RayOutcome>(outcomes, rays_));
    out[0] = finish(answer.visibility, answer.distance);
    uint32 blocked = 0;
    double distance = 0.0;
    bool allBlocked = true;
    if (!outcomes[0].blocked) {
        out[1] = finish(1.0, 0.0);
    }

    for (uint32 ray = 0; ray < rays_; ++ray) {
        blocked += outcomes[ray].blocked ? 1u : 0u;
        allBlocked = allBlocked && outcomes[ray].blocked;
        distance += outcomes[ray].distance;
        // 둘째 광선부터 끝낼 수 있다.
        if (allBlocked && ray >= 1) {
            out[ray + 1] = finish(0.0, distance / (ray + 1));
        }
    }

    return blocked;
}

VirtualShadowMaskExpectation::Difference
VirtualShadowMaskExpectation::Compare(Span<const float> actual) const noexcept {
    using namespace virtual_shadow_mask_expectation;
    Difference result;
    double sum = 0.0;
    double rawSum = 0.0;
    double worst = 0.0;
    for (int32 y = 0; y < VirtualShadowMaskWorld::ViewHeight; ++y) {
        for (int32 x = 0; x < VirtualShadowMaskWorld::ViewWidth; ++x) {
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
            rawSum += value - wanted;
            Surface surface;
            const bool measures = receiver_.LoadSurface(pixel, surface) && surface.opacity >= 0.0;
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

            sum += value - math::Clamp(value, low, high);
            result.ambiguous += high - low > tolerance ? 1u : 0u;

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
    result.rawMeanDifference = math::Abs(rawSum) / math::Max(result.pixels, 1u);
    return result;
}

} // namespace sandbox
