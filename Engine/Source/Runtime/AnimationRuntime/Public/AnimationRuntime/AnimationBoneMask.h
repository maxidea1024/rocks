#pragma once

#include <AnimationRuntime/BlendMaskEntry.h>
#include <Core/Containers/Array.h>
#include <Core/Text/Name.h>

namespace rocks {

// 스켈레톤의 블렌드 마스크 하나다(BlendMask 방식의 BoneBlendProfile). 애니메이션 그래프의 본별
// 섞기가 이름으로 찾는다(Docs/Design/AnimationGraph 14.2절).
struct AnimationBoneMask {
    explicit AnimationBoneMask(Allocator& allocator) noexcept : entries(allocator) {
    }

    Name name;
    // 스켈레톤에 적힌 순서다.
    Array<BlendMaskEntry> entries;
};

} // namespace rocks
