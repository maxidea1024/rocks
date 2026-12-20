#include <Object/SubobjectDefaultsContext.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/LightBake/LightBakeImportanceVolume.generated.h>
#include <World/LightBake/LightBakeImportanceVolume.h>
#include <World/LightBake/LightBakeImportanceVolumeComponent.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include "LightBakeVolumeDefaults.h"

// 굽기 중요도 볼륨 Actor(Docs/Design/Ignis 14.8.2절).
namespace rocks {

Result<void>
LightBakeImportanceVolume::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    if (auto bounds = context.With(&LightBakeImportanceVolume::bounds,
                                   [](BoxComponent& box) noexcept {
                                       return light_bake_volume_defaults::ApplyBounds(box);
                                   });
        !bounds) {
        return bounds;
    }

    return context.With(&LightBakeImportanceVolume::importanceVolume,
                        [](LightBakeImportanceVolumeComponent& volume) noexcept {
                            volume.SetMobility(ComponentMobility::Static);
                            return Result<void>::Success();
                        });
}

} // namespace rocks
