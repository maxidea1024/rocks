#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 동기 그룹에서 재생이 맡는 역할이다(Docs/Design/AnimationGraph 7.1절, UE EAnimGroupRole). 번호는
// 저장 값이라 바꾸지 않는다.
ROCKS_ENUM()
enum class AnimationSyncRole : uint8 {
    // 누적 가중이 가장 크면 이끈다.
    CanLead = 0,
    // 늘 이끈다. 여럿이면 가장 나중에 갱신한 것이다.
    AlwaysLead = 1,
    // 따르기만 한다. 따르는 것뿐이면 가중이 가장 큰 것이 이끈다.
    AlwaysFollow = 2,
    // 가중이 1이 된 다음 갱신부터 들어간다. 그 뒤로 사라질 때까지 CanLead다.
    LeadWhenBlended = 3,
    // 가중이 1이 된 다음 갱신부터 들어간다. 그 뒤로 사라질 때까지 AlwaysFollow다.
    FollowWhenBlended = 4,
    // 이끌 때만 그룹에 있다. 이끌지 못하면 혼자 진행한다.
    ExclusiveLead = 5
};

inline constexpr uint32 AnimationSyncRoleCount = 6;

// 시간을 값으로 받는 표본이 맡을 수 있는 역할인지다. 그룹이 시간을 바꿀 수 없어 이끌기만 한다.
constexpr bool CanSampleTakeSyncRole(AnimationSyncRole role) noexcept {
    return role == AnimationSyncRole::CanLead || role == AnimationSyncRole::AlwaysLead ||
           role == AnimationSyncRole::ExclusiveLead;
}

} // namespace rocks
