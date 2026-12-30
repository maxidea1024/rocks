#pragma once

#include <Abilities/TargetTraceActor.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>
#include <World/Physics/HitResult.h>

namespace rocks {

// 바라보는 곳 아래의 바닥을 고른다(UE AGameplayAbilityTargetActor_GroundTrace —
// Docs/Design/Abilities 7.4절). 고른 것은 바닥에 닿는 자리가 location인 HitResult 하나다. 바닥이
// 없으면 확인을 들어도 고르지 않는다.
//
// 크기를 주면 그만한 물체가 설 자리를 찾는다. 겨눈 자리에 들어가지 않으면 시작점 쪽으로 당긴다.
//
// 사용 예(지름 2 m, 높이 3 m의 포탑이 설 자리):
//   return world.With<TargetGroundActor>(actor, [](TargetGroundActor& ground) noexcept {
//       ground.maxRange = 2000.0;
//       ground.collisionRadius = 100.0;
//       ground.collisionHeight = 300.0;
//       ground.maxSlope = 30.0;
//   });
ROCKS_CLASS()
class ROCKS_ABILITIES_API TargetGroundActor : public TargetTraceActor {
    ROCKS_GENERATED_BODY()

public:
    // 기울기를 보지 않는 maxSlope다(도).
    static constexpr double AnySlope = 90.0;

    explicit TargetGroundActor(Allocator& allocator) noexcept;
    ~TargetGroundActor() noexcept;

    // 놓을 것의 반지름이다(cm). 0이면 크기를 보지 않는다.
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Ground") double collisionRadius = 0.0;
    // 놓을 것의 높이다(cm). 지름보다 크면 캡슐이고 아니면 구다.
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Ground") double collisionHeight = 0.0;
    // 바닥이 될 수 있는 가장 가파른 기울기다(도).
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Ground") double maxSlope = AnySlope;

protected:
    Result<void> CheckSettings() const noexcept override;
    Result<void> FindAim() noexcept override;
    bool CanConfirm() const noexcept override;
    // 바닥의 Actor는 겨누는 대상이 아니다.
    ObjectHandle AimActor() const noexcept override;

private:
    // from에서 곧게 내려가 만나는 바닥을 ground에 쓴다. 바닥이 될 수 없는 것을 만났으면 그것을 쓰고
    // 거짓이다. 아무것도 만나지 않으면 그대로 두고 거짓이다.
    Result<bool> FindGround(const Vec3d& from, HitResult& ground) const noexcept;

    // 놓을 것이 shape일 때 중심 from에서 곧게 내려가 설 자리를 ground에 쓴다.
    Result<bool> FindStand(const Vec3d& from, const CollisionShape& shape,
                           HitResult& ground) const noexcept;

    // aimed의 바닥에서 source 쪽으로 당기며 설 자리를 찾는다. ground의 location은 바닥에 닿는
    // 자리다.
    Result<bool> FindRoom(const Vec3d& source, const HitResult& aimed,
                          HitResult& ground) const noexcept;

    bool IsGround(const HitResult& hit) const noexcept;
};

} // namespace rocks
