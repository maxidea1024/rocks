#include "SkyCloud.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

namespace rocks::bake_extract {

namespace SkyCloud_cpp {

// 맵의 투과율에 세기를 준다(셰이더 saturate(lerp(1, T, 세기))).
double WithStrength(double transmittance, float strength) noexcept {
    return math::Clamp(1.0 + (transmittance - 1.0) * static_cast<double>(strength), 0.0, 1.0);
}

} // namespace SkyCloud_cpp

SkyCloud::SkyCloud(ExtractState& state, const SkyAir& air, uint32 resolution) noexcept
    : state_(state), air_(air),
      layer_(render::VolumetricCloudLayerOf(state.cloud, state.atmosphere)),
      cameraCm_(state.skies[0].position), material_(state),
      shadows_{SkyCloudMap(state.allocator), SkyCloudMap(state.allocator)}, skyAo_(state.allocator),
      columns_(state, air, resolution) {
}

const render::RenderLightDesc* SkyCloud::ShadowLight(uint32 sun) const noexcept {
    const DirectionalRecord* record = state_.atmosphereSuns[sun];
    return record != nullptr && render::VolumetricCloudShadowMapWanted(&record->desc, settings_)
               ? &record->desc
               : nullptr;
}

uint64 SkyCloud::WorkingBytes(bool hasTargets) const noexcept {
    uint64 bytes = columns_.WorkingBytes(
        render::VolumetricCloudSampleCountMax(settings_, state_.cloud, true), hasTargets);
    for (uint32 sun = 0; sun < render::VolumetricCloudShadowMaxLights; ++sun) {
        if (const render::RenderLightDesc* light = ShadowLight(sun); light != nullptr) {
            bytes += SkyCloudMap::WorkingBytes(
                render::VolumetricCloudShadowMapResolution(*light, settings_));
        }
    }

    const render::RenderSkyLightDesc& sky = state_.skies[0].cloudOcclusion;
    if (render::VolumetricCloudSkyAoWanted(sky, settings_)) {
        bytes += SkyCloudMap::WorkingBytes(render::VolumetricCloudSkyAoResolution(sky, settings_));
    }

    return bytes;
}

// 광원의 값은 렌더러와 같다(Renderer.cpp FillVolumetricCloudLights).
void SkyCloud::FillLights() noexcept {
    const render::RenderSkyAtmosphereDesc& atmosphere = state_.atmosphere;
    const bool isPerSample =
        render::VolumetricCloudUsesPerSampleAtmosphere(state_.cloud, atmosphere);
    for (uint32 sun = 0; sun < render::RenderAtmosphereLightCount; ++sun) {
        const DirectionalRecord* record = state_.atmosphereSuns[sun];
        if (record == nullptr) {
            continue;
        }

        const render::RenderLightDesc& light = record->desc;
        Vec3d illuminance = light.color;
        if (atmosphere.present && !isPerSample) {
            illuminance =
                illuminance * render::ComputeSkyTransmittanceAtGround(atmosphere, light.direction);
        }

        input_.lights[sun] = render::MakeVolumetricCloudLight(light, illuminance, settings_);
    }

    if (isPerSample) {
        input_.atmosphereTransmittance = [](uint32 light, const Vec3d& planetPositionKm,
                                            const void* context) noexcept {
            return static_cast<const SkyAir*>(context)->TransmittanceToLight(light,
                                                                             planetPositionKm);
        };
        input_.atmosphereTransmittanceContext = &air_;
    }
}

Result<void> SkyCloud::Prepare() noexcept {
    const render::RenderVolumetricCloudDesc& cloud = state_.cloud;
    input_.layer = layer_;
    input_.cameraKm = cameraCm_ * render::SkyKilometersPerCentimeter;
    input_.depthCm = platform::PlatformMath::Infinity<double>();
    input_.settings = settings_;
    // capture view는 반사 view의 표본 수를 쓴다.
    input_.sampleCountMax = render::VolumetricCloudSampleCountMax(settings_, cloud, true);
    input_.shadowSampleCount = render::VolumetricCloudShadowSampleCount(settings_, cloud, true);
    input_.shadowTracingDistanceCm = render::VolumetricCloudKilometersToCentimeters *
                                     math::Max(render::VolumetricCloudMinShadowTracingDistanceKm,
                                               static_cast<double>(cloud.shadowTracingDistanceKm));
    input_.stopTracingTransmittanceThreshold =
        math::Clamp(static_cast<double>(cloud.stopTracingTransmittanceThreshold), 0.0, 1.0);
    // 대기가 없으면 렌더러는 sky light의 빛을 쓴다. 여기서는 그것이 지금 굽는 하늘 자신이라 0이다.
    input_.distantSkyLuminance = air_.DistantLight();
    input_.skyLightBottomVisibility = 1.0 - static_cast<double>(cloud.skyLightCloudBottomOcclusion);
    input_.groundAlbedo = cloud.groundAlbedo;
    FillLights();
    if (auto prepared = material_.Prepare(cameraCm_, input_); !prepared || HasError(state_)) {
        return prepared;
    }

    for (uint32 sun = 0; sun < render::VolumetricCloudShadowMaxLights; ++sun) {
        const render::RenderLightDesc* light = ShadowLight(sun);
        if (light == nullptr) {
            continue;
        }

        const render::VolumetricCloudShadowMap space = render::VolumetricCloudShadowMapOf(
            layer_, *light, settings_, cameraCm_, render::VolumetricCloudCaptureShadowFrameIndex);
        auto built = shadows_[sun].BuildShadow(state_, material_, layer_, settings_, space);
        if (!built || HasError(state_)) {
            return built;
        }
    }

    const render::RenderSkyLightDesc& sky = state_.skies[0].cloudOcclusion;
    if (render::VolumetricCloudSkyAoWanted(sky, settings_)) {
        const render::VolumetricCloudShadowMap space =
            render::VolumetricCloudSkyAoMapOf(layer_, sky, settings_, cameraCm_);
        auto built = skyAo_.BuildSkyAo(state_, material_, layer_, sky, settings_, space);
        if (!built || HasError(state_)) {
            return built;
        }
    }

    // 직접 행진하지 않는 머티리얼이 읽는다. 맵이 없는 광원은 가리지 않는다.
    input_.shadowOpticalDepth = [](uint32 light, const Vec3d& translatedCm,
                                   const void* context) noexcept {
        const auto& self = *static_cast<const SkyCloud*>(context);
        double opticalDepth = 0.0;
        if (self.shadows_[light].IsBuilt()) {
            (void)self.shadows_[light].Sample(self.cameraCm_ + translatedCm, &opticalDepth);
        }

        return opticalDepth;
    };
    input_.shadowContext = this;
    return Result<void>::Success();
}

render::SkyCloudShadowSampler SkyCloud::Shadow() const noexcept {
    render::SkyCloudShadowSampler sampler;
    sampler.context = this;
    for (const SkyCloudMap& map : shadows_) {
        if (map.IsBuilt()) {
            sampler.function = [](uint32 light, const Vec3d& translatedCm, const void* context) {
                const auto& self = *static_cast<const SkyCloud*>(context);
                if (!self.shadows_[light].IsBuilt()) {
                    return 1.0;
                }

                return SkyCloud_cpp::WithStrength(
                    self.shadows_[light].Sample(self.cameraCm_ + translatedCm),
                    self.state_.atmosphereSuns[light]->desc.cloudShadowOnAtmosphereStrength);
            };
        }
    }

    if (skyAo_.IsBuilt()) {
        sampler.skyAo = [](const Vec3d& translatedCm, const void* context) {
            const auto& self = *static_cast<const SkyCloud*>(context);
            return self.skyAo_.Sample(self.cameraCm_ + translatedCm);
        };
    }

    return sampler;
}

Result<void> SkyCloud::BeginFace(uint32 face, bool hasTargets) noexcept {
    return columns_.Trace(material_, input_, face, hasTargets);
}

double SkyCloud::SurfaceTransmittance(uint32 sun, const Vec3d& worldCm) const noexcept {
    if (!shadows_[sun].IsBuilt()) {
        return 1.0;
    }

    return SkyCloud_cpp::WithStrength(
        shadows_[sun].Sample(worldCm),
        state_.atmosphereSuns[sun]->desc.cloudShadowOnSurfaceStrength);
}

} // namespace rocks::bake_extract
