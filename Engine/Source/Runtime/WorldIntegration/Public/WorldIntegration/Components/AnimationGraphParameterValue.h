#pragma once

#include <AnimationGraph/AnimationGraphValue.h>
#include <AnimationGraph/AnimationValueType.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 애니메이션 그래프의 파라미터 하나에 준 값이다(Docs/Design/AnimationGraph 15.3절). 컴포넌트가
// 레벨에 저장하는 시작 값과 게임이 준 값을 이렇게 갖는다. 타입을 함께 적으므로 그래프를 로드하기
// 전에도 읽을 수 있다. 이름과 타입이 그래프의 선언과 같아야 쓰인다.
//
// 사용 예(시작 값 하나):
//   AnimationGraphParameterValue speed;
//   speed.name = speedName;                       // "Speed"
//   speed.type = AnimationValueType::Float;
//   speed.value.x = 320.0f;
//   if (auto set = mesh.SetInitialAnimationParameters({&speed, 1}); !set) { return set; }
ROCKS_STRUCT()
struct AnimationGraphParameterValue {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Parameter",
                   Help = "Name of a parameter declared by the animation graph.")
    Name name;
    ROCKS_PROPERTY(Edit, Category = "Parameter",
                   Help = "Type of the value. It must match the declared parameter.")
    AnimationValueType type = AnimationValueType::Float;
    // type이 쓰는 칸만 뜻이 있다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") AnimationGraphValue value;
};

} // namespace rocks
