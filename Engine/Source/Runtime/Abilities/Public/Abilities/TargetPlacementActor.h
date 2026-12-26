#pragma once

#include <Abilities/TargetGroundActor.h>
#include <Base/InitializerList.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <World/Actor.h>

namespace rocks {

// 바닥을 고르며 거기에 놓을 물체를 미리 보여 준다(UE AGameplayAbilityTargetActor_ActorPlacement —
// Docs/Design/Abilities 7.4절). 고른 것은 TargetGroundActor와 같고, 만드는 일은 능력이 한다.
//
// 미리보기는 placedClass의 메시만 본뜬 다른 Actor다. 놓을 물체의 게임 코드는 돌지 않는다. 스킨
// 메시는 기본 자세이고, OnAwake에서 더하는 컴포넌트는 보이지 않는다. 충돌은 없다.
//
// 사용 예:
//   (void)WaitTargetsTask::Start(
//       *this, {.type = ClassRef<AbilityTargetActor>::Of<TargetPlacementActor>()},
//       [&](ObjectHandle actor) noexcept {
//           return world.With<TargetPlacementActor>(
//               actor, [&](TargetPlacementActor& placement) noexcept {
//                   placement.placedClass = turretClass;
//                   placement.collisionRadius = 100.0;
//                   return placement.previewMaterial.TryAssign(hologram);
//               });
//       },
//       [this](TargetAnswer answer, const AbilityTargetData& targets) noexcept {
//           if (answer == TargetAnswer::Chosen) { BuildTurret(*targets.TargetLocation(0)); }
//           (void)End();
//       });
ROCKS_CLASS()
class ROCKS_ABILITIES_API TargetPlacementActor : public TargetGroundActor {
    ROCKS_GENERATED_BODY()

public:
    explicit TargetPlacementActor(Allocator& allocator) noexcept;
    ~TargetPlacementActor() noexcept;

    // 조준하는 동안 둔 미리보기 Actor다. 없으면 null이다.
    ObjectHandle Preview() const noexcept {
        return preview_;
    }

    // Sparks가 부르는 Preview다(9.5절).
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "Preview")
    WeakObjectRef<Actor> ScriptPreview() const noexcept;

    // placedClass를 정한다. Sparks에서는 클래스를 타입 인자로 준다.
    //
    // 사용 예(Sparks): UsePlacedClass<Turret>();
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "UsePlacedClass")
    void ScriptUsePlacedClass(ClassRef<Actor> type) noexcept {
        placedClass = type;
    }

    // 놓을 물체다. 정해야 한다.
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Placement") ClassRef<Actor> placedClass;
    // 미리보기의 방향(도)이다. 조준하는 동안 바꿀 수 있다. 고른 자리에는 방향이 없으므로 능력이 이
    // 값으로 만든다. Actor 자신의 방향(Sparks `Rotation`)과는 다른 값이다.
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Placement") Rotator<double> placedRotation;
    // 미리보기의 모든 슬롯에 쓸 머티리얼이다. 비면 물체의 것을 그대로 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Placement") SoftObjectRef<Object> previewMaterial;
    // 놓을 수 없는 자리일 때 쓸 머티리얼이다. 비면 previewMaterial이다. previewMaterial이 있어야
    // 한다.
    ROCKS_PROPERTY(Edit, Category = "Placement") SoftObjectRef<Object> blockedMaterial;

protected:
    Result<void> CheckSettings() const noexcept override;
    // 재정의는 기반을 부른다.
    void OnStartTargeting() noexcept override;
    void OnStopTargeting() noexcept override;
    void OnAim() noexcept override;

private:
    ROCKS_NATIVE() ObjectHandle preview_ {};
    // 칠하지 못한 것을 알렸다.
    ROCKS_NATIVE() bool paintReported_ = false;
};

} // namespace rocks
