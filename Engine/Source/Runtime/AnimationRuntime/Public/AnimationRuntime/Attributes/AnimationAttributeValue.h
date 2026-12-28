#pragma once

#include <Animation/AnimationAttributeType.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Core/Variant.h>

namespace rocks {

// 속성의 글이다. 여러 pose가 함께 쓰므로 복사할 때 할당하지 않는다. nullptr은 빈 글이다.
//
// 글은 마지막 pose가 놓을 때 만든 할당기로 돌아간다. 그래서 그 할당기는 어느 스레드에서나 쓸 수
// 있어야 하고, 글이 든 모든 묶음과 섞는 객체보다 오래 살아야 한다.
using AnimationAttributeText = SharedPtr<const String>;

// 애니메이션 속성의 값이다(Docs/Design/AnimationRuntime 10.1절). 대안의 순서는
// AnimationAttributeType의 번호와 같다.
//
// 사용 예:
//   AnimationAttributeValue value = 3;                          // Int
//   if (const int32* step = value.TryGet<int32>()) { Use(*step); }
using AnimationAttributeValue =
    Variant<float, int32, Vec3, Quat, Transform3f, AnimationAttributeText>;

// value에 든 값의 타입이다.
inline AnimationAttributeType
AnimationAttributeTypeOf(const AnimationAttributeValue& value) noexcept {
    return static_cast<AnimationAttributeType>(value.Index());
}

// type의 기본값이다. 그 속성이 없는 pose는 이 값을 가진 것으로 본다.
ROCKS_ANIMATIONRUNTIME_API AnimationAttributeValue
DefaultAnimationAttributeValue(AnimationAttributeType type) noexcept;

// 타입과 값이 같은지다. 글은 내용을 견준다.
ROCKS_ANIMATIONRUNTIME_API bool
IsSameAnimationAttributeValue(const AnimationAttributeValue& left,
                              const AnimationAttributeValue& right) noexcept;

} // namespace rocks
