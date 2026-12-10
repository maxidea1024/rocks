// navmesh area modifier 영역 Actor(Docs/Design/Navigation 4.8절 NV3c — UE ANavModifierVolume).
#include <Navigation/NavModifierVolume.generated.h>
#include <Navigation/NavModifierVolume.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/SceneComponent.generated.h>

namespace rocks {

Result<void> NavModifierVolume::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    // NavMeshBoundsVolume과 같다(NoCollision profile, Mobility Static, 내비 형상 아님, UE 기본
    // brush 크기).
    return context.With(
        &NavModifierVolume::volumeComponent, [](BoxComponent& box) noexcept -> Result<void> {
            if (auto extent = box.SetBoxExtent(Vec3d(
                    DefaultVolumeHalfExtent, DefaultVolumeHalfExtent, DefaultVolumeHalfExtent));
                !extent) {
                return extent;
            }

            if (auto profile = box.SetCollisionProfileName(StringView(VolumeCollisionProfileName));
                !profile) {
                return profile;
            }

            box.SetCanEverAffectNavigation(false);
            box.SetMobility(ComponentMobility::Static);
            return Result<void>::Success();
        });
}

} // namespace rocks
