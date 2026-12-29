#pragma once

#include <AnimationGraph/AnimationValueRef.h>
#include <AnimationGraph/AnimationValueType.h>
#include <AnimationGraphTools/AnimationSourceNode.h>
#include <Core/Text/Name.h>

namespace rocks {

// 값 노드의 출력 핀 하나와, 프로그램에서 그 값이 있는 자리다. 파라미터 노드면 파라미터의 자리다.
struct AnimationSourceValue {
    AnimationSourceNode source;
    Name pin;
    AnimationValueRef value;
    // 그 자리를 읽는 타입이다. 문서의 핀은 컴파일한 뒤에 바뀌었을 수 있다.
    AnimationValueType type = AnimationValueType::Float;
};

} // namespace rocks
