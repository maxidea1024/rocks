#pragma once

#include <AnimationRuntime/PoseSkeletonWarning.h>
#include <Core/Containers/Array.h>

namespace rocks {

// BuildPoseSkeleton의 부수 보고다(Docs/Design/AnimationRuntime 3.3절). 연결을 만드는 쪽(skinned
// 컴포넌트)이 경고를 로그로 남긴다.
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다.
struct PoseSkeletonReport {
    explicit PoseSkeletonReport(Allocator& allocator) noexcept : warnings(allocator) {
    }

    // 발생 순서(가상 본 → 소켓)다.
    Array<PoseSkeletonWarning> warnings;
};

} // namespace rocks
