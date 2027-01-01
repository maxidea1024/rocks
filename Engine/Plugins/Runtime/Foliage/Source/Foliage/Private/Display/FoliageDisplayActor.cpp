// 칸의 식생을 보이는 Actor와 인스턴스 컴포넌트(Docs/Design/Foliage 8.5절).
#include <Foliage/Display/FoliageDisplayActor.generated.h>
#include <Foliage/Display/FoliageDisplayActor.h>
#include <Foliage/Display/FoliageInstancedStaticMeshComponent.generated.h>
#include <Foliage/Display/FoliageInstancedStaticMeshComponent.h>
#include <World/SceneComponent.generated.h>

namespace rocks {

FoliageInstancedStaticMeshComponent::FoliageInstancedStaticMeshComponent(
    Allocator& allocator) noexcept
    : InstancedStaticMeshComponent(allocator) {
}

FoliageDisplayActor::FoliageDisplayActor(Allocator& allocator) noexcept : Actor(allocator) {
}

Result<void>
FoliageDisplayActor::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    return context.With(&FoliageDisplayActor::sceneRoot, [](SceneComponent& root) noexcept {
        root.SetMobility(ComponentMobility::Static);
        return Result<void>::Success();
    });
}

} // namespace rocks
