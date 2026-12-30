#pragma once

#include <AnimationGraph/AnimationValueRef.h>
#include <AnimationGraphTools/AnimationSourceNode.h>
#include <Core/Text/Name.h>

namespace rocks {

// 값 노드의 출력 핀 하나와, 프로그램에서 그 값이 있는 자리다. 파라미터 노드면 파라미터의 자리다.
struct AnimationSourceValue {
    AnimationSourceNode source;
    Name pin;
    AnimationValueRef value;
};

} // namespace rocks
