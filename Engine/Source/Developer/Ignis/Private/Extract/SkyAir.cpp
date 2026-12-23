#include "SkyAir.h"

#include "ExtractState.h"

#include <Renderer/VolumetricCloud.h>

namespace rocks::bake_extract {

namespace SkyAir_cpp {

const render::RenderLightDesc* DescOf(const DirectionalRecord* sun) noexcept {
    return sun != nullptr ? &sun->desc : nullptr;
}

SkyLayer ToLayer(const render::SkyAtmospherePixel& pixel) noexcept {
    return SkyLayer{.luminance = pixel.luminance, .transmittance = pixel.transmittance};
}

} // namespace SkyAir_cpp

SkyAir::SkyAir(const ExtractState& state) noexcept : state_(&state), luts_(state.allocator) {
}

Result<void> SkyAir::Prepare() noexcept {
    using namespace SkyAir_cpp;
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

SkyLayer SkyAir::Sky(const Vec3d& direction) const noexcept {
    if (!state_->atmosphere.present) {
        return {};
    }

    return SkyAir_cpp::ToLayer(render::EvaluateSkyAtmosphereRayMarch(
        state_->atmosphere, view_, lights_, luts_, direction, &cloudShadow_));
}

SkyLayer SkyAir::Aerial(const Vec3d& direction, double distance) const noexcept {
    if (!state_->atmosphere.present) {
        return {};
    }

    return SkyAir_cpp::ToLayer(render::EvaluateSkyAerialPerspective(
        state_->atmosphere, view_, lights_, luts_, direction,
        distance * render::SkyKilometersPerCentimeter, &cloudShadow_));
}

SkyLayer SkyAir::CloudAerial(const Vec3d& direction, double distance) const noexcept {
    const render::RenderVolumetricCloudDesc& cloud = state_->cloud;
    if (!state_->atmosphere.present ||
        !render::VolumetricCloudWantsSeparatedAerialPerspective(cloud, {})) {
        return Aerial(direction, distance);
    }

    const render::SkyAerialComponentStart rayleigh{
        .startKm = cloud.aerialPerspectiveRayleighScatteringStartDistanceKm,
        .fadeInvKm = render::VolumetricCloudAerialPerspectiveFadeInverse(
            cloud.aerialPerspectiveRayleighScatteringFadeDistanceKm)};
    const render::SkyAerialComponentStart mie{
        .startKm = cloud.aerialPerspectiveMieScatteringStartDistanceKm,
        .fadeInvKm = render::VolumetricCloudAerialPerspectiveFadeInverse(
            cloud.aerialPerspectiveMieScatteringFadeDistanceKm)};
    return SkyAir_cpp::ToLayer(render::EvaluateSkySeparatedAerialPerspective(
        state_->atmosphere, view_, lights_, luts_, direction,
        distance * render::SkyKilometersPerCentimeter, rayleigh, mie, &cloudShadow_));
}

SkyLayer SkyAir::Fog(const Vec3d& direction, double distance) const noexcept {
    if (!state_->fog.present) {
        return {};
    }

    const render::HeightFogSample fog =
        render::EvaluateHeightFog(fog_, direction * distance, distantLight_);
    return SkyLayer{.luminance = fog.color, .transmittance = fog.transmittance};
}

Vec3d SkyAir::TransmittanceToLight(uint32 light, const Vec3d& planetPositionKm) const noexcept {
    return render::ComputeSkyAtmosphereTransmittance(state_->atmosphere, luts_.transmittance.View(),
                                                     planetPositionKm, lights_[light].direction);
}

} // namespace rocks::bake_extract
