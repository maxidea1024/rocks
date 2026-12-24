#pragma once

#include <Abilities/TargetReticleFacing.h>
#include <Base/InitializerList.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>
#include <World/SceneComponent.h>

namespace rocks {

class AbilityTargetActor;

// 조준하는 동안 겨누는 자리에 두는 Actor다(UE AGameplayAbilityWorldReticle — Docs/Design/Abilities
// 7.4절). 조준 Actor의 reticleClass에 정하면 그 Actor가 만들고, 옮기고, 없앤다. 충돌은 꺼 둔다.
//
// 사용 예(고를 수 있으면 초록, 없으면 빨강):
//   ROCKS_CLASS()
//   class BlastCircle final : public TargetReticle {
//       ROCKS_GENERATED_BODY()
//   public:
//       using TargetReticle::TargetReticle;
//   protected:
//       void OnAimChanged() noexcept override { Tint(CanChoose() ? Green : Red); }
//       ROCKS_PROPERTY(Subobject) ObjectRef<DecalComponent> circle;   // base에 붙는다
//   };
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_ABILITIES_API TargetReticle : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit TargetReticle(Allocator& allocator) noexcept;
    ~TargetReticle() noexcept;

    // 지금 확인하면 고를 수 있는지다.
    ROCKS_FUNCTION(ScriptCallable, Pure) bool CanChoose() const noexcept {
        return canChoose_;
    }

    // 겨누는 Actor다. 없으면 null이다.
    ObjectHandle TargetActor() const noexcept {
        return target_;
    }

    // Sparks가 부르는 TargetActor다(9.5절).
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "TargetActor")
    WeakObjectRef<Actor> ScriptTargetActor() const noexcept;

    // Sparks가 재정의하는 OnAimChanged다. 그 기본 본문이 부른다.
    ROCKS_FUNCTION(ScriptOverridable) virtual void ReceiveAimChanged() noexcept;

    // 겨누는 Actor가 있으면 그 Actor의 자리에 놓는다.
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Reticle") bool snapToActor = false;
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Reticle")
    TargetReticleFacing facing = TargetReticleFacing::World;

protected:
    // 처음 놓였거나 CanChoose나 TargetActor가 바뀌었다. 새 자리로 옮긴 다음이다.
    virtual void OnAimChanged() noexcept;

    ROCKS_PROPERTY(Subobject, Root) ObjectRef<SceneComponent> base;

private:
    friend class AbilityTargetActor;

    // 조준 Actor가 겨눌 때마다 부른다. source는 시작점이다.
    void Place(const Vec3d& location, const Vec3d& source, ObjectHandle target,
               bool canChoose) noexcept;

    ROCKS_NATIVE() ObjectHandle target_ {};
    ROCKS_NATIVE() bool canChoose_ = false;
    ROCKS_NATIVE() bool placed_ = false;
};

} // namespace rocks
