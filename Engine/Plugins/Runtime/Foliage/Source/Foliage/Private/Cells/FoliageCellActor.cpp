#include <Foliage/Cells/FoliageCellActor.h>

#include <Foliage/Cells/FoliageCellGrid.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks {

bool FoliageCellActor::IsInPlace() const noexcept {
    if (!HasWorld() || RootComponent().IsNull()) {
        return false;
    }

    auto placed = GetWorld().With<SceneComponent>(
        RootComponent(), [](SceneComponent& root) noexcept { return root.TryWorldTransform(); });
    return placed && placed.Value().translation == FoliageCellGrid::Center(cell, gridSize) &&
           placed.Value().rotation == Quatd::Identity() &&
           placed.Value().scale == Vec3d(1.0, 1.0, 1.0);
}

} // namespace rocks
