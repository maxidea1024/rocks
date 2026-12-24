#pragma once

#include <Abilities/AbilityTargetActor.h>
#include <Base/InitializerList.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>

namespace rocks {

// source에서 radius 안에 있는 모두를 고른다(UE AGameplayAbilityTargetActor_Radius —
// Docs/Design/Abilities 7.4절). 고른 것은 가까운 순서의 AbilityTargetActors 하나다. 거리는 Actor의
// 자리로 잰다. 아무도 없으면 빈 목록이다. 벽에 가린 것도 고른다. 몸 Actor도 고르므로 빼려면
// filter.self를 ExceptSelf로 한다.
//
// 사용 예(주위 5 m를 바로 고른다):
//   (void)WaitTargetsTask::Start(
//       *this,
//       {.type = ClassRef<AbilityTargetActor>::Of<TargetRadiusActor>(),
//        .confirm = TargetConfirm::Instant},
//       [&](ObjectHandle actor) noexcept {
//           return world.With<TargetRadiusActor>(actor, [](TargetRadiusActor& area) noexcept {
//               area.radius = 500.0;
//               area.filter.self = AbilityTargetSelf::ExceptSelf;
//           });
//       },
//       [this](TargetAnswer, const AbilityTargetData& targets) noexcept { Shock(targets); });
ROCKS_CLASS()
class ROCKS_ABILITIES_API TargetRadiusActor : public AbilityTargetActor {
    ROCKS_GENERATED_BODY()

public:
    explicit TargetRadiusActor(Allocator& allocator) noexcept;
    ~TargetRadiusActor() noexcept;

    // 형상이 이 구에 닿으면 안에 있는 것이다(cm).
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Radius") double radius = 0.0;
    // 충돌 object type이 Pawn인 것만 찾는다. 끄면 모든 물체를 찾는다.
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Radius") bool pawnsOnly = true;

protected:
    Result<void> CheckSettings() const noexcept override;
    void OnAim() noexcept override;
    // 구의 가운데다. 가늠쇠의 크기를 반지름에 맞추면 범위가 보인다.
    Vec3d AimLocation() const noexcept override;
    Result<void> CollectTargets(AbilityTargetData& targets) noexcept override;

private:
    // 마지막 OnAim의 source 자리다.
    ROCKS_NATIVE() Vec3d center_ {};
};

} // namespace rocks
