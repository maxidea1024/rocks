#include <Animation/AnimationClip.generated.h>
#include <Collision/BodySettings.generated.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Actors/SkeletalMeshActor.generated.h>
#include <WorldIntegration/Actors/SkeletalMeshActor.h>
#include <WorldIntegration/Components/AnimationMode.generated.h>
#include <WorldIntegration/Components/KinematicBonesUpdateToPhysics.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/PhysicsTransformUpdateMode.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

// 스켈레탈 메시 Actor다(Docs/Design/EngineRuntime 38.9절, CM7d).
namespace rocks {

Result<void> SkeletalMeshActor::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    // UE ASkeletalMeshActor 생성자의 root 설정이다.
    return context.With(
        &SkeletalMeshActor::skeletalMeshComponent, [](SkeletalMeshComponent& mesh) noexcept {
            mesh.SetVisibilityBasedPoseTick(VisibilityBasedPoseTick::AlwaysTickPose);
            return mesh.SetCollisionProfileName(StringView(SkeletalMeshActorCollisionProfileName));
        });
}

} // namespace rocks
