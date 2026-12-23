#include "SkyMedium.h"

#include "ExtractState.h"

#include <Base/NumericLimits.h>
#include <Platform/PlatformMath.h>

namespace rocks::bake_extract {

namespace SkyMedium_cpp {

constexpr double InfiniteDistance = platform::PlatformMath::Infinity<double>();
constexpr uint32 NoLight = NumericLimits<uint32>::Max();

} // namespace SkyMedium_cpp

SkyMedium::SkyMedium(ExtractState& state, uint32 resolution) noexcept
    : state_(&state), air_(state), cloud_(state, air_, resolution),
      lights_{SkyMedium_cpp::NoLight, SkyMedium_cpp::NoLight} {
}

uint64 SkyMedium::WorkingBytes(bool hasTargets) const noexcept {
    return state_->cloud.present ? cloud_.WorkingBytes(hasTargets) : 0;
}

Result<void> SkyMedium::Prepare() noexcept {
    if (auto prepared = air_.Prepare(); !prepared || !state_->cloud.present) {
        return prepared;
    }

    if (auto prepared = cloud_.Prepare(); !prepared || HasError(*state_)) {
        return prepared;
    }

    air_.SetCloudShadow(cloud_.Shadow());
    return Result<void>::Success();
}

void SkyMedium::BindLights(Span<const BakeLight> lights, const Vec3d& sceneOrigin) noexcept {
    sceneOrigin_ = sceneOrigin;
    for (uint32 sun = 0; sun < render::RenderAtmosphereLightCount; ++sun) {
        const DirectionalRecord* record = state_->atmosphereSuns[sun];
        lights_[sun] = SkyMedium_cpp::NoLight;
        for (uint32 index = 0; record != nullptr && index < lights.Size(); ++index) {
            if (lights[index].key == record->key) {
                lights_[sun] = index;
            }
        }
    }
}

Result<void> SkyMedium::BeginFace(uint32 face, bool hasTargets) noexcept {
    return state_->cloud.present ? cloud_.BeginFace(face, hasTargets) : Result<void>::Success();
}

SkyLayer SkyMedium::CoverWithCloud(const Vec3d& direction, double distance,
                                   const SkyLayer& back) const noexcept {
    return state_->cloud.present ? CoverSkyLayer(cloud_.Front(direction, distance), back) : back;
}

Vec3d SkyMedium::Background(const Vec3d& direction) const noexcept {
    const SkyLayer sky =
        CoverSkyLayer(air_.Fog(direction, render::HeightFogSkyDistance), air_.Sky(direction));
    return CoverWithCloud(direction, SkyMedium_cpp::InfiniteDistance, sky).luminance;
}

ignis::BakeMediumSample SkyMedium::Evaluate(const Vec3& direction, float distance,
                                            uint32 materialCombo) const noexcept {
    // sky 재질은 하늘 그 자체다(UE sky pass는 깊이를 쓰지 않는다): 대기를 받지 않고, 안개와 구름은
    // 물체의 거리가 아니라 하늘의 거리로 덮는다.
    const Vec3d ray(direction);
    const bool isSky = state_->materials[materialCombo].traits.isSky;
    const SkyLayer air = isSky ? air_.Fog(ray, render::HeightFogSkyDistance)
                               : CoverSkyLayer(air_.Fog(ray, distance), air_.Aerial(ray, distance));
    const SkyLayer total =
        CoverWithCloud(ray, isSky ? SkyMedium_cpp::InfiniteDistance : distance, air);
    const auto transmittance = static_cast<float>(total.transmittance);
    return ignis::BakeMediumSample{.scattering = Vec3(static_cast<float>(total.luminance.x),
                                                      static_cast<float>(total.luminance.y),
                                                      static_cast<float>(total.luminance.z)),
                                   .transmittance =
                                       Vec3(transmittance, transmittance, transmittance)};
}

float SkyMedium::LightTransmittance(uint32 light, const Vec3& position) const noexcept {
    if (!state_->cloud.present) {
        return 1.0f;
    }

    for (uint32 sun = 0; sun < render::RenderAtmosphereLightCount; ++sun) {
        if (lights_[sun] == light) {
            return static_cast<float>(
                cloud_.SurfaceTransmittance(sun, Vec3d(position) + sceneOrigin_));
        }
    }

    return 1.0f;
}

} // namespace rocks::bake_extract
