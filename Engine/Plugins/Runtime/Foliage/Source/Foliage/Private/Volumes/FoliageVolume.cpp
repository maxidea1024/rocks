#include <Base/Compiler.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <Foliage/Volumes/FoliageVolume.generated.h>
#include <Foliage/Volumes/FoliageVolume.h>
#include <Foliage/Volumes/FoliageVolumeBox.generated.h>
#include <World/World.h>

namespace rocks {

FoliageVolume::FoliageVolume(Allocator& allocator) noexcept
    : Volume(allocator), spawner(allocator) {
}

Result<void> FoliageVolume::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    return context.With(&FoliageVolume::box_,
                        [](FoliageVolumeBox& box) noexcept { return box.InitDefaults(); });
}

#if ROCKS_WITH_EDITOR_DATA
void FoliageVolume::OnFrameworkComponentsRegistered() noexcept {
    Volume::OnFrameworkComponentsRegistered();
    if (auto* foliage = GetWorld().GetSubsystem<FoliageWorldSubsystem>()) {
        foliage->RegisterVolume(Handle());
    }
}

void FoliageVolume::OnFrameworkComponentsUnregistering() noexcept {
    if (auto* foliage = GetWorld().GetSubsystem<FoliageWorldSubsystem>()) {
        foliage->UnregisterVolume(Handle());
    }

    Volume::OnFrameworkComponentsUnregistering();
}
#endif

} // namespace rocks
