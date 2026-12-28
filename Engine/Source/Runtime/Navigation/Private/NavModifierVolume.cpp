// navmesh area modifier 영역 Actor(Docs/Design/Navigation 4.8절 NV3c — UE ANavModifierVolume).
#include "NavigationLog.h"

#include <Navigation/NavModifierVolume.generated.h>
#include <Navigation/NavModifierVolume.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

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

void NavModifierVolume::SetArea(Name value) noexcept {
    if (!(area == value)) {
        area = value;
        NotifyVolumeChanged();
    }
}

void NavModifierVolume::SetAreaToReplace(Name value) noexcept {
    if (!(areaToReplace == value)) {
        areaToReplace = value;
        NotifyVolumeChanged();
    }
}

void NavModifierVolume::SetMaskFillCollisionUnderneath(bool mask) noexcept {
    if (maskFillCollisionUnderneath != mask) {
        maskFillCollisionUnderneath = mask;
        NotifyVolumeChanged();
    }
}

void NavModifierVolume::NotifyVolumeChanged() noexcept {
    const ObjectHandle box = volumeComponent.Handle();
    if (!HasWorld() || box.IsNull()) {
        return;
    }

    auto notified = GetWorld().With<BoxComponent>(
        box, [](BoxComponent& value) noexcept { value.NotifyNavigationDataChanged(); });
    if (!notified) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation modifier volume #{Slot} could not notify its volume box: {Error}; "
                     "the navmesh keeps the previous area",
                     Handle().slot, ErrorCodeName(notified.Error()));
    }
}

} // namespace rocks
