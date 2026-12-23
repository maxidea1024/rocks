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

// 면의 clip 위치를 world 축으로 옮긴다(역방향 z, 무한 원평면 — clip = (x, y, 근평면, z)). 방향만
// 쓰므로 근평면의 값은 아무 양수나 된다.
Mat4d ClipToTranslatedWorld(const bake_material::BakeSkyCamera& camera) noexcept {
    Mat4d matrix = Mat4d::Zero();
    matrix.SetRow(0, Vec4d(camera.right.x, camera.right.y, camera.right.z, 0.0));
    matrix.SetRow(1, Vec4d(camera.up.x, camera.up.y, camera.up.z, 0.0));
    matrix.SetRow(2, Vec4d(0.0, 0.0, 0.0, 1.0));
    matrix.SetRow(3, Vec4d(camera.forward.x, camera.forward.y, camera.forward.z, 0.0));
    return matrix;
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

        // 앞 방향은 sky view LUT의 기준 축만 정한다. cube는 면이 여섯이라 하나로 고정한다.
        view_ = render::ComputeSkyAtmosphereViewData(atmosphere, sky.position, Vec3d::UnitX(),
                                                     sky.distanceThreshold);
        fogInputs.heightFogContribution = atmosphere.heightFogContribution;
        for (uint32 index = 0; index < render::RenderAtmosphereLightCount; ++index) {
            const render::RenderLightDesc* sun = DescOf(state_->atmosphereSuns[index]);
            lights_[index] = render::MakeSkyAtmosphereLight(sun);
            if (sun == nullptr) {
                continue;
            }

            fogInputs.lightPresent[index] = true;
            fogInputs.lightIlluminanceOnGround[index] =
                state_->atmosphereSuns[index]->groundIlluminance;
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

Result<void> SkyAir::PrepareMaterials(const bake_material::BakeSkyReads& reads) noexcept {
    reads_ = reads;
    // 광원 0이 없으면 주 directional의 방향이다(14.14.5절).
    if (const DirectionalRecord* main = state_->mainDirectional; main != nullptr) {
        materialLights_.mainDirection = main->desc.direction;
        materialLights_.mainIlluminance = main->groundIlluminance;
        materialLights_.directions[0] = main->desc.direction;
    }

    for (uint32 index = 0; index < render::RenderAtmosphereLightCount; ++index) {
        if (const DirectionalRecord* sun = state_->atmosphereSuns[index]; sun != nullptr) {
            materialLights_.directions[index] = sun->desc.direction;
            materialLights_.groundIlluminance[index] = sun->groundIlluminance;
        }
    }

    materialLights_.distantLight = distantLight_;
    if (!state_->atmosphere.present || !reads.viewLuminance) {
        return Result<void>::Success();
    }

    return render::BuildSkyViewLut(state_->atmosphere, view_, lights_, luts_, luts_.skyView,
                                   &cloudShadow_);
}

Result<void> SkyAir::BeginFace(uint32 face) noexcept {
    const SkyRecord& sky = state_->skies[0];
    camera_ = bake_material::MakeBakeSkyCamera(sky.position, face, sky.distanceThreshold);
    if (!state_->atmosphere.present || !reads_.aerialPerspective) {
        return Result<void>::Success();
    }

    return render::BuildSkyAerialPerspectiveVolume(state_->atmosphere, view_, lights_,
                                                   SkyAir_cpp::ClipToTranslatedWorld(camera_),
                                                   luts_, luts_.aerialPerspective, &cloudShadow_);
}

Vec3d SkyAir::ViewLuminance(const Vec3d& direction) const noexcept {
    if (!state_->atmosphere.present) {
        return Vec3d();
    }

    return render::SampleSkyViewLut(state_->atmosphere, view_, luts_.skyView.View(),
                                    direction.NormalizedOr(Vec3d::UnitZ()));
}

Vec3d SkyAir::LightIlluminance(const Vec3d& translatedCm, uint32 light) const noexcept {
    const DirectionalRecord* sun = state_->atmosphereSuns[light];
    if (sun == nullptr) {
        return Vec3d();
    }

    const Vec3d& color = sun->desc.color;
    if (!state_->atmosphere.present) {
        return color;
    }

    const Vec3d planetPositionKm =
        (translatedCm - view_.planetCenterTranslated) * render::SkyKilometersPerCentimeter;
    const Vec3d transmittance = TransmittanceToLight(light, planetPositionKm);
    return Vec3d(color.x * transmittance.x, color.y * transmittance.y, color.z * transmittance.z);
}

Vec4d SkyAir::AerialPerspective(const Vec3d& translatedCm, const Vec2d& ndc) const noexcept {
    if (!state_->atmosphere.present) {
        return Vec4d(0.0, 0.0, 0.0, 1.0);
    }

    return render::SampleSkyAerialPerspective(view_, luts_.aerialPerspective.View(), translatedCm,
                                              ndc.x, ndc.y, view_.aerialPerspectiveStartDepthKm,
                                              render::SkyAerialPerspectiveNearFadeInvKm);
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
