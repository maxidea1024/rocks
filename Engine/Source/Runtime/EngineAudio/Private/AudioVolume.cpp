#include <EngineAudio/AudioVolume.generated.h>
#include <EngineAudio/AudioVolume.h>
#include <EngineAudio/ReverbZoneComponent.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/SceneComponent.generated.h>

namespace rocks {

Result<void> AudioVolume::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    constexpr StringView NoCollisionProfile = "NoCollision";
    auto shaped =
        context.With(&AudioVolume::bounds, [&](BoxComponent& box) noexcept -> Result<void> {
            if (auto extent = box.SetBoxExtent(Vec3d(
                    DefaultVolumeHalfExtent, DefaultVolumeHalfExtent, DefaultVolumeHalfExtent));
                !extent) {
                return extent;
            }

            if (auto profile = box.SetCollisionProfileName(NoCollisionProfile); !profile) {
                return profile;
            }

            box.SetCanEverAffectNavigation(false);
            box.SetMobility(ComponentMobility::Static);
            return Result<void>::Success();
        });
    if (!shaped) {
        return shaped;
    }

    return context.With(&AudioVolume::zone, [](ReverbZoneComponent& zone) noexcept {
        // 상자를 Movable로 바꿔도 붙어 있게 한다.
        zone.SetMobility(ComponentMobility::Movable);
        return Result<void>::Success();
    });
}

} // namespace rocks
