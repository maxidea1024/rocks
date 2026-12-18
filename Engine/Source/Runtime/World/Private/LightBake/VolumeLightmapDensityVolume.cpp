#include <Object/SubobjectDefaultsContext.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/LightBake/VolumeLightmapDensityVolume.generated.h>
#include <World/LightBake/VolumeLightmapDensityVolume.h>
#include <World/LightBake/VolumeLightmapDensityVolumeComponent.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include "LightBakeVolumeDefaults.h"

// 볼륨 라이트맵 밀도 볼륨 Actor(Docs/Design/Ignis 14.8.2절).
namespace rocks {

Result<void>
VolumeLightmapDensityVolume::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    if (auto bounds = context.With(&VolumeLightmapDensityVolume::bounds,
                                   [](BoxComponent& box) noexcept {
                                       return light_bake_volume_defaults::ApplyBounds(box);
                                   });
        !bounds) {
        return bounds;
    }

    return context.With(&VolumeLightmapDensityVolume::densityVolume,
                        [](VolumeLightmapDensityVolumeComponent& volume) noexcept {
                            volume.SetMobility(ComponentMobility::Static);
                            return Result<void>::Success();
                        });
}

} // namespace rocks
