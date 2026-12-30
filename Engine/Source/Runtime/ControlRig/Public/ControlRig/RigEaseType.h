#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// Ease 노드가 값을 휘는 모양이다(UE ERigVMAnimEasingType, 번호도 같다. Docs/Design/ControlRig
// 10.8절). In은 처음에, Out은 끝에 느리고 InOut은 둘 다다. 저장하는 값이라 번호를 바꾸지 않는다.
// 새 계열은 셋씩 뒤에 더한다.
ROCKS_ENUM()
enum class RigEaseType : uint8 {
    Linear = 0,
    QuadraticIn = 1,
    QuadraticOut = 2,
    QuadraticInOut = 3,
    CubicIn = 4,
    CubicOut = 5,
    CubicInOut = 6,
    QuarticIn = 7,
    QuarticOut = 8,
    QuarticInOut = 9,
    QuinticIn = 10,
    QuinticOut = 11,
    QuinticInOut = 12,
    SineIn = 13,
    SineOut = 14,
    SineInOut = 15,
    CircularIn = 16,
    CircularOut = 17,
    CircularInOut = 18,
    ExponentialIn = 19,
    ExponentialOut = 20,
    ExponentialInOut = 21,
    ElasticIn = 22,
    ElasticOut = 23,
    ElasticInOut = 24,
    BackIn = 25,
    BackOut = 26,
    BackInOut = 27,
    BounceIn = 28,
    BounceOut = 29,
    BounceInOut = 30
};

inline constexpr uint32 RigEaseTypeCount = 31;

} // namespace rocks
