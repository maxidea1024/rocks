#include "ExtractState.h"

#include <Renderer/SkyAtmosphere.h>

// 대기를 지난 햇빛이다(Docs/Design/Ignis 14.10.3절, 결정 IGD79).
namespace rocks::bake_extract {

Result<void> ApplyAtmosphere(ExtractState& state) noexcept {
    if (!state.atmosphere.present || state.suns.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<const render::RenderLightDesc*> candidates(state.allocator);
    if (auto reserved = candidates.TryReserve(state.suns.Size()); !reserved) {
        return reserved;
    }

    for (const AtmosphereSunRecord& sun : state.suns) {
        (void)candidates.TryPushBack(&sun.desc);
    }

    const render::RenderLightDesc* selected[render::RenderAtmosphereLightCount] = {};
    render::SelectSkyAtmosphereLights(candidates.View(), selected);
    for (const AtmosphereSunRecord& sun : state.suns) {
        const bool isSelected = selected[sun.desc.atmosphereSunLightIndex] == &sun.desc;
        if (!isSelected || sun.light == AtmosphereSunRecord::NotBaked) {
            continue;
        }

        const Vec3d transmittance =
            render::ComputeSkyTransmittanceAtGround(state.atmosphere, sun.desc.direction);
        LightRecord& record = state.lights[sun.light];
        record.isAtmosphereSun = true;
        record.light.color.r *= static_cast<float>(transmittance.x);
        record.light.color.g *= static_cast<float>(transmittance.y);
        record.light.color.b *= static_cast<float>(transmittance.z);
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_extract
