#include "VirtualShadowLocalMaskExpectation.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <Renderer/LightGrid.h>
#include <Renderer/VirtualShadowLocalRays.h>
#include <Renderer/VirtualShadowProjection.h>

namespace sandbox {

using namespace rocks;

namespace virtual_shadow_local_mask_expectation {

namespace mask_bits = render::virtual_shadow_mask;

// 셰이더의 잡음 자리다(VirtualShadowLocalMask.rsf).
constexpr uint32 NoiseSlot = 16;
constexpr uint32 PackNoise = 5;
constexpr uint32 ContactRow = 9;
// 칸의 경계에 있어 견주지 않는 화소의 수다.
constexpr uint32 Skipped = NumericLimits<uint32>::Max();
// 식의 float 오차와, 두께로 읽는 표면에서 막은 거리에 실리는 오차다. 양자화의 경계를 넘을 수 있다.
constexpr double ValueTolerance = 0.002;
constexpr double ThicknessTolerance = 0.01;
// 반경, 원뿔, 등진 쪽의 판정이 이만큼 안이면 숫자의 오차로 갈린다.
constexpr double ReachTolerance = 1.0e-3;
// 화면의 점과 광원의 자리를 float로 담는 오차다: 2^-24의 네 배를 카메라와 광원까지의 거리에 곱한다.
constexpr double PositionError = 4.0 / 16777216.0;
// texel 자리의 오차다(16384 안의 float).
constexpr double TexelError = 0.004;

usize IndexOf(const IntVec2& pixel) noexcept {
    return static_cast<usize>(pixel.y * VirtualShadowMaskWorld::ViewWidth + pixel.x);
}

} // namespace virtual_shadow_local_mask_expectation

VirtualShadowLocalMaskExpectation::VirtualShadowLocalMaskExpectation(
    Allocator& allocator, const VirtualShadowLocalMaskScene& scene) noexcept
    : scene_(scene), receiver_(scene.World()), values_(allocator), states_(allocator),
      counts_(allocator) {
}

bool VirtualShadowLocalMaskExpectation::Compute(const Settings& settings) noexcept {
    values_.Clear();
    states_.Clear();
    counts_.Clear();
    if (!values_.TryResize(VirtualShadowMaskWorld::ViewPixels) ||
        !states_.TryResize(VirtualShadowMaskWorld::ViewPixels * Slots) ||
        !counts_.TryResize(VirtualShadowMaskWorld::ViewPixels)) {
        return false;
    }

    for (int32 y = 0; y < VirtualShadowMaskWorld::ViewHeight; ++y) {
        for (int32 x = 0; x < VirtualShadowMaskWorld::ViewWidth; ++x) {
            ComputePixel(settings, IntVec2(x, y));
        }
    }

    return true;
}

void VirtualShadowLocalMaskExpectation::ComputePixel(const Settings& settings,
                                                     const IntVec2& pixel) noexcept {
    using namespace virtual_shadow_local_mask_expectation;
    const usize index = IndexOf(pixel);
    VirtualShadowMaskReceiver::Surface surface;
    if (!receiver_.LoadSurface(pixel, surface)) {
        return;
    }

    const render::LightGridLayout& layout = scene_.Layout();
    const uint32 slice = render::LightGridSliceFromDepth(layout, surface.viewDepth);
    // 깊이의 단이 float의 오차로 갈리는 화소다.
    if (render::LightGridSliceFromDepth(layout, surface.viewDepth * (1.0 - 1.0e-5)) != slice ||
        render::LightGridSliceFromDepth(layout, surface.viewDepth * (1.0 + 1.0e-5)) != slice) {
        counts_[index] = Skipped;
        return;
    }

    const uint32 cell = layout.CellIndex(static_cast<uint32>(pixel.x) / layout.pixelSize,
                                         static_cast<uint32>(pixel.y) / layout.pixelSize, slice);
    uint32 slot = 0;
    for (uint32 entry = 0; entry < scene_.LightsIn(cell); ++entry) {
        const uint32 light = scene_.LightAt(cell, entry);
        const shader::ShaderFloat4* const cells = scene_.CellsOf(light);
        if (!mask_bits::TakesSlot(cells[render::ForwardLightShadowRow].y, cells[ContactRow].w)) {
            continue;
        }

        if (slot < Slots) {
            ComputeSlot(settings, pixel, slot, light, surface);
        }

        ++slot;
    }

    counts_[index] = slot;
}

VirtualShadowLocalMaskExpectation::Reach VirtualShadowLocalMaskExpectation::Receives(
    uint32 light, const VirtualShadowMaskReceiver::Surface& surface) const noexcept {
    using namespace virtual_shadow_local_mask_expectation;
    const render::RenderLightDesc& desc = scene_.Light(light);
    if ((desc.lightingChannels & 1u) == 0) {
        return Reach::No;
    }

    const Vec3d toLight = desc.position - (scene_.World().View().cameraLocation + surface.position);
    const double distance = toLight.Length();
    // 셋 다 양수여야 비춘다.
    double least = 1.0 - distance / desc.attenuationRadius;
    if (desc.kind == render::RenderLightKind::Spot) {
        least = math::Min(least, Dot(toLight, desc.direction) / distance -
                                     static_cast<double>(desc.cosOuterCone));
    } else if (desc.kind == render::RenderLightKind::Rect) {
        least = math::Min(least, Dot(toLight, desc.direction) / distance);
    }

    if (VirtualShadowMaskReceiver::BackSideIsBlack(surface.shadingModel, desc.transmission)) {
        const double extent = static_cast<double>(desc.sourceRadius) +
                              static_cast<double>(desc.softSourceRadius) +
                              static_cast<double>(desc.sourceLength);
        least = math::Min(least, (Dot(surface.normal, toLight) + extent) / distance);
    }

    if (math::Abs(least) < ReachTolerance) {
        return Reach::Uncertain;
    }

    return least > 0.0 ? Reach::Yes : Reach::No;
}

void VirtualShadowLocalMaskExpectation::ComputeSlot(
    const Settings& settings, const IntVec2& pixel, uint32 slot, uint32 light,
    VirtualShadowMaskReceiver::Surface surface) noexcept {
    using namespace virtual_shadow_local_mask_expectation;
    const usize index = IndexOf(pixel);
    SlotState& state = states_[index * Slots + slot];
    const Reach reach = Receives(light, surface);
    state.uncertain = reach == Reach::Uncertain;
    if (reach != Reach::Yes) {
        return;
    }

    const double noise = receiver_.Noise(pixel, NoiseSlot + slot, PackNoise, settings.noiseFrame);
    if (!scene_.HasMaps(light)) {
        mask_bits::Pack(values_[index], slot, 1.0, noise);
        state.accepted = 1u << mask_bits::SlotMax;
        return;
    }

    const double tolerance = surface.opacity >= 0.0 ? ThicknessTolerance : ValueTolerance;
    const auto accept = [&](double low, double high) noexcept {
        for (uint32 bits = mask_bits::Quantize(low - tolerance, noise);
             bits <= mask_bits::Quantize(high + tolerance, noise); ++bits) {
            state.accepted = static_cast<uint16>(state.accepted | 1u << bits);
        }
    };

    // 빛 쪽으로 자리의 오차만큼, 옆으로 texel 자리의 오차만큼 옮긴다.
    const Vec3d start = surface.position;
    const Vec3d camera = scene_.World().View().cameraLocation;
    const Vec3d toLight = scene_.Light(light).position - (camera + start);
    const double distance = toLight.Length();
    const Vec3d axis = toLight * (1.0 / distance);
    const Vec3d side =
        Cross(axis, math::Abs(axis.z) < 0.7 ? Vec3d(0.0, 0.0, 1.0) : Vec3d(1.0, 0.0, 0.0));
    const double error = PositionError * (start.Length() + distance);
    const double texel =
        TexelError * render::VirtualShadowTexelSize(scene_.Faces(light)[0], distance);
    const Vec3d along = axis * error;
    const Vec3d aside = (side + Cross(axis, side)) * (math::Max(error, texel) / side.Length());
    const Vec3d moves[Places] = {Vec3d(0.0, 0.0, 0.0), along, along * -1.0, aside, aside * -1.0};
    double low = 0.0;
    double high = 0.0;
    for (uint32 place = 0; place < Places; ++place) {
        surface.position = start + moves[place];
        const Traced traced = Trace(settings, pixel, slot, light, surface);
        if (place == 0) {
            mask_bits::Pack(values_[index], slot, traced.full, noise);
            state.partial = traced.blocked > 0 && traced.blocked < settings.counts.rays;
            low = traced.full;
            high = traced.full;
        }

        low = math::Min(low, traced.full);
        high = math::Max(high, traced.full);
        for (uint32 count = 0; count <= settings.counts.rays; ++count) {
            if (traced.early[count] >= 0.0) {
                accept(traced.early[count], traced.early[count]);
            }
        }
    }

    // 광선마다 반올림이 달라 옮긴 자리들의 값 사이도 나온다.
    accept(low, high);
}

VirtualShadowLocalMaskExpectation::Traced VirtualShadowLocalMaskExpectation::Trace(
    const Settings& settings, const IntVec2& pixel, uint32 slot, uint32 light,
    const VirtualShadowMaskReceiver::Surface& surface) const noexcept {
    using namespace virtual_shadow_local_mask_expectation;
    namespace rays = render::virtual_shadow_rays;
    const render::RenderLightDesc& desc = scene_.Light(light);
    const Vec3d toLight = desc.position - (scene_.World().View().cameraLocation + surface.position);
    const rays::Query query =
        receiver_.Start(pixel, NoiseSlot + slot, surface, toLight * (1.0 / toLight.Length()),
                        settings.counts, settings.screenRayLength, settings.noiseFrame);
    const VirtualShadowLocalMaskScene::LightPages pages = scene_.PagesOf(light);
    const rays::LocalRays<VirtualShadowLocalMaskScene::LightPages> tracer(
        scene_.Faces(light), scene_.FirstMip(light), scene_.Bias(light), pages);
    rays::RayOutcome outcomes[render::VirtualShadowMaxRays];
    const rays::Answer answer =
        tracer.Trace(static_cast<double>(desc.sourceRadius), query,
                     Span<rays::RayOutcome>(outcomes, settings.counts.rays));
    const shader::ShaderFloat4& cell = scene_.CellsOf(light)[render::ForwardLightShadowRow];
    const auto finish = [&](double visibility, double distance) noexcept {
        return VirtualShadowMaskReceiver::Finish(cell, surface, visibility, distance);
    };
    Traced traced;
    traced.full = finish(answer.visibility, answer.distance);
    for (double& value : traced.early) {
        value = -1.0;
    }

    // 첫 광선이 빗나갔거나, 앞의 광선이 모두 막히면(둘째부터) 끝낼 수 있다.
    if (!outcomes[0].blocked) {
        traced.early[0] = finish(1.0, 0.0);
    }

    bool allBlocked = true;
    double distance = 0.0;
    for (uint32 ray = 0; ray < settings.counts.rays; ++ray) {
        traced.blocked += outcomes[ray].blocked ? 1u : 0u;
        allBlocked = allBlocked && outcomes[ray].blocked;
        distance += outcomes[ray].distance;
        if (allBlocked && ray >= 1) {
            traced.early[ray + 1] = finish(0.0, distance / (ray + 1));
        }
    }

    return traced;
}

VirtualShadowLocalMaskExpectation::Difference
VirtualShadowLocalMaskExpectation::Compare(Span<const Packed> actual) const noexcept {
    using namespace virtual_shadow_local_mask_expectation;
    Difference result;
    double sum = 0.0;
    for (usize index = 0; index < VirtualShadowMaskWorld::ViewPixels; ++index) {
        if (counts_[index] == Skipped) {
            continue;
        }

        result.crowded += counts_[index] > Slots ? 1u : 0u;
        for (uint32 slot = 0; slot < Slots; ++slot) {
            const SlotState& state = states_[index * Slots + slot];
            const uint32 bits = mask_bits::BitsAt(actual[index], slot);
            if (state.uncertain) {
                continue;
            }

            if (state.accepted == 0) {
                result.unreceived += bits != 0 ? 1u : 0u;
                continue;
            }

            const uint32 wanted = mask_bits::BitsAt(values_[index], slot);
            ++result.values;
            result.partial += state.partial ? 1u : 0u;
            sum += (static_cast<double>(bits) - wanted) / mask_bits::SlotMax;
            if ((state.accepted >> bits & 1u) == 0) {
                if (result.different == 0) {
                    result.pixel =
                        IntVec2(static_cast<int32>(index) % VirtualShadowMaskWorld::ViewWidth,
                                static_cast<int32>(index) / VirtualShadowMaskWorld::ViewWidth);
                    result.slot = slot;
                    result.actual = bits;
                    result.expected = wanted;
                }

                ++result.different;
            }
        }
    }

    result.meanDifference = math::Abs(sum) / math::Max(result.values, 1u);
    return result;
}

} // namespace sandbox
