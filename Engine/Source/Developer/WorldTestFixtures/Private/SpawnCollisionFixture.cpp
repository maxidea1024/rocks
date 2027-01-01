#include <Object/SubobjectDefaultsContext.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/SpawnCollisionFixture.generated.h>

namespace rocks::world_fixture {

Result<void>
SpawnCollisionCrate::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    return context.With(&SpawnCollisionCrate::box, [](BoxComponent& value) noexcept {
        if (auto sized = value.SetBoxExtent(Vec3d(HalfSize, HalfSize, HalfSize)); !sized) {
            return sized;
        }

        return value.SetCollisionProfileName("BlockAllDynamic");
    });
}

Result<void> SpawnCollisionCrate::OnFrameworkPostAwake() noexcept {
    ++postAwakeCalls;
    return GetWorld().With<SceneComponent>(RootComponent(), [this](SceneComponent& root) noexcept {
        postAwakeLocation = root.WorldLocation();
    });
}

} // namespace rocks::world_fixture
