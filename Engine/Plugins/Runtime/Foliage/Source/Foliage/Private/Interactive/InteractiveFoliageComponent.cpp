#include <Foliage/Interactive/InteractiveFoliageActor.generated.h>
#include <Foliage/Interactive/InteractiveFoliageActor.h>
#include <Foliage/Interactive/InteractiveFoliageComponent.h>
#include <World/World.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>

namespace rocks {

void InteractiveFoliageComponent::OnMeshInfoChanged() noexcept {
    StaticMeshComponent::OnMeshInfoChanged();
    // 다른 액터에 더한 컴포넌트면 할 일이 없다.
    (void)GetWorld().With<InteractiveFoliageActor>(
        GetOwner(), [this](InteractiveFoliageActor& actor) noexcept { actor.FitCapsule(*this); });
}

} // namespace rocks
