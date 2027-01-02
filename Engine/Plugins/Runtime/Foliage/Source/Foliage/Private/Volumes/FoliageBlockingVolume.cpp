#include <Base/Compiler.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <Foliage/Volumes/FoliageBlockingVolume.generated.h>
#include <Foliage/Volumes/FoliageBlockingVolume.h>
#include <Foliage/Volumes/FoliageVolumeBox.generated.h>
#include <World/World.h>

#include "../FoliageLine.h"

namespace rocks {

FoliageBlockingVolume::FoliageBlockingVolume(Allocator& allocator) noexcept
    : Volume(allocator), targetVolume(allocator), falloffCurve(allocator) {
    SetFoliageLine(falloffCurve, 0.0f, 1.0f);
}

Result<void>
FoliageBlockingVolume::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    return context.With(&FoliageBlockingVolume::box_,
                        [](FoliageVolumeBox& box) noexcept { return box.InitDefaults(); });
}

#if ROCKS_WITH_EDITOR_DATA
void FoliageBlockingVolume::OnFrameworkComponentsRegistered() noexcept {
    Volume::OnFrameworkComponentsRegistered();
    if (auto* foliage = GetWorld().GetSubsystem<FoliageWorldSubsystem>()) {
        foliage->RegisterBlockingVolume(Handle());
    }
}

void FoliageBlockingVolume::OnFrameworkComponentsUnregistering() noexcept {
    if (auto* foliage = GetWorld().GetSubsystem<FoliageWorldSubsystem>()) {
        foliage->UnregisterBlockingVolume(Handle());
    }

    Volume::OnFrameworkComponentsUnregistering();
}
#endif

} // namespace rocks
