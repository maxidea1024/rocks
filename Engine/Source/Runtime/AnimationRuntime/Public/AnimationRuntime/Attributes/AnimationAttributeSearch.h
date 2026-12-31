#pragma once

#include <Animation/AnimationAttributeLookup.h>
#include <AnimationRuntime/Attributes/AnimationAttributeKey.h>
#include <AnimationRuntime/Attributes/AnimationAttributeValue.h>

namespace rocks {

class AnimationAttributeSet;
class PoseSkeleton;

// key의 본에서 시작해 lookup이 정한 데까지 위로 올라가며 이름과 타입이 같은 속성을
// 찾는다(Docs/Design/AnimationRuntime 10.5절). 가장 가까운 본의 것이고, 없거나 key의 본이 bones에
// 없으면 nullptr이다.
//
// 사용 예:
//   const AnimationAttributeValue* grip = FindAnimationAttribute(
//       channels.attributes, bones, {hand, gripName, AnimationAttributeType::Transform},
//       AnimationAttributeLookup::ParentHierarchy);
//
// 수명: 결과는 attributes를 바꾸면 무효다.
ROCKS_ANIMATIONRUNTIME_API const AnimationAttributeValue*
FindAnimationAttribute(const AnimationAttributeSet& attributes, const PoseSkeleton& bones,
                       const AnimationAttributeKey& key, AnimationAttributeLookup lookup) noexcept;

} // namespace rocks
