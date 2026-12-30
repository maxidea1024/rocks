#pragma once

#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>

namespace rocks {

// RVO 회피 대상이다(Docs/Design/AiRuntime 10.8절 — UE IRVOAvoidanceInterface). 캐릭터 이동이
// 구현하고 AvoidanceManager가 등록·자료 갱신·회피 속도 계산 때 읽는다. id는 manager가 정해
// SetRvoAvoidanceUid로 돌려준다.
//
// 사용 예(manager 쪽):
//   if (auto cast = ObjectCast<IRvoAvoidance>(object); cast && cast.Value() != nullptr) {
//       const Vec3d origin = cast.Value()->RvoAvoidanceOrigin();
//   }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_INTERFACE(NativeOnly)
class ROCKS_WORLD_API IRvoAvoidance {
    ROCKS_GENERATED_BODY()

public:
    // manager가 정한 id·무게를 넣는다(UE SetRVOAvoidanceUID·SetRVOAvoidanceWeight).
    virtual void SetRvoAvoidanceUid(int32 uid) noexcept = 0;
    virtual void SetRvoAvoidanceWeight(float weight) noexcept = 0;

    virtual int32 RvoAvoidanceUid() const noexcept = 0;
    // 0–1이다(1이면 피하지 않고 다른 쪽이 비킨다).
    virtual float RvoAvoidanceWeight() const noexcept = 0;
    // 회피 원점(cm — 캐릭터는 발 위치)·반경·halfHeight(cm)다.
    virtual Vec3d RvoAvoidanceOrigin() const noexcept = 0;
    virtual float RvoAvoidanceRadius() const noexcept = 0;
    virtual float RvoAvoidanceHeight() const noexcept = 0;
    // 다른 대상을 살필 수평 반경(cm)이다(UE GetRVOAvoidanceConsiderationRadius).
    virtual float RvoAvoidanceConsiderationRadius() const noexcept = 0;
    // 회피 계산에 쓸 속도(cm/s)다(UE GetVelocityForRVOConsideration).
    virtual Vec3d VelocityForRvoConsideration() const noexcept = 0;
    // 자기 그룹·피할 그룹·무시할 그룹 bit다(NavAvoidanceMask 값).
    virtual uint32 AvoidanceGroupMask() const noexcept = 0;
    virtual uint32 GroupsToAvoidMask() const noexcept = 0;
    virtual uint32 GroupsToIgnoreMask() const noexcept = 0;
    // 그룹 bit를 바꾼다(UE SetAvoidanceGroupMask·SetGroupsToAvoidMask·SetGroupsToIgnoreMask(int32)
    // — crowd 따라가기가 넘긴다, EngineRuntime 42.5.3절). 예: rvo->SetGroupsToAvoidMask(0b0110u);
    virtual void SetAvoidanceGroupMask(uint32 bits) noexcept = 0;
    virtual void SetGroupsToAvoidMask(uint32 bits) noexcept = 0;
    virtual void SetGroupsToIgnoreMask(uint32 bits) noexcept = 0;

protected:
    ~IRvoAvoidance() = default;
};

} // namespace rocks
