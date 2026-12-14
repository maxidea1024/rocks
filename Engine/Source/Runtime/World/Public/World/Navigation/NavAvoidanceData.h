#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 회피 대상 하나의 자료다(Docs/Design/AiRuntime 10.7절 — UE FNavAvoidanceData). AvoidanceManager가
// id마다 쥐고 회피 속도 계산이 읽는다. 값은 AvoidanceManager::MakeAvoidanceData로 만든다(반경 확장·
// 수명이 manager 설정이다).
//
// - center: 원점(cm — 캐릭터 발), velocity: 속도(cm/s, z는 0 — 2D 회피)
// - radius: 반경 × manager 확장 배율, halfHeight: 높이 거르기 반 높이(cm)
// - weight: 0–1로 자른 무게, overrideWeightTime: 이 World 시각(초)까지 max weight(VO로 다룬다)
// - remainingTimeToLive: 남은 수명(초 — 0 이하면 만료), testRadius2D: 다른 대상을 살필 수평 반경
// - groupMask·groupsToAvoid·groupsToIgnore: NavAvoidanceMask bit
struct NavAvoidanceData {
    Vec3d center{};
    Vec3d velocity{};
    float radius = 0.0f;
    float halfHeight = 0.0f;
    float weight = 0.0f;
    double overrideWeightTime = 0.0;
    float remainingTimeToLive = 0.0f;
    float testRadius2D = 0.0f;
    uint32 groupMask = 0;
    uint32 groupsToAvoid = 0;
    uint32 groupsToIgnore = 0;

    // 만료되었는지다(UE ShouldBeIgnored).
    bool ShouldBeIgnored() const noexcept {
        return remainingTimeToLive <= 0.0f;
    }

    // otherGroupMask 대상을 피하지 않는지다(UE ShouldIgnoreGroup).
    bool ShouldIgnoreGroup(uint32 otherGroupMask) const noexcept {
        return (groupsToAvoid & otherGroupMask) == 0 || (groupsToIgnore & otherGroupMask) != 0;
    }
};

} // namespace rocks
