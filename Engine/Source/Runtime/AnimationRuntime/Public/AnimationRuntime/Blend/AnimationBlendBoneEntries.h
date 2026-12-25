#pragma once

#include <Animation/Blend/AnimationBlendBoneSpeed.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks {

class PoseSkeleton;

// 본별 속도에 들지 않는 본의 항목 번호다.
inline constexpr int32 NoAnimationBlendBoneEntry = -1;

// 본마다 쓸 본별 속도 항목의 번호를 out에 만든다(UE UBlendSpace::GetPerBoneInterpolationIndex —
// Docs/Design/AnimationBlend 5.2절). 항목은 그 본과 자손에 쓰고, 겹치면 더 가까운 본의 항목이다.
// 어느 항목에도 들지 않으면 NoAnimationBlendBoneEntry다. 메시에 없는 본의 항목은 건너뛴다.
//
// 인자: speeds는 AnimationBlendData::boneSpeeds다. out은 bones의 본 번호 순서로 채운다.
// 오류: 할당 실패. 실패하면 out은 그대로다. 메시와 블렌드가 바뀔 때만 부른다.
ROCKS_ANIMATIONRUNTIME_API Result<void>
BuildAnimationBlendBoneEntries(const PoseSkeleton& bones,
                               Span<const AnimationBlendBoneSpeed> speeds,
                               Array<int32>& out) noexcept;

} // namespace rocks
