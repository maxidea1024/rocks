#pragma once

#include <AnimationRuntime/Composition/AnimationSlotGroupMember.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks {

class NamePool;
class Skeleton;

// skeleton의 모든 슬롯과 그 그룹을 out 뒤에 덧붙인다. 스켈레톤에 적혀 있지 않은 DefaultSlot은
// DefaultGroup으로 더한다(FindAnimationSlotGroup과 같다). names는 skeleton의 이름을 만든 pool이다.
//
// 오류: 이름을 만들지 못함, 할당 실패. 실패하면 out의 뒤쪽은 정하지 않는다.
ROCKS_ANIMATIONRUNTIME_API Result<void>
ReadAnimationSlotGroups(const Skeleton& skeleton, NamePool& names,
                        Array<AnimationSlotGroupMember>& out) noexcept;

// slots에서 slot이 속한 그룹이다. 없으면 null이다.
ROCKS_ANIMATIONRUNTIME_API const Name*
FindAnimationSlotGroupName(Span<const AnimationSlotGroupMember> slots, Name slot) noexcept;

} // namespace rocks
