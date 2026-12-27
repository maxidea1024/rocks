#pragma once

#include <AnimationRuntime/AnimationClipData.h>
#include <Base/NumericLimits.h>
#include <Core/Memory/SharedPtr.h>

namespace rocks {

// 기준 클립이 없다는 번호다.
inline constexpr uint32 NoSharedAnimationClip = NumericLimits<uint32>::Max();

// 재생 자료가 함께 쓰는 클립 하나다. 컴포지션(Docs/Design/AnimationComposition 4.5절)과 애니메이션
// 블렌드(Docs/Design/AnimationBlend 3.3절)가 쓴다. 사본은 같은 클립 데이터를 가리킨다.
struct SharedAnimationClip {
    // 재생 자료에 들어간 클립은 늘 있다.
    SharedPtr<const AnimationClipData> data;
    // 가산 기준 pose(Scaled·Frame)를 내는 클립의 번호다(같은 재생 자료의 clips). 필요 없거나
    // 에셋에서 비어 있으면 NoSharedAnimationClip이다.
    uint32 baseClip = NoSharedAnimationClip;
};

} // namespace rocks
