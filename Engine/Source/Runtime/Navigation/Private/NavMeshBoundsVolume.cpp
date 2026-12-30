// navmesh 빌드 경계 Actor(Docs/Design/Navigation 4.6절 NV2d — UE ANavMeshBoundsVolume).
#include <Navigation/NavMeshBoundsVolume.generated.h>
#include <Navigation/NavMeshBoundsVolume.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/SceneComponent.generated.h>

namespace rocks {

Result<void>
NavMeshBoundsVolume::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    // UE 생성자와 같다(NoCollision profile, Mobility Static, 내비 형상 아님). 크기는 UE 기본
    // brush다.
    return context.With(
        &NavMeshBoundsVolume::boundsComponent, [](BoxComponent& box) noexcept -> Result<void> {
            if (auto extent = box.SetBoxExtent(Vec3d(
                    DefaultVolumeHalfExtent, DefaultVolumeHalfExtent, DefaultVolumeHalfExtent));
                !extent) {
                return extent;
            }

            if (auto profile = box.SetCollisionProfileName(StringView(BoundsCollisionProfileName));
                !profile) {
                return profile;
            }

            box.SetCanEverAffectNavigation(false);
            box.SetMobility(ComponentMobility::Static);
            return Result<void>::Success();
        });
}

} // namespace rocks
