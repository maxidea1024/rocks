#pragma once

#include <Meta/Annotations.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Actor.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

namespace rocks {

// 스켈레탈 메시를 배치하는 Actor다(UE ASkeletalMeshActor — Docs/Design/EngineRuntime 38.9절).
// 선언 root SkeletalMeshComponent의 기본값: 보이기 기반 pose Tick AlwaysTickPose, 충돌 profile
// "PhysicsActor"(UE SkeletalMeshActor.cpp 생성자).
//
// 사용 예:
//   auto placed = world.SpawnActor<SkeletalMeshActor>();
//   const ObjectHandle mesh = world.With<SkeletalMeshActor>(placed.Value(),
//       [](SkeletalMeshActor& actor) noexcept { return actor.SkeletalMeshComponentHandle();
//       }).Value();
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_WORLDINTEGRATION_API SkeletalMeshActor : public Actor {
    ROCKS_GENERATED_BODY()

public:
    // UE UCollisionProfile::PhysicsActor_ProfileName이다.
    static constexpr const char* SkeletalMeshActorCollisionProfileName = "PhysicsActor";

    explicit SkeletalMeshActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    // 선언 root SkeletalMeshComponent다(SpawnActor부터 있다, 파괴되면 null).
    ObjectHandle SkeletalMeshComponentHandle() const noexcept {
        return skeletalMeshComponent.Handle();
    }

    // 애니메이션 이벤트(notify)를 처리할지다(적용은 CM7e).
    bool ShouldDoAnimNotifies() const noexcept {
        return shouldDoAnimNotifies_;
    }

    void SetShouldDoAnimNotifies(bool notify) noexcept {
        (void)AssignShouldDoAnimNotifies(notify);
    }

    // 선언 root의 기본값을 정한다(Docs/Design/Prefab 10.2절 — SpawnActor·로드 instancing이 부른다).
    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<SkeletalMeshComponent> skeletalMeshComponent;

private:
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "shouldDoAnimNotifies", Edit, Advanced,
                   Category = "Animation")
    bool shouldDoAnimNotifies_ = true;
    ROCKS_SETTER(AssignShouldDoAnimNotifies, shouldDoAnimNotifies_)
};

} // namespace rocks
