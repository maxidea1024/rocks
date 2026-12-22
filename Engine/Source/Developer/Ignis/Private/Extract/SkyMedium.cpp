#include "SkyMedium.h"

#include "ExtractState.h"

namespace rocks::bake_extract {

namespace SkyMedium_cpp {

Vec3 ToFloat(const Vec3d& value) noexcept {
    return Vec3(static_cast<float>(value.x), static_cast<float>(value.y),
                static_cast<float>(value.z));
}

const render::RenderLightDesc* DescOf(const DirectionalRecord* sun) noexcept {
    return sun != nullptr ? &sun->desc : nullptr;
}

} // namespace SkyMedium_cpp

SkyMedium::SkyMedium(const ExtractState& state) noexcept : state_(&state), luts_(state.allocator) {
}

Result<void> SkyMedium::Prepare() noexcept {
    using namespace SkyMedium_cpp;
    const SkyRecord& sky = state_->skies[0];
    const render::RenderSkyAtmosphereDesc& atmosphere = state_->atmosphere;
    render::HeightFogAtmosphereInputs fogInputs;
    if (atmosphere.present) {
        if (auto built = render::BuildSkyTransmittanceLut(atmosphere, luts_.transmittance);
            !built) {
            return built;
        }

        if (auto built = render::BuildSkyMultiScatteringLut(atmosphere, luts_.transmittance.View(),
                                                            luts_.multiScattering);
            !built) {
            return built;
        }

        // 앞 방향은 sky view LUT의 기준 축만 정하고, 여기서는 그 LUT를 쓰지 않는다.
        view_ = render::ComputeSkyAtmosphereViewData(atmosphere, sky.position, Vec3d::UnitX(),
                                                     sky.distanceThreshold);
        fogInputs.heightFogContribution = atmosphere.heightFogContribution;
        for (uint32 index = 0; index < render::RenderAtmosphereLightCount; ++index) {
            const render::RenderLightDesc* sun = DescOf(state_->atmosphereSuns[index]);
            lights_[index] = render::MakeSkyAtmosphereLight(sun);
            if (sun == nullptr) {
                continue;
            }

            const Vec3d transmittance =
                render::ComputeSkyTransmittanceAtGround(atmosphere, sun->direction);
            fogInputs.lightPresent[index] = true;
            fogInputs.lightIlluminanceOnGround[index] =
                Vec3d(sun->color.x * transmittance.x, sun->color.y * transmittance.y,
                      sun->color.z * transmittance.z);
            fogInputs.lightDirection[index] = sun->direction;
        }

        distantLight_ = render::ComputeSkyDistantLight(atmosphere, lights_, luts_);
    }

    if (state_->fog.present) {
        fog_ = render::ComputeHeightFogConstants(state_->fog, sky.position.z,
                                                 DescOf(state_->fogSun), fogInputs);
    }

    return Result<void>::Success();
}

SkyMedium::Segment SkyMedium::CoverWithFog(const Vec3d& direction, double distance,
                                           const Segment& back) const noexcept {
    if (!state_->fog.present) {
        return back;
    }

    const render::HeightFogSample fog =
        render::EvaluateHeightFog(fog_, direction * distance, distantLight_);
    return Segment{.scattering = fog.color + back.scattering * fog.transmittance,
                   .transmittance = fog.transmittance * back.transmittance};
}

SkyMedium::Segment SkyMedium::Aerial(const Vec3d& direction, double distance) const noexcept {
    const render::RenderSkyAtmosphereDesc& atmosphere = state_->atmosphere;
    if (!atmosphere.present) {
        return {};
    }

    const render::SkyAtmospherePixel air =
        render::EvaluateSkyAerialPerspective(atmosphere, view_, lights_, luts_, direction,
                                             distance * render::SkyKilometersPerCentimeter);
    return Segment{.scattering = air.luminance, .transmittance = air.transmittance};
}

Vec3d SkyMedium::Background(const Vec3d& direction) const noexcept {
    Segment sky;
    if (state_->atmosphere.present) {
        sky.scattering = render::EvaluateSkyAtmosphereRayMarch(state_->atmosphere, view_, lights_,
                                                               luts_, direction)
                             .luminance;
    }

    return CoverWithFog(direction, render::HeightFogSkyDistance, sky).scattering;
}

ignis::BakeMediumSample SkyMedium::Evaluate(const Vec3& direction, float distance,
                                            uint32 materialCombo) const noexcept {
    // sky 재질은 하늘 그 자체다(UE sky pass는 깊이를 쓰지 않는다): 대기를 받지 않고, 안개는 물체의
    // 거리가 아니라 하늘의 거리로 덮는다.
    const Vec3d ray(direction);
    const bool isSky = state_->materials[materialCombo].traits.isSky;
    const Segment total = isSky ? CoverWithFog(ray, render::HeightFogSkyDistance, Segment())
                                : CoverWithFog(ray, distance, Aerial(ray, distance));
    const auto transmittance = static_cast<float>(total.transmittance);
    return ignis::BakeMediumSample{.scattering = SkyMedium_cpp::ToFloat(total.scattering),
                                   .transmittance =
                                       Vec3(transmittance, transmittance, transmittance)};
}

} // namespace rocks::bake_extract
