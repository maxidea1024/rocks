// 레벨의 식생 팔레트(Docs/Design/Foliage 11.9절).
#include <Base/Compiler.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <Foliage/FoliagePaletteActor.generated.h>
#include <Foliage/FoliagePaletteActor.h>
#include <World/World.h>

namespace rocks {

FoliagePaletteActor::FoliagePaletteActor(Allocator& allocator) noexcept
    : Actor(allocator), types(allocator) {
    SetDefaultSpatiallyLoaded(false);
}

#if ROCKS_WITH_EDITOR_DATA
void FoliagePaletteActor::OnFrameworkComponentsRegistered() noexcept {
    Actor::OnFrameworkComponentsRegistered();
    if (auto* foliage = GetWorld().GetSubsystem<FoliageWorldSubsystem>()) {
        foliage->RegisterPalette(Handle());
    }
}

void FoliagePaletteActor::OnFrameworkComponentsUnregistering() noexcept {
    if (auto* foliage = GetWorld().GetSubsystem<FoliageWorldSubsystem>()) {
        foliage->UnregisterPalette(Handle());
    }

    Actor::OnFrameworkComponentsUnregistering();
}
#endif

} // namespace rocks
