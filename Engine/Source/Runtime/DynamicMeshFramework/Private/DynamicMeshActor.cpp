// 편집 메시 Actor다(Docs/Design/DynamicMesh 6.6절).
#include <DynamicMeshFramework/DynamicMeshActor.generated.h>
#include <DynamicMeshFramework/DynamicMeshActor.h>
#include <DynamicMeshFramework/DynamicMeshComponent.generated.h>

namespace rocks {

Result<void> DynamicMeshActor::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    return context.With(&DynamicMeshActor::dynamicMeshComponent,
                        [](DynamicMeshComponent& mesh) noexcept {
                            mesh.SetMobility(ComponentMobility::Movable);
                            mesh.SetGenerateOverlapEvents(false);
                            mesh.SetCollisionComplexity(CollisionComplexity::Default);
                            return mesh.SetCollisionProfileName("BlockAll");
                        });
}

} // namespace rocks
