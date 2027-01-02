#include <Foliage/Volumes/FoliageVolumeBox.generated.h>
#include <Foliage/Volumes/FoliageVolumeBox.h>

namespace rocks {

Result<void> FoliageVolumeBox::InitDefaults() noexcept {
    if (auto extent = SetBoxExtent(Vec3d(DefaultHalfExtent, DefaultHalfExtent, DefaultHalfExtent));
        !extent) {
        return extent;
    }

    if (auto profile = SetCollisionProfileName("NoCollision"); !profile) {
        return profile;
    }

    SetCanEverAffectNavigation(false);
    SetMobility(ComponentMobility::Static);
    return Result<void>::Success();
}

} // namespace rocks
