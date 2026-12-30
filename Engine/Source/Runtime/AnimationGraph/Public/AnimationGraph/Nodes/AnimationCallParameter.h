#pragma once

#include <AnimationGraph/AnimationValueType.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 부르는 노드가 핀으로 이어 주는 파라미터 하나다(AnimationCallGraphProperties).
ROCKS_STRUCT()
struct AnimationCallParameter {
    ROCKS_GENERATED_BODY()

    // 불린 그래프의 파라미터 이름과 타입이다. 다르면 컴파일이 실패한다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") Name name;
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    AnimationValueType type = AnimationValueType::Float;
};

} // namespace rocks
