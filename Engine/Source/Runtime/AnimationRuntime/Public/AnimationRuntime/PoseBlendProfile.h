#pragma once

#include <Animation/BoneBlendProfileMode.h>
#include <Core/Containers/Array.h>
#include <Core/Text/Name.h>

namespace rocks {

// 스켈레톤의 본별 블렌드 프로필 하나를 메시의 본 번호로 옮긴 것이다(Docs/Design/AnimationRuntime
// 3.3절). BuildPoseSkeleton이 만든다.
struct PoseBlendProfile {
    explicit PoseBlendProfile(Allocator& allocator) noexcept : scales(allocator) {
    }

    Name name;
    BoneBlendProfileMode mode = BoneBlendProfileMode::WeightFactor;
    // 본 번호 순서다. 프로필에 없는 본은 1이다.
    Array<float> scales;
};

} // namespace rocks
