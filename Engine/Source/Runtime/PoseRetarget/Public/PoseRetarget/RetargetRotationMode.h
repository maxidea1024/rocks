#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 사슬의 본이 회전을 원본의 어디에서 보는지다(Docs/Design/PoseRetarget 3.2절 — UE
// EFKChainRotationMode).
ROCKS_ENUM()
enum class RetargetRotationMode : uint8 {
    // 사슬의 길이로 잰 같은 비율이다. 본 수가 달라도 굽은 모양이 고르게 나뉜다.
    Interpolated,
    // 시작에서 같은 번째다. 원본이 모자라면 마지막 본이다.
    OneToOne,
    // 끝에서 같은 번째다. 대상이 남으면 앞쪽 본은 부모를 따라간다.
    OneToOneReversed,
    // Interpolated 뒤에 뼈의 끝이 원본 사슬의 선 위에 오게 돌린다.
    MatchChain,
    // MatchChain과 같되 원본의 선을 대상의 길이로 맞춘 뒤에 돌린다.
    MatchScaledChain,
    // 비율이 가장 가까운 본의 local 회전을 옮긴다. 두 본의 축이 같을 때만 맞다.
    CopyLocal,
    // 보지 않는다. 부모를 따라간다.
    None,
};

} // namespace rocks
